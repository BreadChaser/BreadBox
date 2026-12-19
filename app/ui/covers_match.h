/* Cover names: a game's cover key -> the libretro-thumbnails file name, its URL
 * escape, its cache file and its hash (covers.c, covers_fetch.c). Host-testable:
 * no 3DS headers (tests/app/covers/match.py). */
#ifndef BB_COVERS_MATCH_H
#define BB_COVERS_MATCH_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "bb_paths.h"

#define COVER_DIR BBP_COVERS_DIR

void covers_thumb_name(const char *key, char *out, size_t len);
void covers_url_escape(const char *in, char *out, size_t len);
#ifdef BB_COVER_MULTIDB
// A system's cover_db may name several thumbnail databases separated by '|'
// (Game Boy and Game Boy Color share one system). Index past the last: false.
unsigned covers_database_count(const char *list);
bool covers_database(const char *list, unsigned index, char *out, size_t len);
/* With several databases, the descriptor lists its extensions in database order. */
int covers_database_for_path(const char *list, const char *const *extensions, const char *path);
#endif
void covers_cache_path(const char *key, const char *ext, char *out, size_t len);
void covers_legacy_path(const char *key, const char *ext, char *out, size_t len);
// FNV-1a of the key; inline in every caller, as before the split
static inline uint64_t covers_name_hash(const char *s)
{
	uint64_t h = 1469598103934665603ull;   // FNV-1a
	for (; *s; s++)
		h = (h ^ (uint8_t)*s) * 1099511628211ull;
	return h;
}

#endif
