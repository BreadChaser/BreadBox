/* Menu blocks across game launches, on a model of the Old 3DS app heap (14 MiB, boundary tags, first fit,
 * neighbours merged on free). Each cycle makes the menu's allocations in their real order and sizes (Home's
 * room file and hands, the Continue job, the shelf's boxes and wood-grain job, the library index, the PS1
 * library builder, a cover logo, all while the PS1 importer's 4.25 MiB workspace is live), launches a game
 * (the menu release frees what it frees), lets the game take its big blocks, and quits.
 *
 * Two lifetime sets run the same 30 launches (Game Boy, GBA and PS1, in the order that split the Old's heap
 * on 2026-11-28 and in reverse):
 *  - before: the lifetimes up to e9252df64 (grain job kept when unfinished, the Continue picture moved to a
 *    fresh block after every game and kept through it, the PS1 builder kept mid-scan, logos kept, the PS1 and
 *    GBA lists grown by realloc while the importer ran, the FPS overlay's text made mid-game and kept), which
 *    must lose more than 2 MiB of the largest block (the test sees the fault); each of those alone must lose
 *    more than 64 KiB (each is a real culprit, not a passenger);
 *  - after: the fixed lifetimes (fix/menu-heap-kept-blocks): the same blocks are made on every visit (logos,
 *    grain, builder, overlay text) but freed at the launch, and the two lists are reserved at boot, so the
 *    largest free block at every launch must stay within 64 KiB of the boot value.
 * The real code's lifetimes are checked block by block by tests/shelf/grain.py, tests/system_iface/continue.py
 * and the PS1 release hook's test. GPL-2.0-or-later. */
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

enum { HEAP = 14 << 20, KIB = 1024, MIB = 1024 * 1024, ALIGN = 8, HEAD = 16 };
static unsigned char heap[HEAP] __attribute__((aligned(16)));
typedef struct { size_t size; size_t used; } tag;   /* size includes the tag */

static void heap_init(void) { tag *t = (tag *)heap; t->size = HEAP; t->used = 0; }
static tag *next_of(tag *t) { return (tag *)((unsigned char *)t + t->size); }
static bool inside(tag *t) { return (unsigned char *)t < heap + HEAP; }

static void *alloc(size_t n)
{
	size_t need = (n + HEAD + ALIGN - 1) & ~(size_t)(ALIGN - 1);
	for (tag *t = (tag *)heap; inside(t); t = next_of(t)) {
		if (t->used || t->size < need) continue;
		if (t->size - need >= HEAD + ALIGN) {
			tag *rest = (tag *)((unsigned char *)t + need);
			rest->size = t->size - need; rest->used = 0;
			t->size = need;
		}
		t->used = 1;
		return (unsigned char *)t + HEAD;
	}
	return NULL;
}

static void release(void *p)
{
	if (!p) return;
	tag *t = (tag *)((unsigned char *)p - HEAD);
	assert(t->used);
	t->used = 0;
	for (tag *a = (tag *)heap; inside(a); ) {   /* merge every free run */
		tag *b = next_of(a);
		if (!a->used && inside(b) && !b->used) { a->size += b->size; continue; }
		a = b;
	}
}

static size_t largest(void)
{
	size_t best = 0;
	for (tag *t = (tag *)heap; inside(t); t = next_of(t))
		if (!t->used && t->size - HEAD > best) best = t->size - HEAD;
	return best;
}

typedef enum { GB, GBA, PS1 } sys;
typedef struct { const char *name; sys system; size_t rom; } game;
/* The Old cohort order of 2026-11-28 with GBA and PS1 launches between, as a player plays. */
static const game order[] = {
	{"Shantae", GB, 4 * MIB}, {"Golden Sun", GBA, 0}, {"Mario Land", GB, 64 * KIB}, {"Crash", PS1, 0},
	{"Mario Land 2", GB, 512 * KIB}, {"Kirby", GB, 256 * KIB}, {"Emerald", GBA, 0}, {"Donkey Kong", GB, 512 * KIB},
	{"Batman", GB, 128 * KIB}, {"DK Country", GB, 4 * MIB}, {"Tekken 3", PS1, 0}, {"Metal Gear", GB, 2 * MIB},
	{"Perfect Dark", GB, 4 * MIB}, {"Mario Kart", GBA, 0}, {"SF Alpha", GB, 1 * MIB},
};
enum { N = sizeof(order) / sizeof(order[0]) };

typedef struct {
	bool keep_unfinished_grain, move_continue_picture, keep_ps1_builder, keep_logos, grow_lists, keep_overlay,
	     names_on_heap;
} lifetimes;

static void *boot_continue;   /* after: the permanent picture buffer */
static void *kept_continue, *kept_grain, *kept_builder, *kept_logo, *ps1_list, *gba_list, *overlay;
/* The GBA list's names (path, title, cover key of 95 games) and the cover misses: strdup'd on the heap until
 * fix/boxart-strings-off-heap, made again when the library is republished (a game added between boot and the
 * first launch: the Old's run of 2026-11-30 lost 1.6 MB of its largest block) and kept through every game. After
 * the fix they live in fixed areas reserved before any temporary menu blocks. */
enum { NAMES = 95 * 3, MISSES = 64 };
static void *names[NAMES], *misses[MISSES];
static int nmisses;
static void republish(const lifetimes *l)
{
	if (!l->names_on_heap) return;
	for (int i = 0; i < NAMES; i++) { release(names[i]); names[i] = alloc(24 + (size_t)(i * 37 % 48)); }
}

static size_t play(const lifetimes *l, const game *g, int cycle, bool *game_ok)
{
	/* Home: room file (read whole, then shrunk), hands, the Continue job for the last game */
	void *room_file = alloc(552 * KIB), *room_small = alloc(5 * KIB);
	release(room_file);
	void *hands = alloc(263 * KIB);
	void *job_pixels = alloc(96 * KIB), *job_tv = alloc(128 * KIB), *job_card = alloc(128 * KIB);
	/* the importer and the index run in the background while the shelf comes up */
	void *workspace = alloc(4352 * KIB), *stack = alloc(192 * KIB);
	void *snapshot = alloc(48 * KIB), *items = alloc(1 * MIB);
	void *builder = alloc(168 * KIB);   /* PS1 library builder, mid-scan */
	/* the index found a game added since boot (first visit) or later (every 10th): the GBA list is published again
	 * while the bookcase is built; covers not found on the server are remembered */
	if (cycle == 0 || cycle % 10 == 4) republish(l);
	if (l->names_on_heap && nmisses < MISSES) for (int i = 0; i < 4 && nmisses < MISSES; i++) misses[nmisses++] = alloc(32);
	/* Continue published: the picture taken over from the job */
	if (l->move_continue_picture) { release(kept_continue); kept_continue = job_pixels; job_pixels = NULL; }
	void *boxes = alloc(444 * KIB);
	void *grain = alloc(256 * KIB);
	bool grain_unfinished = cycle % 2 == 1;   /* the launch came before the grain job finished */
	void *logo = alloc(64 * KIB);   /* the shelf's system logo, decoded on the visit */
	if (l->keep_logos && !kept_logo) { kept_logo = logo; logo = NULL; }
	if (l->grow_lists && cycle % 10 == 3) {   /* games added: the lists grow while the importer runs */
		void *p = alloc(168 * KIB), *g = alloc(76 * KIB);
		release(ps1_list); release(gba_list); ps1_list = p; gba_list = g;
	}
	/* launch: the drain stops the importer and the index, then the menu release */
	release(workspace); release(stack); release(snapshot); release(items);
	release(boxes); release(hands); release(job_tv); release(job_card); release(job_pixels);
	release(room_small); release(logo);
	if (!l->keep_overlay) { release(overlay); overlay = NULL; }   /* the overlay text goes at the launch */
	if (l->keep_unfinished_grain && grain_unfinished) { release(kept_grain); kept_grain = grain; } else release(grain);
	if (l->keep_ps1_builder) { release(kept_builder); kept_builder = builder; } else release(builder);
	size_t at_launch = largest();
	/* the game's big blocks */
	void *a = NULL, *b = NULL;
	if (g->system == PS1) { a = alloc(4506 * KIB); b = alloc(2 * MIB); }        /* state + buffers */
	else if (g->system == GBA) { a = alloc(4 * MIB); b = alloc(1 * MIB); }      /* cartridge cache + rewind */
	else { a = alloc(g->rom); b = alloc(1 * MIB); }                              /* ROM + rewind history */
	if (cycle % 7 == 5 && !overlay) overlay = alloc(72 * KIB);   /* the FPS overlay switched on mid-game */
	*game_ok = a && b;
	release(a); release(b);   /* quit */
	return at_launch;
}

static size_t run(const lifetimes *l, bool reverse, size_t *baseline, bool *all_games)
{
	heap_init();
	void *textbuf = alloc(288 * KIB), *socket_buffer = alloc(1 * MIB), *romfs = alloc(252 * KIB), *playlog = alloc(112 * KIB);
	(void)textbuf; (void)socket_buffer; (void)romfs; (void)playlog;
	boot_continue = l->move_continue_picture ? NULL : alloc(96 * KIB);
	kept_continue = kept_grain = kept_builder = kept_logo = ps1_list = gba_list = overlay = NULL;
	memset(names, 0, sizeof(names)); nmisses = 0;
	if (l->names_on_heap) republish(l);   /* the list read from the index cache at boot */
	else alloc(256 * KIB);   /* fixed name and record storage rounded up, reserved at boot */
	if (!l->grow_lists) { ps1_list = alloc(168 * KIB); gba_list = alloc(76 * KIB); }   /* reserved at boot */
	*baseline = largest();
	size_t worst = *baseline;
	*all_games = true;
	for (int c = 0; c < 30; c++) {
		const game *g = &order[reverse ? N - 1 - c % N : c % N];
		bool ok;
		size_t at_launch = play(l, g, c, &ok);
		*all_games = *all_games && ok;
		if (at_launch < worst) worst = at_launch;
	}
	return worst;
}

int main(void)
{
	const lifetimes before = {true, true, true, true, true, true, true}, after = {0};
	for (int reverse = 0; reverse < 2; reverse++) {
		size_t base_before, base_after;
		bool games_before, games_after;
		size_t worst_before = run(&before, reverse, &base_before, &games_before);
		size_t worst_after = run(&after, reverse, &base_after, &games_after);
		printf("%s order: before %zu KiB of %zu at worst, after %zu KiB of %zu\n", reverse ? "reverse" : "Old",
		       worst_before / KIB, base_before / KIB, worst_after / KIB, base_after / KIB);
		assert(worst_before + 2 * MIB < base_before);   /* the old lifetimes split the heap: the model sees it */
		assert(worst_after + 64 * KIB >= base_after);   /* the fixed ones keep it whole at every launch */
		assert(games_after);
		static const char *const culprits[] = {"unfinished grain", "Continue picture", "PS1 builder", "logo", "grown lists",
			"overlay text", "names on the heap"};
		for (int culprit = 0; culprit < 7; culprit++) {   /* each old lifetime alone splits the heap (field order) */
			lifetimes one = after;
			((bool *)&one)[culprit] = true;
			size_t base_one;
			bool games_one;
			size_t worst_one = run(&one, reverse, &base_one, &games_one);
			printf("  %s alone: %zu KiB of %zu\n", culprits[culprit], worst_one / KIB, base_one / KIB);
			assert(worst_one + 64 * KIB < base_one);
		}
	}
	puts("menu heap: 30 mixed launches, Old order and reverse: largest block within 64 KiB of boot after the fix PASS");
	return 0;
}
