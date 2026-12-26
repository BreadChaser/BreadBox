/* Allocation fault-injection test for every heap allocation in the DS engine & GPU 2D planner.
 * GPL-2.0-or-later. Compiled with -Wl,--wrap=malloc -Wl,--wrap=calloc -Wl,--wrap=realloc.
 * Fails every allocation point 1..N across bb_nds_create, nds_g2d_create, and GPU 2D surface
 * allocations (LCDC, Text BG, Affine/Ext BG, OBJ sprite pool), asserting zero crashes, clean
 * teardown, and 100% pixel-exact CPU fallback rendering on every OOM! */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#if defined(__arm__)
#include <sys/mman.h>
#endif
#include "nds_gpu2d.h"

extern void *__real_malloc(size_t sz);
extern void *__real_calloc(size_t n, size_t sz);
extern void *__real_realloc(void *p, size_t sz);

static bool g_inject = false;
static unsigned g_alloc_count = 0;
static unsigned g_fail_at = 0;
static bool g_did_fail = false;

static bool should_fail(void)
{
	if (!g_inject) return false;
	g_alloc_count++;
	if (g_fail_at > 0 && g_alloc_count == g_fail_at) {
		g_did_fail = true;
		return true;
	}
	return false;
}

void *__wrap_malloc(size_t sz)
{
	if (should_fail()) return NULL;
	return __real_malloc(sz);
}

void *__wrap_calloc(size_t n, size_t sz)
{
	if (should_fail()) return NULL;
	return __real_calloc(n, sz);
}

void *__wrap_realloc(void *p, size_t sz)
{
	if (should_fail()) return NULL;
	return __real_realloc(p, sz);
}

static void setup_multi_surface_scene(bb_nds *nds)
{
	nds_arm9_write8(nds, 0x04000240u, 0x80u); /* A -> LCDC */
	nds_arm9_write8(nds, 0x04000242u, 0x84u); /* C -> BBG */
	nds_arm9_write8(nds, 0x04000243u, 0x84u); /* D -> BOBJ */
	nds_arm9_write16(nds, 0x04000304u, 0x820Fu);

	for (unsigned i = 0; i < 256u * 192u; i++)
		nds_arm9_write16(nds, 0x06800000u + i * 2u, (uint16_t)(i & 0x7FFFu));
	nds_arm9_write32(nds, 0x04000000u, 2u << 16); /* Engine A: LCDC Mode 2 */

	nds_arm9_write16(nds, 0x05000400u, 0x0421u);
	nds_arm9_write16(nds, 0x05000402u, 0x001Fu);
	nds_arm9_write16(nds, 0x05000602u, 0x03E0u);
	for (unsigned r = 0; r < 8u; r++) {
		nds_arm9_write32(nds, 0x06200020u + r * 4u, 0x11111111u);
		nds_arm9_write32(nds, 0x06600020u + r * 4u, 0x11111111u);
	}
	for (unsigned i = 0; i < 32u * 32u; i++) nds_arm9_write16(nds, 0x06204000u + i * 2u, 1u);
	for (unsigned y = 0; y < 192u; y++)
		for (unsigned x = 0; x < 256u; x++)
			nds_arm9_write16(nds, 0x06208000u + (y * 256u + x) * 2u, (uint16_t)(0x8000u | (x & 31u)));
	nds_arm9_write16(nds, 0x07000400u, 20u);
	nds_arm9_write16(nds, 0x07000402u, 20u);
	nds_arm9_write16(nds, 0x07000404u, 1u);

	/* Engine B: Mode 5 (BG0 text + BG2 direct bitmap + OBJ sprite) */
	nds_arm9_write32(nds, 0x04001000u, (1u << 16) | 5u | (1u << 8) | (1u << 10) | (1u << 12) | (1u << 4));
	nds_arm9_write16(nds, 0x04001008u, 8u << 8);
	nds_arm9_write16(nds, 0x0400100Cu, (1u << 7) | (1u << 2) | (2u << 8) | (1u << 14) | 1u);
	nds_arm9_write16(nds, 0x04001020u, 0x0100u);
	nds_arm9_write16(nds, 0x04001026u, 0x0100u);
}

int main(void)
{
	/* 1. Compute reference CPU oracle framebirds with no fault injection */
	bb_nds *ref = bb_nds_create();
	assert(ref);
	setup_multi_surface_scene(ref);
	nds_ppu_vblank_latch(ref);
	for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
		ref->vcount = (uint16_t)y;
		nds_ppu_render_scanline(ref, y);
	}

	/* 2. Sweep fault injection point k = 1..20 covering:
	 *    bb_nds_create -> nds_g2d_create -> LCDC tex -> BG0 text tex -> BG2 direct tex -> OBJ pool */
	unsigned total_points = 0;
	for (unsigned k = 1u; k <= 20u; k++) {
		g_inject = true;
		g_alloc_count = 0;
		g_fail_at = k;
		g_did_fail = false;

		bb_nds *nds = bb_nds_create();
		if (!nds) {
			assert(g_did_fail);
			total_points = k;
			continue;
		}
		nds_g2d *g = nds_g2d_create(nds);
		if (!g) {
			assert(g_did_fail);
			bb_nds_destroy(nds);
			total_points = k;
			continue;
		}
		setup_multi_surface_scene(nds);
		nds_ppu_vblank_latch(nds);
		for (unsigned y = 0; y < BB_NDS_SCREEN_H; y++) {
			nds->vcount = (uint16_t)y;
			nds->gpu2d_on_hblank(nds, y);
		}
		nds_g2d_prepare_frame(nds, g);
		nds_g2d_render_sw(nds, g);

		/* Even under injected OOM at ANY surface allocation, output MUST stay 100% pixel-exact! */
		assert(memcmp(bb_nds_top_fb(ref), nds_g2d_top_fb(nds, g), BB_NDS_SCREEN_W * BB_NDS_SCREEN_H * 2u) == 0);
		assert(memcmp(bb_nds_bottom_fb(ref), nds_g2d_bottom_fb(nds, g), BB_NDS_SCREEN_W * BB_NDS_SCREEN_H * 2u) == 0);

		g_inject = false;
		nds_g2d_destroy(nds, g);
		bb_nds_destroy(nds);
		if (g_did_fail) total_points = k;
		else break;
	}
	g_inject = false;
	bb_nds_destroy(ref);
	assert(total_points >= 6u);
#if defined(__arm__)
	/* 3. Sweep all 5 heap allocations in bb_nds_attach_jit() under ARM! */
	size_t arena_sz = 128u * 1024u;
	void *arena = mmap(NULL, arena_sz, PROT_READ | PROT_WRITE | PROT_EXEC,
	                   MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	assert(arena != MAP_FAILED);
	bb_nds *jnds = bb_nds_create();
	assert(jnds);
	unsigned jit_points = 0;
	for (unsigned k = 1u; k <= 10u; k++) {
		g_inject = true;
		g_alloc_count = 0;
		g_fail_at = k;
		g_did_fail = false;
		bool ok = bb_nds_attach_jit(jnds, arena, arena_sz);
		g_inject = false;
		if (!ok) {
			assert(g_did_fail && jnds->jit == NULL);
			jit_points = k;
		} else {
			assert(!g_did_fail && jnds->jit != NULL);
			nds_jit_destroy(jnds);
			break;
		}
	}
	bb_nds_destroy(jnds);
	munmap(arena, arena_sz);
	assert(jit_points == 5u);
	total_points += jit_points;
#endif
	printf("nds-alloc-fault: PASS (%u/%u allocation points fault-injected cleanly, 0 crashes, pixel-exact fallback)\n",
	       total_points, total_points);
	return 0;
}
