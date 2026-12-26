#ifndef _GNU_SOURCE
#define _GNU_SOURCE   // strcasestr (before any header: a forced -include may come first)
#endif
#include "app_policy.h"
// Which game a save name belongs to. Memory cards, states,
// the Continue save, per-game settings and cheats are named after disc 1's
// file name ("game" for Game A/game.bin), so two different games with the
// same file name in different folders would share them and overwrite each
// other's progress. saves/<name>.id records the game that owns a name: the
// size of its disc 1 data file and the serials it started with. A different
// game that comes with an owned name gets a name of its own,
// "<name> [SLUS01234]" (its serial, or a hash of its size when it has none),
// and the player is told once. The same game moved to another folder, or
// converted (.bin to .chd: same serial), keeps its saves.
//
// Saves from before this (no .id) belong to the first game started with that
// name, unless the library shows another game with the same name and the
// memory card holds only other games' saves; then that other game may still
// claim them. Nothing is moved or renamed, ever: unambiguous games keep using
// exactly the files they always used.
//
// Library and folder browser agree: a disc the browser starts that belongs to
// a library game (disc 2, a disc of a playlist) uses that game's name, and
// discs of one game share disc 1's name in both.
#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include "safefile.h"
#include "clip.h"
#include "devtools.h"
#include "bb_pause.h"
#include "app_paths.h"
#include "app_log.h"
#include "cold_code.h"
#include "saveid.h"
#include "bb_loading.h"
#include "ps1_playlist.h"
#include "ps1_playlist_path.h"
#include "library.h"
#include "safefile.h"

// Names are bounded by PATH_LEN; cutting one off is intentional.
#pragma GCC diagnostic ignored "-Wformat-truncation"

#define ID_SERIALS 8
#define ID_ALIASES 99      // other games' names for one file name ("[...]-2" ...)
#define CARD_BYTES (128 * 1024)

typedef struct {
	bool ok;                          // the file was there and read whole (exactly as a writer makes it)
	bool unreadable;                  // there, but not complete and valid (an SD error, a cut-off record)
	bool incomplete;                  // there but not complete and valid: r holds what trunk's own reader made of it
	bool moved;                       // ...and it is a .bak trunk's recovery would have renamed in place
	long long size;                   // disc 1 data file, 0 = not known
	char first[10];                   // serial when started from disc 1
	char serials[ID_SERIALS][10];     // every serial it started with
	int nserials;
	char disc[PATH_LEN];              // where disc 1 was first seen (for people)
} rec_t;

// the game being started (saveid_begin -> saveid_confirm)
static struct {
	char base[PATH_LEN];     // its file name: the save name of old
	char name[PATH_LEN];     // what saveid_begin gave
	char disc[PATH_LEN];     // disc 1 data file, normalized
	long long size;
	bool first;              // starts from disc 1
	int twins;               // other library games with the same file name
} cur;

// ---------------------------------------------------------------- paths

// one spelling per file (FAT): no "sdmc:", "/" only, lower case
static void norm(const char *in, char *out, size_t len)
{
	size_t n = 0;
	if (!strncasecmp(in, "sdmc:", 5))
		in += 5;
	for (; *in && n + 1 < len; in++)
		out[n++] = *in == '\\' ? '/' : tolower((unsigned char)*in);
	out[n] = 0;
}

static bool same_file(const char *a, const char *b)
{
	char na[PATH_LEN], nb[PATH_LEN];
	norm(a, na, sizeof(na));
	norm(b, nb, sizeof(nb));
	return !strcmp(na, nb);
}

static const char *base_of(const char *path)
{
	const char *s = strrchr(path, '/');
	return s ? s + 1 : path;
}

static const char *ext_of(const char *path)
{
	const char *b = base_of(path), *dot = strrchr(b, '.');
	return dot ? dot : "";
}

// file name without folder and extension
static void stem(const char *path, char *out, size_t len)
{
	snprintf(out, len, "%s", base_of(path));
	char *dot = strrchr(out, '.');
	if (dot)
		*dot = 0;
}

// name as a list (.cue/.m3u at list) names it: relative to the list's folder;
// "/x" is the SD card's x (that is how the core reads it)
static void ref_path(const char *list, const char *name, char *out, size_t len)
{
	if (name[0] == '/' || name[0] == '\\')
		snprintf(out, len, "sdmc:%s", name);
	else if (!strncasecmp(name, "sdmc:", 5))
		snprintf(out, len, "%s", name);
	else
		snprintf(out, len, "%.*s%s", (int)(base_of(list) - list), list, name);
	for (char *p = out; *p; p++)
		if (*p == '\\')
			*p = '/';
}

static char *trim(char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	char *e = s + strlen(s);
	while (e > s && isspace((unsigned char)e[-1]))
		*--e = 0;
	return s;
}

// FILE "name.bin" BINARY, or FILE name.bin BINARY: the name; else NULL
static char *cue_file(char *l)
{
	l = trim(l);
	if (strncasecmp(l, "FILE", 4) || !isspace((unsigned char)l[4]))
		return NULL;
	l = trim(l + 4);
	if (*l == '"') {
		char *q = strchr(++l, '"');
		if (q)
			*q = 0;
		return l;
	}
	char *w = l + strlen(l);
	while (w > l && !isspace((unsigned char)w[-1]))
		w--;
	if (w > l)
		w[-1] = 0;
	return trim(l);
}

// one path per line, "#" comments, "path|label"
static char *m3u_file(char *l)
{
	l = trim(l);
	if (*l == '#')
		return NULL;
	char *bar = strchr(l, '|');
	if (bar)
		*bar = 0;
	l = trim(l);
	return *l ? l : NULL;
}

// The files a .cue or .m3u names, in order: each() gets each one, until it
// returns true. true if one did.
static bool list_each(const char *list, bool (*each)(const char *path, void *ud), void *ud)
{
	static char buf[16 * 1024 + 1];
	bool cue = !strcasecmp(ext_of(list), ".cue");
	FILE *f = fopen(list, "rb");
	if (!f)
		return false;
	size_t n = fread(buf, 1, sizeof(buf) - 1, f);
	fclose(f);
	buf[n] = 0;
	char *l = buf;
	if (!memcmp(l, "\xEF\xBB\xBF", 3))
		l += 3;
	while (*l) {
		size_t len = strcspn(l, "\r\n");
		char next = l[len];
		l[len] = 0;
		char *name = cue ? cue_file(l) : m3u_file(l);
		if (name && *name) {
			char path[PATH_LEN];
			ref_path(list, name, path, sizeof(path));
			if (each(path, ud))
				return true;
		}
		if (!next)
			break;
		l += len + 1;
	}
	return false;
}

// Expose the same parser to menu startup while keeping the save owner's
// local implementation and address in the pinned resident text.
__asm__(".global ps1_list_each\n.set ps1_list_each, list_each");

static bool take_first(const char *path, void *ud)
{
	snprintf(ud, PATH_LEN, "%s", path);
	return true;
}

// The file holding disc 1's data: a playlist's first disc, a cue sheet's
// first track, a .ccd's .img; else the file itself.
static void data_file(const char *path, char *out)
{
	snprintf(out, PATH_LEN, "%s", path);
	for (int depth = 0; depth < 3; depth++) {
		const char *e = ext_of(out);
		char next[PATH_LEN];
		if (!strcasecmp(e, ".m3u") || !strcasecmp(e, ".cue")) {
			if (safe_read_cancelled(NULL) || !list_each(out, take_first, next))
				return;
		} else if (!strcasecmp(e, ".ccd")) {
			snprintf(next, sizeof(next), "%.*s.img", (int)(e - out), out);
		} else
			return;
		snprintf(out, PATH_LEN, "%s", next);
	}
}

static long long size_of(const char *path)
{
	struct stat st;
	return !safe_read_cancelled(NULL) && stat(path, &st) == 0 ? (long long)st.st_size : 0;
}

// ---------------------------------------------------------------- library

typedef struct { const char *want; } find_t;
static bool names_want(const char *path, void *ud)
{
	return same_file(path, ((find_t *)ud)->want);
}

// The library game a disc file started from the browser belongs to: one of
// its discs, or a file its playlist (anywhere) or cue sheet (same folder)
// names. NULL: none.
static const game_t *library_game_of(const char *path)
{
	int n = library_count();
	for (int i = 0; i < n; i++) {
		const game_t *g = library_get(i);
		for (int d = 0; d < g->ndiscs; d++)
			if (same_file(g->discs[d], path))
				return g;
	}
	find_t f = { path };
	size_t dir = base_of(path) - path;
	for (int i = 0; i < n; i++) {
		const game_t *g = library_get(i);
		for (int d = 0; d < g->ndiscs; d++) {
			const char *e = ext_of(g->discs[d]);
			bool here = (size_t)(base_of(g->discs[d]) - g->discs[d]) == dir && !strncasecmp(g->discs[d], path, dir);
			if (safe_read_cancelled(NULL)) return NULL;
			if ((!strcasecmp(e, ".m3u") || (here && !strcasecmp(e, ".cue"))) && list_each(g->discs[d], names_want, &f))
				return g;
		}
	}
	return NULL;
}

// "Game (Disc 2).cue" -> 2 (0: no disc number)
static int disc_no(const char *name)
{
	const char *p = strcasestr(name, "(Disc ");
	return p ? atoi(p + 6) : 0;
}

// ---------------------------------------------------------------- records

static void id_path(const char *name, char *out, size_t len)
{
	bbp_path(out, len, BBP_IDENTITY, BBP_LOOSE(name), 0, ".id");
}

static bool rec_has(const rec_t *r, const char *serial)
{
	for (int i = 0; i < r->nserials; i++)
		if (!strcmp(r->serials[i], serial))
			return true;
	return false;
}

static void rec_add(rec_t *r, const char *serial)
{
	if (serial[0] && !rec_has(r, serial) && r->nserials < ID_SERIALS)
		snprintf(r->serials[r->nserials++], sizeof(r->serials[0]), "%s", serial);
}

/* One copy of a record, in the one form every writer (PSX3D 0.5, BreadBox 0.9.0 on) has made: its first line
 * "# BreadBox: the game these saves belong to" (or PSX3D's), "version=1", "size=<digits>", at most one "first=" and
 * up to ID_SERIALS "serial=" (serials of letters and digits), then "disc=<path>" as the last line, ended by a newline.
 * Anything else (empty, the first line only, cut anywhere, another stamp or version, an unknown line, a stream or
 * close error) is unreadable: never a partial owner, never "no owner", never rewritten. */
typedef enum { REC_ABSENT, REC_VALID, REC_BAD, REC_ERROR } rec_copy_t;   // REC_ERROR: the SD card could not read it
#define REC_TEXT (2 * PATH_LEN + 512)
#define REC_FILE_MAX (2 * REC_TEXT)   /* no writer makes a record this long: a bigger file is bad, and never read */
/* the exact bytes a writer makes for r (app: the stamp's name); -1 when they would not fit */
static int rec_text(const rec_t *r, const char *app, char *out, size_t cap)
{
	int n = snprintf(out, cap, "# %s: the game these saves belong to\nversion=1\nsize=%lld\n", app, r->size);
	if (r->first[0] && n >= 0 && (size_t)n < cap)
		n += snprintf(out + n, cap - n, "first=%s\n", r->first);
	for (int i = 0; i < r->nserials && n >= 0 && (size_t)n < cap; i++)
		n += snprintf(out + n, cap - n, "serial=%s\n", r->serials[i]);
	if (n >= 0 && (size_t)n < cap)
		n += snprintf(out + n, cap - n, "disc=%s\n", r->disc);
	return n >= 0 && (size_t)n < cap ? n : -1;
}
/* the writers' input domain (every writer since PSX3D's first wrote these): a serial as serial_norm makes it, a disc
 * as norm makes it, with no control character (a carriage return is not part of a path any writer gave) */
static void serial_norm(const char *in, char *out);
static bool rec_value(const char *v)
{
	char s[16];
	if (strlen(v) > 9)
		return false;
	serial_norm(v, s);
	return s[0] && !strcmp(s, v);
}
static bool rec_disc_value(const char *v)
{
	char d[PATH_LEN];
	for (const char *c = v; *c; c++)
		if ((unsigned char)*c < 0x20 || *c == 0x7f)
			return false;
	if (strlen(v) >= sizeof(d))
		return false;
	norm(v, d, sizeof(d));
	return !strcmp(d, v);
}
static rec_copy_t rec_parse(const char *path, rec_t *r)
{
	char line[PATH_LEN + 16];
	memset(r, 0, sizeof(*r));
	errno = 0;
	FILE *f = safe_text_open(path, REC_FILE_MAX);
	if (!f)
		return errno == EFBIG ? REC_BAD : errno == ENOENT && safe_name(path, NULL) == SAFE_NAME_ABSENT ? REC_ABSENT : REC_ERROR;
	int at = 0;   // 0 stamp, 1 version, 2 size, 3 first/serial/disc, 4 after disc
	bool good = true, first = false, psx3d = false;
	static char raw[REC_TEXT], canon[REC_TEXT];   // main thread only (launch, settings menu)
	size_t got = 0;
	while (good && !safe_read_cancelled(NULL) && fgets(line, sizeof(line), f)) {
		size_t n = strlen(line);
		if (got + n >= sizeof(raw)) { good = false; break; }
		memcpy(raw + got, line, n);
		got += n;
		if (!n || line[n - 1] != '\n') { good = false; break; }   // cut, or a line longer than any writer's
		line[n - 1] = 0;
		char *v = strchr(line, '=');
		if (at == 0)
			good = !strcmp(line, "# BreadBox: the game these saves belong to") ||
				(psx3d = !strcmp(line, "# PSX3D: the game these saves belong to"));
		else if (at == 1)
			good = !strcmp(line, "version=1");
		else if (at == 2) {
			good = !strncmp(line, "size=", 5) && line[5] && strspn(line + 5, "0123456789") == strlen(line + 5);
			if (good) r->size = strtoll(line + 5, NULL, 10);
		} else if (at == 3 && !strncmp(line, "first=", 6) && !first && !r->nserials && rec_value(line + 6)) {
			first = true;
			snprintf(r->first, sizeof(r->first), "%s", line + 6);
			continue;
		} else if (at == 3 && !strncmp(line, "serial=", 7) && r->nserials < ID_SERIALS && rec_value(line + 7)) {
			rec_add(r, line + 7);
			continue;
		} else if (at == 3 && !strncmp(line, "disc=", 5) && v && rec_disc_value(line + 5))
			snprintf(r->disc, sizeof(r->disc), "%s", line + 5);
		else
			good = false;
		at++;
	}
	bool error = ferror(f) != 0;
	if (fclose(f))
		error = true;
	if (error)
		return REC_ERROR;
	/* only the exact bytes a writer made for what was read (no "size=0300", no repeated serial) */
	if (good && at == 4) {
		int n = rec_text(r, psx3d ? "PSX3D" : "BreadBox", canon, sizeof(canon));
		good = n >= 0 && (size_t)n == got && !memcmp(canon, raw, got);
	}
	return good && at == 4 ? REC_VALID : REC_BAD;
}

/* Set by every record read that finds one there but not complete and valid, and by a listing of the saves folder
 * that failed part way: the decision it was part of is not made (the start is refused, nothing written). */
static bool seen_bad;
/* Like cur, scoped to the serialized owner lookup. A preview reads a complete
 * backup in place. Only the actual launch may finish its interrupted write. */
static bool card_read;

/* Compatibility reader for the legacy record format. Used when the
 * record is not complete and valid. false: it could not be opened. */
static bool rec_loose(const char *path, rec_t *r)
{
	char line[PATH_LEN + 16];
	memset(r, 0, sizeof(*r));
	FILE *f = safe_text_open(path, REC_FILE_MAX);
	if (!f)
		return false;
	r->ok = true;
	while (!safe_read_cancelled(NULL) && fgets(line, sizeof(line), f)) {
		line[strcspn(line, "\r\n")] = 0;
		char *eq = strchr(line, '=');
		if (!eq || line[0] == '#')
			continue;
		*eq++ = 0;
		if (!strcmp(line, "size"))
			r->size = strtoll(eq, NULL, 10);
		else if (!strcmp(line, "first"))
			snprintf(r->first, sizeof(r->first), "%.9s", eq);
		else if (!strcmp(line, "serial"))
			rec_add(r, eq);
		else if (!strcmp(line, "disc"))
			snprintf(r->disc, sizeof(r->disc), "%s", eq);
	}
	fclose(f);
	return true;
}

/* The record of name, as trunk reads it. With the record absent, a complete .bak is put in place exactly as trunk's
 * safe_recover does (renamed, the .tmp removed) and read. An incomplete record (or an incomplete .bak trunk would
 * have renamed) changes no file: r is what trunk's reader made of it, marked incomplete, and the decision refuses
 * where trunk would use it (rec_used). A record the SD card cannot read refuses at once (seen_bad). */
static void rec_read(const char *name, rec_t *r)
{
	char path[PATH_LEN], bak[PATH_LEN + 8], tmp[PATH_LEN + 8];
	id_path(name, path, sizeof(path));
	snprintf(bak, sizeof(bak), "%s.bak", path);
	snprintf(tmp, sizeof(tmp), "%s.tmp", path);
	rec_copy_t at = rec_parse(path, r);
	const char *from = path;
	bool moved = false;
	if (at == REC_ABSENT) {
		rec_copy_t b = rec_parse(bak, r);
		if (b == REC_VALID) {
			if (card_read) at = b;
			else if (!rename(bak, path)) {   // trunk's safe_recover, exactly
				remove(tmp);
				at = rec_parse(path, r);
			}
		} else if (b != REC_ABSENT) {
			at = b;
			from = bak;
			moved = true;
		}
	}
	if (at == REC_VALID) {
		r->ok = true;
		r->incomplete = r->moved = false;
		return;
	}
	memset(r, 0, sizeof(*r));
	if (at == REC_ERROR) {
		seen_bad = true;
		log_printf("saves: could not read %s: its owner is unknown\n", from);
		return;
	}
	if (at == REC_BAD) {
		rec_loose(from, r);
		r->incomplete = true;
		r->moved = moved;
	}
}
/* trunk decides from r here (the base, the family it picks): an incomplete record refuses */
static void rec_used(const rec_t *r, const char *name)
{
	if (r->incomplete) {
		seen_bad = true;
		log_printf("saves: %s is not complete: its owner is unknown\n", name);
	}
}
/* trunk passes r over here: only one trunk would have moved (its .bak renamed) refuses */
static void rec_passed(const rec_t *r, const char *name)
{
	if (r->incomplete && r->moved)
		rec_used(r, name);
}

static bool rec_write(const char *name, const rec_t *r)
{
	char path[PATH_LEN];
	bbp_make_folders(BBP_FOLDER_SAVES, BBP_LOOSE(NULL), false);
	id_path(name, path, sizeof(path));
	static char text[REC_TEXT];
	int n = rec_text(r, APP_NAME, text, sizeof(text));
	FILE *f = n >= 0 ? safe_begin(path) : NULL;
	if (!f) {
		log_printf("saves: cannot write %s\n", path);
		return false;
	}
	bool ok = fwrite(text, 1, (size_t)n, f) == (size_t)n;   // the one form rec_parse reads back
	if (!safe_finish(f, path, ok)) {
		log_printf("saves: cannot write %s\n", path);
		return false;
	}
	return true;
}

// a real disc serial (4 letters, 5 digits), upper case without "-_.", in out;
// "" for none (the core's SLUS99999 stand-in, names made from the EXE)
static void serial_norm(const char *in, char *out)
{
	int n = 0;
	for (; in && *in && n < 9; in++) {
		unsigned char c = *in;
		if (c == '-' || c == '_' || c == '.')
			continue;
		if (n < 4 ? !isalpha(c) : !isdigit(c))
			break;
		out[n++] = toupper(c);
	}
	out[n] = 0;
	if (n != 9 || (in && *in) || !strcmp(out, "SLUS99999"))
		out[0] = 0;
}

// Is the game being started the one r belongs to? A different disc 1 serial
// says no; the same data size or a serial it started with says yes.
static bool rec_same(const rec_t *r, const char *serial)
{
	if (serial[0] && cur.first && r->first[0] && strcmp(r->first, serial))
		return false;
	if (r->size && cur.size)
		return r->size == cur.size || (serial[0] && rec_has(r, serial));
	if (serial[0] && r->nserials)   // a size unknown: the serials still tell
		return rec_has(r, serial);
	return true;   // nothing to tell them apart by: as before
}

// this game owns name (its record r, or a new one): record what it brings
static void rec_claim(const char *name, rec_t *r, const char *serial)
{
	bool dirty = !r->ok;
	if (!r->size && cur.size) {
		r->size = cur.size;
		dirty = true;
	}
	if (cur.first && serial[0] && !r->first[0]) {
		snprintf(r->first, sizeof(r->first), "%s", serial);
		dirty = true;
	}
	if (serial[0] && !rec_has(r, serial) && r->nserials < ID_SERIALS) {
		rec_add(r, serial);
		dirty = true;
	}
	if (!r->disc[0] && cur.disc[0]) {
		snprintf(r->disc, sizeof(r->disc), "%s", cur.disc);
		dirty = true;
	}
	if (dirty && rec_write(name, r))
		r->ok = true;
	else if (dirty)
		saveid_unrecorded = true;   // the next game with this name can't tell: say so
}

// the other names of base ("base [...]"), each passed to each() until it
// returns true; the number of them
static int aliases(bool (*each)(const char *name, void *ud), void *ud)
{
	errno = 0;
	if (safe_read_cancelled(NULL)) return -1;
	DIR *d = opendir(BBP_SAVES_DIR);
	if (!d) {   // no saves folder: no names; any other error: not every name was looked at
		if (errno == ENOENT && safe_name(BBP_SAVES_DIR, NULL) == SAFE_NAME_ABSENT)
			return 0;
		seen_bad = true;
		return -1;
	}
	size_t bl = strlen(cur.base);
	int n = 0;
	struct dirent *de = NULL;
	while (!safe_read_cancelled(NULL) && (errno = 0, de = readdir(d))) {
		size_t l = strlen(de->d_name);
		if (l < bl + 6 || strncasecmp(de->d_name, cur.base, bl) || strncmp(de->d_name + bl, " [", 2) ||
		    strcasecmp(de->d_name + l - 3, ".id") || !strchr(de->d_name + bl, ']'))
			continue;
		char name[PATH_LEN];
		snprintf(name, sizeof(name), "%.*s", (int)(l - 3), de->d_name);
		n++;
		if (each && each(name, ud))
			break;
	}
	if (!de && errno) {   // a read error part way
		seen_bad = true;
		n = -1;
	}
	closedir(d);
	return n;
}

/* the name found by size before loading is an incomplete record: trunk takes it as the provisional name, and
 * decides after loading whether it is this game's (decide: used there refuses, passed over it does not) */
static bool size_name_incomplete;
static bool alias_by_size(const char *name, void *ud)
{
	rec_t r;
	rec_read(name, &r);
	if (r.ok && r.size && r.size == cur.size) {
		size_name_incomplete = r.incomplete;
		snprintf(ud, PATH_LEN, "%s", name);
		return true;
	}
	rec_passed(&r, name);
	return false;
}
// The save codes on a memory card ("BASLUS-00594..." -> SLUS00594): true
// when it has some and none is serial.
static bool card_of_others(const char *serial)
{
	char path[PATH_LEN];
	bbp_path(path, sizeof(path), BBP_BATTERY, BBP_LOOSE(cur.base), 0, NULL);
	FILE *f = fopen(path, "rb");
	if (!f)
		return false;
	static unsigned char card[128 * 16];   // header + directory frames
	size_t n = fread(card, 1, sizeof(card), f);
	fclose(f);
	if (n != sizeof(card) || size_of(path) != CARD_BYTES || card[0] != 'M' || card[1] != 'C')
		return false;
	int codes = 0;
	for (int i = 1; i < 16; i++) {
		const unsigned char *e = card + 128 * i;
		if (e[0] != 0x51)   // first block of a save
			continue;
		char code[16], s[10];
		snprintf(code, sizeof(code), "%.4s%.5s", (const char *)e + 12, (const char *)e + 17);
		serial_norm(code, s);
		if (!s[0])
			continue;
		if (!strcmp(s, serial))
			return false;
		codes++;
	}
	return codes > 0;
}

// ---------------------------------------------------------------- API

bool saveid_unrecorded, saveid_provisional, saveid_unreadable;
const char saveid_refusal_title[] = "Could not start the game";
const char saveid_refusal_text[] = APP_NAME " couldn't read which game these saves belong to. They stay on your SD card. "
	"Check the SD card and try again.";

/* saveid_preflight's reading, kept for the saveid_begin of the same launch (the records are read once) */
static struct { bool ready; char path[PATH_LEN], base[PATH_LEN]; } prepared;
static bool prepared_for(const char *path, const char *base)
{
	bool same = prepared.ready && !strcmp(prepared.path, path) && !strcmp(prepared.base, base ? base : "");
	prepared.ready = false;
	return same;
}

static void begin_name(const char *path, const char *base, char *name, size_t len, bool (*absent)(const char *))
{
	if (prepared_for(path, base)) {   /* saveid_preflight just read these records: nothing on the SD card changed */
		snprintf(name, len, "%s", cur.name);
		return;
	}
	saveid_unrecorded = saveid_provisional = saveid_unreadable = seen_bad = false;
	char disc1[PATH_LEN], data[PATH_LEN];
	memset(&cur, 0, sizeof(cur));
	snprintf(disc1, sizeof(disc1), "%s", path);
	cur.first = true;
	if (base)
		snprintf(cur.base, sizeof(cur.base), "%s", base);
	else {
		// the folder browser: the library's name if the disc is one of its games'
		const game_t *g = library_game_of(path);
		if (g) {
			snprintf(cur.base, sizeof(cur.base), "%s", g->cover_key);
			snprintf(disc1, sizeof(disc1), "%s", g->discs[0]);
			char a[PATH_LEN], b[PATH_LEN];
			data_file(path, a);
			data_file(g->discs[0], b);
			cur.first = same_file(a, b);   // started from disc 1
		} else {
			stem(path, cur.base, sizeof(cur.base));
			// "X (Disc 2)" next to its "X (Disc 1)": disc 1's name, as the library has it
			const char *b = base_of(path), *tag = strcasestr(b, "(Disc ");
			if (disc_no(b) > 1) {
				const char *close = strchr(tag, ')');
				char one[PATH_LEN];
				snprintf(one, sizeof(one), "%.*s(Disc 1%s", (int)(tag - path), path, close ? close : ")");
				struct stat st;
				if (!safe_read_cancelled(NULL) && !stat(one, &st)) {
					snprintf(disc1, sizeof(disc1), "%s", one);
					stem(one, cur.base, sizeof(cur.base));
					cur.first = false;
				}
			}
		}
	}
	// the library's own playlist for a multi-disc game starts with disc 1
	data_file(disc1, data);
	cur.size = size_of(data);
	norm(data, cur.disc, sizeof(cur.disc));
	for (int i = 0; i < library_count(); i++) {
		const game_t *g = library_get(i);
		char other[PATH_LEN];
		if (safe_read_cancelled(NULL)) break;
		if (strcasecmp(g->cover_key, cur.base) || !g->ndiscs)
			continue;
		data_file(g->discs[0], other);
		cur.twins += !same_file(other, data);
	}

	// before loading: the owner's size matches, or another name of ours does
	rec_t r;
	if (absent && absent(cur.base)) memset(&r, 0, sizeof r);
	else rec_read(cur.base, &r);
	rec_used(&r, cur.base);   // the base record decides whose the base name is
	snprintf(cur.name, sizeof(cur.name), "%s", cur.base);
	size_name_incomplete = false;
	if (r.ok && r.size && cur.size && r.size != cur.size)
		aliases(alias_by_size, cur.name);
	/* a record trunk read here was there but incomplete (or the listing failed): the start is refused before
	 * anything of the game is opened */
	saveid_unreadable = seen_bad;
	// the name belongs to another game and none of ours was found: its
	// per-game settings must not apply while this one loads (saveid_confirm
	// decides the name after loading)
	saveid_provisional = saveid_unreadable || size_name_incomplete ||   // no settings of an unknown owner before loading
		(r.ok && r.size && cur.size && r.size != cur.size && !strcasecmp(cur.name, cur.base));
	snprintf(name, len, "%s", cur.name);
	log_printf("saves: %s (disc 1 %s, %lld bytes%s)\n", cur.name, cur.disc, cur.size,
		cur.twins ? ", same file name as another library game" : "");
}

/* The catalog holds disc 1. Play will write a playlist, but ownership is
 * proved against the real disc even before that cache file exists. */
bool saveid_card_begin(const char *path, char *name, size_t len)
{
	for (int i = 0; i < library_count(); i++) {
		const game_t *g = library_get(i);
		if (g->ndiscs > 1) {
			for (int d = 0; d < g->ndiscs; d++) {
				if (!strcmp(path, g->discs[d])) {
					char playlist[PATH_LEN], base[PATH_LEN];
					ps1_playlist_path(g->cover_key, playlist, sizeof playlist);
					stem(playlist, base, sizeof base);
					card_read = true;
					saveid_begin(g->discs[0], base, name, len);
					card_read = false;
					return true;
				}
			}
		}
	}
	return false;
}

void saveid_begin(const char *path, const char *base, char *name, size_t len)
{
	begin_name(path, base, name, len, NULL);
}

#if BB_PS1_FOLDERS
void saveid_plan_begin(const char *path, char *name, size_t len, bool (*absent)(const char *))
{
	begin_name(path, NULL, name, len, absent);
}
#endif

bool saveid_preflight(const char *path, const char *base)
{
	char name[PATH_LEN];
	prepared.ready = false;   // always read afresh here
	saveid_begin(path, base, name, sizeof(name));
	prepared.ready = !saveid_unreadable;
	snprintf(prepared.path, sizeof(prepared.path), "%s", path);
	snprintf(prepared.base, sizeof(prepared.base), "%s", base ? base : "");
	if (saveid_unreadable)
		log_printf("game: refused before loading, the save owner record could not be read\n");
	return !saveid_unreadable;
}

/* Trunk's decision after loading, unchanged, with one difference: it only decides. The family it picks is claimed
 * (rec_claim: records written, a .bak put in place) by saveid_confirm afterwards, and only when no record the
 * decision read was incomplete and no listing failed (seen_bad). false: refused. An empty file name (".bin") is never
 * the save name, as on trunk: when it is this game's, its record is claimed too (*empty_mine, *empty_rec) and the
 * game's own name is made as for another game's. */
static bool decide(const char *serial, char *final, rec_t *chosen, bool *created, bool *empty_mine, rec_t *empty_rec)
{
	rec_t r;

	// a name of ours found before loading
	if (strcasecmp(cur.name, cur.base)) {
		rec_read(cur.name, &r);
		if (seen_bad) return false;
		if (r.ok && rec_same(&r, serial)) {
			rec_used(&r, cur.name);
			if (seen_bad) return false;
			snprintf(final, PATH_LEN, "%s", cur.name);
			*chosen = r;
			return true;
		}
		rec_passed(&r, cur.name);
		if (seen_bad) return false;
	}
	rec_read(cur.base, &r);
	rec_used(&r, cur.base);
	if (seen_bad) return false;
	bool mine;
	if (!r.ok) {
		// saves from before .id files (or none): this game's, unless its
		// memory card shows only other games' saves and a library game
		// with the same file name has no name of its own yet. The names are
		// counted before the card is opened (a failed listing refuses first).
		bool legacy = cur.twins && serial[0] && cur.first;
		int n = legacy ? aliases(NULL, NULL) : 0;
		if (seen_bad) return false;
		mine = !(legacy && card_of_others(serial) && n < cur.twins);
	} else
		mine = rec_same(&r, serial);
	if (mine && cur.base[0]) {
		snprintf(final, PATH_LEN, "%s", cur.base);
		*chosen = r;
		return true;
	}
	if (mine) {   // trunk's empty final means "none chosen yet": it claims the empty name and goes on
		*empty_mine = true;
		*empty_rec = r;
	} else
		log_printf("saves: %s belongs to another game (%s, %lld bytes)\n", cur.base,
			r.ok ? (r.first[0] ? r.first : "no serial") : "its memory card", r.size);
	// this game's own name: "<name> [serial]" ([size hash] without one);
	// made the first time, found again later (also after a move)
	char tag[16];
	if (serial[0])
		snprintf(tag, sizeof(tag), "%s", serial);
	else {
		u32 h = 2166136261u;
		for (int i = 0; i < 8; i++)
			h = (h ^ (u8)(cur.size >> (8 * i))) * 16777619u;
		snprintf(tag, sizeof(tag), "%08lX", (unsigned long)h);
	}
	for (int k = 1; k <= ID_ALIASES; k++) {
		char try_[PATH_LEN];
		if (k == 1)
			snprintf(try_, sizeof(try_), "%s [%s]", cur.base, tag);
		else
			snprintf(try_, sizeof(try_), "%s [%s]-%d", cur.base, tag, k);
		rec_read(try_, &r);
		if (seen_bad) return false;
		if (r.ok && !rec_same(&r, serial)) {
			rec_passed(&r, try_);
			if (seen_bad) return false;
			continue;   // taken by yet another game
		}
		rec_used(&r, try_);
		if (seen_bad) return false;
		snprintf(final, PATH_LEN, "%s", try_);
		*created = !r.ok;
		*chosen = r;
		return true;
	}
	// all taken (never seen): one named after where the disc is
	u32 h = 2166136261u;
	for (const char *p = cur.disc; *p; p++)
		h = (h ^ (u8)*p) * 16777619u;
	snprintf(final, PATH_LEN, "%s [%s-%08lX]", cur.base, tag, (unsigned long)h);
	rec_read(final, &r);
	rec_used(&r, final);
	if (seen_bad) return false;
	*created = !r.ok;
	*chosen = r;
	return true;
}

#if BB_PS1_FOLDERS
/* Refused: a name no file can have ('?' is not allowed on the SD card), so nothing of any game's is read or
 * written while the start ends (the card question, or the remote load's refusal) */
void saveid_refuse(char *name, size_t len)
{
	saveid_unreadable = true;
	snprintf(cur.name, sizeof(cur.name), "%s [?]", cur.base);
	snprintf(name, len, "%s", cur.name);
	clip_close();                            // a replay (replay= in switches.txt) is refused like a launch
	dev_game_refused(saveid_refusal_text);   // a remote load ends before its first frame
	bb_continue_went_back();                 // nothing was played: the menus record nothing of it
}
#endif

BB_MENU_DATA char saveid_disc_id[10] = "";
/* In serial_norm's place, so that saveid_confirm keeps its size (measured code lies behind it). */
static BB_MENU_CODE __attribute__((noipa)) void owner_serial(const char *core_serial, char *out)
{
	serial_norm(saveid_disc_id[0] ? saveid_disc_id : core_serial, out);
}

bool saveid_confirm(const char *core_serial, char *name, size_t len, bool *created)
{
#ifdef __3DS__
 /* retro_load_game has returned. Card publication and all owner decisions
  * remain on this thread and in their original order. */
 bb_loading_report(470,800,3550,false);
#endif
	char serial[10], final[PATH_LEN] = "";
	rec_t r, empty_rec;
	bool empty_mine = false;
	owner_serial(core_serial, serial);
	*created = false;
	seen_bad = false;
	if (saveid_unreadable || !decide(serial, final, &r, created, &empty_mine, &empty_rec)) {
#if BB_PS1_FOLDERS
		log_printf("game: refused, a save owner record could not be read\n");
		saveid_refuse(name, len);
		*created = false;
		return true;
	}
#else
		/* Refused: a name no file can have ('?' is not allowed on the SD card), so nothing of any game's is
		 * read or written while the start ends (the card question, or the remote load's refusal) */
		saveid_unreadable = true;
		*created = false;
		snprintf(cur.name, sizeof(cur.name), "%s [?]", cur.base);
		snprintf(name, len, "%s", cur.name);
		log_printf("game: refused, a save owner record could not be read\n");
		clip_close();                            // a replay (replay= in switches.txt) is refused like a launch
		dev_game_refused(saveid_refusal_text);   // a remote load ends before its first frame
		bb_continue_went_back();                 // nothing was played: the menus record nothing of it
		return true;
	}
#endif
	if (empty_mine)
		rec_claim(cur.base, &empty_rec, serial);   // before the own name, in trunk's order
	rec_claim(final, &r, serial);
	if (strcmp(final, cur.base) || strcasecmp(cur.name, cur.base))
		log_printf("saves: this game saves as %s%s\n", final, *created ? " (new)" : "");
	bool changed = strcmp(final, cur.name) != 0;
	snprintf(cur.name, sizeof(cur.name), "%s", final);
	snprintf(name, len, "%s", final);
	return changed;
}

/* Menu-only identity lookup: use the same collision decision as launch, and
 * recover the recorded serial without booting a core or claiming a new owner. */
bool ps1_settings_identity(const char *path,const char *base,char *name,size_t cap,char serial[10])
{
 prepared.ready=false;
 saveid_begin(path,base,name,cap);
 if(saveid_provisional || saveid_unreadable)return false;
 rec_t r;rec_read(name,&r);serial[0]=0;
 if(r.incomplete || seen_bad)return false;
 if(r.ok)snprintf(serial,10,"%s",r.first[0]?r.first:r.nserials?r.serials[0]:"");
 return true;
}
