// Host regression test for PlayStation "Record audio" DSP capture bounds.
// Compiles the real platform/3ds/audio.c with ASan/UBSan against a fake NDSP
// that replicates libctru 2.7.0 ndspUpdateCapture() (160-frame unconditional
// memcpy before wrap) at 100%, 74% and 50% guest speed.
#define _GNU_SOURCE
#include <assert.h>
#include <math.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define TEST_TMPDIR_RMTREE
#include "../common/test_tmpdir.h"

#include "../common/fake_ndsp.h"

static long file_size_bytes(const char *name, u32 *first_word)
{
	FILE *f = fopen(fake_dev_path(name), "rb");
	assert(f != NULL);
	if (first_word) {
		*first_word = 0;
		(void)fread(first_word, sizeof(*first_word), 1, f);
	}
	assert(fseek(f, 0, SEEK_END) == 0);
	long sz = ftell(f);
	fclose(f);
	return sz;
}

static void run_speed_case(int speed_pct, int stretch, u32 expect_wraps)
{
	int16_t pcm[735 * 2];
	for (size_t i = 0; i < 735; i++) {
		pcm[i * 2] = (int16_t)(i & 0x7ff);
		pcm[i * 2 + 1] = (int16_t)-(int)(i & 0x7ff);
	}
	g_cfg.audio_stretch = stretch;
	fake_tick = 1000;
	fake_cap = NULL;
	fake_cap_blocks = 0;
	fake_cap_wraps = 0;

	assert(audio_init(44100.0));
	assert(audio_capture_start());
	assert(fake_cap != NULL);
	assert(fake_cap->nsamples == CAP_OUT_FRAMES);

	const double batch_wall_s = (735.0 / 44100.0) / (speed_pct / 100.0);
	double dsp_accum = 0.0;
	int steps = 0;
	while (capturing && steps < 10000) {
		fake_tick += (u64)(batch_wall_s * (double)SYSCLOCK_ARM11);
		fake_ndsp_advance(batch_wall_s, &dsp_accum);
		audio_write(pcm, 735);
		steps++;
	}
	assert(!capturing);
	assert(fake_cap == NULL);
	assert(fake_cap_wraps == expect_wraps);

	long core_sz = file_size_bytes("audio_core.raw", NULL);
	long played_sz = file_size_bytes("audio_played.raw", NULL);
	u32 dsp_first = 0;
	long dsp_sz = file_size_bytes("audio_dspout.raw", &dsp_first);

	assert(core_sz == (long)(CAP_FRAMES * 4));
	assert(played_sz >= (long)((CAP_FRAMES - 4096) * 4));
	assert(played_sz <= (long)(CAP_FRAMES * 4));

	u32 blocks_per_buf = CAP_OUT_FRAMES / FAKE_DSP_BLOCK;
	u32 expect_tail_blocks = fake_cap_blocks % blocks_per_buf;
	assert(dsp_sz == (long)(expect_tail_blocks * FAKE_DSP_BLOCK * 4));
	if (expect_tail_blocks > 0) {
		/* No wrap: buffer starts at block 0. After wrap: first blocks were
		 * overwritten cleanly starting at block (expect_wraps * blocks_per_buf). */
		u32 expect_first_block = expect_wraps * blocks_per_buf;
		assert(dsp_first == (expect_first_block << 16));
	}
	audio_exit();
}

int main(void)
{
	assert(test_mkdtemp(tmp_root, sizeof(tmp_root), "audio-capture") != NULL);
	/* 100% speed finishes at ~30.0 s (before the 34.998 s wrap boundary): no wrap. */
	run_speed_case(100, 1, 0);
	/* 74% speed (~40.54 s) and 50% speed (~60.0 s): DSP reaches the end at 34.998 s
	 * and wraps cleanly onto block 0 without writing past cap_out. */
	run_speed_case(74, 1, 1);
	run_speed_case(74, 0, 1);
	run_speed_case(50, 1, 1);
	assert(test_rmtree(tmp_root) == 0);
	puts("audio-capture bounds and wrap PASS (100% no-wrap, 74%/50% clean wrap)");
	return 0;
}
