/* Fixture helpers for the 3DS SD card's FAT behaviour. Names on FAT are case-insensitive: "saves" (0.9.5) and "Saves"
 * (the folder layout) are ONE folder there, as are "cache" and "Cache". tools/build/host-tests-fat.sh runs the host
 * suites on such a file system; these keep the fixtures true on both kinds. */
#pragma once
#include <errno.h>
#include <stdbool.h>
#include <string.h>
#include <sys/stat.h>

/* mkdir that also accepts the folder being there already (a fixture that made one spelling made the other). */
static inline int test_mkdir(const char *path, mode_t mode)
{
	if (!mkdir(path, mode)) return 0;
	struct stat st;
	return errno == EEXIST && !stat(path, &st) && S_ISDIR(st.st_mode) ? 0 : -1;
}

/* True when the two paths name one folder (a case-insensitive card). */
static inline bool test_one_folder(const char *a, const char *b)
{
	struct stat x, y;
	return !stat(a, &x) && !stat(b, &y) && x.st_dev == y.st_dev && x.st_ino == y.st_ino;
}

/* An entry the folder layout keeps in its Saves root (system folders, Backups, fences), as seen from 0.9.5's saves
 * when the two are one folder: a leading dot, or a capital letter in a folder name. 0.9.5 keeps lowercase system
 * folders and PlayStation files there. rel: the path below saves ("Backups/x", "gba/y.sav", "Atlas.srm"). */
static inline bool test_new_layout_entry(const char *rel)
{
	if (rel[0] == '.') return true;
	for (const char *c = rel; *c && *c != '/'; c++)
		if (*c >= 'A' && *c <= 'Z') return strchr(rel, '/') != NULL || !strchr(rel, '.');
	return false;
}
