// Curated per-game data: one INI file per game in romfs:/presets (built in),
// optionally newer files in sdmc:/3ds/PSX3D/presets (same format, own VERSION).
// Startup loads the built-in index. The cover worker can prepare a replacement
// SD index while the active one stays readable. Disc identification is a lookup.
#include <stddef.h>
#include <string.h>
#include "app_paths.h"
#include "app_log.h"
#include "app_config.h"
#include "core_options.h"
#include "dev_switches.h"
#include "cheat_codes.h"
#include "app_input.h"
#include "presets.h"
#include "cold_code.h"
#include "ps1_pad.h"
#include "ps1_disc_serial.h"
#include "app_main.h"
#include <ctype.h>
#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { BUILTIN, SD };
typedef struct file { struct file *next; game_preset_t preset; int layer, version; char *evidence[2][32]; char name[]; } file_t;
typedef struct { char serial[10]; file_t *file[2]; } entry_t;
struct game_preset_pack {
	const char *dir;
	file_t *files;
	entry_t *index;
	int count, version;
	unsigned scanned, accepted;
};
static game_preset_pack built_in, *downloaded;

static const game_preset_pack *active_pack(void) { return downloaded ? downloaded : &built_in; }
static const game_preset_t *current_preset;
static const file_t *current_file;
// game_capabilities() result, recomputed when the preset or console changes.
static game_preset_options_t cached;
static const game_preset_t *cached_preset;
static int cached_model = -1;
#ifdef PSX3D_PS1_OVERCLOCK_PRESETS
static bool core_clock; // the core set this game's clock itself
#endif

// Named keys in game_preset_options_t field order. Value words count from 0
// (touch slots from -1 = hide); psxclock takes a number.
#define PRESET_KEY(key, words, lo, hi) { #key, words, lo, hi },
static const struct { const char *name, *words; int lo, hi; } preset_keys[] = {
#include "preset_schema.def"
};
#undef PRESET_KEY
#define NKEYS (sizeof(preset_keys) / sizeof(preset_keys[0]))
_Static_assert(NKEYS * sizeof(int) == sizeof(game_preset_options_t), "keys follow the struct");
_Static_assert(NKEYS <= 32, "file_t evidence has room for every key");
// Evidence text only for the keys a file sets (most set one or two).
static void file_free(file_t *file)
{
	for (int c = 0; c < 2; c++)
		for (unsigned k = 0; k < NKEYS; k++)
			free(file->evidence[c][k]);
	free(file);
}
enum { MAX_FILES = 256, MAX_SERIALS = 2048, MAX_LINE = 256, MAX_LINES = 512 };

static int preset_word(const char *list, const char *v)
{
	for (int i = 0; *list; i++) {
		size_t n = strcspn(list, "|");
		if (n == strlen(v) && !strncmp(list, v, n))
			return i;
		list += n + (list[n] == '|');
	}
	return -1;
}
static int preset_number(const char *v)
{
	if (!*v || strspn(v, "0123456789") != strlen(v) || strlen(v) > 6)
		return -1;
	return atoi(v);
}
static char *preset_trim(char *s)
{
	while (isspace((unsigned char)*s))
		s++;
	for (char *e = s + strlen(s); e > s && isspace((unsigned char)e[-1]);)
		*--e = 0;
	return s;
}

static BB_MENU_CODE entry_t *find_serial(const game_preset_pack *table, const char *serial)
{
	for (int i = 0; i < table->count; i++)
		if (!strcmp(table->index[i].serial, serial)) return &table->index[i];
	return NULL;
}

static void index_add(game_preset_pack *table, const char *serial, file_t *file)
{
	entry_t *e = find_serial(table, serial);
	if (!e) {
		e = &table->index[table->count++];
		memset(e, 0, sizeof(*e));
		strcpy(e->serial, serial);
	}
	e->file[file->layer] = file;
}

// Validate a complete bounded file before adding any serial to the index.
static bool valid_serial(const char *s)
{
	if (strlen(s) != 9) return false;
	for (int i = 0; i < 9; i++)
		if (i < 4 ? s[i] < 'A' || s[i] > 'Z' : s[i] < '0' || s[i] > '9') return false;
	return true;
}
// Return one complete ASCII line, including newline in the 255-byte bound.
static int preset_line(FILE *f, char line[MAX_LINE])
{
	unsigned n = 0; int c;
	while ((c = fgetc(f)) != EOF) {
		if (!c || c > 127 || n == MAX_LINE-1) return -1;
		line[n++] = c;
		if (c == '\n') break;
	}
	line[n] = 0;
	return ferror(f) ? -1 : n ? 1 : 0;
}
static BB_MENU_CODE void read_preset(game_preset_pack *table, int layer, const char *name, bool (*stop)(void))
{
	char path[PATH_LEN], line[MAX_LINE], serials[MAX_LINE] = "";
	snprintf(path, sizeof(path), "%s/%s", table->dir, name);
	FILE *f = fopen(path, "r");
	file_t *file = f ? calloc(1, sizeof(*file) + strlen(name) + 1) : NULL;
	if (!file) { if (f) fclose(f); return; }
	int *opt[2] = { (int *)&file->preset.old3ds, (int *)&file->preset.new3ds };
	for (unsigned k = 0; k < NKEYS; k++) opt[0][k] = opt[1][k] = k >= 6 && k < 12 ? -2 : -1;
	unsigned seen[3][NKEYS] = {{0}}, meta = 0, lines = 0;
	char sources[3][NKEYS][128] = {{{0}}}, confidence[3][NKEYS][16] = {{{0}}};
	int section = 0, version = 0, read;
	int values[3][NKEYS] = {{0}};
	bool ok = true;
	while (ok && (read = preset_line(f, line)) != 0) {
		if (stop && !(lines & 31) && stop()) { fclose(f); file_free(file); return; }
		if (read < 0 || ++lines > MAX_LINES) { ok = false; break; }
		line[strcspn(line, ";#\r\n")] = 0;
		char *key = preset_trim(line), *v = strchr(key, '=');
		if (!*key) continue;
		if (*key == '[') {
			section = preset_word("[common]|[old]|[new]", key);
			if (section < 0) ok = false;
			continue;
		}
		if (!v) { ok = false; break; }
		*v = 0; key = preset_trim(key); v = preset_trim(v + 1);
		char *suffix = strchr(key, '.');
		if (suffix) *suffix++ = 0;
		unsigned k;
		for (k = 0; k < NKEYS && strcmp(key, preset_keys[k].name); k++);
		if (k < NKEYS) {
			unsigned bit = !suffix ? 1 : !strcmp(suffix, "source") ? 2 : !strcmp(suffix, "confidence") ? 4 : 0;
			if (!bit || (seen[section][k] & bit) || !*v) { ok = false; break; }
			seen[section][k] |= bit;
			if (bit == 2) {
				if (strlen(v) >= sizeof(sources[0][0])) { ok = false; break; }
				strcpy(sources[section][k], v);
			} else if (bit == 4) {
				if (preset_word("high|medium|low|unassessed", v) < 0) { ok = false; break; }
				strcpy(confidence[section][k], v);
			} else {
				int value = *preset_keys[k].words ? preset_word(preset_keys[k].words, v) - (k >= 6 && k < 12) : preset_number(v);
				if (value < preset_keys[k].lo || value > preset_keys[k].hi) { ok = false; break; }
				if (k == 1 && value == 1 && section != 2) { ok = false; break; }
				values[section][k] = value;
			}
		} else {
			int m = preset_word("title|version|serials|curated", key);
			if (suffix || section || m < 0 || (meta & (1u << m)) || !*v) { ok = false; break; }
			meta |= 1u << m;
			if (m == 1) version = *v == '0' ? -1 : preset_number(v);
			if (m == 2) strcpy(serials, v);
			if (m == 3) {
				int value = preset_word("no|yes", v);
				if (value < 0) { ok = false; break; }
				file->preset.curated = value;
			}
		}
	}
	ok = ok && !ferror(f) && (meta & 7) == 7 && version > 0 && version <= table->version;
	fclose(f);
	for (unsigned k = 0; ok && k < NKEYS; k++) {
		for (int sec = 0; sec < 3; sec++)
			if (seen[sec][k] && seen[sec][k] != 7) ok = false;
		for (int c = 0; c < 2; c++) {
			int sec = seen[c+1][k] ? c+1 : 0;
			// Fast forward (key 0) is always allowed (docs/settings.md): an
			// older SD pack may still say no; the value is checked and dropped.
			if (seen[sec][k] && k) opt[c][k] = values[sec][k];
			if (seen[sec][k]) {
				char text[160];
				snprintf(text, sizeof(text), "%s: %s", confidence[sec][k], sources[sec][k]);
				if (!(file->evidence[c][k] = strdup(text))) ok = false;
			}
		}
	}
	char ids[26][10]; unsigned n = 0;
	char *s = serials;
	while (ok) {
		char *comma = strchr(s, ','); if (comma) *comma = 0;
		s = preset_trim(s);
		if (n == 26 || !valid_serial(s)) { ok = false; break; }
		for (unsigned i = 0; i < n; i++) if (!strcmp(ids[i], s)) ok = false;
		strcpy(ids[n++], s);
		if (!comma) break;
		s = comma + 1;
	}
	// A cross-file duplicate rejects the entire later file, including its other IDs.
	// Count only new serials: replacing a built-in entry consumes no index slot.
	unsigned additional = 0;
	for (unsigned j = 0; ok && j < n; j++) {
		entry_t *entry = find_serial(table, ids[j]);
		if (entry && entry->file[layer]) ok = false;
		additional += entry == NULL;
	}
	if (!ok || table->count + additional > MAX_SERIALS) {
		log_printf("presets: rejected %s (invalid metadata, option, evidence, serial or bounds)\n", path);
		file_free(file); return;
	}
	// Reserve all new index slots before publishing any serial from this file.
	if (additional) {
		entry_t *grown = realloc(table->index, (table->count + additional) * sizeof(*grown));
		if (!grown) { file_free(file); return; }
		table->index = grown;
	}
	table->accepted++;
	file->layer = layer; file->version = version; strcpy(file->name, name);
	file->next = table->files; table->files = file;
	for (unsigned i = 0; i < n; i++) index_add(table, ids[i], file);
}

static int name_compare(const void *a, const void *b) { return strcmp(*(char *const *)a, *(char *const *)b); }

static BB_MENU_CODE int pack_version(const char *dir)
{
	char path[PATH_LEN], line[MAX_LINE];
	snprintf(path, sizeof(path), "%s/VERSION", dir);
	FILE *f = fopen(path, "r");
	if (!f) return 0;
	bool ok = preset_line(f, line) > 0 && fgetc(f) == EOF && !ferror(f);
	fclose(f);
	if (!ok) return 0;
	char *version = preset_trim(line);
	int value = *version == '0' ? 0 : preset_number(version);
	return value > 0 ? value : 0;
}

static BB_MENU_CODE __attribute__((noipa)) void scan_pack(game_preset_pack *table, int layer, bool (*stop)(void))
{
	if (!table->version) return;
	bool ok = true;
	char *names[MAX_FILES]; unsigned n = 0;
	DIR *d = opendir(table->dir); struct dirent *de;
	while (d && (!stop || !stop()) && (de = readdir(d))) {
		size_t len = strlen(de->d_name);
		if (len <= 4 || strcmp(de->d_name + len - 4, ".ini") || !strcmp(de->d_name, "defaults.ini")) continue;
		if (n == MAX_FILES) { ok = false; break; }
		names[n] = strdup(de->d_name);
		if (!names[n]) { ok = false; break; }
		n++;
	}
	if (d) closedir(d);
	if (!ok) {
		table->version = 0;
		log_printf("presets: pack exceeds file/memory limit\n");
	}
	qsort(names, n, sizeof(*names), name_compare);
	for (unsigned i = 0; i < n; i++) {
		if (ok && (!stop || !stop())) { table->scanned++; read_preset(table, layer, names[i], stop); }
		free(names[i]);
	}
}

static BB_MENU_CODE void clear_pack(game_preset_pack *table)
{
	while (table->files) {
		file_t *file = table->files;
		table->files = file->next;
		file_free(file);
	}
	free(table->index);
	*table = (game_preset_pack){0};
}

BB_MENU_CODE void game_presets_discard(game_preset_pack *table)
{
	if (!table) return;
	clear_pack(table);
	free(table);
}

static BB_MENU_CODE game_preset_pack *read_sd(const char *dir, bool (*stop)(void))
{
	if (stop && stop()) return NULL;
	int version = pack_version(dir);
	if (!version || version < built_in.version) return NULL;
	game_preset_pack *table = calloc(1, sizeof(*table));
	if (!table) return NULL;
	if (built_in.count) {
		size_t bytes = built_in.count * sizeof(*table->index);
		table->index = malloc(bytes);
		if (!table->index) { free(table); return NULL; }
		memcpy(table->index, built_in.index, bytes);
		table->count = built_in.count;
	}
	table->dir = dir;
	table->version = version;
	scan_pack(table, SD, stop);
	return table;
}

/* Boot initializes the immutable ROMFS index before a worker can prepare an SD layer. */
BB_MENU_CODE void game_presets_init(const char *builtin, const char *sd)
{
	game_presets_publish(NULL, NULL);
	clear_pack(&built_in);
	built_in.dir = builtin;
	char path[PATH_LEN];
	snprintf(path, sizeof(path), "%s/defaults.ini", builtin);
	defaults_init(path);
	built_in.version = pack_version(builtin);
	scan_pack(&built_in, BUILTIN, NULL);
	if (sd) downloaded = read_sd(sd, NULL);
	log_printf("presets: built-in pack %d, SD pack %d, %d serials\n",
	           built_in.version, downloaded ? downloaded->version : 0, active_pack()->count);
}

BB_MENU_CODE game_preset_pack *game_presets_prepare(const char *dir, int version, unsigned files, bool (*stop)(void))
{
	game_preset_pack *table = read_sd(dir, stop);
	if (table && table->version == version && table->scanned == files && table->accepted == files) return table;
	game_presets_discard(table);
	return NULL;
}

/* The staged index is fully parsed. Publication never accesses the card. */
BB_MENU_CODE void game_presets_publish(game_preset_pack *table, const char *dir)
{
	game_presets_reset();
	game_presets_discard(downloaded);
	downloaded = table;
	if (table) table->dir = dir;
}

#ifndef __3DS__
/* The pack builder checks presets through the same strict parser. */
bool game_presets_validate(const char *builtin, const char *dir, int version, unsigned files)
{
	game_presets_init(builtin, NULL);
	game_preset_pack *table = game_presets_prepare(dir, version, files, NULL);
	game_presets_publish(table, dir);
	return table != NULL;
}
#endif

BB_MENU_CODE int game_presets_builtin_pack(void) { return built_in.version; }
static BB_MENU_CODE __attribute__((noipa)) int newest_pack_version(const game_preset_pack *sd)
{
	return sd && sd->version > built_in.version ? sd->version : built_in.version;
}

int game_presets_pack(void) { return newest_pack_version(downloaded); }
int game_preset_version(void) { return current_file ? current_file->version : 0; }
const char *game_preset_source(void) { return !current_file ? "none" : current_file->layer ? "sd" : "builtin"; }

static int key_index(const char *key)
{
	for (unsigned k = 0; k < NKEYS; k++) if (!strcmp(key, preset_keys[k].name)) return k;
	return -1;
}
bool game_preset_sets(const char *key)
{
	int k = key_index(key);
	if (!current_preset || k < 0) return false;
	const int *p = (const int *)(g_new3ds ? &current_preset->new3ds : &current_preset->old3ds);
	return p[k] >= (k >= 6 && k < 12 ? -1 : 0);
}
const char *game_preset_evidence(const char *key)
{
	int k = key_index(key);
	const char *e = current_file && k >= 0 ? current_file->evidence[g_new3ds][k] : NULL;
	return e ? e : "";
}
int game_auto_floor(void)
{
	for (int i = 0; i < 8 && sw_opt[i][0]; i++)
		if (!strncmp(sw_opt[i], "auto_floor=", 11)) {
			int n = preset_number(sw_opt[i]+11); if (n >= 1 && n <= 60) return n;
		}
	// No menu row: a tested preset value or the forced default (defaults.ini).
	int n = game_capabilities().auto_floor;
	return n >= 1 && n <= 60 ? n : 15;
}
bool game_preset_tested(void)
{
	int n = game_capabilities().tested_with;
	return current_preset && n > 0 && n <= defaults_version();
}
// Technical core options a preset can set, by schema key (core key minus prefix).
static int tech_key(const char *core_key)
{
	if (strncmp(core_key, "pcsx_rearmed_", 13)) return -1;
	int k = key_index(core_key + 13);
	return k >= key_index("alt_flip") && k <= key_index("nocompathacks") ? k : -1;
}
const char *game_preset_core_value(const char *core_key)
{
	int k = tech_key(core_key);
	if (k < 0 || !current_preset) return NULL;
	int v = ((const int *)(g_new3ds ? &current_preset->new3ds : &current_preset->old3ds))[k];
	if (v < 0) return NULL;
	const char *w = preset_keys[k].words;
	for (int i = 0; i < v; i++) w += strcspn(w, "|") + 1;
	size_t n = strcspn(w, "|");
	if (n == 2 && !strncmp(w, "on", 2)) return "enabled";
	if (n == 3 && !strncmp(w, "off", 3)) return "disabled";
	static char word[16];
	snprintf(word, sizeof(word), "%.*s", (int)n, w);
	return word;
}
bool game_preset_curated(void) { return current_preset && current_preset->curated; }
void game_presets_invalidate(void) { cached_model = -1; }
void game_presets_reset(void)
{
	current_preset = NULL;
	current_file = NULL;
	cached_model = -1;
#ifdef PSX3D_PS1_OVERCLOCK_PRESETS
	core_clock = false;
#endif
}
game_preset_options_t game_capabilities(void)
{
	if (cached_model == g_new3ds && cached_preset == current_preset)
		return cached;
	// Uncurated games expose every available feature except rewind, which is off
	// until a preset or the player turns it on; stick clicks and the touch stick
	// appear when the game switches the pad to analog.
	game_preset_options_t result = {
		.frameskip = 1,
		.auto_floor = 15,
		.fast_forward = 1,
		.rewind = 0,
		.touch_controls = TOUCH_CONTROLS_AUTO,
		.needs_l2r2 = !g_new3ds,
		.needs_l3r3 = NEEDS_ANALOG,
		.needs_right_stick = g_new3ds ? 0 : NEEDS_ANALOG,
		.touch_bindings = {-2, -2, -2, -2, -2, -2},
		.widescreen = 1, // offered when the game has a widescreen fix
	};
	for (int *f = &result.controller; f <= &result.tested_with; f++) *f = -1;
	result.auto_floor = defaults_word("auto_floor", "", 15);
	if (current_preset) {
		// Set values replace defaults; touch slots inherit at -2, the rest at -1.
		const int *p = (const int *)(g_new3ds ? &current_preset->new3ds : &current_preset->old3ds);
		for (unsigned k = 0; k < NKEYS; k++)
			if (p[k] >= (k >= 6 && k < 12 ? INPUT_BIND_HIDE : 0))
				((int *)&result)[k] = p[k];
	}
	// The current rewind engine needs memory and a New 3DS worker core, so Old
	// never reports it even when a preset sets the value.
	if (!g_new3ds)
		result.rewind = 0;
#ifdef PSX3D_PS1_OVERCLOCK_PRESETS
	if (core_clock)
		result.psxclock = 0;
#endif
	if (g_new3ds && config_in_game() && config_rewind_on()) result.rewind = 1;
	cached = result;
	cached_preset = current_preset;
	cached_model = g_new3ds;
	return result;
}

void game_presets_disc_log(const char *message)
{
	static const char prefix[] = "CD-ROM ID: ";
	if (strncmp(message, prefix, sizeof(prefix) - 1))
		return;
	const char *p = message + sizeof(prefix) - 1;
	char serial[10];
	int n = 0;
	bool valid = true;
	for (; *p && *p != '\n' && *p != '\r'; p++) {
		unsigned char c = (unsigned char)*p;
		if (c == '-' || c == '_' || c == '.')
			continue;
		if (n == 9 || (n < 4 ? !isalpha(c) : !isdigit(c))) {
			valid = false;
			break;
		}
		serial[n++] = toupper(c);
	}
	serial[n] = 0;
	game_presets_reset();
	entry_t *entry = valid && n == 9 ? find_serial(active_pack(), serial) : NULL;
	if (entry) {
		file_t *sd = entry->file[SD], *use = entry->file[BUILTIN];
		// The higher file version wins; equal versions keep the built-in file.
		if (sd && (!use || sd->version > use->version))
			use = sd;
		use->preset.serial = entry->serial;
		current_preset = &use->preset;
		current_file = use;
		log_printf("preset: %s %s/%s version %d\n", serial,
		           use->layer == SD ? downloaded->dir : built_in.dir, use->name, use->version);
	}
	if (!current_preset)
		log_printf("preset: %s none\n", serial);
	cheats_disc_changed();
}

#ifdef PSX3D_PS1_OVERCLOCK_PRESETS
// The core logs its own per-game clock fix right after the disc ID (Musashi,
// Digimon, Legaia...). An explicit psxclock would replace it, so a preset clock
// never applies to those games (tools/presets/check.py also rejects them).
void game_presets_core_log(const char *message)
{
	// Both BIOS paths report initialization after padReset and before any
	// BIOS/game execution. retro_reset only requests that deferred reset.
	if (!strcmp(message, "HLE BIOS initialized.\n") || !strncmp(message, "BIOS: ", 6)) {
		if (config_controller() && !padAnalogMode(0))
			padToggleAnalog(0);
		ps1_pad_settle();
	}

	if (ps1_core_line(message, "using cycle_multiplier_override", 31))
		return;
	core_clock = true;
	cached_model = -1;
	options_mark_updated();
	log_printf("preset: psxclock ignored, the core sets this game's clock\n");
}
#endif

// ---------------------------------------------------------------- defaults.ini
// Startup only. Sections [old] [new] [forced.old] [forced.new]; values are words.
enum { DEF_KEYS = 96, DEF_WORD = 24 };
static struct { char key[DEF_WORD], value[4][DEF_WORD]; } defs[DEF_KEYS];
static int ndefs, defs_version;
static bool defs_loaded;
static char defs_path[PATH_LEN] = "romfs:/presets/defaults.ini";
void defaults_init(const char *path)
{
	snprintf(defs_path, sizeof(defs_path), "%s", path);
	ndefs = defs_version = 0;
	memset(defs, 0, sizeof(defs));
	defs_loaded = true;
	FILE *f = fopen(defs_path, "r");
	char line[MAX_LINE];
	int section = -1, read, lines = 0;
	bool ok = f != NULL;
	while (ok && (read = preset_line(f, line)) != 0) {
		if (read < 0 || ++lines > MAX_LINES) { ok = false; break; }
		line[strcspn(line, ";#\r\n")] = 0;
		char *key = preset_trim(line), *v = strchr(key, '=');
		if (!*key) continue;
		if (*key == '[') {
			section = preset_word("[old]|[new]|[forced.old]|[forced.new]", key);
			if (section < 0) ok = false;
			continue;
		}
		if (!v) { ok = false; break; }
		*v = 0; key = preset_trim(key); v = preset_trim(v + 1);
		if (strlen(key) >= DEF_WORD || strlen(v) >= DEF_WORD || !*v) { ok = false; break; }
		if (section < 0) {
			if (strcmp(key, "defaults_version") || defs_version) { ok = false; break; }
			defs_version = preset_number(v);
			continue;
		}
		int i = 0;
		while (i < ndefs && strcmp(defs[i].key, key)) i++;
		if (i == ndefs) {
			if (ndefs == DEF_KEYS) { ok = false; break; }
			strcpy(defs[ndefs++].key, key);
		}
		if (defs[i].value[section][0]) { ok = false; break; }
		strcpy(defs[i].value[section], v);
	}
	if (f) fclose(f);
	if (!ok || defs_version <= 0) {
		log_printf("defaults: %s unusable, core defaults apply\n", defs_path);
		ndefs = defs_version = 0;
	}
}
static const char *def_value(const char *key, int section)
{
	if (!defs_loaded) defaults_init(defs_path);
	for (int i = 0; i < ndefs; i++)
		if (!strcmp(defs[i].key, key))
			return defs[i].value[section + g_new3ds][0] ? defs[i].value[section + g_new3ds] : NULL;
	return NULL;
}
int defaults_version(void) { if (!defs_loaded) defaults_init(defs_path); return defs_version; }
const char *defaults_get(const char *key) { return def_value(key, 0); }
const char *defaults_forced(const char *key) { return def_value(key, 2); }
const char *defaults_core(const char *core_key, bool *forced)
{
	const char *k = !strncmp(core_key, "pcsx_rearmed_", 13) ? core_key + 13 : core_key;
	if (!strcmp(k, "frameskip_type")) k = "frameskip";
	const char *v = defaults_forced(k);
	*forced = v != NULL;
	if (!v) v = defaults_get(k);
	if (!v) return NULL;
	return !strcmp(v, "on") ? "enabled" : !strcmp(v, "off") ? "disabled" : v;
}
// Index of this console's default word in "a|b|c" (a number when words is "").
int defaults_word(const char *key, const char *words, int fallback)
{
	const char *v = defaults_forced(key);
	if (!v) v = defaults_get(key);
	if (!v) return fallback;
	int n = *words ? preset_word(words, v) : preset_number(v);
	return n < 0 ? fallback : n;
}
