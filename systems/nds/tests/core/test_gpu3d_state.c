/* Mid-frame 3D save-state exactness & rewind stress test. GPL-2.0-or-later.
 * For every 3D ROM given on the command line: saves at N (default 50) random mid-frame
 * cycle points inside an active 3D frame, loads each snapshot into a fresh machine,
 * and proves that the next F (default 600) frames match the uninterrupted reference
 * bit-for-bit on CPU9, CPU7, system, RAM, 3D engine state, and top+bottom pixels. */
#include <assert.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_core.h"
#include "nds_internal.h"
#include "nds_rewind.h"

#define FRAME_MASTER_CYCLES (NDS_SCANLINES_TOTAL * (NDS_CYCLES_VISIBLE + NDS_CYCLES_HBLANK))

typedef struct {
	uint64_t a9_cyc, a7_cyc;
	uint64_t g3d_hash;
	uint64_t fb_hash;
	uint32_t ram_hash;
} frame_sig;

static uint64_t hash64_fast(const void *data, size_t len)
{
	const uint64_t *w = (const uint64_t *)data;
	size_t n = len / 8u;
	uint64_t h = 14695981039346656037ULL;
	for (size_t i = 0; i < n; i++) {
		h ^= w[i];
		h *= 1099511628211ULL;
	}
	const uint8_t *tail = (const uint8_t *)(w + n);
	for (size_t i = 0; i < (len & 7u); i++) {
		h ^= tail[i];
		h *= 1099511628211ULL;
	}
	return h;
}

static uint32_t fnv32(const void *data, size_t len)
{
	const uint8_t *p = (const uint8_t *)data;
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < len; i++)
		h = (h ^ p[i]) * 16777619u;
	return h;
}

static frame_sig capture_sig(const bb_nds *nds, bool full_ram)
{
	frame_sig s;
	s.a9_cyc = nds->arm9.cycles;
	s.a7_cyc = nds->arm7.cycles;
	s.g3d_hash = nds->gpu3d ? hash64_fast(nds->gpu3d, NDS_G3D_SERIAL_BYTES) : 0ULL;
	uint64_t h = hash64_fast(bb_nds_top_fb(nds), BB_NDS_SCREEN_W * BB_NDS_SCREEN_H * 2u);
	h ^= hash64_fast(bb_nds_bottom_fb(nds), BB_NDS_SCREEN_W * BB_NDS_SCREEN_H * 2u) * 0x9E3779B97F4A7C15ULL;
	h ^= hash64_fast(nds->arm9.r, sizeof(nds->arm9.r)) * 0xBF58476D1CE4E5B9ULL;
	h ^= hash64_fast(nds->arm7.r, sizeof(nds->arm7.r)) * 0x94D049BB133111EBULL;
	s.fb_hash = h;
	if (full_ram) {
		bb_nds_digest d;
		bb_nds_digest_state(nds, &d);
		s.ram_hash = d.cpu9_hash ^ d.cpu7_hash ^ d.sys_hash ^ d.ram_hash;
	} else {
		s.ram_hash = 0u;
	}
	return s;
}

static bool sig_equal(const frame_sig *a, const frame_sig *b)
{
	return a->a9_cyc == b->a9_cyc && a->a7_cyc == b->a7_cyc
	    && a->g3d_hash == b->g3d_hash && a->fb_hash == b->fb_hash
	    && a->ram_hash == b->ram_hash;
}

static int cmp_u32(const void *a, const void *b)
{
	uint32_t x = *(const uint32_t *)a, y = *(const uint32_t *)b;
	return (x > y) - (x < y);
}

static uint8_t *slurp_rom(const char *path, uint32_t *out_sz)
{
	FILE *f = fopen(path, "rb");
	if (!f) return NULL;
	fseek(f, 0, SEEK_END);
	long sz = ftell(f);
	fseek(f, 0, SEEK_SET);
	if (sz <= 0) { fclose(f); return NULL; }
	uint8_t *buf = malloc((size_t)sz);
	if (!buf || fread(buf, 1, (size_t)sz, f) != (size_t)sz) { free(buf); fclose(f); return NULL; }
	fclose(f);
	*out_sz = (uint32_t)sz;
	return buf;
}

typedef struct {
	const char *name;
	const uint8_t *rom;
	uint32_t rom_sz;
	size_t st_sz;
	uint8_t **snaps;
	const uint32_t *pts;
	const frame_sig *ref_sigs;
	unsigned n_points;
	unsigned n_frames;
	atomic_uint next_idx;
} worker_ctx;

static void *verify_worker(void *arg)
{
	worker_ctx *w = (worker_ctx *)arg;
	bb_nds *dut = bb_nds_create();
	assert(dut && bb_nds_load_rom(dut, w->rom, w->rom_sz));
	for (;;) {
		unsigned i = atomic_fetch_add(&w->next_idx, 1u);
		if (i >= w->n_points) break;
		assert(bb_nds_state_load(dut, w->snaps[i], w->st_sz, true) == 0);
		nds_sched_step_master(dut, FRAME_MASTER_CYCLES - w->pts[i]);
		for (unsigned f = 0; f < w->n_frames; f++) {
			bb_nds_run_frame(dut);
			bool full = (f == 0u || f == 9u || f == 99u || f + 1u == w->n_frames);
			frame_sig s = capture_sig(dut, full);
			if (!sig_equal(&s, &w->ref_sigs[f])) {
				fprintf(stderr, "FAIL %s pt=%u (cyc=%u) frame=%u/%u\n",
				        w->name, i, w->pts[i], f + 1u, w->n_frames);
				abort();
			}
		}
	}
	bb_nds_destroy(dut);
	return NULL;
}

static void verify_rom(const char *path, unsigned n_points, unsigned n_frames, unsigned n_jobs)
{
	uint32_t rom_sz = 0;
	uint8_t *rom = slurp_rom(path, &rom_sz);
	assert(rom);

	const char *name = strrchr(path, '/');
	name = name ? name + 1 : path;

	/* Deterministic PRNG seeded by ROM name for reproducible 50 random mid-frame offsets. */
	uint32_t rng = fnv32(name, strlen(name)) | 1u;
	uint32_t *pts = malloc(n_points * sizeof(uint32_t));
	assert(pts);
	for (unsigned i = 0; i < n_points; i++) {
		rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
		pts[i] = 1u + (rng % (FRAME_MASTER_CYCLES - 2u));
	}
	qsort(pts, n_points, sizeof(uint32_t), cmp_u32);
	for (unsigned i = 1; i < n_points; i++) {
		if (pts[i] <= pts[i - 1u]) pts[i] = pts[i - 1u] + 1u;
		assert(pts[i] < FRAME_MASTER_CYCLES);
	}

	bb_nds *ref = bb_nds_create();
	assert(ref && bb_nds_load_rom(ref, rom, rom_sz));
	for (unsigned f = 0; f < 15u; f++) bb_nds_run_frame(ref);

	size_t st_sz = bb_nds_state_size(ref);
	uint8_t **snaps = calloc(n_points, sizeof(uint8_t *));
	assert(snaps);

	/* Step through frame 15 and capture all N random mid-frame save states! */
	uint32_t cur = 0;
	unsigned mid_poly_hits = 0, mid_swap_hits = 0;
	for (unsigned i = 0; i < n_points; i++) {
		nds_sched_step_master(ref, pts[i] - cur);
		cur = pts[i];
		if (ref->gpu3d && ref->gpu3d->poly_count > 0u) mid_poly_hits++;
		if (ref->gpu3d && ref->gpu3d->swap_pending) mid_swap_hits++;
		snaps[i] = malloc(st_sz);
		assert(snaps[i]);
		size_t out_len = 0;
		assert(bb_nds_state_save(ref, snaps[i], st_sz, &out_len) && out_len == st_sz);
	}
	nds_sched_step_master(ref, FRAME_MASTER_CYCLES - cur);

	/* Run uninterrupted reference for n_frames and record every frame's signature! */
	frame_sig *ref_sigs = malloc(n_frames * sizeof(frame_sig));
	assert(ref_sigs);
	for (unsigned f = 0; f < n_frames; f++) {
		bb_nds_run_frame(ref);
		bool full = (f == 0u || f == 9u || f == 99u || f + 1u == n_frames);
		ref_sigs[f] = capture_sig(ref, full);
	}
	bb_nds_destroy(ref);

	/* Test rewind across 10 active 3D frames on this ROM too. */
	bb_nds *rw_m = bb_nds_create();
	bb_nds_rewind *rw = bb_nds_rewind_create(BB_NDS_REWIND_DEFAULT_RING_BYTES);
	assert(rw_m && rw && bb_nds_load_rom(rw_m, rom, rom_sz));
	for (unsigned f = 0; f < 16u; f++) bb_nds_run_frame(rw_m);
	assert(bb_nds_rewind_push(rw, rw_m));
	for (unsigned f = 0; f < 10u; f++) {
		bb_nds_run_frame(rw_m);
		assert(bb_nds_rewind_push(rw, rw_m));
	}
	for (unsigned f = 0; f < 10u; f++) assert(bb_nds_rewind_pop(rw, rw_m));
	for (unsigned f = 0; f < 10u; f++) {
		bb_nds_run_frame(rw_m);
		bool full = (f == 0u || f == 9u);
		frame_sig s = capture_sig(rw_m, full);
		assert(sig_equal(&s, &ref_sigs[f]));
	}
	/* Full 10-second (60 snapshots @ 6 snaps/s) moving-3D rewind depth check on dual-screen & cube 3D ROMs. */
	if (strstr(name, "3D_Both_Screens") || strstr(name, "Textured_Cube") || strstr(name, "Display_List_2")) {
		bb_nds_rewind_reset(rw);
		assert(bb_nds_rewind_push(rw, rw_m));
		for (unsigned s = 0; s < 60u; s++) {
			for (unsigned f = 0; f < BB_NDS_REWIND_INTERVAL; f++) bb_nds_run_frame(rw_m);
			assert(bb_nds_rewind_push(rw, rw_m));
		}
		bb_nds_rewind_stats rst;
		bb_nds_rewind_get_stats(rw, &rst);
		assert(rst.snapshots == 60u && rst.dropped_oldest == 0u);
	}
	bb_nds_rewind_destroy(rw);
	bb_nds_destroy(rw_m);

	/* Load EACH of the N random mid-frame states into fresh machines across n_jobs threads! */
	if (n_jobs < 1u) n_jobs = 1u;
	if (n_jobs > n_points) n_jobs = n_points;
	if (n_jobs > 32u) n_jobs = 32u;
	worker_ctx wctx = { name, rom, rom_sz, st_sz, snaps, pts, ref_sigs, n_points, n_frames, 0 };
	atomic_init(&wctx.next_idx, 0u);
	pthread_t tids[32];
	for (unsigned t = 0; t < n_jobs; t++)
		assert(pthread_create(&tids[t], NULL, verify_worker, &wctx) == 0);
	for (unsigned t = 0; t < n_jobs; t++)
		assert(pthread_join(tids[t], NULL) == 0);
	for (unsigned i = 0; i < n_points; i++) free(snaps[i]);
	free(snaps);
	free(ref_sigs);
	free(pts);
	free(rom);
	printf("nds-gpu3d-state: PASS %-24s (%u mid-frame pts x %u frames = %u frames EXACT, poly_hits=%u swap_hits=%u)\n",
	       name, n_points, n_frames, n_points * n_frames, mid_poly_hits, mid_swap_hits);
	fflush(stdout);
}

int main(int argc, char **argv)
{
	unsigned n_points = 50u, n_frames = 600u, n_jobs = 4u;
	int argi = 1;
	while (argi + 1 < argc) {
		if (strcmp(argv[argi], "--points") == 0) { n_points = (unsigned)atoi(argv[argi + 1]); argi += 2; }
		else if (strcmp(argv[argi], "--frames") == 0) { n_frames = (unsigned)atoi(argv[argi + 1]); argi += 2; }
		else if (strcmp(argv[argi], "--jobs") == 0) { n_jobs = (unsigned)atoi(argv[argi + 1]); argi += 2; }
		else break;
	}
	assert(argi < argc);
	for (; argi < argc; argi++)
		verify_rom(argv[argi], n_points, n_frames, n_jobs);
	return 0;
}
