/* Single-baseline streaming XOR-RLE rewind for Nintendo DS. GPL-2.0-or-later.
 * Keeps ONE 5.04 MiB baseline (base) plus a circular word-aligned XOR-RLE delta ring
 * (default 2 MiB) and a small 8 KiB regs scratch buffer (~5.1 MiB fixed vs 17.6 MiB 3.5x).
 * Unchanged VRAM banks and battery RAM are skipped in O(1) via dirty generations. */
#include <stdlib.h>
#include <string.h>
#include "nds_internal.h"
#include "nds_rewind.h"

#define REGS_SCRATCH_BYTES 8192u

struct bb_nds_rewind {
	uint32_t *base;             /* 1x payload_words (excludes cartridge battery) */
	size_t    payload_words;
	uint32_t *ring;             /* circular word buffer of [len, rle..., len] frames */
	size_t    ring_words;
	size_t    head;             /* oldest entry start word index */
	size_t    tail;             /* next free write word index */
	size_t    used_words;
	unsigned  count;            /* number of deltas in ring (plus base = count+1 states) */
	bool      has_base;
	bool      last_gpu3d_active;
	uint32_t  last_vram_ver[VRAM_BANK_COUNT];
	size_t    last_delta_bytes;
	uint32_t  last_dirty_pages;
	uint64_t  total_pushes;
	uint64_t  dropped_oldest;
	uint8_t   regs_scratch[REGS_SCRATCH_BYTES];
};

void bb_nds_cadence_reset(bb_nds_frame_cadence *c)
{
	if (!c) return;
	c->live_frames = 0u;
	c->rewind_held_frames = 0u;
}

bb_nds_frame_actions bb_nds_cadence_step(bb_nds_frame_cadence *c, bool rewind_held, bool has_rewind)
{
	bb_nds_frame_actions a = {0};
	if (!c) return a;
	if (rewind_held && has_rewind) {
		a.do_rewind_pop = ((c->rewind_held_frames % BB_NDS_REWIND_POP_DIV) == 0u);
		c->rewind_held_frames++;
		return a;
	}
	c->rewind_held_frames = 0u;
	a.do_emulate_frame = true;
	a.do_rewind_push = has_rewind && ((c->live_frames % BB_NDS_REWIND_INTERVAL) == 0u);
	c->live_frames++;
	a.do_save_queue = ((c->live_frames % BB_NDS_SAVE_QUEUE_INTERVAL) == 0u);
	return a;
}

bb_nds_rewind *bb_nds_rewind_create(size_t ring_bytes)
{
	if (ring_bytes < 64u * 1024u) ring_bytes = BB_NDS_REWIND_DEFAULT_RING_BYTES;
	size_t pbytes = nds_state_payload_size();
	bb_nds_rewind *rw = calloc(1, sizeof(*rw));
	if (!rw) return NULL;
	rw->payload_words = pbytes / 4u;
	rw->ring_words = ring_bytes / 4u;
	rw->base = malloc(pbytes);
	rw->ring = malloc(rw->ring_words * sizeof(uint32_t));
	if (!rw->base || !rw->ring) {
		free(rw->base);
		free(rw->ring);
		free(rw);
		return NULL;
	}
	return rw;
}

void bb_nds_rewind_destroy(bb_nds_rewind *rw)
{
	if (!rw) return;
	free(rw->base);
	free(rw->ring);
	free(rw);
}

void bb_nds_rewind_reset(bb_nds_rewind *rw)
{
	if (!rw) return;
	rw->head = rw->tail = rw->used_words = 0;
	rw->count = 0;
	rw->has_base = false;
	rw->last_delta_bytes = 0;
}

static inline size_t ring_adv(const bb_nds_rewind *rw, size_t idx, size_t n)
{
	idx += n;
	if (idx >= rw->ring_words) idx -= rw->ring_words;
	return idx;
}

static inline size_t ring_sub(const bb_nds_rewind *rw, size_t idx, size_t n)
{
	return (idx >= n) ? (idx - n) : (rw->ring_words - (n - idx));
}

static void drop_oldest(bb_nds_rewind *rw)
{
	if (rw->count == 0) return;
	uint32_t entry_words = rw->ring[rw->head];
	size_t total = (size_t)entry_words + 2u; /* [len_hdr] + entry_words + [len_ftr] */
	rw->head = ring_adv(rw, rw->head, total);
	rw->used_words -= total;
	rw->count--;
	rw->dropped_oldest++;
}

static bool ring_put(bb_nds_rewind *rw, uint32_t w, size_t *written, size_t max_words)
{
	if (*written >= max_words) return false;
	while (rw->used_words + 1u > rw->ring_words) {
		if (rw->count == 0) return false;
		drop_oldest(rw);
	}
	rw->ring[rw->tail] = w;
	rw->tail = ring_adv(rw, rw->tail, 1u);
	rw->used_words++;
	(*written)++;
	return true;
}

static void record_dirty_versions(bb_nds_rewind *rw, bb_nds *nds)
{
	rw->last_gpu3d_active = (nds->gpu3d != NULL);
	memcpy(rw->last_vram_ver, nds->vram.bank_ver, sizeof(rw->last_vram_ver));
	memset(nds->rw_dirty_main, 0, sizeof(nds->rw_dirty_main));
}

static bool diff_zero_span(bb_nds_rewind *rw, uint32_t *base, size_t words,
                           uint32_t *zero_run, size_t *written, size_t max_entry)
{
	size_t i = 0;
	while (i < words) {
		while (i < words && base[i] == 0u) { i++; (*zero_run)++; }
		if (i >= words) break;
		size_t run_start = i;
		while (i < words && base[i] != 0u) i++;
		uint32_t l = (uint32_t)(i - run_start);
		if (!ring_put(rw, *zero_run, written, max_entry)
		    || !ring_put(rw, l, written, max_entry))
			return false;
		*zero_run = 0;
		for (size_t k = run_start; k < i; k++) {
			uint32_t x = base[k];
			base[k] = 0u;
			if (!ring_put(rw, x, written, max_entry)) return false;
		}
	}
	return true;
}

static bool diff_word_span(bb_nds_rewind *rw, const uint32_t *src, uint32_t *base,
                           size_t words, uint32_t *zero_run, size_t *written, size_t max_entry,
                           uint32_t *lz_ht, size_t entry_start)
{
	size_t i = 0;
	while (i < words) {
		while (i + 4u <= words && src[i] == base[i] && src[i + 1u] == base[i + 1u]
		       && src[i + 2u] == base[i + 2u] && src[i + 3u] == base[i + 3u]) {
			i += 4u;
			*zero_run += 4u;
		}
		while (i < words && src[i] == base[i]) { i++; (*zero_run)++; }
		if (i >= words) break;

		size_t run_start = i;
		uint32_t first_x = base[i] ^ src[i];
		/* Token 1 (bit 31): repeated-word RLE when >=3 consecutive XOR words match. */
		if (i + 2u < words && (base[i + 1u] ^ src[i + 1u]) == first_x
		    && (base[i + 2u] ^ src[i + 2u]) == first_x) {
			i += 3u;
			while (i < words && (base[i] ^ src[i]) == first_x && (i - run_start) < 0x3FFFFFFFu) i++;
			uint32_t l = (uint32_t)(i - run_start);
			if (!ring_put(rw, *zero_run, written, max_entry)
			    || !ring_put(rw, 0x80000000u | l, written, max_entry)
			    || !ring_put(rw, first_x, written, max_entry))
				return false;
			*zero_run = 0;
			for (size_t k = run_start; k < i; k++) base[k] = src[k];
			continue;
		}
		/* Token 2 (bit 30): 1-pass word-LZ backreference into earlier words of this entry. */
		if (i + 2u < words) {
			uint32_t x1 = base[i + 1u] ^ src[i + 1u];
			uint32_t h = ((first_x * 2654435761u) ^ (x1 * 2246822519u)) >> 20;
			uint32_t ref_off = lz_ht[h];
			if (ref_off > 0u && ref_off + 3u <= *written) {
				size_t ridx = ring_adv(rw, entry_start, ref_off);
				size_t mlen = 0;
				while (i + mlen < words && ref_off + mlen < *written && mlen < 0x3FFFFFFFu) {
					uint32_t cur_x = base[i + mlen] ^ src[i + mlen];
					if (cur_x == 0u || cur_x != rw->ring[ring_adv(rw, ridx, mlen)]) break;
					mlen++;
				}
				if (mlen >= 4u) {
					if (!ring_put(rw, *zero_run, written, max_entry)
					    || !ring_put(rw, 0x40000000u | (uint32_t)mlen, written, max_entry)
					    || !ring_put(rw, ref_off, written, max_entry))
						return false;
					*zero_run = 0;
					for (size_t k = 0; k < mlen; k++) base[i + k] = src[i + k];
					i += mlen;
					continue;
				}
			}
		}
		while (i < words && src[i] != base[i]) {
			if (i > run_start && i + 2u < words) {
				uint32_t rx = base[i] ^ src[i];
				if ((base[i + 1u] ^ src[i + 1u]) == rx && (base[i + 2u] ^ src[i + 2u]) == rx)
					break;
				if (i + 3u < words) {
					uint32_t rx1 = base[i + 1u] ^ src[i + 1u];
					uint32_t h = ((rx * 2654435761u) ^ (rx1 * 2246822519u)) >> 20;
					uint32_t ref_off = lz_ht[h];
					if (ref_off > 0u && ref_off + 4u <= *written) {
						size_t ridx = ring_adv(rw, entry_start, ref_off);
						if (rw->ring[ridx] == rx
						    && rw->ring[ring_adv(rw, ridx, 1u)] == rx1
						    && rw->ring[ring_adv(rw, ridx, 2u)] == (base[i + 2u] ^ src[i + 2u])
						    && rw->ring[ring_adv(rw, ridx, 3u)] == (base[i + 3u] ^ src[i + 3u]))
							break;
					}
				}
			}
			i++;
		}
		uint32_t l = (uint32_t)(i - run_start);
		if (!ring_put(rw, *zero_run, written, max_entry)
		    || !ring_put(rw, l, written, max_entry))
			return false;
		*zero_run = 0;
		for (size_t k = run_start; k < i; k++) {
			uint32_t nv = src[k];
			uint32_t x = base[k] ^ nv;
			base[k] = nv;
			if (k + 1u < i) {
				uint32_t nx = base[k + 1u] ^ src[k + 1u];
				uint32_t h = ((x * 2654435761u) ^ (nx * 2246822519u)) >> 20;
				lz_ht[h] = (uint32_t)(*written);
			}
			if (!ring_put(rw, x, written, max_entry)) return false;
		}
	}
	return true;
}

bool bb_nds_rewind_push(bb_nds_rewind *rw, bb_nds *nds)
{
	if (!rw || !nds) return false;
	if (!rw->has_base) {
		nds_state_save_payload(nds, rw->base);
		record_dirty_versions(rw, nds);
		rw->has_base = true;
		rw->total_pushes++;
		rw->last_delta_bytes = 0;
		rw->last_dirty_pages = NDS_SMC_MAIN_PAGES;
		return true;
	}

	nds_state_seg segs[NDS_STATE_MAX_SEGS];
	unsigned n_segs = nds_state_collect_segs(nds, rw->regs_scratch, sizeof(rw->regs_scratch),
	                                         segs, rw->last_vram_ver, rw->last_gpu3d_active);

	/* Reserve header slot at start of this entry; if delta exceeds ring capacity, reset cleanly. */
	size_t max_entry = rw->ring_words > 4u ? (rw->ring_words - 4u) : 0u;
	while (rw->used_words + 2u > rw->ring_words && rw->count > 0) drop_oldest(rw);
	size_t start_tail = rw->tail;
	size_t written = 0;
	if (!ring_put(rw, 0u, &written, max_entry + 2u)) return false;

	size_t base_pos = 0;
	uint32_t zero_run = 0;
	uint32_t dirty_pages = 0;
	uint32_t lz_ht[4096];
	memset(lz_ht, 0, sizeof(lz_ht));
	bool ok = true;

	for (unsigned s = 0; s < n_segs && ok; s++) {
		size_t seg_words = segs[s].bytes / 4u;
		if (segs[s].skippable) {
			zero_run += (uint32_t)seg_words;
			base_pos += seg_words;
			continue;
		}
		/* Segment 1 is 4 MiB Main RAM: skip clean 4 KiB pages in O(1) via rw_dirty_main[]! */
		if (segs[s].ptr == nds->main_ram && segs[s].bytes == NDS_MAIN_RAM_SIZE) {
			const uint32_t *src = (const uint32_t *)nds->main_ram;
			uint32_t *base = rw->base + base_pos;
			for (unsigned p = 0; p < NDS_SMC_MAIN_PAGES && ok; p++) {
				if (!nds->rw_dirty_main[p]) {
					zero_run += 1024u;
					continue;
				}
				dirty_pages++;
				ok = diff_word_span(rw, src + (size_t)p * 1024u, base + (size_t)p * 1024u,
				                    1024u, &zero_run, &written, max_entry, lz_ht, start_tail);
			}
			base_pos += seg_words;
			continue;
		}
		if (!segs[s].ptr) {
			ok = diff_zero_span(rw, rw->base + base_pos, seg_words, &zero_run, &written, max_entry);
		} else {
			ok = diff_word_span(rw, (const uint32_t *)segs[s].ptr, rw->base + base_pos,
			                    seg_words, &zero_run, &written, max_entry, lz_ht, start_tail);
		}
		base_pos += seg_words;
	}

	if (!ok) {
		/* Delta exceeded entire ring: reset ring and keep updated baseline cleanly. */
		nds_state_save_payload(nds, rw->base);
		record_dirty_versions(rw, nds);
		rw->head = rw->tail = rw->used_words = 0;
		rw->count = 0;
		rw->last_delta_bytes = 0;
		rw->last_dirty_pages = dirty_pages;
		return false;
	}

	uint32_t payload_w = (uint32_t)(written - 1u);
	rw->ring[start_tail] = payload_w;
	if (!ring_put(rw, payload_w, &written, max_entry + 2u)) {
		rw->head = rw->tail = rw->used_words = 0;
		rw->count = 0;
		return false;
	}
	rw->count++;
	rw->total_pushes++;
	rw->last_delta_bytes = (size_t)payload_w * 4u;
	rw->last_dirty_pages = dirty_pages;
	record_dirty_versions(rw, nds);
	return true;
}

bool bb_nds_rewind_pop(bb_nds_rewind *rw, bb_nds *nds)
{
	if (!rw || !nds || !rw->has_base || rw->count == 0) return false;
	/* Never mutate rw->base or discard live post-restore progress if durable archiving fails! */
	if (!nds_backup_archive_for_restore(nds)) return false;

	size_t ftr_idx = ring_sub(rw, rw->tail, 1u);
	uint32_t payload_w = rw->ring[ftr_idx];
	size_t total = (size_t)payload_w + 2u;
	size_t entry_start = ring_sub(rw, rw->tail, total);

	/* XOR-apply the delta in-place onto rw->base to step back 1 snapshot! */
	size_t rpos = ring_adv(rw, entry_start, 1u);
	size_t rem = payload_w;
	size_t bpos = 0;
	while (rem >= 2u) {
		uint32_t z = rw->ring[rpos]; rpos = ring_adv(rw, rpos, 1u);
		uint32_t l = rw->ring[rpos]; rpos = ring_adv(rw, rpos, 1u);
		rem -= 2u;
		bpos += z;
		if (l & 0x80000000u) {
			uint32_t cnt = l & 0x3FFFFFFFu;
			if (rem == 0u) break;
			uint32_t x = rw->ring[rpos]; rpos = ring_adv(rw, rpos, 1u);
			rem--;
			for (uint32_t k = 0; k < cnt; k++) {
				if (bpos < rw->payload_words) rw->base[bpos] ^= x;
				bpos++;
			}
		} else if (l & 0x40000000u) {
			uint32_t cnt = l & 0x3FFFFFFFu;
			if (rem == 0u) break;
			uint32_t ref_off = rw->ring[rpos]; rpos = ring_adv(rw, rpos, 1u);
			rem--;
			size_t src_pos = ring_adv(rw, entry_start, ref_off);
			for (uint32_t k = 0; k < cnt; k++) {
				if (bpos < rw->payload_words) rw->base[bpos] ^= rw->ring[src_pos];
				bpos++;
				src_pos = ring_adv(rw, src_pos, 1u);
			}
		} else {
			for (uint32_t k = 0; k < l && rem > 0; k++) {
				if (bpos < rw->payload_words)
					rw->base[bpos] ^= rw->ring[rpos];
				bpos++;
				rpos = ring_adv(rw, rpos, 1u);
				rem--;
			}
		}
	}

	rw->tail = entry_start;
	rw->used_words -= total;
	rw->count--;

	if (!nds_state_load_payload(nds, rw->base, /*keep_battery=*/true)) return false;
	record_dirty_versions(rw, nds);
	return true;
}

unsigned bb_nds_rewind_depth(const bb_nds_rewind *rw)
{
	return rw ? rw->count : 0u;
}

void bb_nds_rewind_get_stats(const bb_nds_rewind *rw, bb_nds_rewind_stats *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!rw) return;
	out->base_bytes = rw->payload_words * 4u;
	out->ring_bytes = rw->ring_words * 4u;
	out->ring_used = rw->used_words * 4u;
	out->snapshots = rw->count;
	out->last_delta_bytes = rw->last_delta_bytes;
	out->last_dirty_pages = rw->last_dirty_pages;
	out->total_pushes = rw->total_pushes;
	out->dropped_oldest = rw->dropped_oldest;
}
