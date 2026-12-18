/* Small pure helper split out of home.c to keep home.c under the file size gate. */
#include <3ds.h>
#include "cold_code.h"
#include "library.h"
BB_MENU_OBJECT_TEXT_CONST;

// Three different games at random for the Library tile.
void home_pick_covers(int picks[3], int *npicks)
{
	int n = library_count();
	*npicks = 0;
	if (n <= 0)
		return;
	u32 seed = (u32)svcGetSystemTick();   // a small generator of our own: no new library code
	while (*npicks < 3 && *npicks < n) {
		seed = seed * 1664525u + 1013904223u;
		int g = (int)((seed >> 8) % (u32)n), dup = 0;
		for (int i = 0; i < *npicks; i++)
			dup |= picks[i] == g;
		if (!dup)
			picks[(*npicks)++] = g;
	}
}
