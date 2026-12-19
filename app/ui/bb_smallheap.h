/* Small-block pool (bb_smallheap.c). GPL-2.0-or-later. */
#ifndef BB_SMALLHEAP_H
#define BB_SMALLHEAP_H
#include <stdlib.h>
#include <string.h>
/* strdup(), but through malloc(): newlib's own strdup calls its internal allocator, which the pool does not see, so a
 * short string that outlives a game (a setting kept for the next start) pinned the heap top between two big blocks. */
#ifndef bb_smallheap_dup   /* a host test may inject allocation failure by defining it */
static inline char *bb_smallheap_dup(const char *s)
{
	size_t n = strlen(s) + 1;
	char *p = (char *)malloc(n);
	if (p) memcpy(p, s, n);
	return p;
}
#endif
typedef struct { unsigned in_use[3], peak[3], overflow; } bb_smallheap_stat;   /* 16/32/64-byte classes */
void bb_smallheap_stats(bb_smallheap_stat *);
#endif
