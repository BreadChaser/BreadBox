/* Fixed areas for long-lived names (bb_names.h). */
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "bb_names.h"
#ifdef __3DS__
#include "app_log.h"
#include "cold_code.h"
BB_MENU_OBJECT;
#else
#include <stdio.h>
#define log_printf(...) fprintf(stderr, __VA_ARGS__)
#endif
/* Host tests under ASan: bytes not holding a live name are poisoned, so a read of a name already dropped or reset (a
 * stale pointer into an area) fails the test at once instead of reading an old or newer name. */
#if defined(__SANITIZE_ADDRESS__)
void __asan_poison_memory_region(void const volatile *addr, size_t size);
void __asan_unpoison_memory_region(void const volatile *addr, size_t size);
#define POISON(p, n) __asan_poison_memory_region((p), (n))
#define UNPOISON(p, n) __asan_unpoison_memory_region((p), (n))
#else
#define POISON(p, n) ((void)(p), (void)(n))
#define UNPOISON(p, n) ((void)(p), (void)(n))
#endif

bool bb_names_init(bb_names *n, size_t cap, const char *what)
{
	if (!n) return false;
	if (n->base) return true;
	*n = (bb_names){ .what = what };
	n->base = malloc(cap);
	if (!n->base) return false;
	n->cap = cap;
	POISON(n->base, cap);
	return true;
}

static char *copy_in(bb_names *n, const char *s, size_t len)
{
	if (!n || !n->base || n->cap - n->used < len)
		return NULL;
	char *at = n->base + n->used;
	UNPOISON(at, len);
	memcpy(at, s, len);
	n->used += len;
	n->live += len;
	return at;
}

char *bb_names_copy(bb_names *n, const char *s)
{
	if (!n || !s) return NULL;
	size_t len = strlen(s) + 1;
	char *at = copy_in(n, s, len);
	if (!at) {
		if (!n->full_logged && n->what) {
			log_printf("names: %s (%u B)\n", n->what, (unsigned)n->cap);
			n->full_logged = true;
		}
		return NULL;
	}
	return at;
}

void bb_names_reset(bb_names *n)
{
	if (!n) return;
	if (n->base) POISON(n->base, n->cap);
	n->used = n->live = 0;
	n->full_logged = false;
}

bool bb_names_owns(const bb_names *n, const void *p)
{
	/* as integers: comparing pointers into different objects is undefined in C */
	return n && n->base && p && (uintptr_t)p >= (uintptr_t)n->base && (uintptr_t)p - (uintptr_t)n->base < n->cap;
}

size_t bb_names_free_bytes(const bb_names *n)
{
	return n && n->base ? n->cap - n->used : 0;
}

bool bb_names_pair_init(bb_names_pair *p, size_t each, const char *what)
{
	if (!p) return false;
	bool ok = bb_names_init(&p->area[0], each, what) && bb_names_init(&p->area[1], each, NULL);
	return ok;
}

/* an area with no live names starts again from its beginning */
static void reuse_if_empty(bb_names *n)
{
	if (!n->live && n->used) {
		POISON(n->base, n->cap);
		n->used = 0;
	}
}

char *bb_names_pair_copy(bb_names_pair *p, const char *s)
{
	if (!p || !s) return NULL;
	size_t len = strlen(s) + 1;
	bb_names *cur = &p->area[p->cur];
	reuse_if_empty(cur);
	char *at = copy_in(cur, s, len);
	if (!at && !p->area[0].full_logged && p->area[0].what) {
		log_printf("names: %s (2 x %u B)\n", p->area[0].what, (unsigned)p->area[0].cap);
		p->area[0].full_logged = true;
	}
	return at;
}

bool bb_names_pair_drop(bb_names_pair *p, char *s)
{
	if (!p || !s) return false;
	for (int i = 0; i < 2; i++)
		if (bb_names_owns(&p->area[i], s)) {
			size_t len = strlen(s) + 1;
			p->area[i].live -= len;
			POISON(s, len);   /* given back: never read again */
			return true;
		}
	return false;
}

void bb_names_pair_begin(bb_names_pair *p)
{
	if (!p) return;
	const bb_names *cur = &p->area[p->cur], *other = &p->area[!p->cur];
	if (!other->live && (cur->live || (!cur->base && other->base)))
		p->cur = !p->cur;
	reuse_if_empty(&p->area[p->cur]);
	p->area[0].full_logged = false;
}
