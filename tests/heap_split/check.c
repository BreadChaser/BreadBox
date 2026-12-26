/* The heap / linear split and the memory-limit table: the normal layouts keep exactly the split the app has
 * always used, an Old 3DS extended mode shares its extra memory out, nothing overruns what was granted. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include "heap_split.h"
#include "mem_limits.h"

#define MB (1024u * 1024u)

/* The split as it was before extended memory, verbatim. */
static bb_heap_split_t legacy(uint32_t remaining)
{
	uint32_t reserve = 12 * MB;
	uint32_t linear = remaining / 3;
	if (linear > 24 * MB) linear = 24 * MB;
	if (linear < 19 * MB) linear = 19 * MB;
	uint32_t heap = remaining > linear + reserve + 8 * MB ? remaining - linear - reserve : 8 * MB;
	if (heap > 64 * MB) heap = 64 * MB;
	if (heap + linear > remaining)
		heap = remaining - linear;
	bb_heap_split_t r = { heap & ~0xFFFu, linear & ~0xFFFu };
	return r;
}

static void same_as_legacy(uint32_t remaining, uint32_t limit)
{
	bb_heap_split_t a = bb_heap_split(remaining, limit), b = legacy(remaining);
	assert(a.heap == b.heap && a.linear == b.linear);
}

int main(void)
{
	/* An Old 3DS in its normal mode (64 MB, ~45 MB left after the image) and smaller grants: unchanged, over a sweep */
	for (uint32_t remaining = 19 * MB; remaining <= 128 * MB; remaining += 0x35000) {
		same_as_legacy(remaining, 64 * MB);
		same_as_legacy(remaining, 32 * MB);    /* less than normal: no surplus */
	}
	bb_heap_split_t n = bb_heap_split(45 * MB, 64 * MB);
	assert(n.heap == 14 * MB && n.linear == 19 * MB);

	/* New 3DS (124 MB / 178 MB): linear cap rises to 32 MB while keeping the 12 MB reserve intact. */
	for (uint32_t remaining = 19 * MB; remaining <= 160 * MB; remaining += 0x35000) {
		for (int k = 0; k < 2; k++) {
			uint32_t limit = k ? 178 * MB : 124 * MB;
			bb_heap_split_t r = bb_heap_split(remaining, limit);
			assert(!(r.heap & 0xFFF) && !(r.linear & 0xFFF));
			assert(r.heap + r.linear <= remaining);
			assert(r.linear >= 19 * MB && r.linear <= 32 * MB);
			assert(r.heap <= 64 * MB);
			if (remaining >= 39 * MB)
				assert(r.heap + r.linear + 12 * MB <= remaining);
		}
	}
	bb_heap_split_t new_105 = bb_heap_split(105 * MB, 124 * MB);
	assert(new_105.linear == 32 * MB);
	assert(new_105.heap == 61 * MB && new_105.heap >= 58 * MB);
	assert(new_105.heap + new_105.linear + 12 * MB == 105 * MB);
	assert(new_105.heap >= 30 * MB + 28 * MB); /* SNES 30 MiB launch heap headroom */
	bb_heap_split_t new_106 = bb_heap_split(106 * MB, 124 * MB);
	assert(new_106.linear == 32 * MB && new_106.heap == 62 * MB);
	assert(new_106.heap + new_106.linear + 12 * MB == 106 * MB);
	bb_heap_split_t new_178 = bb_heap_split(160 * MB, 178 * MB);
	assert(new_178.linear == 32 * MB && new_178.heap == 64 * MB);
	assert(new_178.heap + new_178.linear + 12 * MB <= 160 * MB);

	/* Old 3DS, 80 MB: 16 MB more, two thirds of it (10 2/3 MB) to the linear heap */
	bb_heap_split_t e = bb_heap_split(61 * MB, 80 * MB);
	assert(e.linear >= 29 * MB + 512 * 1024 && e.linear <= 30 * MB);
	assert(e.heap >= 19 * MB && e.heap <= 20 * MB);
	assert(e.heap + e.linear + 12 * MB <= 61 * MB);   /* the 12 MB reserve is intact */
	assert(e.linear > n.linear + 10 * MB && e.heap > n.heap + 5 * MB);

	/* 96 MB: the linear heap stops at 32 MB, the rest goes to the heap */
	bb_heap_split_t b = bb_heap_split(77 * MB, 96 * MB);
	assert(b.linear == 32 * MB);
	assert(b.heap + b.linear + 12 * MB <= 77 * MB);
	/* 72 MB */
	bb_heap_split_t s = bb_heap_split(53 * MB, 72 * MB);
	assert(s.linear > n.linear && s.heap > n.heap && s.linear < e.linear);

	/* Every grant: aligned, inside what was granted, never below the normal split's pools */
	for (uint32_t limit = 64 * MB; limit <= 100 * MB; limit += 0x100000)
		for (uint32_t used = 14 * MB; used <= 48 * MB; used += MB) {
			uint32_t remaining = (limit - used) & ~0xFFFu;
			bb_heap_split_t r = bb_heap_split(remaining, limit);
			assert(!(r.heap & 0xFFF) && !(r.linear & 0xFFF));
			assert(r.heap + r.linear <= remaining);
			assert(r.linear >= (remaining < 19 * MB ? remaining : 19 * MB) && r.linear <= 32 * MB);
			if (limit > 64 * MB && remaining >= 39 * MB)
				assert(r.heap + r.linear + 12 * MB <= remaining);
			if (remaining >= 39 * MB) {
				bb_heap_split_t base = bb_heap_split(remaining - (limit - 64 * MB), 64 * MB);
				assert(r.heap >= base.heap && r.linear >= base.linear);
			} else {
				bb_heap_split_t base = bb_heap_split(remaining, 64 * MB);
				assert(r.heap == base.heap && r.linear == base.linear);
			}
		}
	bb_heap_split_t grown = bb_heap_split(53 * MB, 80 * MB);
	assert(grown.heap + grown.linear + 12 * MB == 53 * MB);
	bb_heap_split_t small_base = bb_heap_split(40 * MB, 80 * MB);
	assert(small_base.heap + small_base.linear + 12 * MB == 40 * MB);
	small_base = bb_heap_split(42 * MB, 96 * MB);
	assert(small_base.heap + small_base.linear + 12 * MB == 42 * MB);
	bb_heap_split_t threshold = bb_heap_split(39 * MB, 80 * MB);
	assert(threshold.heap == 8 * MB && threshold.linear == 19 * MB);
	same_as_legacy(39 * MB - 0x1000, 80 * MB);

	/* Tiny or unaligned grants cannot wrap the subtraction or exceed the available pages. */
	for (uint32_t limit = 0; limit <= 80 * MB; limit += 16 * MB) {
		bb_heap_split_t empty = bb_heap_split(0, limit);
		assert(empty.heap == 0 && empty.linear == 0);
	}
	bb_heap_split_t short_ext = bb_heap_split(10 * MB, 80 * MB);
	assert(short_ext.heap == 0 && short_ext.linear == 10 * MB);
	const uint32_t odd = 40 * MB + 17;
	bb_heap_split_t unaligned = bb_heap_split(odd, 80 * MB + 9);
	assert(!(unaligned.heap & 0xFFF) && !(unaligned.linear & 0xFFF));
	assert(unaligned.heap + unaligned.linear + 12 * MB <= odd);

	/* A .3dsx host can also grant less than the regular linear pool. */
	bb_heap_split_t tiny = bb_heap_split(4 * MB, 32 * MB);
	assert(tiny.heap == 0 && tiny.linear == 4 * MB);

	/* Tiers and the table. */
	assert(bb_mem_tier_of(0) == BB_MEM_OLD_STANDARD);
	assert(bb_mem_tier_of(32 * MB) == BB_MEM_OLD_STANDARD);
	assert(bb_mem_tier_of(64 * MB) == BB_MEM_OLD_STANDARD);
	assert(bb_mem_tier_of(64 * MB + 1) == BB_MEM_OLD_EXTENDED);
	assert(bb_mem_tier_of(72 * MB) == BB_MEM_OLD_EXTENDED);
	assert(bb_mem_tier_of(80 * MB) == BB_MEM_OLD_EXTENDED);
	assert(bb_mem_tier_of(96 * MB) == BB_MEM_OLD_EXTENDED);
	assert(bb_mem_tier_of(100 * MB) == BB_MEM_OLD_EXTENDED);
	assert(bb_mem_tier_of(100 * MB + 1) == BB_MEM_NEW);
	assert(bb_mem_tier_of(124 * MB) == BB_MEM_NEW);
	assert(bb_mem_tier_of(178 * MB) == BB_MEM_NEW);
	/* Both a Legacy CIA and a .3dsx can have a smaller process grant
	 * than the New firmware partition described by APPMEMTYPE 6. */
	bb_mem_limits legacy_cia = bb_mem_limits_make(6, 64 * MB, n.heap, n.linear, 2112, 4096);
	assert(legacy_cia.appmemtype == 6 && legacy_cia.region_kib == 65536 && legacy_cia.tier == BB_MEM_OLD_STANDARD);
	bb_mem_limits refused = bb_mem_limits_make(3, 64 * MB, n.heap, n.linear, 2112, 4096);
	assert(refused.appmemtype == 3 && refused.tier == BB_MEM_OLD_STANDARD);
	assert(refused.region_kib == 65536 && refused.linear_pool_kib == 19456);
	bb_mem_limits homebrew = bb_mem_limits_make(6, 32 * MB, tiny.heap, tiny.linear, 2112, 4096);
	assert(homebrew.region_kib == 32768 && homebrew.tier == BB_MEM_OLD_STANDARD && homebrew.linear_pool_kib == 4096);
	bb_mem_limits l = bb_mem_limits_make(3, 80 * MB, e.heap, e.linear, 2112, 4096);
	assert(l.tier == BB_MEM_OLD_EXTENDED && l.region_kib == 81920 && l.launch_linear_kib == 4096);
	assert(l.margin_linear_kib == bb_mem_margin_kib[BB_MEM_OLD_EXTENDED].linear_kib);
	assert(bb_mem_menu_heap_need_kib(&l) == 7 * 1024);
	l.launch_heap_kib = 30 * 1024;
	assert(bb_mem_menu_heap_need_kib(&l) == l.launch_heap_kib);
	assert(bb_mem_spare_kib(10000, 4096, 512) == 10000 - 4096 - 512);
	assert(bb_mem_spare_kib(4000, 4096, 512) == 0);
	assert(bb_mem_spare_kib(4096 + 512, 4096, 512) == 0);
	/* the extended Old keeps launch room and still has more to give the menu than the normal Old, by the extra linear heap */
	uint32_t free_normal = 5449, free_extended = 5449 + (e.linear - n.linear) / 1024;
	assert(bb_mem_spare_kib(free_extended, 4096, 512) > bb_mem_spare_kib(free_normal, 4096, 512) + 10000);

	/* Art preload budgets: Old Standard keeps exact legacy caps; Old Extended and New 3DS scale safely inside linear_pool_kib. */
	bb_art_preload_budget b_std = bb_art_preload_budget_of(BB_MEM_OLD_STANDARD);
	bb_art_preload_budget b_ext = bb_art_preload_budget_of(BB_MEM_OLD_EXTENDED);
	bb_art_preload_budget b_new = bb_art_preload_budget_of(BB_MEM_NEW);
	assert(b_std.cover_slots == 24 && b_std.thumb_slots == 40 && b_std.pool_buffers == 6 &&
	       b_std.spine_slots == 34 && b_std.shelf_preload_reach == 2 && b_std.list_preload_reach == 0 &&
	       b_std.stale_clock == 40);
	assert(bb_art_preload_linear_kib(&b_std) == 5248u);
	assert(bb_art_preload_budget_med.cover_slots == 40 && bb_art_preload_budget_med.thumb_slots == 96 &&
	       bb_art_preload_budget_med.pool_buffers == 8 && bb_art_preload_budget_med.spine_slots == 48 &&
	       bb_art_preload_budget_med.shelf_preload_reach == 5 && bb_art_preload_budget_med.list_preload_reach == 4 &&
	       bb_art_preload_budget_med.stale_clock == 88);
	assert(bb_art_preload_linear_kib(&bb_art_preload_budget_med) == 8448u);
	assert(b_ext.cover_slots == 72 && b_ext.thumb_slots == 160 && b_ext.pool_buffers == 12 &&
	       b_ext.spine_slots == 68 && b_ext.shelf_preload_reach == 10 && b_ext.list_preload_reach == 6 &&
	       b_ext.stale_clock == 168);
	assert(bb_art_preload_linear_kib(&b_ext) == 14208u);
	assert(b_new.cover_slots == 80 && b_new.thumb_slots == 160 && b_new.pool_buffers == 12 &&
	       b_new.spine_slots == 68 && b_new.shelf_preload_reach == 10 && b_new.list_preload_reach == 8 &&
	       b_new.stale_clock == 168);
	assert(bb_art_preload_linear_kib(&b_new) == 15232u);

	/* Per-tier structural invariants: active preload window fits comfortably inside cover_slots, and staleness = 8 full shelf frames. */
	for (int t = 0; t < BB_MEM_TIERS; t++) {
		bb_art_preload_budget bt = bb_art_preload_budget_of((bb_mem_tier)t);
		assert(1u + 2u * bt.shelf_preload_reach <= bt.cover_slots);
		assert(1u + 2u * bt.list_preload_reach <= bt.cover_slots);
		assert(bt.spine_slots <= BB_ART_SPINE_SLOTS_MAX);
		assert(bt.stale_clock == 8u * (1u + 2u * bt.shelf_preload_reach));
	}
	assert(1u + 2u * bb_art_preload_budget_med.shelf_preload_reach <= bb_art_preload_budget_med.cover_slots);
	assert(1u + 2u * bb_art_preload_budget_med.list_preload_reach <= bb_art_preload_budget_med.cover_slots);
	assert(bb_art_preload_budget_med.spine_slots <= BB_ART_SPINE_SLOTS_MAX);
	assert(bb_art_preload_budget_med.stale_clock == 8u * (1u + 2u * bb_art_preload_budget_med.shelf_preload_reach));
	/* Out-of-range tier and NULL limits fall back to Old Standard. */
	bb_art_preload_budget b_oob = bb_art_preload_budget_of(BB_MEM_TIERS);
	bb_art_preload_budget b_null = bb_art_preload_budget_for(NULL);
	assert(b_oob.cover_slots == b_std.cover_slots && b_null.cover_slots == b_std.cover_slots);

	/* Pool-aware selection: every realistic layout keeps at least Old Standard's non-art linear headroom (14,208 KiB). */
	const uint32_t std_non_art_kib = n.linear / 1024u - bb_art_preload_linear_kib(&b_std);
	assert(std_non_art_kib == 14208u);
	bb_mem_limits lim_old64 = bb_mem_limits_make(0, 64 * MB, n.heap, n.linear, 2112, 4096);
	bb_mem_limits lim_old72 = bb_mem_limits_make(2, 72 * MB, s.heap, s.linear, 2112, 4096);
	bb_mem_limits lim_old80 = bb_mem_limits_make(3, 80 * MB, e.heap, e.linear, 2112, 4096);
	bb_mem_limits lim_old96 = bb_mem_limits_make(4, 96 * MB, b.heap, b.linear, 2112, 4096);
	bb_heap_split_t new_split = bb_heap_split(105 * MB, 124 * MB);
	bb_mem_limits lim_new = bb_mem_limits_make(6, 124 * MB, new_split.heap, new_split.linear, 30 * 1024, 4096);
	bb_mem_limits lim_new_24 = bb_mem_limits_make(6, 124 * MB, 64 * MB, 24 * MB, 30 * 1024, 4096);
	bb_mem_limits lim_new_29 = bb_mem_limits_make(6, 124 * MB, 60 * MB, 29 * MB, 30 * 1024, 4096);
	bb_mem_limits lim_3dsx_ext = bb_mem_limits_make(3, 80 * MB, tiny.heap, tiny.linear, 2112, 4096);

	bb_art_preload_budget g64 = bb_art_preload_budget_for(&lim_old64);
	bb_art_preload_budget g72 = bb_art_preload_budget_for(&lim_old72);
	bb_art_preload_budget g80 = bb_art_preload_budget_for(&lim_old80);
	bb_art_preload_budget g96 = bb_art_preload_budget_for(&lim_old96);
	bb_art_preload_budget gnew = bb_art_preload_budget_for(&lim_new);
	bb_art_preload_budget gnew24 = bb_art_preload_budget_for(&lim_new_24);
	bb_art_preload_budget gnew29 = bb_art_preload_budget_for(&lim_new_29);
	bb_art_preload_budget gtiny = bb_art_preload_budget_for(&lim_3dsx_ext);

	assert(g64.cover_slots == 24 && g64.shelf_preload_reach == 2);
	assert(g72.cover_slots == 40 && g72.shelf_preload_reach == 5);    /* 72 MiB (~24.3 MiB linear) steps down to medium tier */
	assert(g80.cover_slots == 72 && g80.shelf_preload_reach == 10 && g80.list_preload_reach == 6);  /* 80 MiB (~29.7 MiB linear) gets extended tier */
	assert(g96.cover_slots == 72 && g96.shelf_preload_reach == 10 && g96.list_preload_reach == 6);  /* 96 MiB (32 MiB linear) gets extended tier */
	assert(gnew.cover_slots == 80 && gnew.shelf_preload_reach == 10 && gnew.list_preload_reach == 8); /* New 3DS (32 MiB linear) gets full New tier */
	assert(gnew24.cover_slots == 40 && gnew24.shelf_preload_reach == 5); /* degraded 24 MiB New 3DS steps down to medium tier */
	assert(gnew29.cover_slots == 72 && gnew29.shelf_preload_reach == 10 && gnew29.list_preload_reach == 6); /* degraded 29 MiB New 3DS steps down to extended tier */
	assert(gtiny.cover_slots == 24 && gtiny.shelf_preload_reach == 2); /* degraded linear pool falls back to Old Standard */

	assert(lim_old72.linear_pool_kib - bb_art_preload_linear_kib(&g72) >= std_non_art_kib);
	assert(lim_old80.linear_pool_kib - bb_art_preload_linear_kib(&g80) >= std_non_art_kib);
	assert(lim_old96.linear_pool_kib - bb_art_preload_linear_kib(&g96) >= std_non_art_kib);
	assert(lim_new.linear_pool_kib - bb_art_preload_linear_kib(&gnew) >= std_non_art_kib);
	assert(lim_new_24.linear_pool_kib - bb_art_preload_linear_kib(&gnew24) >= std_non_art_kib);
	assert(lim_new_29.linear_pool_kib - bb_art_preload_linear_kib(&gnew29) >= std_non_art_kib);
	puts("heap split: PASS");
	return 0;
}
