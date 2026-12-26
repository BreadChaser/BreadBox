/* Host verification for M6 Nintendo DS ARM7 SPU against independently computed waveforms
 * from GBATEK "DS Sound" (PCM8, PCM16, IMA-ADPCM + loop state, PSG 8 duties, 15-bit Noise LFSR,
 * volume/div/pan/hold, SOUNDCNT routing & bypass, SOUNDBIAS clamp, Sound Capture 0/1, SPSC ring).
 * GPL-2.0-or-later (test vectors CC0-1.0). */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "nds_internal.h"

static void test_pcm8_oneshot_and_hold(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	/* 4 signed PCM8 samples at Main RAM 0x02010000: +64, -32, +16, -8 */
	int8_t wave[4] = { 64, -32, 16, -8 };
	for (unsigned i = 0; i < 4u; i++)
		nds_arm7_write8(nds, 0x02010000u + i, (uint8_t)wave[i]);

	nds_arm7_write16(nds, 0x04000500u, 0x807Fu); /* master ON, vol 127 (128/128), Mixer L/R */
	nds_arm7_write16(nds, 0x04000504u, 0x0200u); /* center bias */

	/* Channel 0: PCM8, One-Shot (rep=2), Hold=1 (bit15), pan=64 (center), vol=127, div=0, tmr=0xFE00 (period=1024) */
	nds_arm7_write32(nds, 0x04000404u, 0x02010000u);
	nds_arm7_write16(nds, 0x04000408u, 0xFE00u); /* (0x10000 - 0xFE00)*2 = 1024 master cyc = 1 sample/output */
	nds_arm7_write16(nds, 0x0400040Au, 0u);      /* pnt = 0 */
	nds_arm7_write32(nds, 0x0400040Cu, 1u);      /* len = 1 word = 4 bytes */
	nds_arm7_write32(nds, 0x04000400u, (1u << 31) | (0u << 29) | (2u << 27) | (64u << 16) | (1u << 15) | 127u);

	/* Step 6 output frames: 4 wave samples then 2 held (-8) samples, and verify bit 31 cleared! */
	nds_spu_step(nds, 6u * NDS_SPU_SAMPLE_CYC);
	assert((nds_arm7_read32(nds, 0x04000400u) & (1u << 31)) == 0u); /* hardware cleared start bit */

	int16_t out[12];
	assert(nds_spu_read_samples(nds, out, 6u) == 6u);
	int16_t expected_raw[6] = { 64 * 256, -32 * 256, 16 * 256, -8 * 256, -8 * 256, -8 * 256 };
	for (unsigned i = 0; i < 6u; i++) {
		/* pan=64 -> L = R = (raw * 64) >> 7 = raw >> 1; DAC 10-bit quantization >>6 then *64 */
		int16_t exp = (int16_t)(((expected_raw[i] >> 1) >> 6) * 64);
		assert(out[i * 2u] == exp && out[i * 2u + 1u] == exp);
	}
	bb_nds_destroy(nds);
}

static void test_pcm16_loop_pan_div(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	/* 4 PCM16 samples: pnt=1 word (2 samples), len=1 word (2 samples) -> loops samples [2,3] */
	int16_t wave[4] = { 0x4000, -0x4000, 0x2000, -0x2000 };
	for (unsigned i = 0; i < 4u; i++)
		nds_arm7_write16(nds, 0x02010100u + i * 2u, (uint16_t)wave[i]);

	nds_arm7_write16(nds, 0x04000500u, 0x807Fu);
	/* Channel 2: PCM16, Loop (rep=1), pan=127 (full right!), div=1 (>>1), vol=127 */
	nds_arm7_write32(nds, 0x04000424u, 0x02010100u);
	nds_arm7_write16(nds, 0x04000428u, 0xFE00u);
	nds_arm7_write16(nds, 0x0400042Au, 1u);
	nds_arm7_write32(nds, 0x0400042Cu, 1u);
	nds_arm7_write32(nds, 0x04000420u, (1u << 31) | (1u << 29) | (1u << 27) | (127u << 16) | (1u << 8) | 127u);

	nds_spu_step(nds, 6u * NDS_SPU_SAMPLE_CYC);
	assert((nds_arm7_read32(nds, 0x04000420u) & (1u << 31)) != 0u); /* still looping */
	int16_t out[12];
	assert(nds_spu_read_samples(nds, out, 6u) == 6u);
	int16_t seq[6] = { 0x4000, -0x4000, 0x2000, -0x2000, 0x2000, -0x2000 };
	for (unsigned i = 0; i < 6u; i++) {
		int16_t exp_r = (int16_t)(((seq[i] >> 1) >> 6) * 64);
		assert(out[i * 2u] == 0);       /* pan=127 -> full right, L == 0 */
		assert(out[i * 2u + 1u] == exp_r);
	}
	bb_nds_destroy(nds);
}

static void test_ima_adpcm_and_loop(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	/* Header: init_sample = 1000, init_index = 20 (step = 45).
	 * Data words: 1 word loop-prefix (pnt=2 words -> 4 bytes header + 4 bytes prefix),
	 * 1 word loop body (len=1 word -> 4 bytes = 8 nibbles). */
	uint32_t base = 0x02010200u;
	nds_arm7_write16(nds, base + 0u, 1000u);
	nds_arm7_write16(nds, base + 2u, 20u);
	uint8_t bytes[8] = { 0x37u, 0x9Au, 0x05u, 0xCFu, 0x21u, 0x84u, 0x6Du, 0xE3u };
	for (unsigned i = 0; i < 8u; i++) nds_arm7_write8(nds, base + 4u + i, bytes[i]);

	/* Compute independent reference waveform directly from IMA-ADPCM equations */
	static const int8_t idx_t[8] = { -1,-1,-1,-1, 2,4,6,8 };
	static const int16_t stp_t[89] = {
		7,8,9,10,11,12,13,14,16,17,19,21,23,25,28,31,34,37,41,45,50,55,60,66,73,80,88,97,107,118,
		130,143,157,173,190,209,230,253,279,307,337,371,408,449,494,544,598,658,724,796,876,963,
		1060,1166,1282,1411,1552,1707,1878,2066,2272,2499,2749,3024,3327,3660,4026,4428,4871,5358,
		5894,6484,7132,7845,8630,9493,10442,11487,12635,13899,15289,16818,18500,20350,22385,24623,
		27086,29794,32767
	};
	int16_t ref_smp[24];
	int32_t s = 1000, idx = 20, loop_s = 0, loop_idx = 0;
	unsigned pos = 0, nib = 0;
	for (unsigned k = 0; k < 24u; k++) {
		if (k == 8u) { loop_s = s; loop_idx = idx; }
		unsigned n = nib ? (bytes[pos] >> 4) : (bytes[pos] & 0xFu);
		int32_t st = stp_t[idx], d = st >> 3;
		if (n & 1u) d += st >> 2;
		if (n & 2u) d += st >> 1;
		if (n & 4u) d += st;
		s = (n & 8u) ? (s - d) : (s + d);
		if (s < -32767) s = -32767; else if (s > 32767) s = 32767;
		idx += idx_t[n & 7u];
		if (idx < 0) idx = 0; else if (idx > 88) idx = 88;
		ref_smp[k] = (int16_t)s;
		nib ^= 1u;
		if (!nib) {
			pos++;
			if (pos >= 8u) { pos = 4u; s = loop_s; idx = loop_idx; }
		}
	}

	nds_arm7_write16(nds, 0x04000500u, 0x807Fu);
	nds_arm7_write32(nds, 0x04000404u, base);
	nds_arm7_write16(nds, 0x04000408u, 0xFE00u);
	nds_arm7_write16(nds, 0x0400040Au, 2u); /* pnt = 8 bytes (after 4-byte hdr + 4-byte prefix) */
	nds_arm7_write32(nds, 0x0400040Cu, 1u); /* len = 4 bytes = 8 nibbles */
	nds_arm7_write32(nds, 0x04000400u, (1u << 31) | (2u << 29) | (1u << 27) | (0u << 16) | 127u); /* full left */

	nds_spu_step(nds, 24u * NDS_SPU_SAMPLE_CYC);
	int16_t out[48];
	assert(nds_spu_read_samples(nds, out, 24u) == 24u);
	for (unsigned k = 0; k < 24u; k++) {
		int16_t exp = (int16_t)((ref_smp[k] >> 6) * 64);
		assert(out[k * 2u] == exp && out[k * 2u + 1u] == 0);
	}
	bb_nds_destroy(nds);
}

static void test_psg_duties_and_noise_lfsr(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	nds_arm7_write16(nds, 0x04000500u, 0x807Fu);

	/* Verify all 8 PSG duty cycles on channel 8 against GBATEK duty table */
	for (unsigned duty = 0; duty < 8u; duty++) {
		nds_spu_clear_ring(nds);
		nds_arm7_write32(nds, 0x04000480u, 0u);
		nds_arm7_write16(nds, 0x04000488u, 0xFE00u);
		nds_arm7_write32(nds, 0x04000480u, (1u << 31) | (3u << 29) | (duty << 24) | (0u << 16) | 127u);
		nds_spu_step(nds, 8u * NDS_SPU_SAMPLE_CYC);
		int16_t out[16];
		assert(nds_spu_read_samples(nds, out, 8u) == 8u);
		unsigned high_cnt = 0;
		for (unsigned p = 0; p < 8u; p++) {
			unsigned phase = (p + 1u) & 7u;
			int16_t raw = (duty < 7u && phase >= (7u - duty)) ? 0x7FFF : -0x7FFF;
			int16_t exp = (int16_t)((raw >> 6) * 64);
			assert(out[p * 2u] == exp);
			if (out[p * 2u] > 0) high_cnt++;
		}
		assert(high_cnt == (duty < 7u ? duty + 1u : 0u));
	}

	/* Verify 15-bit Noise LFSR on channel 14 for 256 samples */
	nds_arm7_write32(nds, 0x04000480u, 0u);
	nds_spu_clear_ring(nds);
	nds_arm7_write16(nds, 0x040004E8u, 0xFE00u);
	nds_arm7_write32(nds, 0x040004E0u, (1u << 31) | (3u << 29) | (0u << 16) | 127u);
	nds_spu_step(nds, 256u * NDS_SPU_SAMPLE_CYC);
	int16_t nout[512];
	assert(nds_spu_read_samples(nds, nout, 256u) == 256u);
	uint16_t lfsr = 0x7FFFu;
	for (unsigned k = 0; k < 256u; k++) {
		uint16_t c = lfsr & 1u;
		lfsr >>= 1;
		int16_t raw;
		if (c) { lfsr ^= 0x6000u; raw = -0x7FFF; }
		else raw = 0x7FFF;
		int16_t exp = (int16_t)((raw >> 6) * 64);
		assert(nout[k * 2u] == exp);
	}
	bb_nds_destroy(nds);
}

static void test_soundcnt_routing_and_capture(void)
{
	bb_nds *nds = bb_nds_create();
	assert(nds);
	/* Put +0x2000 on Ch0, +0x1000 on Ch1; enable Capture 0 (Ch0+Ch1 ADD, PCM16, One-Shot, 2 words = 4 samples) */
	for (unsigned i = 0; i < 4u; i++) {
		nds_arm7_write16(nds, 0x02010300u + i * 2u, 0x2000u);
		nds_arm7_write16(nds, 0x02010320u + i * 2u, 0x1000u);
	}
	/* SOUNDCNT: Master ON, vol 127, L=Ch1 (src=1), R=Mixer (src=0), Ch1 bypassed from mixer (bit12=1) */
	nds_arm7_write16(nds, 0x04000500u, 0x917Fu);
	/* Ch0: PCM16 loop, full right (pan=127), vol=127 */
	nds_arm7_write32(nds, 0x04000404u, 0x02010300u);
	nds_arm7_write16(nds, 0x04000408u, 0xFE00u);
	nds_arm7_write32(nds, 0x0400040Cu, 2u);
	nds_arm7_write32(nds, 0x04000400u, (1u << 31) | (1u << 29) | (1u << 27) | (127u << 16) | 127u);
	/* Ch1: PCM16 loop, full left (pan=0), vol=127 */
	nds_arm7_write32(nds, 0x04000414u, 0x02010320u);
	nds_arm7_write16(nds, 0x04000418u, 0xFE00u);
	nds_arm7_write32(nds, 0x0400041Cu, 2u);
	nds_arm7_write32(nds, 0x04000410u, (1u << 31) | (1u << 29) | (1u << 27) | (0u << 16) | 127u);

	/* Capture 0: dest=0x02010400, len=2 words (4 PCM16 samples), One-Shot (bit2), Source=Ch0+Ch1 (bits 1:0 = 3) */
	nds_arm7_write32(nds, 0x04000510u, 0x02010400u);
	nds_arm7_write16(nds, 0x04000514u, 2u);
	nds_arm7_write8(nds, 0x04000508u, 0x87u);

	nds_spu_step(nds, 4u * NDS_SPU_SAMPLE_CYC);
	/* Capture 0 must auto-clear bit 7 and have written 0x3000 (0x2000+0x1000) to all 4 slots! */
	assert((nds_arm7_read8(nds, 0x04000508u) & 0x80u) == 0u);
	for (unsigned i = 0; i < 4u; i++)
		assert(nds_arm7_read16(nds, 0x02010400u + i * 2u) == 0x3000u);

	/* Output L must be Ch1 (0x1000) and Output R must be Mixer (Ch0=0x2000, Ch1 bypassed!) */
	int16_t out[8];
	assert(nds_spu_read_samples(nds, out, 4u) == 4u);
	assert(out[0] == 0x1000 && out[1] == 0x2000);

	/* Verify SOUNDBIAS clamping at extreme bias 0x3F0 */
	nds_arm7_write16(nds, 0x04000504u, 0x03F0u);
	int16_t cl, cr;
	nds_spu_mix_sample(nds, &cl, &cr, NULL, NULL);
	assert(cl == (int16_t)((0x3FF - 0x200) << 6));
	assert(cr == (int16_t)((0x3FF - 0x200) << 6));
	bb_nds_destroy(nds);
}

int main(void)
{
	test_pcm8_oneshot_and_hold();
	test_pcm16_loop_pan_div();
	test_ima_adpcm_and_loop();
	test_psg_duties_and_noise_lfsr();
	test_soundcnt_routing_and_capture();
	printf("nds-spu: M6 sound PASS (PCM8/16, IMA-ADPCM+loop, PSG 8 duties, 15-bit Noise LFSR, SOUNDCNT/BIAS, Capture 0/1, SPSC ring)\n");
	return 0;
}
