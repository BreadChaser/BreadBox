// Per-game settings: sdmc:/3ds/PSX3D/games/<game>.ini, "key=value" lines
// (screen mode, rewind, button mapping...). Loaded when a game starts,
// written back whenever a value changes.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <errno.h>
#include <stddef.h>
#include "safefile.h"
#include "app_paths.h"
#include "gamecfg.h"
#include "cold_code.h"
#include "config_scope.h"
#include "cold_code.h"

#define DIR_ PSX3D_DIR "/games"
#define MAX_KEYS 64

static struct { char key[32], value[64]; } kv[MAX_KEYS];
static int nkv;
static char game[PATH_LEN];
static bool read_failed;

static void path_of(char *out, size_t len)
{
/* Bounded truncation is intentional; preserve the validated release code layout. */
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Wformat-truncation"
	snprintf(out, len, DIR_ "/%s.ini", game);
#pragma GCC diagnostic pop
}

static PSX3D_COLD bool read_keys(FILE *f, void *data)
{
	int *count = data;
	char line[128];
	while (fgets(line, sizeof(line), f)) {
		if (!strchr(line, '\n') && !feof(f))
			return false;
		line[strcspn(line, "\r\n")] = 0;
		char *eq = strchr(line, '=');
		if (!eq)
			continue;
		*eq++ = 0;
		if (*count == MAX_KEYS || strlen(line) >= sizeof(kv[0].key) ||
		    strlen(eq) >= sizeof(kv[0].value))
			return false;
		strcpy(kv[*count].key, line);
		strcpy(kv[*count].value, eq);
		++*count;
	}
	return true;
}

void gamecfg_load(const char *name)
{
	char path[PATH_LEN];
	int count = 0;
	int length = snprintf(game, sizeof(game), "%s", name);
	nkv = 0;
	path_of(path, sizeof(path));
	read_failed = length < 0 || length > (int)(sizeof(path) - sizeof(DIR_ "/.ini")) ||
		!bb_scope_can_write(bb_scope_load(path, read_keys, &count));
	/* The parser's table entries stay private until EOF and close succeed. */
	if (!read_failed)
		nkv = count;
}

PSX3D_COLD bool gamecfg_read_failed(void)
{
	return game[0] && read_failed;
}

static PSX3D_COLD __attribute__((noclone)) bool inspect_keys(FILE *f, void *data)
{
	int count = 0;
	bool *unsupported = data;
	*unsupported = !read_keys(f, &count);
	/* An unsupported entry can precede an SD error. Check the rest of the
	 * file before treating it as safe to set aside. */
	if (*unsupported) {
		char tail[512];
		while (fread(tail, 1, sizeof(tail), f) == sizeof(tail)) {}
	}
	return true;
}

static PSX3D_COLD __attribute__((noclone)) bool inspect_recovery(char *path, char *backup, bool *has_primary, bool *has_backup)
{
	if (!gamecfg_read_failed() || strlen(game) > PATH_LEN - sizeof(DIR_ "/.ini")) return false;
	path_of(path, PATH_LEN);
	snprintf(backup, PATH_LEN + 8, "%s.bak", path);
	bool unsupported = false;
	bb_scope_read primary = bb_scope_read_file(path, inspect_keys, &unsupported);
	if (primary != BB_SCOPE_MISSING && (primary != BB_SCOPE_READ || !unsupported)) return false;
	*has_primary = primary == BB_SCOPE_READ;
	unsupported = false;
	bb_scope_read other = bb_scope_read_file(backup, inspect_keys, &unsupported);
	*has_backup = other == BB_SCOPE_READ;
	return *has_primary ? bb_scope_can_write(other) : *has_backup && unsupported;
}

PSX3D_COLD bool gamecfg_can_start_over(void)
{
	char path[PATH_LEN], backup[PATH_LEN + 8];
	bool has_primary, has_backup;
	return inspect_recovery(path, backup, &has_primary, &has_backup);
}

PSX3D_COLD bool gamecfg_start_over(void)
{
	char path[PATH_LEN], backup[PATH_LEN + 8];
	bool has_primary, has_backup;
	if (!inspect_recovery(path, backup, &has_primary, &has_backup)) return false;
	/* Park the backup first so an interruption cannot promote it after the
	 * primary moves. Both originals keep their bytes. */
	if ((has_backup && !safe_park(backup)) || (has_primary && !safe_park(path))) return false;
	read_failed = false;
	return true;
}

static void save(void)
{
	char path[PATH_LEN];
	if (!game[0])
		return;
	mkdir(DIR_, 0777);
	path_of(path, sizeof(path));
	FILE *f = safe_begin(path);
	if (!f)
		return;
	for (int i = 0; i < nkv; i++)
		fprintf(f, "%s=%s\n", kv[i].key, kv[i].value);
	safe_finish(f, path, true);
}

/* A batch is one player action (gamecfg_hold.c): while one is open set_value and unset_value only mark the file stale and the
 * batch's end writes it once, through gamecfg_writer. */
extern int gamecfg_batch_depth;
extern bool gamecfg_batch_dirty;
BB_MENU_CONST void (*const gamecfg_writer)(void) = save;

const char *gamecfg_get(const char *key)
{
	for (int i = 0; i < nkv; i++)
		if (!strcmp(kv[i].key, key))
			return kv[i].value;
	return NULL;
}

int gamecfg_int(const char *key, int def)
{
	const char *v = gamecfg_get(key);
	return v ? atoi(v) : def;
}

static PSX3D_COLD void set_value(const char *key, const char *value)
{
	int i;
	for (i = 0; i < nkv; i++)
		if (!strcmp(kv[i].key, key))
			break;
	if (i == nkv) {
		if (nkv == MAX_KEYS)
			return;
		nkv++;
		snprintf(kv[i].key, sizeof(kv[i].key), "%s", key);
		kv[i].value[0] = 0;
	} else if (!strcmp(kv[i].value, value)) {
		return;   // unchanged
	}
	snprintf(kv[i].value, sizeof(kv[i].value), "%s", value);
	if (gamecfg_batch_depth) gamecfg_batch_dirty = true; else save();
}

__attribute__((noinline, noclone))
void gamecfg_set(const char *key, const char *value)
{
	if (!read_failed)
		set_value(key, value);
}

void gamecfg_set_int(const char *key, int v)
{
	char b[16];
	snprintf(b, sizeof(b), "%d", v);
	gamecfg_set(key, b);
}

void gamecfg_end(void)
{
	game[0] = 0;
	nkv = 0;
}

static PSX3D_COLD void unset_value(const char *key)
{
	for (int i = 0; i < nkv; i++)
		if (!strcmp(kv[i].key, key)) {
			memmove(&kv[i], &kv[i+1], (nkv-i-1) * sizeof(kv[0]));
			nkv--;
			if (gamecfg_batch_depth) gamecfg_batch_dirty = true; else save();
			return;
		}
}

void gamecfg_unset(const char *key)
{
	if (!read_failed)
		unset_value(key);
}

static PSX3D_COLD bool reset_values(void)
{
	char path[PATH_LEN];
	if (!game[0]) return false;
	path_of(path, sizeof(path));
	if (remove(path) && errno != ENOENT) return false;
	char other[PATH_LEN + 8];
	snprintf(other, sizeof(other), "%s.bak", path);
	remove(other);   // or an interrupted save would bring the settings back
	nkv = 0;
	return true;
}

bool gamecfg_reset(void)
{
	return !read_failed && reset_values();
}
