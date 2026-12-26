/* Verify per-system x per-model memory budget invariants against bb_heap_split(),
 * fixed_loader.h reserve caps, and bb_mem_limits_make(). */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "bb_mem_budgets.h"
#include "fixed_loader.h"
#include "heap_split.h"
#include "mem_limits.h"

int main(void)
{
	/* Unallocated MEMREGION_APPLICATION reserve must hold PS1 fixed maps PLUS
	 * the resident module (BB_RESIDENT_MODULE_MAX_BYTES) PLUS transient menu
	 * overlay (BB_OVERLAY_SLOT_BYTES) PLUS in-game loadable image
	 * (BB_INGAME_IMAGE_MAX_BYTES) PLUS safety margin. Upper-bound sizing
	 * is enforced below by verifying every model's heap + linear budgets fit. */
	uint32_t reserve_need = BB_MEM_PS1_FIXED_MAPS_KIB * 1024u
		+ (uint32_t)BB_RESIDENT_MODULE_MAX_BYTES
		+ (uint32_t)BB_OVERLAY_SLOT_BYTES
		+ (uint32_t)BB_INGAME_IMAGE_MAX_BYTES
		+ BB_MEM_RESERVE_MARGIN_BYTES;
	assert(BB_SPLIT_RESERVE >= reserve_need);

	/* SNES must be marked supported on both Old and New 3DS. */
	assert(bb_mem_budgets[BB_SCENE_SNES][BB_BUDGET_OLD_64].supported);
	assert(bb_mem_budgets[BB_SCENE_SNES][BB_BUDGET_OLD_80].supported);
	assert(bb_mem_budgets[BB_SCENE_SNES][BB_BUDGET_NEW_124].supported);

	for (unsigned m = 0; m < BB_BUDGET_MODEL_COUNT; m++) {
		const bb_budget_model_spec *spec = &bb_budget_models[m];
		uint32_t commit = spec->app_region_kib * 1024u;
		uint32_t static_max = BB_MEM_STATIC_PROG_MAX * 1024u;
		assert(commit > static_max);
		uint32_t remaining = (commit - static_max) & ~0xFFFu;
		bb_heap_split_t sp = bb_heap_split(remaining, commit);
		uint32_t heap_kib = sp.heap / 1024u;
		uint32_t lin_kib = sp.linear / 1024u;
		uint32_t unalloc = remaining - sp.heap - sp.linear;
		assert(unalloc >= reserve_need);
		assert(unalloc >= BB_SPLIT_RESERVE);
		if (m == BB_BUDGET_NEW_124) {
			/* New 3DS gets the full 32 MiB linear pool while retaining >= 58 MiB C heap
			 * (comfortably above SNES's 30 MiB launch heap need) and >= 12 MiB reserve. */
			assert(lin_kib == 32u * 1024u);
			assert(heap_kib >= 58u * 1024u);
			assert(heap_kib >= 30u * 1024u + 28u * 1024u);
		}

		for (unsigned s = 0; s < BB_SCENE_COUNT; s++) {
			const bb_mem_budget_entry *e = &bb_mem_budgets[s][m];
			if (!e->supported) continue;
			if (!bb_mem_budget_fits_pools(e, spec, heap_kib, lin_kib)) {
				fprintf(stderr, "FAIL budget overrun: scene=%s model=%s "
					"heap(%u+%u > %u) or linear(%u+%u > %u) or vram(%u > %u)\n",
					bb_budget_scene_names[s], spec->name,
					e->heap_used_kib_max, e->min_heap_largest_kib, heap_kib,
					e->linear_used_kib_max, e->min_linear_free_kib, lin_kib,
					e->vram_used_kib_max, spec->vram_kib);
				return 1;
			}
		}

		/* Home art preload budget must still fit inside linear pool with non-art room. */
		bb_mem_limits lim = bb_mem_limits_make(m == BB_BUDGET_NEW_124 ? 6 : (m == BB_BUDGET_OLD_80 ? 3 : 0),
			commit, sp.heap, sp.linear, m == BB_BUDGET_NEW_124 ? 30u * 1024u : 2112u, 4096u);
		bb_art_preload_budget art = bb_art_preload_budget_for(&lim);
		assert(bb_art_preload_linear_kib(&art) + 14208u <= lin_kib);
		if (m == BB_BUDGET_OLD_80)
			assert(art.cover_slots == 72u && art.shelf_preload_reach == 10u && art.list_preload_reach == 6u);
		if (m == BB_BUDGET_NEW_124)
			assert(art.cover_slots == 80u && art.shelf_preload_reach == 10u && art.list_preload_reach == 8u);
	}

	printf("memory budgets table (folders=%d): PASS (reserve=%u KiB >= need=%u KiB, 6 scenes x 3 models)\n",
		(int)BB_NEW_GAME_FOLDERS, (unsigned)(BB_SPLIT_RESERVE / 1024u), (unsigned)(reserve_need / 1024u));
	return 0;
}
