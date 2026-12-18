// Cheats. Codes come from the libretro cheat database bundled in romfs
// (romfs:/cheats, CC BY-SA 4.0, see tools/art/CREDITS.md) or from the user's
// own sdmc:/3ds/PSX3D/cheats/<game>.cht, which wins. Files use the RetroArch
// .cht format. The cheats switched on are remembered per game in
// the game's .codes file. Legacy .on descriptions are still read.
#define _GNU_SOURCE   // strcasestr
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <stddef.h>
#include "libretro.h"
#include "safefile.h"
#define CHEATS_FILE_MAX (2 * 1024 * 1024)   /* a bigger cheat file is skipped unread (never renamed: it is the player's) */
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "dev_switches.h"
#include "cheat_codes.h"
#include "cheat_undo.h"
#include "bb_cheatdb.h"
#include "cold_code.h"
#include "settings_turn.h"
BB_MENU_OBJECT;   /* the whole file is menu code: its strings and tables go to the linker gaps */
BB_MENU_TEXT_STRINGS;   /* its string literals go to the code gaps: constant room is the scarce kind */
#include "presets.h"
#include "safefile.h"
#include "widescreen.h"
#include "bb_system.h"
#include "bb_pause.h"
#if BB_PS1_FOLDERS
#include "ps1_progress_paths.h"
#endif
extern char CdromId[10];
extern uint32_t CdromExeHash;
extern void (*psx3d_widescreen_hook)(void);
extern void (*psx3d_widescreen_state_hook)(void);
extern void psx3d_patch_clear(uint32_t address, unsigned bytes);
void *ws_memory(void) { return retro_get_memory_data(RETRO_MEMORY_SYSTEM_RAM); }
void ws_invalidate(uint32_t a, unsigned n) { psx3d_patch_clear(a, n); }

#define DB_FILE  "romfs:/cheats/ps1.bbc"
enum { LINE_MAX_BYTES = 1 << 16, USER_INDEX_MAX = 1 << 14, WANT_MAX = 4096, SOURCES_MAX = 255 };
#define ON_BYTES_MAX (64u << 10)   // the text of bundled cheats that are on, kept while a game runs
#define NO_ROW (~0u)
#define SWITCH_LINE_MAX (LINE_MAX_BYTES + 32)

// the player's own cheats (<game>.txt and <game>.cht); desc and code are ours
typedef struct { char *desc, *code; bool on; } cheat_t;
// a bundled cheat that is on: its text stays in memory; row: its row of the open list (NO_ROW: not shown)
typedef struct { char *desc, *code; uint64_t hash; unsigned row; bool downloaded; } on_t;

/* Memory: the game's own cheats and the bundled cheats that are on are all a running game holds. The cheats screen
 * opens the bundled lists (bb_cheatdb.h), which are read row by row from the packed file: block tables, a row
 * cache, three inflated blocks of a few KB, and 4 bytes a row when rows are hidden or lists merged. */
/* One block on the heap while a game is loaded (cheats_load .. cheats_unload): the zeroed state the menu files may take is small. */
typedef struct {
	cheat_t *cheats;
	int ncheats, ncap;
	on_t *act;
	int nact, actcap;
	char **missing;
	unsigned nmissing;
	unsigned act_bytes;
	bb_cheatlist *list;
	uint32_t *sources;     // the packed lists that fit this game, best first
	int nsources;
	bool sources_known;
	uint8_t sources_file;  // which file the record numbers belong to (bb_cheatdb source)
	bool load_failed;
	bool unwritable;       // a switches file that could not be read is never written over
	bool user_loaded;      // the player's own list is in memory (only while a cheats screen is open: a running game keeps the codes in the core)
	bool screen;           // a cheats screen is open
	int user_on;           // how many of the player's own cheats are on (kept while the list is not in memory)
	bool game_starting;    // cheats_load applies the remembered ones before the first frame
	const char *refusal;
	char *game;            // the loaded game's name, made when it loads (a name is not a static buffer)
	cheat_undo *undo;      // what the cheats on wrote over (cheat_undo.h)
	char msg[64];
} cstate;
static cstate *S;
#define cheats (S->cheats)
#define ncheats (S->ncheats)
#define ncap (S->ncap)
#define act (S->act)
#define nact (S->nact)
#define actcap (S->actcap)
#define act_bytes (S->act_bytes)
#define list (S->list)
#define sources (S->sources)
#define nsources (S->nsources)
#define sources_known (S->sources_known)
#define load_failed (S->load_failed)
#define game_starting (S->game_starting)
#define refusal (S->refusal)
#define game (S->game)
#define user_loaded (S->user_loaded)
/* the core calls this after a state, postcard or rewind put other RAM in place */
static void cheats_state_loaded(void)
{
	if (S)
		cheat_undo_clear_saved(S->undo);
	ws_state_loaded();
}
/* the game was reset: what the cheats wrote over belongs to the game that is gone */
void cheats_game_reset(void)
{
	if (S)
		cheat_undo_clear_saved(S->undo);
}
static const char *game_name(void) { return S && game ? game : ""; }

static int act_index(unsigned row)
{
	for (int i = 0; i < nact; i++)
		if (act[i].row == row)
			return i;
	return -1;
}

/* Downloaded codes that disappeared from the current list remain visible and can be turned off. */
static BB_MENU_CODE int saved_row(int row)
{
	if (row < 0) return -1;
	if (!list) return row < nact ? row : -1;
	unsigned bundled = bb_cheatlist_count(list);
	if ((unsigned)row < bundled) return act_index((unsigned)row);
	row -= (int)bundled;
	for (int i = 0; i < nact; i++)
		if (act[i].row == NO_ROW && !row--) return i;
	return -1;
}

BB_MENU_CODE int cheats_count(void)
{
	if (!S) return 0;
	if (!list) return ncheats + nact + (!user_loaded && S->user_on > 0);
	int count = ncheats + (int)bb_cheatlist_count(list);
	for (int i = 0; i < nact; i++) count += act[i].row == NO_ROW;
	return count;
}

BB_MENU_CODE const char *cheats_desc(int i)
{
	if (!S || i < 0) return "";
	if (i < ncheats) return cheats[i].desc;
	unsigned row = (unsigned)(i - ncheats);
	if (list && row < bb_cheatlist_count(list)) {
		const char *desc = bb_cheatlist_row(list, row, NULL);
		return desc ? desc : "";
	}
	int saved = saved_row((int)row);
	return saved < 0 ? "" : act[saved].desc;
}

BB_MENU_CODE bool cheats_on(int i)
{
	if (!S || i < 0) return false;
	if (i < ncheats) return cheats[i].on;
	return saved_row(i - ncheats) >= 0 ||
	       (!list && !user_loaded && S->user_on && i == ncheats + nact);
}
bool cheats_forced(int i) { (void)i; return false; }

// "Tekken 3 (World) (GameShark).cht" -> "Tekken 3"
static void base_title(const char *name, char *out, size_t len)
{
/* Bounded truncation is intentional; preserve the validated release code layout. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(out, len, "%s", name);
#pragma GCC diagnostic pop
	char *p = strstr(out, " (");
	if (p) *p = 0;
	if ((p = strstr(out, ".cht"))) *p = 0;
}

// the first "(...)" of a name: the region, e.g. "USA"
static void region_of(const char *name, char *out, size_t len)
{
	out[0] = 0;
	const char *a = strchr(name, '('), *b = a ? strchr(a, ')') : NULL;
	if (a && b)
/* Bounded truncation is intentional; preserve the validated release code layout. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
		snprintf(out, len, "%.*s", (int)(b - a - 1), a + 1);
#pragma GCC diagnostic pop
}

// how well a database file fits the game, 0 = not at all
static int score(const char *file, const char *key)
{
	char ft[PATH_LEN], kt[PATH_LEN], fr[64], kr[64];
	if (!strcasecmp(file, key))
		return 100;
	base_title(file, ft, sizeof(ft));
	base_title(key, kt, sizeof(kt));
	if (strcasecmp(ft, kt))
		return 0;
	region_of(file, fr, sizeof(fr));
	region_of(key, kr, sizeof(kr));
	int s = 10;
	if (kr[0] && strstr(fr, kr))
		s = 60;   // same region ("USA" in "USA, Europe")
	else if (strstr(fr, "World"))
		s = 40;
	if (strstr(file, "(diff)"))
		s -= 5;   // a variant list: prefer the main one
	// Game Buster was a German device: its "World" lists carry PAL codes,
	// which write to the wrong places on a USA or Japanese disc
	if (strstr(file, "(Game Buster)") && !strstr(kr, "Europe") && !strstr(kr, "Germany") && !strstr(kr, "France"))
		s = s >= 40 ? 15 : s;
	return s;
}

static char *unquote(char *v)
{
	while (*v == ' ' || *v == '=') v++;
	if (*v == '"') v++;
	char *e = v + strlen(v);
	while (e > v && (e[-1] == '\n' || e[-1] == '\r' || e[-1] == ' ' || e[-1] == '"'))
		*--e = 0;
	return v;
}

static bool reserve(int n, bool exact)
{
	if (n <= ncap)
		return true;
	int cap = exact || n > ncap * 2 ? n : ncap * 2;
	cheat_t *grown = realloc(cheats, (size_t)cap * sizeof(*grown));
	if (!grown) {
		load_failed = true;
		return false;
	}
	memset(grown + ncap, 0, (size_t)(cap - ncap) * sizeof(*grown));
	cheats = grown;
	ncap = cap;
	return true;
}

static char *own_copy(const char *s)
{
	char *c = strdup(s);
	if (!c)
		load_failed = true;
	return c;
}

// RetroArch .cht: cheatN_desc / cheatN_code / cheatN_enable lines. A line is read whole (to LINE_MAX_BYTES); a longer
// one is refused, never split into pieces that read as other fields.
static void parse(const char *path)
{
	FILE *f = safe_text_open(path, CHEATS_FILE_MAX);
	if (!f)
		return;
	char *line = NULL;
	size_t room = 0;
	long got = 0;
	int base = ncheats;
	while (!load_failed && (got = bb_read_line(f, &line, &room, LINE_MAX_BYTES)) >= 0) {
		int idx;
		char field[16];
		if (got >= LINE_MAX_BYTES || sscanf(line, "cheat%d_%15[a-z]", &idx, field) != 2 || idx < 0 || idx >= USER_INDEX_MAX)
			continue;
		char *eq = strchr(line, '=');
		if (!eq || !reserve(base + idx + 1, false))
			continue;
		cheat_t *c = &cheats[base + idx];
		if (!strcmp(field, "desc")) {
			free(c->desc);
			c->desc = own_copy(unquote(eq));
		} else if (!strcmp(field, "code")) {
			free(c->code);
			c->code = own_copy(unquote(eq));
		}
		if (base + idx + 1 > ncheats)
			ncheats = base + idx + 1;
	}
	if (got == -2)
		load_failed = true;
	free(line);
	fclose(f);
	// drop incomplete entries and templates that need a value typed in ("?")
	int n = base;
	for (int i = base; i < ncheats; i++) {
		cheat_t c = cheats[i];
		if (!c.desc || !c.code || !c.code[0] || strchr(c.code, '?')) {
			free(c.desc);
			free(c.code);
			continue;
		}
		cheats[n++] = c;
	}
	for (int i = n; i < ncheats; i++)
		memset(&cheats[i], 0, sizeof(cheats[i]));
	ncheats = n;
	if (ncap > 64 && ncap > 2 * n) {   // a file with a high number does not keep room for every number below it
		cheat_t *less = realloc(cheats, (size_t)(n ? n : 1) * sizeof(*less));
		if (less) {
			cheats = less;
			ncap = n ? n : 1;
		}
	}
}

// Pull GameShark codes out of free text: pairs of 8 and 4 hex digits
// ("8001EDDE 241B", "8001EDDE:241B", "8001EDDE241B"), joined with '+'.
// Returns false when there are none, or when the text does not fit `out` (never a shortened code).
static bool normalize_codes(const char *in, char *out, size_t len)
{
	char *hex = malloc(strlen(in) + 1);
	size_t n = 0, o = 0;
	if (!hex)
		return false;
	for (const char *p = in; *p; p++)
		if (isxdigit((unsigned char)*p))
			hex[n++] = (char)toupper((unsigned char)*p);
		else if (n % 12 && strchr(" :+-\t\r\n", *p) == NULL) {
			free(hex);
			return false;   // something that isn't a code
		}
	hex[n] = 0;
	bool ok = n && !(n % 12);
	out[0] = 0;
	for (size_t i = 0; ok && i < n; i += 12) {
		if (o + 14 >= len) {
			ok = false;
			break;
		}
		o += snprintf(out + o, len - o, "%s%.8s %.4s", o ? "+" : "", hex + i, hex + i + 8);
	}
	free(hex);
	return ok;
}

// Plain text: a name on its own line, then its code lines under it. Lines are read whole; a line past
// LINE_MAX_BYTES is refused.
static void add_plain(const char *name, const char *codes)
{
	if (!name || !codes || !codes[0] || !reserve(ncheats + 1, false))
		return;
	cheats[ncheats].desc = own_copy(name);
	cheats[ncheats].code = own_copy(codes);
	ncheats++;
}

static void parse_plain(const char *path)
{
	FILE *f = safe_text_open(path, CHEATS_FILE_MAX);
	if (!f)
		return;
	char *line = NULL, *codes = NULL, *name = NULL;
	size_t room = 0, clen = 0;
	long got = 0;
	while (!load_failed) {
		bool more = (got = bb_read_line(f, &line, &room, LINE_MAX_BYTES)) >= 0;
		if (got == -2)
			load_failed = true;
		if (more) {
			line[strcspn(line, "\r\n")] = 0;
			if (!line[0])
				continue;
			if (got >= LINE_MAX_BYTES)
				continue;
			char *norm = malloc(strlen(line) * 2 + 16);
			bool is_code = norm && normalize_codes(line, norm, strlen(line) * 2 + 16);
			if (is_code) {
				char *grown = realloc(codes, clen + strlen(norm) + 2);
				if (!grown)
					load_failed = true;
				else {
					codes = grown;
					clen += (size_t)sprintf(codes + clen, "%s%s", clen ? "+" : "", norm);
				}
			}
			free(norm);
			if (is_code)
				continue;
		}
		// a new name (or the end): finish the cheat before it
		add_plain(name, codes);
		free(name);
		name = NULL;
		free(codes);
		codes = NULL;
		clen = 0;
		if (!more)
			break;
		name = own_copy(line);
	}
	free(line);
	free(name);
	free(codes);
	fclose(f);
}

static bool settings_preview;

static void apply(void)
{
	if (settings_preview || !S || !user_loaded)
		return;
	const char **codes = malloc((size_t)(ncheats + nact + 1) * sizeof(*codes));
	if (!codes) {   // no memory: what is on stays on, nothing is put back or reset on a guess
		log_printf("cheats: out of memory applying the list\n");
		return;
	}
	int k = 0;
	for (int i = 0; i < ncheats; i++)
		if (cheats[i].on)
			codes[k++] = cheats[i].code;
	for (int i = 0; i < nact; i++)
		codes[k++] = act[i].code;
	// codes that went off give back what they wrote, before the core's list is rebuilt without them
	cheat_undo_sync(&S->undo, codes, k, game_starting ? NULL : ws_memory(), ws_invalidate);
	retro_cheat_reset();
	for (int i = 0; i < k; i++)
		retro_cheat_set((unsigned)i, true, codes[i]);
	free(codes);
	if (k)
		log_printf("cheats: %d on\n", k);
}

#if BB_PS1_FOLDERS
/* The game's cheat file: in its folder once moved (the running game's route, or
 * Settings before launch bound to the folder), else the 0.9.5 file. true: in the
 * folder (no loose cheats folder to make). */
static bool cheat_path(char *out, size_t cap, const char *ext)
{
	const char *folder = settings_preview ? ps1_settings_folder(game_name()) : NULL;
	if (folder) {
		if (!ps1_progress_cheat_in_folder(out, cap, folder, ext)) out[0] = 0;
		return true;
	}
	if (!settings_preview && ps1_progress_cheat_path(out, cap, game_name(), ext))
		return true;
	bbp_path(out, cap, BBP_CHEATS, BBP_LOOSE(game_name()), 0, ext);
	return false;
}
#endif

static void on_path(char *out, size_t len)
{
#if BB_PS1_FOLDERS
	cheat_path(out, len, ".on");
#else
/* Bounded truncation is intentional; preserve the validated release code layout. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	bbp_path(out, len, BBP_CHEATS, BBP_LOOSE(game_name()), 0, ".on");
#pragma GCC diagnostic pop
#endif
}

// A cheat is remembered by its code, not its description: the lists are refreshed from upstream, which rewords
// descriptions. <game>.codes holds the hash of each switched-on cheat's code (bb_cheat_hash, 16 hex digits a line;
// this build reads it first); <game>.on keeps the descriptions as before, so an older build still finds its switches.
static BB_MENU_CODE void codes_path(char *out, size_t len)
{
#if BB_PS1_FOLDERS
	cheat_path(out, len, ".codes");
#else
	bbp_path(out, len, BBP_CHEATS, BBP_LOOSE(game_name()), 0, ".codes");
#endif
}

static BB_MENU_CODE bool write_codes(void)
{
	char path[PATH_LEN];
	codes_path(path, sizeof(path));
	FILE *f = safe_begin(path);
	if (!f)
		return false;
	for (int i = 0; i < ncheats; i++)
		if (cheats[i].on)
			fprintf(f, "%016llx\n", (unsigned long long)bb_cheat_hash(cheats[i].code));
	for (int i = 0; i < nact; i++) {
		fprintf(f, "%016llx", (unsigned long long)act[i].hash);
		if (act[i].downloaded) fprintf(f, "\t%s\t%s", act[i].desc, act[i].code);
		fputc('\n', f);
	}
	for (unsigned i = 0; i < S->nmissing; i++) fprintf(f, "%s\n", S->missing[i]);
	return safe_finish(f, path, true);
}

static BB_MENU_CODE bool write_names(void)
{
	char path[PATH_LEN];
	on_path(path, sizeof(path));
	FILE *f = safe_begin(path);
	if (!f)
		return false;
	for (int i = 0; i < ncheats; i++)
		if (cheats[i].on)
			fprintf(f, "%s\n", cheats[i].desc);
	for (int i = 0; i < nact; i++)
		fprintf(f, "%s\n", act[i].desc);
	for (unsigned i = 0; i < S->nmissing; i++)
		if (!strncmp(S->missing[i], "legacy\t", 7)) fprintf(f, "%s\n", S->missing[i] + 7);
	return safe_finish(f, path, true);
}

static bool save_on(void)
{
	if (S->unwritable)
		return false;
#if BB_PS1_FOLDERS
	char routed[PATH_LEN];
	if (!cheat_path(routed, sizeof(routed), ".codes"))
#endif
		bbp_make_folders(BBP_FOLDER_CHEATS, BBP_LOOSE(NULL), false);
	if (!write_codes()) return false;
	/* .codes is authoritative. Keep the downgrade file in step when the card allows it. */
	if (!write_names()) log_printf("cheats: could not update the legacy switch file\n");
	return true;
}

// The switches the player had on, as read from <game>.codes (hashes) or, when there is none yet, from the
// descriptions in <game>.on (written by an earlier build; converted once).
typedef struct { uint64_t hash; char *desc, *code; bool taken; } want_item;
typedef struct { want_item *items; unsigned n, cap, left; bool legacy; } want_t;

static BB_MENU_CODE void want_free(want_t *w)
{
	for (unsigned i = 0; i < w->n; i++) {
		free(w->items[i].desc);
		free(w->items[i].code);
	}
	free(w->items);
}

static BB_MENU_CODE bool want_add(want_t *w, char *line)
{
	if (w->n == WANT_MAX) return false;
	if (w->n == w->cap) {
		unsigned cap = w->cap ? w->cap * 2 : 8;
		want_item *grown = realloc(w->items, cap * sizeof(*grown));
		if (!grown) return false;
		w->items = grown;
		w->cap = cap;
	}
	want_item *item = &w->items[w->n++];
	*item = (want_item){0};
	if (w->legacy || !strncmp(line, "legacy\t", 7)) {
		item->desc = strdup(line + (w->legacy ? 0 : 7));
		return item->desc != NULL;
	}
	size_t digits = strspn(line, "0123456789abcdefABCDEF");
	if (digits != 16 || (line[16] && line[16] != '\t')) return false;
	item->hash = strtoull(line, NULL, 16);
	if (!line[16]) return true;
	char *desc = line + 17, *code = strchr(desc, '\t');
	if (!code || code == desc || !code[1] || strchr(code + 1, '\t') || bb_cheat_hash(code + 1) != item->hash)
		return false;
	*code++ = 0;
	item->desc = strdup(desc);
	item->code = strdup(code);
	return item->desc && item->code;
}

#if BB_PS1_FOLDERS
/* In a game folder's Slot directory (~5-15 entries), one listing avoids 8 missing
 * stat/fopen probes when neither Cheats on.ini nor Cheats on.legacy exists. Any
 * listing error falls back to the ordinary per-file probes. */
static BB_MENU_CODE __attribute__((optimize("Os"))) bool folder_switches_absent(const char *codes_file)
{
	const char *slash = strrchr(codes_file, '/');
	if (!slash || slash == codes_file || strcasecmp(slash + 1, "Cheats on.ini")) return false;
	char dir[PATH_LEN];
	size_t n = (size_t)(slash - codes_file);
	if (n >= sizeof(dir)) return false;
	memcpy(dir, codes_file, n);
	dir[n] = 0;
	DIR *d = opendir(dir);
	if (!d) return false;
	bool found = false, ok = true;
	struct dirent *e;
	while ((errno = 0, (e = readdir(d)))) {
		if (!strncasecmp(e->d_name, "Cheats on.", 10)) {
			found = true;
			break;
		}
	}
	if (!found && errno) ok = false;
	if (closedir(d)) ok = false;
	return ok && !found;
}
#endif

static BB_MENU_CODE __attribute__((optimize("Os"))) bool want_read(want_t *w)
{
	char path[PATH_LEN];
	codes_path(path, sizeof(path));
#if BB_PS1_FOLDERS
	if (folder_switches_absent(path))
		return true;
#endif
	safe_recover(path);
	FILE *f = safe_text_open(path, CHEATS_FILE_MAX);
	/* a switches file that could not be read (too big, or an SD error) is never written over */
	S->unwritable |= !f && (errno != ENOENT || safe_name(path, NULL) != SAFE_NAME_ABSENT);
	if (!f) {
		on_path(path, sizeof(path));
		safe_recover(path);
		f = safe_text_open(path, CHEATS_FILE_MAX);
		w->legacy = f != NULL;
		S->unwritable |= !f && (errno != ENOENT || safe_name(path, NULL) != SAFE_NAME_ABSENT);
	}
	if (f) {   // the other switches file too: both are rewritten by a save
		on_path(path, sizeof(path));
		safe_recover(path);
		FILE *g = w->legacy ? NULL : safe_text_open(path, CHEATS_FILE_MAX);
		S->unwritable |= !g && !w->legacy && (errno != ENOENT || safe_name(path, NULL) != SAFE_NAME_ABSENT);
		if (g)
			fclose(g);
	}
	if (!f)
		return true;
	char *line = NULL;
	size_t room = 0;
	long got = 0;
	bool ok = true;
	while (ok && (got = bb_read_line(f, &line, &room, SWITCH_LINE_MAX)) >= 0) {
		if (got > SWITCH_LINE_MAX) { ok = false; break; }
		line[strcspn(line, "\r\n")] = 0;
		if (line[0]) ok = want_add(w, line);
	}
	free(line);
	if (got == -2 || ferror(f)) ok = false;
	if (fclose(f) || !ok) S->unwritable = true;

	w->left = w->n;
	return ok;
}

// the wanted line this cheat satisfies (not yet satisfied by another cheat), or -1
static BB_MENU_CODE int want_find(const want_t *w, uint64_t hash, const char *desc)
{
	for (unsigned i = 0; i < w->n; i++) {
		const want_item *v = &w->items[i];
		bool matches = v->desc && !v->code ? !strcmp(v->desc, desc) : v->hash == hash;
		if (!v->taken && matches) return (int)i;
	}
	return -1;
}

static BB_MENU_CODE void want_take(want_t *w, unsigned i)
{
	w->items[i].taken = true;
	w->left--;
}

static BB_MENU_CODE bool act_push(const char *desc, const char *code, uint64_t hash, unsigned row, bool downloaded)
{
	unsigned bytes = (unsigned)(strlen(desc) + strlen(code) + 2);
	if (act_bytes + bytes > ON_BYTES_MAX) {
		refusal = "Too many cheats on at once. Turn one off first.";
		return false;
	}
	if (nact == actcap) {
		on_t *grown = realloc(act, (size_t)(actcap ? actcap * 2 : 8) * sizeof(*act));
		if (!grown) {
			refusal = "Not enough memory for this cheat.";
			load_failed = true;
			return false;
		}
		act = grown;
		actcap = actcap ? actcap * 2 : 8;
	}
	char *d = strdup(desc), *c = strdup(code);
	if (!d || !c) {
		free(d);
		free(c);
		refusal = "Not enough memory for this cheat.";
		load_failed = true;
		return false;
	}
	act[nact++] = (on_t){ d, c, hash, row, downloaded };
	act_bytes += bytes;
	return true;
}

static BB_MENU_CODE on_t act_unlink(int k)
{
	on_t o = act[k];
	act_bytes -= (unsigned)(strlen(o.desc) + strlen(o.code) + 2);
	memmove(&act[k], &act[k + 1], (size_t)(nact - k - 1) * sizeof(*act));
	nact--;
	return o;
}

// The lists that fit the game (exact name, same region or "World"), best first.
typedef struct { uint32_t record; int score; } found_t;

static BB_MENU_CODE bool scan_sources(bb_cheatdb *db)
{
	found_t *found = NULL;
	int n = 0, cap = 0;
	found_t best = {0};
	uint8_t name[BB_CHEATDB_MAX_KEY + 1];
	for (uint32_t r = 0; r < db->count; r++) {
		if (!bb_cheatdb_record(db, r, name)) { free(found); return false; }
		name[db->key_len] = 0;
		int sc = score((const char *)name, game_name());
		if (sc > best.score) best = (found_t){r, sc};
		if (sc < 40 || (n == SOURCES_MAX && sc <= found[n - 1].score)) continue;
		if (n < SOURCES_MAX && n == cap) {
			cap = cap < SOURCES_MAX / 2 ? (cap ? cap * 2 : 8) : SOURCES_MAX;
			found_t *grown = realloc(found, (size_t)cap * sizeof(*found));
			if (!grown) { free(found); return false; }
			found = grown;
		}
		int i = n == SOURCES_MAX ? n - 1 : n++;
		while (i && found[i - 1].score < sc) { found[i] = found[i - 1]; i--; }
		found[i] = (found_t){r, sc};
	}
	if (!n && best.score) {
		found = malloc(sizeof(*found));
		if (!found) return false;
		*found = best;
		n = 1;
	}
	sources = n ? malloc((size_t)n * sizeof(*sources)) : NULL;
	if (n && !sources) { free(found); return false; }
	for (int i = 0; i < n; i++) sources[i] = found[i].record;
	nsources = n;
	free(found);
	sources_known = true;
	return true;
}

/* The ROMFS index can be kept for this game. Every SD open reads its own index. */
static BB_MENU_CODE bb_cheatlist *open_list(bool index, const uint64_t *hide, unsigned nhide, bool builtin_only)
{
	bb_cheatdb db;
	unsigned next = builtin_only ? BB_CHEATDB_BUILTIN : BB_CHEATDB_PACK;
	bool damaged = false;
	while (bb_cheatdb_open_next(&db, DB_FILE, &next)) {
		if (sources_known && (db.source != BB_CHEATDB_BUILTIN || S->sources_file != db.source)) {
			free(sources);
			sources = NULL;
			nsources = 0;
			sources_known = false;
		}
		if (!sources_known && !scan_sources(&db)) {
			damaged = true;
			bb_cheatdb_close(&db);
			continue;
		}
		S->sources_file = db.source;
		bb_cheatlist *l = nsources ? bb_cheatlist_open(&db, sources, (unsigned)nsources, hide, nhide, index) : NULL;
		if (l) return l;
		bb_cheatdb_close(&db);
		if (!nsources) return NULL;
		damaged = true;
	}
	load_failed |= damaged;
	return NULL;
}

// Bundled cheats the player had on: found by their code's hash in the game's lists, streamed block by block.
static BB_MENU_CODE bool resolve_visit(void *user, unsigned row, uint64_t hash, const char *desc, const char *code, char type)
{
	want_t *w = user;
	(void)row; (void)type;
	int i = want_find(w, hash, desc);
	if (i >= 0) {
		if (!act_push(desc, code, hash, NO_ROW, false))
			return false;
		want_take(w, (unsigned)i);
	}
	return w->left > 0;
}

static BB_MENU_CODE bool remember_missing(const want_t *w)
{
	if (!w->left) return true;
	S->missing = calloc(w->left, sizeof(*S->missing));
	if (!S->missing) return false;
	for (unsigned i = 0; i < w->n; i++) {
		const want_item *v = &w->items[i];
		if (v->taken) continue;
		char line[529];
		if (v->code) return false;  /* keep the exact saved code if it could not be loaded */
		int n = v->desc ? snprintf(line, sizeof(line), "legacy\t%s", v->desc) :
		          snprintf(line, sizeof(line), "%016llx", (unsigned long long)v->hash);
		if (n < 0 || (size_t)n >= sizeof(line)) return false;
		char *entry = strdup(line);
		if (!entry) return false;
		S->missing[S->nmissing++] = entry;
	}
	return true;
}

static BB_MENU_CODE void load_on(bool bundled)
{
	want_t w = {0};
	if (!want_read(&w)) {
		load_failed = true;
		want_free(&w);
		return;
	}
	for (int u = 0; u < ncheats && w.left; u++) {
		int i = want_find(&w, bb_cheat_hash(cheats[u].code), cheats[u].desc);
		if (i >= 0) {
			cheats[u].on = true;
			want_take(&w, (unsigned)i);
		}
	}
	if (bundled) {
		for (unsigned i = 0; i < w.n; i++) {
			const want_item *v = &w.items[i];
			if (!v->taken && v->code && act_push(v->desc, v->code, v->hash, NO_ROW, true))
				want_take(&w, i);
		}
		/* Old descriptions and hash-only switches were written against ROMFS or the player's files. */
		if (w.left && !load_failed) {
			bb_cheatlist *l = open_list(false, NULL, 0, true);
			if (l && !bb_cheatlist_each(l, resolve_visit, &w)) load_failed = true;
			bb_cheatlist_close(l);
		}
		if (!remember_missing(&w) || load_failed) S->unwritable = true;
		if (w.legacy && w.n && !w.left && !load_failed) save_on();
	}
	want_free(&w);
}

static void free_list(void)
{
	for (int i = 0; i < ncheats; i++) {
		free(cheats[i].desc);
		free(cheats[i].code);
	}
	free(cheats);
	cheats = NULL;
	ncheats = ncap = 0;
	for (int i = 0; i < nact; i++) {
		free(act[i].desc);
		free(act[i].code);
	}
	free(act);
	act = NULL;
	nact = actcap = 0;
	act_bytes = 0;
	bb_cheatlist_close(list);
	list = NULL;
	free(sources);
	sources = NULL;
	nsources = 0;
	sources_known = false;
}

void cheats_unload(void)
{
	psx3d_widescreen_hook = NULL;
	psx3d_widescreen_state_hook = NULL;
	ws_unload();
	if (S) {
		cheat_undo_forget(&S->undo);   // the game ends: nothing to put back
		free_list();
		for (unsigned i = 0; i < S->nmissing; i++) free(S->missing[i]);
		free(S->missing);
		free(game);
		free(S);
		S = NULL;
	}
}

// the player's codes, hashed and sorted: the bundled lists do not show them again
static BB_MENU_CODE int cmp64(const void *a, const void *b)
{
	uint64_t x = *(const uint64_t *)a, y = *(const uint64_t *)b;
	return x < y ? -1 : x > y;
}

static BB_MENU_CODE bool row_visit(void *user, unsigned row, uint64_t hash, const char *desc, const char *code, char type)
{
	(void)user; (void)desc; (void)code; (void)type;
	for (int i = 0; i < nact; i++)
		if (act[i].hash == hash)
			act[i].row = row;
	return true;
}

// The cheats screen opens: the game's bundled lists are read from the packed file as the rows are shown.
// The player's own list is in memory while a cheats screen is open; a running game keeps only the codes the core holds.
static void user_free(void)
{
	for (int i = 0; i < ncheats; i++) {
		free(cheats[i].desc);
		free(cheats[i].code);
	}
	free(cheats);
	cheats = NULL;
	ncheats = ncap = 0;
	user_loaded = false;
}

static void user_release(void)
{
	if (!S || settings_preview || !user_loaded)
		return;
	S->user_on = 0;
	for (int i = 0; i < ncheats; i++)
		S->user_on += cheats[i].on;
	user_free();
}

// the player's files, read (cheats_load, and each time a cheats screen opens)
static void user_read(void)
{
	char path[PATH_LEN];
#if BB_PS1_FOLDERS
	cheat_path(path, sizeof(path), ".txt");
	parse_plain(path);
	cheat_path(path, sizeof(path), ".cht");
	parse(path);
#else
/* Bounded truncation is intentional; preserve the validated release code layout. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	bbp_path(path, sizeof(path), BBP_CHEATS, BBP_LOOSE(game_name()), 0, ".txt");   // added on the 3DS or pasted in
#pragma GCC diagnostic pop
	parse_plain(path);
/* Bounded truncation is intentional; preserve the validated release code layout. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	bbp_path(path, sizeof(path), BBP_CHEATS, BBP_LOOSE(game_name()), 0, ".cht");
#pragma GCC diagnostic pop
	parse(path);
#endif
}

// false: the list could not be read (memory); nothing is saved over the player's files then
static bool user_load(void)
{
	if (user_loaded)
		return true;
	user_read();
	if (!load_failed)
		load_on(false);   // which of them are on (the bundled ones that are on are already known)
	if (load_failed) {
		user_free();
		load_failed = false;
		S->unwritable = true;
		return false;
	}
	user_loaded = true;
	return true;
}

void cheats_enter(void)
{
	if (!S || S->screen)
		return;
	S->screen = true;
	if (!user_load())
		return;
	uint64_t *hide = malloc((ncheats ? (size_t)ncheats : 1) * sizeof(*hide));
	if (!hide)
		return;
	for (int i = 0; i < ncheats; i++)
		hide[i] = bb_cheat_hash(cheats[i].code);
	qsort(hide, (size_t)ncheats, sizeof(*hide), cmp64);
	list = open_list(true, hide, (unsigned)ncheats, false);
	free(hide);
	if (list && nact)
		bb_cheatlist_each(list, row_visit, NULL);   // which row each cheat that is on has
}

void cheats_leave(void)
{
	if (!S)
		return;
	bb_cheatlist_close(list);
	list = NULL;
	for (int i = 0; i < nact; i++)
		act[i].row = NO_ROW;
	S->screen = false;
	user_release();
}

// a game was loaded: find its cheats and switch on the remembered ones
static cheat_undo *undo_carry;   // handed over by cheats_add_dialog's reload: what the cheats on wrote over

void cheats_load(const char *key)
{
	cheats_unload();
	S = calloc(1, sizeof(*S));
	if (!S) {
		log_printf("cheats: out of memory for %s: no cheats\n", key);
		cheat_undo_forget(&undo_carry);
		return;
	}
	game = strdup(key);
	if (!game) {
		free(S);
		S = NULL;
		cheat_undo_forget(&undo_carry);
		return;
	}
	S->undo = undo_carry;
	undo_carry = NULL;
	if(!settings_preview)ws_load("romfs:/widescreen", CdromId, CdromExeHash, game_capabilities().widescreen);
	psx3d_widescreen_state_hook = settings_preview ? NULL : cheats_state_loaded;

	user_read();
	if (load_failed) {
		free_list();   // out of memory reading the player's files: no list at all
		log_printf("cheats: out of memory reading the files for %s: no list\n", key);
		return;
	}
	user_loaded = true;
	load_on(true);
	if (load_failed) {   // out of memory (or a damaged database) finding the lists' cheats that were on: those stay off
		load_failed = false;
		log_printf("cheats: could not read the bundled lists for %s: its remembered cheats from them stay off\n", key);
	}
	log_printf("cheats: %d of your own, %d from the bundled lists on, for %s\n", ncheats, nact, key);
	game_starting = true;
	apply();
	game_starting = false;
	user_release();   // a running game holds none of the list: the core has the codes
}

// Identification also happens after a disc swap/reset. Retire the old disc's
// bundle before another executable can run, then resolve its exact identity.
void cheats_disc_changed(void)
{
	cheats_game_reset();
	psx3d_widescreen_hook = NULL;
	psx3d_widescreen_state_hook = NULL;
	if(!settings_preview)ws_load("romfs:/widescreen", CdromId, CdromExeHash, game_capabilities().widescreen);
	psx3d_widescreen_state_hook = settings_preview ? NULL : cheats_state_loaded;
	config_ws_sync();
}

// The Screen setting owns the complete curated bundle, independently of
// editable/user cheats. No name matching and no region guessing.
bool cheats_widescreen(bool on)
{
	if(settings_preview)return sw_wsbundle && ws_available();
	bool found = ws_enable(on && sw_wsbundle);
	psx3d_widescreen_hook = on && sw_wsbundle && found ? ws_frame : NULL;
	return sw_wsbundle && found;
}

static __attribute__((noinline)) bool cheat_input(SwkbdState *kb,char *out,size_t capacity)
{
 return swkbdInputText(kb,out,capacity)==SWKBD_BUTTON_CONFIRM && bb_settings_visible();
}

// "Add code": ask for a name and the codes with the system keyboard, append
// them to the game's .txt and switch the new cheat on. Returns a message.
const char *cheats_add_dialog(void)
{
	if (!S)
		return NULL;
	char *msg = S->msg;
	const size_t msg_size = sizeof(S->msg);
	char name[64] = "", codes[512] = "", norm[1024];
	SwkbdState kb;
	swkbdInit(&kb, SWKBD_TYPE_QWERTY, 2, 60);
	swkbdSetHintText(&kb, "Cheat name, e.g. Infinite Health");
	if (!cheat_input(&kb,name,sizeof(name)) || !name[0])
		return NULL;
	swkbdInit(&kb, SWKBD_TYPE_QWERTY, 2, 500);
	swkbdSetFeatures(&kb, SWKBD_MULTILINE);
	swkbdSetHintText(&kb, "GameShark codes: 8001EDDE 241B");
	if (!cheat_input(&kb,codes,sizeof(codes)))
		return NULL;
	if (!normalize_codes(codes, norm, sizeof(norm))) {
		snprintf(msg, msg_size, "Not a GameShark code (8 + 4 hex digits)");
		return msg;
	}
	char path[PATH_LEN];
#if BB_PS1_FOLDERS
	if (!cheat_path(path, sizeof(path), ".txt"))
#endif
	{
		bbp_make_folders(BBP_FOLDER_CHEATS, BBP_LOOSE(NULL), false);
/* Bounded truncation is intentional; preserve the validated release code layout. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
		bbp_path(path, sizeof(path), BBP_CHEATS, BBP_LOOSE(game_name()), 0, ".txt");
#pragma GCC diagnostic pop
	}
	struct stat added;
	FILE *f = !lstat(path, &added) && S_ISREG(added.st_mode) && (unsigned long)added.st_size > CHEATS_FILE_MAX ? NULL : fopen(path, "a");   /* a list too big to read is not added to */
	if (!f) {
		snprintf(msg, msg_size, "Could not save the code");
		return msg;
	}
	fprintf(f, "\n%s\n", name);
	for (char *c = norm; *c; ) {   // one code per line
		char *plus = strchr(c, '+');
		fprintf(f, "%.*s\n", plus ? (int)(plus - c) : (int)strlen(c), c);
		c = plus ? plus + 1 : c + strlen(c);
	}
	fclose(f);
	// reload so the new cheat shows up, keeping what's switched on (and the screen open if it was)
	save_on();
	char key[PATH_LEN];
	snprintf(key, sizeof(key), "%s", game_name());
	bool screen = S->screen;
	undo_carry = S->undo;   // the reload keeps what the cheats on wrote over
	S->undo = NULL;
	cheats_load(key);
	if (!S)
		return "Added";
	if (screen)
		cheats_enter();
	for (int i = 0; i < ncheats; i++)
		if (!strcmp(cheats[i].desc, name) && !cheats[i].on)
			cheats_toggle(i);
	if (!S)
		return "Added";
	snprintf(S->msg, sizeof(S->msg), "Added \"%.40s\"", name);   // the block was made again by the reload
	return S->msg;
}

// A bundled cheat goes on (its text is read from the list and kept) or off; false: nothing changed.
static BB_MENU_CODE bool toggle_bundled(unsigned row)
{
	int k = saved_row((int)row);
	if (k >= 0) {
		on_t gone = act_unlink(k);
		if (!save_on()) {
			act[nact++] = gone;   // back where it was (order does not matter)
			act_bytes += (unsigned)(strlen(gone.desc) + strlen(gone.code) + 2);
			return false;
		}
		free(gone.desc);
		free(gone.code);
		return true;
	}
	char *desc = NULL, *code = bb_cheatlist_code(list, row, &desc);
	bool downloaded = S->sources_file != BB_CHEATDB_BUILTIN;
	bool ok = code && desc && act_push(desc, code, bb_cheat_hash(code), row, downloaded);
	if (!code || !desc)
		refusal = "Could not read the cheat list.";
	free(desc);
	free(code);
	if (ok && !save_on()) {
		on_t gone = act_unlink(nact - 1);
		free(gone.desc);
		free(gone.code);
		return false;
	}
	return ok;
}

void cheats_toggle(int i)
{
	if (!S || !user_loaded)
		return;
	refusal = NULL;
	if (i < 0 || i >= cheats_count())
		return;
	if (i < ncheats) {
		cheats[i].on = !cheats[i].on;
		if(!save_on()){cheats[i].on=!cheats[i].on;return;}
	} else if (!toggle_bundled((unsigned)(i - ncheats)))
		return;
	apply();
}

static const char *manager_value(int i){return cheats_on(i)?"On":"Off";}
static const char *manager_toggle(int i){bool was=cheats_on(i);cheats_toggle(i);return cheats_on(i)==was?(S && refusal?refusal:"Could not save cheats"):NULL;}
static const char *manager_note(int i){(void)i;return "GameShark";}
BB_MENU_CONST const bb_cheat_ops bb_legacy_cheats={cheats_count,cheats_desc,manager_value,manager_toggle,cheats_add_dialog,manager_note,cheats_enter,cheats_leave};

// Settings before launch edits the existing files without touching a core.
void ps1_settings_cheats_begin(const char *key){settings_preview=true;cheats_load(key);}
void ps1_settings_cheats_end(void)
{
	cheats_unload();
	settings_preview=false;
}
