// Fixed areas for long-lived short names (a library's titles and paths, cover keys). strdup() takes its block from
// the main heap (it bypasses the small-block pool), and names made between boot and a game (a library republished,
// a cover that was not found) sat between the menu's big blocks and split the free heap for the whole game. An area
// is taken at the start of the heap during boot and kept for the session; names are packed into it and dropped all at once.
#ifndef BB_NAMES_H
#define BB_NAMES_H
#include <stdbool.h>
#include <stddef.h>

typedef struct {
	char *base;       // NULL: no area (out of memory at boot): every copy says full
	size_t cap, used;
	size_t live;      // bytes of names not yet dropped (bb_names_pair)
	const char *what; // the one log line when it is full, saying what happens next ("... area full: further
	                  // names on the heap"); NULL: no line (the caller logs what it does)
	bool full_logged;
} bb_names;

bool bb_names_init(bb_names *n, size_t cap, const char *what);   // once, at boot
char *bb_names_copy(bb_names *n, const char *s);   // NULL when full: the caller keeps the name elsewhere (and the
                                                   // first time, the log says so)
void bb_names_reset(bb_names *n);                  // every name in it dropped at once
bool bb_names_owns(const bb_names *n, const void *p);
size_t bb_names_free_bytes(const bb_names *n);

/* Two areas for a list that is rebuilt while its old copy is still shown (a library: the new list fills while the
 * old one is on screen, then the old one is dropped). Each name is dropped on its own; an area whose names are all
 * dropped is used again from its start. A rebuild starts in an empty area when there is one, so old and new names
 * never share an area and neither ever reaches the heap. */
typedef struct {
	bb_names area[2];
	int cur;
} bb_names_pair;
bool bb_names_pair_init(bb_names_pair *p, size_t each, const char *what);   // once, at boot
char *bb_names_pair_copy(bb_names_pair *p, const char *s);   // NULL when the current area is full or unavailable; keeps the other area for a rebuild
bool bb_names_pair_drop(bb_names_pair *p, char *s);   // true: s was in an area (never free() it); false: not ours
void bb_names_pair_begin(bb_names_pair *p);           // a rebuild starts

#endif
