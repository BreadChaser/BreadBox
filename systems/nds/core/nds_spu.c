/* Nintendo DS ARM7 Sound Processing Unit (M6: 16 channels, PCM8/16, IMA-ADPCM, PSG, Noise,
 * Sound Capture 0/1, and lock-free SPSC stereo ring for Core-2 mixing/output).
 * GPL-2.0-or-later. Written cleanly from GBATEK "DS Sound". */
#include <string.h>
#include "nds_internal.h"

/* Standard IMA-ADPCM step and index tables (GBATEK: DS Sound IMA-ADPCM). */
static const int8_t adpcm_idx_tbl[8] = { -1, -1, -1, -1, 2, 4, 6, 8 };
static const int16_t adpcm_step_tbl[89] = {
	    7,     8,     9,    10,    11,    12,    13,    14,    16,    17,
	   19,    21,    23,    25,    28,    31,    34,    37,    41,    45,
	   50,    55,    60,    66,    73,    80,    88,    97,   107,   118,
	  130,   143,   157,   173,   190,   209,   230,   253,   279,   307,
	  337,   371,   408,   449,   494,   544,   598,   658,   724,   796,
	  876,   963,  1060,  1166,  1282,  1411,  1552,  1707,  1878,  2066,
	 2272,  2499,  2749,  3024,  3327,  3660,  4026,  4428,  4871,  5358,
	 5894,  6484,  7132,  7845,  8630,  9493, 10442, 11487, 12635, 13899,
	15289, 16818, 18500, 20350, 22385, 24623, 27086, 29794, 32767
};

static inline int32_t clamp_s16(int32_t v)
{
	if (v < -32768) return -32768;
	if (v > 32767) return 32767;
	return v;
}

static inline int32_t clamp_adpcm(int32_t v)
{
	if (v < -32767) return -32767;
	if (v > 32767) return 32767;
	return v;
}

void nds_spu_sync_state(bb_nds *nds)
{
	if (!nds) return;
	nds_spu *spu = &nds->spu;
	for (unsigned p = 0; p < NDS_SMC_MAIN_PAGES; p++)
		nds->smc_main[p] &= (uint8_t)~NDS_SMC_BIT_SPU;
	uint16_t amask = 0u, mmask = 0u;
	bool non_main = false;
	bool master_on = (spu->soundcnt & (1u << 15)) != 0;
	for (unsigned i = 0; i < NDS_SPU_CHANNELS; i++) {
		const nds_spu_ch *c = &spu->ch[i];
		if (c->running) amask |= (uint16_t)(1u << i);
		if (c->running || (c->cnt & (1u << 15))) mmask |= (uint16_t)(1u << i);
		if (c->running && master_on) {
			unsigned fmt = (c->cnt >> 29) & 3u;
			if (fmt < 3u) {
				if ((c->sad >> 24) != 0x02u) {
					non_main = true;
				} else {
					uint32_t len_b = ((uint32_t)c->pnt + c->len) * 4u;
					if (len_b < 4u) len_b = 4u;
					uint32_t p0 = (c->sad & NDS_MAIN_RAM_MASK) >> 12;
					uint32_t np = ((c->sad & 0xFFFu) + len_b + 0xFFFu) >> 12;
					if (np > NDS_SMC_MAIN_PAGES) np = NDS_SMC_MAIN_PAGES;
					for (uint32_t k = 0; k < np; k++)
						nds->smc_main[(p0 + k) & (NDS_SMC_MAIN_PAGES - 1u)] |= NDS_SMC_BIT_SPU;
				}
			}
		}
	}
	spu->active_mask = amask;
	spu->mix_mask = mmask;
	spu->cap_active = ((spu->cap[0].cnt | spu->cap[1].cnt) & 0x80u) != 0;
	spu->non_main_src = non_main;
}

void nds_spu_reset(bb_nds *nds)
{
	memset(&nds->spu, 0, sizeof(nds->spu));
	nds->spu.soundbias = 0x0200u; /* GBATEK default 10-bit center bias */
	nds_spu_sync_state(nds);
}

void nds_spu_defer(bb_nds *nds, uint32_t master_cycles)
{
	if (nds->spu.soundcnt & (1u << 15))
		nds->spu.pending_m += master_cycles;
}

void nds_spu_flush(bb_nds *nds)
{
	uint32_t m = nds->spu.pending_m;
	if (m == 0u) return;
	nds->spu.pending_m = 0u;
	nds_spu_step(nds, m);
}

void nds_spu_clear_ring(bb_nds *nds)
{
	if (!nds) return;
	nds_spu_flush(nds);
	uint32_t wr = __atomic_load_n(&nds->spu.ring_wr, __ATOMIC_ACQUIRE);
	__atomic_store_n(&nds->spu.ring_rd, wr, __ATOMIC_RELEASE);
}

static void start_channel(bb_nds *nds, unsigned idx)
{
	nds_spu_ch *c = &nds->spu.ch[idx];
	unsigned fmt = (c->cnt >> 29) & 3u;
	c->running = true;
	c->timer_acc = 0;
	c->byte_pos = 0;
	c->adpcm_nibble = 0;
	c->adpcm_loop_saved = false;
	c->cur_sample = 0;

	if (fmt == 2u) {
		/* IMA-ADPCM 4-byte header at sad: 16-bit initial sample + 7-bit table index. */
		uint32_t hdr = nds_arm7_read32(nds, c->sad);
		c->adpcm_sample = (int16_t)(hdr & 0xFFFFu);
		int idx_init = (int)((hdr >> 16) & 0x7Fu);
		if (idx_init > 88) idx_init = 88;
		c->adpcm_index = (int8_t)idx_init;
		c->adpcm_loop_sample = c->adpcm_sample;
		c->adpcm_loop_index = c->adpcm_index;
		c->cur_sample = c->adpcm_sample;
		c->byte_pos = 4u;
	} else if (fmt == 3u) {
		if (idx >= 8u && idx <= 13u) {
			c->psg_phase = 0;
			unsigned duty = (c->cnt >> 24) & 7u;
			c->cur_sample = (duty < 7u && c->psg_phase >= (7u - duty)) ? 0x7FFF : -0x7FFF;
		} else if (idx >= 14u) {
			c->noise_lfsr = 0x7FFFu;
			c->cur_sample = -0x7FFF;
		} else {
			c->running = false;
			c->cnt &= ~(1u << 31);
		}
	}
}

static void advance_adpcm(bb_nds *nds, nds_spu_ch *c)
{
	uint32_t loop_start = (uint32_t)c->pnt * 4u;
	uint32_t total_end = ((uint32_t)c->pnt + c->len) * 4u;
	if (loop_start < 4u) loop_start = 4u;
	if (total_end <= 4u) {
		c->running = false;
		c->cnt &= ~(1u << 31);
		if (!(c->cnt & (1u << 15))) c->cur_sample = 0;
		return;
	}
	if (!c->adpcm_loop_saved && c->byte_pos == loop_start && c->adpcm_nibble == 0u) {
		c->adpcm_loop_sample = c->adpcm_sample;
		c->adpcm_loop_index = c->adpcm_index;
		c->adpcm_loop_saved = true;
	}
	uint8_t byte = nds_arm7_read8(nds, c->sad + c->byte_pos);
	unsigned nib = c->adpcm_nibble ? (byte >> 4) : (byte & 0xFu);
	int32_t step = adpcm_step_tbl[c->adpcm_index];
	int32_t diff = step >> 3;
	if (nib & 1u) diff += step >> 2;
	if (nib & 2u) diff += step >> 1;
	if (nib & 4u) diff += step;
	int32_t smp = (nib & 8u) ? (c->adpcm_sample - diff) : (c->adpcm_sample + diff);
	c->adpcm_sample = (int16_t)clamp_adpcm(smp);
	int ni = (int)c->adpcm_index + (int)adpcm_idx_tbl[nib & 7u];
	if (ni < 0) ni = 0;
	if (ni > 88) ni = 88;
	c->adpcm_index = (int8_t)ni;
	c->cur_sample = c->adpcm_sample;

	c->adpcm_nibble ^= 1u;
	if (c->adpcm_nibble == 0u) {
		c->byte_pos++;
		if (c->byte_pos >= total_end) {
			unsigned rep = (c->cnt >> 27) & 3u;
			if (rep == 1u) {
				c->byte_pos = loop_start;
				c->adpcm_sample = c->adpcm_loop_sample;
				c->adpcm_index = c->adpcm_loop_index;
			} else if (rep == 2u) {
				c->running = false;
				c->cnt &= ~(1u << 31);
				if (!(c->cnt & (1u << 15))) c->cur_sample = 0;
			} else {
				c->byte_pos = 4u;
			}
		}
	}
}

static void step_capture(bb_nds *nds, unsigned ci)
{
	nds_spu_cap *cap = &nds->spu.cap[ci];
	if (!(cap->cnt & 0x80u)) return;
	uint32_t max_bytes = (uint32_t)(cap->len ? cap->len : 1u) * 4u;
	int32_t s;
	if (cap->cnt & 0x02u) {
		/* Source 1: Channel 0 (cap0) or Channel 2 (cap1), optionally + Ch1 / Ch3 if bit 0 set */
		unsigned base_ch = ci * 2u;
		s = nds->spu.ch[base_ch].cur_sample;
		if (cap->cnt & 0x01u)
			s = clamp_s16(s + nds->spu.ch[base_ch + 1u].cur_sample);
	} else {
		/* Source 0: Left Mixer (cap0) or Right Mixer (cap1) */
		s = clamp_s16(ci == 0 ? nds->spu.last_mix_l : nds->spu.last_mix_r);
	}
	if (cap->cnt & 0x08u) {
		nds_arm7_write8(nds, cap->dad + cap->byte_pos, (uint8_t)(s >> 8));
		cap->byte_pos += 1u;
	} else {
		nds_arm7_write16(nds, cap->dad + cap->byte_pos, (uint16_t)(int16_t)s);
		cap->byte_pos += 2u;
	}
	if (cap->byte_pos >= max_bytes) {
		cap->byte_pos = 0;
		if (cap->cnt & 0x04u) cap->cnt &= (uint8_t)~0x80u; /* One-Shot stop */
	}
}

static void tick_channel(bb_nds *nds, unsigned idx)
{
	nds_spu_ch *c = &nds->spu.ch[idx];
	unsigned fmt = (c->cnt >> 29) & 3u;
	unsigned rep = (c->cnt >> 27) & 3u;

	if (fmt == 0u || fmt == 1u) {
		uint32_t step_b = (fmt == 0u) ? 1u : 2u;
		uint32_t loop_start = (uint32_t)c->pnt * 4u;
		uint32_t total_end = ((uint32_t)c->pnt + c->len) * 4u;
		if (total_end < step_b) {
			c->running = false;
			c->cnt &= ~(1u << 31);
			if (!(c->cnt & (1u << 15))) c->cur_sample = 0;
			return;
		}
		if (fmt == 0u) {
			int8_t s8 = (int8_t)nds_arm7_read8(nds, c->sad + c->byte_pos);
			c->cur_sample = (int16_t)((int32_t)s8 * 256);
		} else {
			c->cur_sample = (int16_t)nds_arm7_read16(nds, c->sad + c->byte_pos);
		}
		c->byte_pos += step_b;
		if (c->byte_pos >= total_end) {
			if (rep == 1u) {
				c->byte_pos = loop_start < total_end ? loop_start : 0u;
			} else if (rep == 2u) {
				c->running = false;
				c->cnt &= ~(1u << 31);
				if (!(c->cnt & (1u << 15))) c->cur_sample = 0;
			} else {
				c->byte_pos = 0u;
			}
		}
	} else if (fmt == 2u) {
		advance_adpcm(nds, c);
	} else if (idx >= 8u && idx <= 13u) {
		c->psg_phase = (uint8_t)((c->psg_phase + 1u) & 7u);
		unsigned duty = (c->cnt >> 24) & 7u;
		c->cur_sample = (duty < 7u && c->psg_phase >= (7u - duty)) ? 0x7FFF : -0x7FFF;
	} else if (idx >= 14u) {
		uint16_t carry = c->noise_lfsr & 1u;
		c->noise_lfsr >>= 1;
		if (carry) {
			c->noise_lfsr ^= 0x6000u;
			c->cur_sample = -0x7FFF;
		} else {
			c->cur_sample = 0x7FFF;
		}
	}
	if (idx == 1u) step_capture(nds, 0u);
	else if (idx == 3u) step_capture(nds, 1u);
}

static void channel_scaled_lr(const nds_spu_ch *c, int32_t *out_l, int32_t *out_r)
{
	if (!c->running && !(c->cnt & (1u << 15))) {
		*out_l = *out_r = 0;
		return;
	}
	static const uint8_t div_shift[4] = { 0, 1, 2, 4 };
	int32_t vol = (int32_t)(c->cnt & 0x7Fu);
	if (vol == 127) vol = 128;
	int32_t pan = (int32_t)((c->cnt >> 16) & 0x7Fu);
	if (pan == 127) pan = 128;
	int32_t s = ((int32_t)c->cur_sample * vol) >> (7 + div_shift[(c->cnt >> 8) & 3u]);
	*out_l = (s * (128 - pan)) >> 7;
	*out_r = (s * pan) >> 7;
}

void nds_spu_mix_sample(const bb_nds *nds, int16_t *out_l, int16_t *out_r,
                        int32_t *raw_mix_l, int32_t *raw_mix_r)
{
	const nds_spu *spu = &nds->spu;
	if (!(spu->soundcnt & (1u << 15))) {
		if (raw_mix_l) *raw_mix_l = 0;
		if (raw_mix_r) *raw_mix_r = 0;
		*out_l = *out_r = 0;
		return;
	}
	int32_t mix_l = 0, mix_r = 0;
	int32_t ch1_l = 0, ch1_r = 0, ch3_l = 0, ch3_r = 0;
	for (uint32_t mask = spu->mix_mask; mask; mask &= mask - 1u) {
		unsigned i = (unsigned)__builtin_ctz(mask);
		int32_t cl, cr;
		channel_scaled_lr(&spu->ch[i], &cl, &cr);
		if (i == 1u) { ch1_l = cl; ch1_r = cr; if (spu->soundcnt & (1u << 12)) continue; }
		if (i == 3u) { ch3_l = cl; ch3_r = cr; if (spu->soundcnt & (1u << 13)) continue; }
		mix_l += cl;
		mix_r += cr;
	}
	if (raw_mix_l) *raw_mix_l = mix_l;
	if (raw_mix_r) *raw_mix_r = mix_r;

	int32_t sel_l = mix_l, sel_r = mix_r;
	unsigned src_l = (spu->soundcnt >> 8) & 3u;
	unsigned src_r = (spu->soundcnt >> 10) & 3u;
	if (src_l == 1u) sel_l = ch1_l;
	else if (src_l == 2u) sel_l = ch3_l;
	else if (src_l == 3u) sel_l = ch1_l + ch3_l;
	if (src_r == 1u) sel_r = ch1_r;
	else if (src_r == 2u) sel_r = ch3_r;
	else if (src_r == 3u) sel_r = ch1_r + ch3_r;

	int32_t mvol = (int32_t)(spu->soundcnt & 0x7Fu);
	if (mvol == 127) mvol = 128;
	sel_l = (sel_l * mvol) >> 7;
	sel_r = (sel_r * mvol) >> 7;

	/* GBATEK SOUNDBIAS 10-bit DAC clamp [0..0x3FF], re-centered to signed 16-bit PCM */
	int32_t bias = (int32_t)(spu->soundbias & 0x3FFu);
	int32_t dac_l = (sel_l >> 6) + bias;
	int32_t dac_r = (sel_r >> 6) + bias;
	if (dac_l < 0) dac_l = 0; else if (dac_l > 0x3FF) dac_l = 0x3FF;
	if (dac_r < 0) dac_r = 0; else if (dac_r > 0x3FF) dac_r = 0x3FF;
	*out_l = (int16_t)((dac_l - 0x200) * 64);
	*out_r = (int16_t)((dac_r - 0x200) * 64);
}

uint32_t nds_spu_next_event(const bb_nds *nds)
{
	const nds_spu *spu = &nds->spu;
	if (!(spu->soundcnt & (1u << 15))) return UINT32_MAX;
	uint32_t best = (spu->sample_acc < NDS_SPU_SAMPLE_CYC)
	              ? (NDS_SPU_SAMPLE_CYC - spu->sample_acc) : 1u;
	for (uint32_t mask = spu->active_mask; mask; mask &= mask - 1u) {
		unsigned i = (unsigned)__builtin_ctz(mask);
		const nds_spu_ch *c = &spu->ch[i];
		if (!c->running) continue;
		uint32_t period = (0x10000u - (uint32_t)c->tmr) * 2u;
		if (period == 0u) period = 2u;
		uint32_t rem = (c->timer_acc < period) ? (period - c->timer_acc) : 1u;
		if (rem < best) best = rem;
	}
	return best;
}

void nds_spu_step(bb_nds *nds, uint32_t master_cycles)
{
	nds_spu *spu = &nds->spu;
	if (!(spu->soundcnt & (1u << 15))) return;

	uint32_t wr = __atomic_load_n(&spu->ring_wr, __ATOMIC_RELAXED);
	uint32_t rd = __atomic_load_n(&spu->ring_rd, __ATOMIC_ACQUIRE);
	bool pushed = false;
	uint32_t rem = master_cycles;
	while (rem > 0u) {
		uint32_t to_sample = NDS_SPU_SAMPLE_CYC - spu->sample_acc;
		uint32_t step = rem < to_sample ? rem : to_sample;
		rem -= step;

		bool state_changed = false;
		for (uint32_t mask = spu->active_mask; mask; mask &= mask - 1u) {
			unsigned i = (unsigned)__builtin_ctz(mask);
			nds_spu_ch *c = &spu->ch[i];
			if (!c->running) { state_changed = true; continue; }
			uint32_t period = (0x10000u - (uint32_t)c->tmr) * 2u;
			if (period == 0u) period = 2u;
			c->timer_acc += step;
			while (c->timer_acc >= period && c->running) {
				c->timer_acc -= period;
				uint8_t cap0_before = spu->cap[0].cnt, cap1_before = spu->cap[1].cnt;
				tick_channel(nds, i);
				if (!c->running || cap0_before != spu->cap[0].cnt || cap1_before != spu->cap[1].cnt)
					state_changed = true;
			}
		}
		if (state_changed) nds_spu_sync_state(nds);

		spu->sample_acc += step;
		if (spu->sample_acc >= NDS_SPU_SAMPLE_CYC) {
			spu->sample_acc -= NDS_SPU_SAMPLE_CYC;
			int16_t l, r;
			nds_spu_mix_sample(nds, &l, &r, &spu->last_mix_l, &spu->last_mix_r);
			if ((wr - rd) < NDS_SPU_RING_FRAMES) {
				uint32_t slot = (wr & NDS_SPU_RING_MASK) * 2u;
				spu->ring[slot] = l;
				spu->ring[slot + 1u] = r;
				wr++;
				pushed = true;
				spu->samples_produced++;
			} else {
				spu->samples_dropped++;
			}
		}
	}
	if (pushed)
		__atomic_store_n(&spu->ring_wr, wr, __ATOMIC_RELEASE);
}

size_t nds_spu_read_samples(bb_nds *nds, int16_t *dst_stereo, size_t max_frames)
{
	if (!nds || !dst_stereo || max_frames == 0) return 0;
	nds_spu_flush(nds);
	nds_spu *spu = &nds->spu;
	uint32_t rd = __atomic_load_n(&spu->ring_rd, __ATOMIC_RELAXED);
	uint32_t wr = __atomic_load_n(&spu->ring_wr, __ATOMIC_ACQUIRE);
	uint32_t avail = wr - rd;
	size_t n = avail < max_frames ? avail : max_frames;
	for (size_t i = 0; i < n; i++) {
		uint32_t slot = ((rd + (uint32_t)i) & NDS_SPU_RING_MASK) * 2u;
		dst_stereo[i * 2u] = spu->ring[slot];
		dst_stereo[i * 2u + 1u] = spu->ring[slot + 1u];
	}
	__atomic_store_n(&spu->ring_rd, rd + (uint32_t)n, __ATOMIC_RELEASE);
	return n;
}

/* ---- ARM7 SPU I/O Register Access (0x04000400..0x0400051F) ----------------- */
static uint32_t spu_read32(const nds_spu *spu, uint32_t off)
{
	if (off >= 0x400u && off < 0x500u) {
		unsigned ch = (off - 0x400u) >> 4;
		if ((off & 0x0Fu) == 0u) return spu->ch[ch].cnt;
		return 0; /* SAD, TMR, PNT, LEN are write-only on DS hardware */
	}
	switch (off) {
	case 0x500u: return spu->soundcnt;
	case 0x504u: return spu->soundbias;
	case 0x508u: return (uint32_t)spu->cap[0].cnt | ((uint32_t)spu->cap[1].cnt << 8);
	case 0x510u: return spu->cap[0].dad;
	case 0x518u: return spu->cap[1].dad;
	default: return 0;
	}
}

uint32_t nds_spu_read_reg(const bb_nds *nds, uint32_t off, unsigned size)
{
	uint32_t w = spu_read32(&nds->spu, off & ~3u);
	unsigned sh = (off & 3u) * 8u;
	uint32_t m = size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu);
	return (w >> sh) & m;
}

void nds_spu_write_reg(bb_nds *nds, uint32_t off, uint32_t val, unsigned size)
{
	nds_spu *spu = &nds->spu;
	uint32_t base = off & ~3u;
	unsigned sh = (off & 3u) * 8u;
	uint32_t mask = (size == 1 ? 0xFFu : (size == 2 ? 0xFFFFu : 0xFFFFFFFFu)) << sh;
	uint32_t v = (val << sh) & mask;

	if (base >= 0x400u && base < 0x500u) {
		unsigned ch = (base - 0x400u) >> 4;
		unsigned sub = base & 0x0Fu;
		nds_spu_ch *c = &spu->ch[ch];
		if (sub == 0x00u) {
			bool was_on = (c->cnt & (1u << 31)) != 0;
			c->cnt = (c->cnt & ~mask) | (v & 0xFF7F837Fu);
			bool now_on = (c->cnt & (1u << 31)) != 0;
			if (!was_on && now_on) start_channel(nds, ch);
			else if (was_on && !now_on) c->running = false;
			nds_spu_sync_state(nds);
		} else if (sub == 0x04u) {
			c->sad = ((c->sad & ~mask) | v) & 0x07FFFFFCu;
			if (c->running) nds_spu_sync_state(nds);
		} else if (sub == 0x08u) {
			uint32_t cur = (uint32_t)c->tmr | ((uint32_t)c->pnt << 16);
			cur = (cur & ~mask) | v;
			c->tmr = (uint16_t)(cur & 0xFFFFu);
			c->pnt = (uint16_t)(cur >> 16);
			if (c->running) nds_spu_sync_state(nds);
		} else if (sub == 0x0Cu) {
			c->len = ((c->len & ~mask) | v) & 0x003FFFFFu;
			if (c->running) nds_spu_sync_state(nds);
		}
		return;
	}
	if (base == 0x500u) {
		uint16_t old_cnt = spu->soundcnt;
		spu->soundcnt = (uint16_t)(((spu->soundcnt & ~mask) | v) & 0xBF7Fu);
		if ((old_cnt ^ spu->soundcnt) & (1u << 15))
			nds_spu_sync_state(nds);
	} else if (base == 0x504u) {
		spu->soundbias = (uint16_t)(((spu->soundbias & ~mask) | v) & 0x03FFu);
	} else if (base == 0x508u) {
		uint32_t cur = (uint32_t)spu->cap[0].cnt | ((uint32_t)spu->cap[1].cnt << 8);
		uint32_t next = (cur & ~mask) | (v & 0x8F8Fu);
		for (unsigned i = 0; i < 2u; i++) {
			uint8_t n = (uint8_t)((next >> (i * 8u)) & 0x8Fu);
			if (!(spu->cap[i].cnt & 0x80u) && (n & 0x80u)) spu->cap[i].byte_pos = 0;
			spu->cap[i].cnt = n;
		}
		spu->cap_active = ((spu->cap[0].cnt | spu->cap[1].cnt) & 0x80u) != 0;
	} else if (base == 0x510u) {
		spu->cap[0].dad = ((spu->cap[0].dad & ~mask) | v) & 0x07FFFFFCu;
	} else if (base == 0x514u) {
		spu->cap[0].len = (uint16_t)((spu->cap[0].len & ~mask) | v);
	} else if (base == 0x518u) {
		spu->cap[1].dad = ((spu->cap[1].dad & ~mask) | v) & 0x07FFFFFCu;
	} else if (base == 0x51Cu) {
		spu->cap[1].len = (uint16_t)((spu->cap[1].len & ~mask) | v);
	}
}
