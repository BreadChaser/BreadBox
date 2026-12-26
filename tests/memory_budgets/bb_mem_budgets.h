/* Per-system, per-model 3DS memory budget ceilings (KiB) and C2D peak ceilings.
 * Test-only data + invariant helpers (no app code includes this header).
 *
 * How to re-measure and refresh tests/memory_budgets/measured-baseline.json:
 *   1. Build a BB_MEM_MAP=1 CIA:  make BB_MEM_MAP=1 cia
 *   2. Capture Old + New 3DS memmap summaries (Home, PS1, GBA, plus busy-screen
 *      C2D vertex/index/glyph peaks across PSX3D/Room/Simple/Pause/CJK screens)
 *      via headless Azahar or console remote `memmap`.
 *   3. Verify against this table:
 *        python3 tests/memory_budgets/check.py \
 *            --check-summary old_80mb old-summary.json \
 *            --check-summary new_124mb new-summary.json
 *   4. Update measured-baseline.json and tighten ceilings here whenever a
 *      0.9.7 memory optimization lands, keeping the margin comments accurate.
 *
 * GPL-2.0-or-later. */
#ifndef BB_MEM_BUDGETS_H
#define BB_MEM_BUDGETS_H

#include <stdbool.h>
#include <stdint.h>
#include "fixed_loader.h"
#include "heap_split.h"

typedef enum {
	BB_BUDGET_OLD_64 = 0,   /* Old 3DS Mode 0 (64 MiB app region) */
	BB_BUDGET_OLD_80 = 1,   /* Old 3DS Mode 3 (80 MiB app region, shipping Old CIA) */
	BB_BUDGET_NEW_124 = 2,  /* New 3DS Mode 6 (124 MiB app region) */
	BB_BUDGET_MODEL_COUNT
} bb_budget_model_id;

typedef enum {
	BB_SCENE_HOME = 0,
	BB_SCENE_PS1 = 1,
	BB_SCENE_GBA = 2,
	BB_SCENE_GB = 3,
	BB_SCENE_NES = 4,
	BB_SCENE_SNES = 5,
	BB_SCENE_COUNT
} bb_budget_scene_id;

typedef struct {
	const char *name;
	uint32_t app_region_kib;
	uint32_t vram_kib;
} bb_budget_model_spec;

typedef struct {
	bool supported;
	bool measured;                    /* true = backed by real BB_MEM_MAP=1 run; false = informational target */
	uint32_t static_prog_kib_max;     /* ELF RX+RO+RW ceiling (baseline 17,688 KiB + 488 KiB margin) */
	uint32_t heap_used_kib_max;       /* steady-state malloc heap used ceiling */
	uint32_t linear_used_kib_max;     /* steady-state linearAlloc used ceiling */
	uint32_t vram_used_kib_max;       /* steady-state VRAM used ceiling */
	uint32_t exec_arena_kib_max;      /* executable arena claim ceiling */
	uint32_t min_heap_largest_kib;    /* minimum contiguous heap block left free */
	uint32_t min_linear_free_kib;     /* minimum linear memory left free */
} bb_mem_budget_entry;

#define BB_MEM_VRAM_TOTAL_KIB         6144u
#define BB_MEM_EXEC_ARENA_KIB         8320u
#define BB_MEM_STATIC_PROG_MAX        18176u  /* measured 17,688 KiB + 488 KiB margin */
#define BB_MEM_PS1_FIXED_MAPS_KIB     10880u  /* derived in check.py from psxmem.c + pcsxmem.c */
#define BB_MEM_RESERVE_MARGIN_BYTES   (256u * 1024u)

/* Citro2D busy-screen per-frame peak ceilings (measured at C3D_FrameEnd + C2D_TextParse
 * across 54 busy-screen samples: PSX3D, Room + 3D, Simple, 30-game CJK list, Save Slots,
 * Controls, PS1/GBA Pause + Detailed stats). Measured peak: 10,589v / 15,873i (PSX3D)
 * and 355 glyphs (Detailed stats). Ceilings enforce <= 75% of C2D_Init(8192) / 2048g. */
#define BB_MEM_C2D_VTX_PEAK_MAX       24576u  /* measured 10,589v; <= 75% of 32,768v */
#define BB_MEM_C2D_IDX_PEAK_MAX       36864u  /* measured 15,873i; <= 75% of 49,152i */
#define BB_MEM_C2D_GLYPH_PEAK_MAX     1536u   /* measured 355g; <= 75% of 2,048g */

static const bb_budget_model_spec bb_budget_models[BB_BUDGET_MODEL_COUNT] = {
	[BB_BUDGET_OLD_64]  = { "old_64mb",   64u * 1024u, BB_MEM_VRAM_TOTAL_KIB },
	[BB_BUDGET_OLD_80]  = { "old_80mb",   80u * 1024u, BB_MEM_VRAM_TOTAL_KIB },
	[BB_BUDGET_NEW_124] = { "new_124mb", 124u * 1024u, BB_MEM_VRAM_TOTAL_KIB },
};

static const char *const bb_budget_scene_names[BB_SCENE_COUNT] = {
	[BB_SCENE_HOME] = "home",
	[BB_SCENE_PS1]  = "ps1",
	[BB_SCENE_GBA]  = "gba",
	[BB_SCENE_GB]   = "gb",
	[BB_SCENE_NES]  = "nes",
	[BB_SCENE_SNES] = "snes",
};

/* Steady-state ceilings and free-headroom floors per (scene, model).
 * Measured rows (measured=true): calibrated against trunk 051adae4b BB_MEM_MAP=1 headless
 * Azahar baseline + stated margin (informational emulator baseline until hardware readings
 * replace them; tighten once the 0.9.7 memory series lands and console dumps are recorded):
 *   Old 80 home:  heap 2,034K (+1,038K), lin 17,618K (+1,070K), vram 4,950K (+682K)
 *   Old 80 ps1:   heap 5,523K (+1,133K), lin 17,866K (+1,078K), vram 6,006K (+138K)
 *   Old 80 gba:   heap 7,202K (+4,062K ROM cache room), lin 10,114K (+1,150K), vram 4,950K (+1,194K)
 *   New 124 home: heap 2,097K (+1,487K), lin 17,618K (+1,070K), vram 5,462K (+554K)
 *   New 124 ps1:  heap 6,395K (+1,797K), lin 17,866K (+1,078K), vram 6,006K (+138K)
 *   New 124 gba:  heap 8,883K (+32 MiB ROM room), lin 10,114K (+1,150K), vram 4,950K (+1,194K)
 * Unmeasured rows (measured=false): GB/NES (Luma3DS hardware required), SNES (Old+New 3DS
 * supported per 2026-12-18 decision; Old port in progress), and Old 64 Mode 0 targets. */
static const bb_mem_budget_entry bb_mem_budgets[BB_SCENE_COUNT][BB_BUDGET_MODEL_COUNT] = {
	[BB_SCENE_HOME] = {
		[BB_BUDGET_OLD_64]  = { true, false, BB_MEM_STATIC_PROG_MAX,  3072u, 15360u, 5888u,    0u,  9216u,  3072u },
		[BB_BUDGET_OLD_80]  = { true, true,  BB_MEM_STATIC_PROG_MAX,  3072u, 18688u, 5632u,    0u, 15360u, 11264u },
		[BB_BUDGET_NEW_124] = { true, true,  BB_MEM_STATIC_PROG_MAX,  3584u, 18688u, 6016u,    0u, 58368u,  5632u },
	},
	[BB_SCENE_PS1] = {
		[BB_BUDGET_OLD_64]  = { true, false, BB_MEM_STATIC_PROG_MAX,  5120u, 16384u, 6144u, 8320u,  6144u,  2048u },
		[BB_BUDGET_OLD_80]  = { true, true,  BB_MEM_STATIC_PROG_MAX,  6656u, 18944u, 6144u, 8320u, 12288u, 10240u },
		[BB_BUDGET_NEW_124] = { true, true,  BB_MEM_STATIC_PROG_MAX,  8192u, 18944u, 6144u, 8320u, 53248u,  5120u },
	},
	[BB_SCENE_GBA] = {
		[BB_BUDGET_OLD_64]  = { true, false, BB_MEM_STATIC_PROG_MAX, 10240u,  9216u, 6144u, 8320u,  3072u,  9216u },
		[BB_BUDGET_OLD_80]  = { true, true,  BB_MEM_STATIC_PROG_MAX, 11264u, 11264u, 6144u, 8320u,  8192u, 18432u },
		[BB_BUDGET_NEW_124] = { true, true,  BB_MEM_STATIC_PROG_MAX, 40960u, 11264u, 6144u, 8320u, 16384u, 13312u },
	},
	[BB_SCENE_GB] = {
		[BB_BUDGET_OLD_64]  = { true, false, BB_MEM_STATIC_PROG_MAX,  5120u,  9216u, 6144u, 1024u,  8192u,  9216u },
		[BB_BUDGET_OLD_80]  = { true, false, BB_MEM_STATIC_PROG_MAX,  6144u, 10240u, 6144u, 1024u, 12288u, 18432u },
		[BB_BUDGET_NEW_124] = { true, false, BB_MEM_STATIC_PROG_MAX,  8192u, 10240u, 6144u, 1024u, 50176u, 13312u },
	},
	[BB_SCENE_NES] = {
		[BB_BUDGET_OLD_64]  = { true, false, BB_MEM_STATIC_PROG_MAX,  5120u,  9216u, 6144u, 1024u,  8192u,  9216u },
		[BB_BUDGET_OLD_80]  = { true, false, BB_MEM_STATIC_PROG_MAX,  6144u, 10240u, 6144u, 1024u, 12288u, 18432u },
		[BB_BUDGET_NEW_124] = { true, false, BB_MEM_STATIC_PROG_MAX,  8192u, 10240u, 6144u, 1024u, 50176u, 13312u },
	},
	[BB_SCENE_SNES] = {
		/* Supported on both Old and New 3DS (2026-12-18 owner decision; targets unmeasured). */
		[BB_BUDGET_OLD_64]  = { true, false, BB_MEM_STATIC_PROG_MAX,  8192u,  9216u, 6144u, 4096u,  4096u,  9216u },
		[BB_BUDGET_OLD_80]  = { true, false, BB_MEM_STATIC_PROG_MAX, 12288u, 10240u, 6144u, 4096u,  6144u, 18432u },
		[BB_BUDGET_NEW_124] = { true, false, BB_MEM_STATIC_PROG_MAX, 38912u, 12288u, 6144u, 4096u, 16384u, 10240u },
	},
};

static inline bool bb_mem_budget_fits_pools(const bb_mem_budget_entry *e,
	const bb_budget_model_spec *m, uint32_t heap_pool_kib, uint32_t linear_pool_kib)
{
	if (!e || !m || !e->supported) return true;
	if (e->vram_used_kib_max > m->vram_kib) return false;
	if (e->exec_arena_kib_max > BB_MEM_EXEC_ARENA_KIB) return false;
	if (e->heap_used_kib_max + e->min_heap_largest_kib > heap_pool_kib) return false;
	if (e->linear_used_kib_max + e->min_linear_free_kib > linear_pool_kib) return false;
	return true;
}

#endif
