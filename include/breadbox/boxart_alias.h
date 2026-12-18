#pragma once
#include <stddef.h>
#include <string.h>

typedef struct { const char *name, *picture; } boxart_alias;

static inline const char *boxart_alias_find(const boxart_alias *table, size_t count, const char *name)
{
	size_t lo = 0, hi = count;
	while (lo < hi) {
		size_t mid = lo + (hi - lo) / 2;
		int order = strcmp(name, table[mid].name);
		if (!order) return table[mid].picture;
		if (order < 0) hi = mid;
		else lo = mid + 1;
	}
	return NULL;
}
