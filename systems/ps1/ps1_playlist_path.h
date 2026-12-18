#pragma once
#include "ps1_paths.h"
#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <stdbool.h>

/* Exactly the path Play generates. No cache access on a card read. */
static inline void ps1_playlist_path(const char *key, char *buf, size_t len)
{
	char safe[128];
	size_t n = 0;
	for (const char *p = key; *p && n < sizeof(safe) - 1; p++)
		safe[n++] = (isalnum((unsigned char)*p) || *p == ' ' || *p == '-') ? *p : '_';
	safe[n] = 0;
	// names with non-ASCII letters (Japanese titles become "____") get a hash,
	// so two such games never share one playlist
	bool changed = false;
	for (const char *p = key; *p && !changed; p++)
		changed = (uint8_t)*p >= 0x80;
	if (changed) {
		uint32_t h = 2166136261u;
		for (const char *p = key; *p; p++)
			h = (h ^ (uint8_t)*p) * 16777619u;
		snprintf(buf, len, BBP_M3U_HASH_FMT, safe, (unsigned long)h);
	} else
		snprintf(buf, len, BBP_M3U_FMT, safe);
}
