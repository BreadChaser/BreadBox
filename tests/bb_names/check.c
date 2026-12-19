// Host test of the name areas (app/ui/bb_names.c): the two-area store a rebuilt list uses never needs the heap
// across rebuild after rebuild, old and new names never share an area, and full is said once.
#include <assert.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include "bb_names.h"

#define LIST 40
static char *shown[LIST], *next[LIST];

static int area_of(const bb_names_pair *p, const char *s)
{
	return bb_names_owns(&p->area[0], s) ? 0 : bb_names_owns(&p->area[1], s) ? 1 : -1;
}

/* Every entry point in its "not there" states: an area never set up (out of memory at boot), missing arguments, a
 * name read after it was given back (must fail under ASan, not read an old or newer name), a list larger than both
 * areas (the caller's heap fallback, freed without a leak). */
static int read_after(char *dead)
{
	fflush(stdout);
	pid_t child = fork();
	if (!child) { volatile char c = dead[0]; (void)c; _exit(0); }   /* ASan must stop this read */
	int status = 0;
	waitpid(child, &status, 0);
	return !(WIFEXITED(status) && WEXITSTATUS(status) == 0);
}
static void not_there_states(void)
{
	bb_names none = {0};
	bb_names_pair nothing = {0};
	char heap_name[] = "on the heap";
	assert(!bb_names_copy(&none, "a") && !bb_names_owns(&none, heap_name) && !bb_names_free_bytes(&none));
	bb_names_reset(&none);
	assert(!bb_names_copy(NULL, "a") && !bb_names_copy(&none, NULL) && !bb_names_owns(NULL, heap_name) && !bb_names_free_bytes(NULL));
	bb_names_reset(NULL);
	assert(!bb_names_pair_copy(&nothing, "a") && !bb_names_pair_drop(&nothing, heap_name) && !bb_names_pair_drop(&nothing, NULL));
	bb_names_pair_begin(&nothing);
	assert(!bb_names_pair_copy(NULL, "a") && !bb_names_pair_drop(NULL, heap_name));
	bb_names_pair_begin(NULL);
	/* given back or reset: the bytes can no longer be read */
	static bb_names_pair p2;
	static bb_names one;
	assert(bb_names_pair_init(&p2, 256, NULL) && bb_names_init(&one, 256, NULL));
	char *a = bb_names_pair_copy(&p2, "a name given back"), *b = bb_names_copy(&one, "a name reset");
	assert(a && b && !strcmp(a, "a name given back") && !strcmp(b, "a name reset"));
	assert(bb_names_pair_drop(&p2, a));
	bb_names_reset(&one);
#if defined(__SANITIZE_ADDRESS__)
	assert(read_after(a) && read_after(b));
#endif
	/* more names than both areas hold: the caller keeps the rest on the heap and frees them; nothing leaks */
	char *kept[200];
	int in_areas = 0, on_heap = 0;
	for (int i = 0; i < 200; i++) {
		char name[48];
		snprintf(name, sizeof(name), "sdmc:/roms/psx/A rather long game name %03d.cue", i);
		kept[i] = bb_names_pair_copy(&p2, name);
		if (kept[i]) in_areas++;
		else {kept[i] = strdup(name); on_heap++;}
		assert(kept[i] && !strcmp(kept[i], name));
	}
	assert(in_areas > 0 && on_heap > 0);
	for (int i = 0; i < 200; i++) if (!bb_names_pair_drop(&p2, kept[i])) free(kept[i]);   /* as ps1_name_free does */
	assert(!p2.area[0].live && !p2.area[1].live);
	puts("bb_names not-there states: never set up, missing arguments, reads after give-back or reset stopped, "
	     "more names than the areas (heap kept and freed): PASS");
}

/* A full shown list leaves an empty area for the next list, even if the
 * first build needed fallback allocations for some of its names. */
static void oversized_list_keeps_spare_area(void)
{
	static bb_names_pair p;
	assert(bb_names_pair_init(&p, 32, NULL));
	char *first = bb_names_pair_copy(&p, "A name occupying most of a row");
	assert(first && area_of(&p, first) == 0);
	assert(!bb_names_pair_copy(&p, "This name cannot fit"));
	assert(!p.area[1].used && !p.area[1].live);

	bb_names_pair_begin(&p);
	char *new = bb_names_pair_copy(&p, "The rebuilt game");
	assert(new && area_of(&p, new) == 1);
	assert(!strcmp(first, "A name occupying most of a row"));
	assert(bb_names_pair_drop(&p, first) && bb_names_pair_drop(&p, new));
}

static void recover_only_area_after_publication(void)
{
	static bb_names_pair p;
	assert(bb_names_init(&p.area[0], 64, NULL));   /* the other reservation failed at boot */
	char *old = bb_names_pair_copy(&p, "shown");
	assert(old && area_of(&p, old) == 0);
	bb_names_pair_begin(&p);
	assert(!bb_names_pair_copy(&p, "the replacement needs fallback storage"));
	assert(bb_names_pair_drop(&p, old));
	bb_names_pair_begin(&p);
	char *reused = bb_names_pair_copy(&p, "reused");
	assert(reused && area_of(&p, reused) == 0);
	assert(bb_names_pair_drop(&p, reused));
}

int main(void)
{
	not_there_states();
	oversized_list_keeps_spare_area();
	recover_only_area_after_publication();
	static bb_names_pair p;   /* static: the areas live to the end, as at boot */
	assert(bb_names_pair_init(&p, 4096, "test areas full"));
	char name[64];
	for (int i = 0; i < LIST; i++) {
		snprintf(name, sizeof(name), "sdmc:/roms/psx/Game %02d (USA).cue", i);
		shown[i] = bb_names_pair_copy(&p, name);
		assert(area_of(&p, shown[i]) == 0);
	}
	/* fifty rebuilds: the new list fills while the old one is shown, then the old one is given back */
	for (int round = 0; round < 50; round++) {
		bb_names_pair_begin(&p);
		int old_area = area_of(&p, shown[0]);
		for (int i = 0; i < LIST; i++) {
			snprintf(name, sizeof(name), "sdmc:/roms/psx/Game %02d round %02d (USA).cue", i, round);
			next[i] = bb_names_pair_copy(&p, name);
			assert(next[i] && area_of(&p, next[i]) == !old_area);   // never the heap, never the old list's area
			assert(!strcmp(next[i], name));
		}
		for (int i = 0; i < LIST; i++) {
			assert(bb_names_pair_drop(&p, shown[i]));
			shown[i] = next[i];
		}
		assert(!p.area[old_area].live);
	}
	char heap_name[] = "not in an area";
	assert(!bb_names_pair_drop(&p, heap_name));
	/* both areas holding live names and full: NULL (the caller uses the heap) */
	bb_names_pair_begin(&p);
	int copies = 0;
	while (bb_names_pair_copy(&p, "a name that fills the areas up")) copies++;
	assert(copies > 0 && p.area[0].live && p.area[1].live);
	puts("bb_names: 50 rebuilds without the heap, old and new apart, full refused: PASS");
	return 0;
}
