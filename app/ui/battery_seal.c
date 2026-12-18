/* The battery seal of game-folder builds (battery_seal.h); compiled out of the others. */
#include "battery_seal.h"

#if BB_PROGRESS_PATHS
#include "bb_paths.h"
#include "bb_progress_files.h"
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <zlib.h>

static uint64_t seal_fnv(const unsigned char *p, size_t n)
{
	uint64_t h = 14695981039346656037ull;
	for (size_t i = 0; i < n; i++) h = (h ^ p[i]) * 1099511628211ull;
	return h;
}

static bool seal_valid(const void *p)
{
	const bbp_battery_seal *s = p;
	return !memcmp(s->magic, BBP_BATTERY_SEAL_MAGIC, 8) && s->crc == crc32(0, (const Bytef *)s, offsetof(bbp_battery_seal, crc));
}

static const safe_format_t seal_format = { .size = sizeof(bbp_battery_seal), .head = sizeof(bbp_battery_seal), .valid = seal_valid };

/* The seal sits in the game's folder; a battery outside the new layout has none. */
static bool seal_path(const char *bat, char out[SAFE_PATH_CAP])
{
	if (!bbp_new_state_base(bat)) return false;
	const char *sl = strrchr(bat, '/');
	return sl && snprintf(out, SAFE_PATH_CAP, "%.*s/" BBP_BATTERY_SEAL_NAME, (int)(sl - bat), bat) < SAFE_PATH_CAP;
}

bool battery_seal_write(const char *bat, const void *prev, size_t plen, const void *next, size_t nlen)
{
	char sp[SAFE_PATH_CAP];
	if (!seal_path(bat, sp)) return true;
	const unsigned char *pr = prev ? (const unsigned char *)prev : (const unsigned char *)next;
	size_t prl = prev ? plen : nlen;
	bbp_battery_seal s = {
		.prev_size = prl, .prev_fnv = seal_fnv(pr, prl), .prev_crc = (uint32_t)crc32(0, pr, (uInt)prl),
		.next_size = nlen, .next_fnv = seal_fnv(next, nlen), .next_crc = (uint32_t)crc32(0, next, (uInt)nlen),
	};
	memcpy(s.magic, BBP_BATTERY_SEAL_MAGIC, 8);
	s.crc = (uint32_t)crc32(0, (const Bytef *)&s, offsetof(bbp_battery_seal, crc));
	return safe_write(sp, &seal_format, &s, true);
}

safe_name_t battery_seal_present(const char *bat)
{
	char sp[SAFE_PATH_CAP];
	unsigned m = 0;
	return seal_path(bat, sp) ? safe_candidates(sp, &m) : SAFE_NAME_ABSENT;
}

bool battery_seal_matches(const char *bat, const void *data, size_t len)
{
	char sp[SAFE_PATH_CAP];
	if (!seal_path(bat, sp)) return true;
	safe_info_t si;
	bbp_battery_seal *s = safe_load(sp, &seal_format, 0, &si);
	if (!s) return si.outcome == SAFE_ABSENT;
	uint32_t c = (uint32_t)crc32(0, data, (uInt)len);
	uint64_t f = seal_fnv(data, len);
	bool ok = (s->next_size == len && s->next_crc == c && s->next_fnv == f) ||
	          (s->prev_size == len && s->prev_crc == c && s->prev_fnv == f);
	safe_release(s);
	return ok;
}
bool battery_seal_backup(const char *key, const char *bat, size_t ram_bytes, hist_entry_t *e, bool *unproven, uint32_t *pin)
{
	enum { MAX = 64 };
	hist_entry_t *list = malloc(MAX * sizeof(*list));
	int n = list ? history_list(key, false, list, MAX) : 0;
	bool found = false;
	safe_name_t sealed = battery_seal_present(bat);
	if (sealed == SAFE_NAME_UNREADABLE) n = 0;   /* no proof either way */
	*unproven = sealed == SAFE_NAME_ABSENT && bbp_new_state_base(bat);
	for (int i = 0; i < n && !found; i++) {
		if (strcmp(list[i].ext, ".sav") || list[i].size != (long)ram_bytes) continue;
		safe_format_t bf = { .size = ram_bytes };
		void *copy = safe_load(list[i].path, &bf, 0, NULL);
		if ((found = copy && (sealed == SAFE_NAME_ABSENT || battery_seal_matches(bat, copy, ram_bytes)))) {
			*e = list[i];
			*pin = (uint32_t)crc32(0, copy, (uInt)ram_bytes);
		}
		safe_release(copy);
	}
	free(list);
	return found;
}
#endif
