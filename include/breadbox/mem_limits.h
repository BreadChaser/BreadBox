/* The memory limits of the layout the app runs in, as one small table every budget reads (host tested).
 * Three tiers: an Old 3DS in its normal 64 MB mode, an Old 3DS in an extended mode (80 MB, 96 MB or 72 MB
 * application memory), and a New 3DS. The numbers come from the system at run time (bb_memory_mode.c);
 * the menu floors and margins are below. GPL-2.0-or-later. */
#ifndef BB_MEM_LIMITS_H
#define BB_MEM_LIMITS_H
#include <stdint.h>

typedef enum { BB_MEM_OLD_STANDARD, BB_MEM_OLD_EXTENDED, BB_MEM_NEW, BB_MEM_TIERS } bb_mem_tier;

typedef struct {
	bb_mem_tier tier;
	uint32_t appmemtype;          /* the system's APPMEMTYPE (0 = Old 64 MiB, 3 = Old 80 MiB, 6 = New 124 MiB) */
	uint32_t region_kib;          /* process commit limit, including image and heaps */
	uint32_t heap_pool_kib;       /* the app heap (malloc) */
	uint32_t linear_pool_kib;     /* the linear heap (textures, GPU buffers) */
	uint32_t launch_heap_kib;     /* the largest contiguous heap block any system of this console model needs at launch */
	uint32_t launch_linear_kib;   /* the same for the linear heap (from each system's bb_budget) */
	uint32_t margin_heap_kib;     /* kept free above the launch need, for the menu's own later allocations */
	uint32_t margin_linear_kib;
} bb_mem_limits;

/* A kept allocation must also leave room for the cartridge cache: four
 * 1 MiB heap blocks plus a 3 MiB reserve in the GBA runner. Require this as
 * one block before taking more heap. The launch preflight itself still uses
 * the smaller per-system contiguous-block requirements. */
#define BB_MEM_MENU_HEAP_MIN_KIB (7u * 1024u)

/* Extra space for subsequent menu allocations; verify on hardware. */
static const struct { uint32_t heap_kib, linear_kib; } bb_mem_margin_kib[BB_MEM_TIERS] = {
	{ 1024, 512 },    /* Old 3DS, normal mode */
	{ 1024, 512 },    /* Old 3DS, extended mode */
	{ 2048, 1024 },   /* New 3DS */
};

/* By the size of the grant, not the model: a New 3DS running the Old-mode test package (an Old-sized grant) is an Old tier. */
static inline bb_mem_tier bb_mem_tier_of(uint32_t commit_limit)
{
	if (commit_limit > 100u * 1024u * 1024u) return BB_MEM_NEW;
	return commit_limit > 64u * 1024u * 1024u ? BB_MEM_OLD_EXTENDED : BB_MEM_OLD_STANDARD;
}

static inline bb_mem_limits bb_mem_limits_make(uint32_t appmemtype, uint32_t commit_limit, uint32_t heap_pool_bytes,
	uint32_t linear_pool_bytes, uint32_t launch_heap_kib, uint32_t launch_linear_kib)
{
	bb_mem_limits l;
	l.tier = bb_mem_tier_of(commit_limit);
	l.appmemtype = appmemtype;
	l.region_kib = commit_limit / 1024;
	l.heap_pool_kib = heap_pool_bytes / 1024;
	l.linear_pool_kib = linear_pool_bytes / 1024;
	l.launch_heap_kib = launch_heap_kib;
	l.launch_linear_kib = launch_linear_kib;
	l.margin_heap_kib = bb_mem_margin_kib[l.tier].heap_kib;
	l.margin_linear_kib = bb_mem_margin_kib[l.tier].linear_kib;
	return l;
}

static inline uint32_t bb_mem_menu_heap_need_kib(const bb_mem_limits *limits)
{
	return limits->launch_heap_kib > BB_MEM_MENU_HEAP_MIN_KIB ? limits->launch_heap_kib : BB_MEM_MENU_HEAP_MIN_KIB;
}

/* How much more the menu may take from a pool that has `free_kib` free (heap: the largest free block) and still leave a
 * game launch what it needs plus the margin. Things the launch itself lets go (the kept shelf) are not counted against it. */
static inline uint32_t bb_mem_spare_kib(uint32_t free_kib, uint32_t need_kib, uint32_t margin_kib)
{
	return free_kib > need_kib + margin_kib ? free_kib - need_kib - margin_kib : 0;
}

/* Menu box-art & spine preload budgets per memory tier (all released on game launch).
 * Old Standard (19 MiB linear) keeps the exact legacy caps; Old Extended (80/96 MiB -> 29.7-32 MiB linear)
 * and New 3DS (124/178 MiB -> 32 MiB linear) expand resident cache capacity and neighbor preloading while
 * keeping more non-art linear headroom than Old Standard (14,208 KiB). */
typedef struct {
	uint16_t cover_slots;          /* full-size 256x256 RGB565 cover textures (128 KiB linear each) */
	uint16_t thumb_slots;          /* small 64x64 RGB565 cover textures (8 KiB linear each) */
	uint16_t pool_buffers;         /* decoded 128 KiB cover staging buffers in linear pool */
	uint16_t spine_slots;          /* spine game logo cache slots (32 KiB linear ceiling each) */
	uint16_t shelf_preload_reach;  /* Room shelf neighbor cover preload reach (+/-d around selection) */
	uint16_t list_preload_reach;   /* List/PSX3D/Simple neighbor cover preload reach (+/-d, 0 = off) */
	uint32_t stale_clock;          /* cover slot staleness window in covers_use_clock ticks */
} bb_art_preload_budget;

#define BB_ART_COVER_SLOTS_STD 24u
#define BB_ART_THUMB_SLOTS_STD 40u
#define BB_ART_POOL_BUFFERS_STD 6u
#define BB_ART_SPINE_SLOTS_STD 34u
#define BB_ART_SHELF_REACH_STD 2u
#define BB_ART_LIST_REACH_STD 0u
#define BB_ART_STALE_CLOCK_STD 40u

#define BB_ART_SPINE_SLOTS_MAX 68u
#define BB_ART_COVER_KIB 128u
#define BB_ART_THUMB_KIB 8u
#define BB_ART_SPINE_KIB 32u

/* Minimum linear pool sizes required to unlock medium (72 MiB / ~24 MiB), extended (80/96 MiB), and full New 3DS (32 MiB) budgets. */
#define BB_ART_LINEAR_MED_MIN_KIB (23u * 1024u)
#define BB_ART_LINEAR_HIGH_MIN_KIB (28u * 1024u)
#define BB_ART_LINEAR_NEW_MIN_KIB (31u * 1024u)

/* Medium step-down budget for ~24 MiB linear pools (Old 3DS 72 MiB extended mode, or degraded New 3DS):
 * 40*128 + 96*8 + 8*128 + 48*32 = 8,448 KiB (8.25 MiB). */
static const bb_art_preload_budget bb_art_preload_budget_med = {
	40u, 96u, 8u, 48u, 5u, 4u, 88u
};

static const bb_art_preload_budget bb_art_preload_budgets[BB_MEM_TIERS] = {
	/* BB_MEM_OLD_STANDARD (19 MiB linear): 24*128 + 40*8 + 6*128 + 34*32 = 5,248 KiB (5.125 MiB) */
	{ BB_ART_COVER_SLOTS_STD, BB_ART_THUMB_SLOTS_STD, BB_ART_POOL_BUFFERS_STD,
	  BB_ART_SPINE_SLOTS_STD, BB_ART_SHELF_REACH_STD, BB_ART_LIST_REACH_STD, BB_ART_STALE_CLOCK_STD },
	/* BB_MEM_OLD_EXTENDED (80/96 MiB -> 29.7-32 MiB linear): 72*128 + 160*8 + 12*128 + 68*32 = 14,208 KiB (13.875 MiB) */
	{ 72u, 160u, 12u, 68u, 10u, 6u, 168u },
	/* BB_MEM_NEW (124/178 MiB -> 32 MiB linear): 80*128 + 160*8 + 12*128 + 68*32 = 15,232 KiB (14.875 MiB) */
	{ 80u, 160u, 12u, 68u, 10u, 8u, 168u },
};

static inline uint32_t bb_art_preload_linear_kib(const bb_art_preload_budget *b)
{
	return (uint32_t)b->cover_slots * BB_ART_COVER_KIB
	     + (uint32_t)b->thumb_slots * BB_ART_THUMB_KIB
	     + (uint32_t)b->pool_buffers * BB_ART_COVER_KIB
	     + (uint32_t)b->spine_slots * BB_ART_SPINE_KIB;
}

static inline bb_art_preload_budget bb_art_preload_budget_of(bb_mem_tier tier)
{
	return bb_art_preload_budgets[tier < BB_MEM_TIERS ? tier : BB_MEM_OLD_STANDARD];
}

static inline bb_art_preload_budget bb_art_preload_budget_for(const bb_mem_limits *limits)
{
	if (!limits || limits->tier == BB_MEM_OLD_STANDARD)
		return bb_art_preload_budgets[BB_MEM_OLD_STANDARD];
	if (limits->tier == BB_MEM_NEW && limits->linear_pool_kib >= BB_ART_LINEAR_NEW_MIN_KIB)
		return bb_art_preload_budgets[BB_MEM_NEW];
	if (limits->linear_pool_kib >= BB_ART_LINEAR_HIGH_MIN_KIB)
		return bb_art_preload_budgets[BB_MEM_OLD_EXTENDED];
	if (limits->linear_pool_kib >= BB_ART_LINEAR_MED_MIN_KIB)
		return bb_art_preload_budget_med;
	return bb_art_preload_budgets[BB_MEM_OLD_STANDARD];
}
#endif
