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

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t s8;
typedef int16_t s16;
typedef int32_t s32;
typedef int64_t s64;
typedef int32_t Result;

#define CUR_PROCESS_HANDLE 0
#define R_FAILED(res) ((res) < 0)
#define SYSCLOCK_SOC   (16756991u)
#define SYSCLOCK_ARM11 (SYSCLOCK_SOC * 16ULL)
#define CPU_TICKS_PER_MSEC (SYSCLOCK_ARM11 / 1000.0)
#define FAKE_DSP_RATE  (SYSCLOCK_SOC / 512.0)
#define FAKE_DSP_BLOCK 160u

enum { NDSP_OUTPUT_STEREO = 1 };
enum { NDSP_INTERP_POLYPHASE = 0 };
enum { NDSP_FORMAT_STEREO_PCM16 = 6 };
enum {
	NDSP_WBUF_FREE = 0,
	NDSP_WBUF_QUEUED = 1,
	NDSP_WBUF_PLAYING = 2,
	NDSP_WBUF_DONE = 3,
};

typedef struct tag_ndspWaveBuf {
	union {
		s8 *data_pcm8;
		s16 *data_pcm16;
		u8 *data_adpcm;
		const void *data_vaddr;
	};
	u32 nsamples;
	void *adpcm_data;
	u32 offset;
	bool looping;
	u8 status;
	u16 sequence_id;
	struct tag_ndspWaveBuf *next;
} ndspWaveBuf;

static struct { int audio_stretch; } g_cfg = { .audio_stretch = 1 };
static bool sw_csnd, sw_stats, sw_prof;

static char tmp_root[256];
static char dev_path_buf[320];
static const char *fake_dev_path(const char *name)
{
	int n = snprintf(dev_path_buf, sizeof(dev_path_buf), "%s/%s", tmp_root, name);
	assert(n > 0 && (size_t)n < sizeof(dev_path_buf));
	return dev_path_buf;
}
#define BBP_DEV_FILE(name) fake_dev_path(name)

static void log_printf(const char *fmt, ...) { (void)fmt; }
static bool log_linked(void) { return false; }
static bool statsview_collecting(void) { return false; }

static bool csnd_acquire(void) { return false; }
static void csnd_release(void) {}
static int csnd_channel(int i) { (void)i; return -1; }
static double csnd_real_rate(u32 r) { return (double)r; }
static void csnd_setup(int c, bool l, u32 r, float v, float p, void *b, u32 s)
{ (void)c; (void)l; (void)r; (void)v; (void)p; (void)b; (void)s; }
static Result csndExecCmds(bool direct) { (void)direct; return 0; }
static void CSND_SetPlayState(int c, int s) { (void)c; (void)s; }
static void GSPGPU_FlushDataCache(const void *p, u32 n) { (void)p; (void)n; }
static void DSP_FlushDataCache(const void *p, u32 n) { (void)p; (void)n; }
static void svcStoreProcessDataCache(u32 h, u32 p, u32 n) { (void)h; (void)p; (void)n; }
static void *linearAlloc(size_t n) { return malloc(n); }
static void linearFree(void *p) { free(p); }

static u64 fake_tick;
static u64 svcGetSystemTick(void) { return fake_tick; }

static ndspWaveBuf *fake_cap;
static u32 fake_cap_blocks;
static u32 fake_cap_wraps;
static ndspWaveBuf *fake_q[32];
static u32 fake_q_head, fake_q_tail;
static double fake_play_pos;

static Result ndspInit(void) { fake_q_head = fake_q_tail = 0; fake_play_pos = 0; return 0; }
static void ndspExit(void) { fake_cap = NULL; }
static void ndspSetOutputMode(int m) { (void)m; }
static void ndspChnReset(int c) { (void)c; }
static void ndspChnSetInterp(int c, int t) { (void)c; (void)t; }
static void ndspChnSetRate(int c, float r) { (void)c; (void)r; }
static void ndspChnSetFormat(int c, u16 f) { (void)c; (void)f; }
static void ndspChnSetMix(int c, float m[12]) { (void)c; (void)m; }
static void ndspChnSetPaused(int c, bool p) { (void)c; (void)p; }
static void ndspChnWaveBufClear(int c)
{
	(void)c;
	while (fake_q_head != fake_q_tail) {
		fake_q[fake_q_head % 32]->status = NDSP_WBUF_DONE;
		fake_q_head++;
	}
	fake_play_pos = 0;
}
static void ndspChnWaveBufAdd(int c, ndspWaveBuf *buf)
{
	(void)c;
	buf->status = (fake_q_head == fake_q_tail) ? NDSP_WBUF_PLAYING : NDSP_WBUF_QUEUED;
	fake_q[fake_q_tail % 32] = buf;
	fake_q_tail++;
}
static bool ndspChnIsPlaying(int c) { (void)c; return fake_q_head != fake_q_tail; }
static u32 ndspChnGetSamplePos(int c) { (void)c; return (u32)fake_play_pos; }
static void ndspSetCapture(ndspWaveBuf *cap) { fake_cap = cap; }

#include "audio_resample.h"
#include "audio_tsm.h"
#include "../../platform/3ds/audio.c"

static void fake_ndsp_capture_block(u32 block_idx)
{
	if (!fake_cap)
		return;
	u32 block[FAKE_DSP_BLOCK];
	for (u32 i = 0; i < FAKE_DSP_BLOCK; i++)
		block[i] = (block_idx << 16) | i;
	/* Exact libctru 2.7.0 libctru/source/ndsp/ndsp.c:227-230 behavior:
	 * unconditionally copies 160 stereo frames (640 bytes) before wrap check. */
	memcpy((u8 *)fake_cap->data_pcm16 + (size_t)fake_cap->offset * 4, block, FAKE_DSP_BLOCK * 4);
	fake_cap->offset += FAKE_DSP_BLOCK;
	if (fake_cap->offset >= fake_cap->nsamples) {
		fake_cap->offset = 0;
		fake_cap_wraps++;
	}
	fake_cap_blocks++;
}

static void fake_ndsp_advance(double dt_sec, double *dsp_accum)
{
	double play_frames = dt_sec * 44100.0;
	while (fake_q_head != fake_q_tail && play_frames > 0.0) {
		ndspWaveBuf *b = fake_q[fake_q_head % 32];
		b->status = NDSP_WBUF_PLAYING;
		double rem = (double)b->nsamples - fake_play_pos;
		if (play_frames >= rem) {
			play_frames -= rem;
			b->status = NDSP_WBUF_DONE;
			fake_q_head++;
			fake_play_pos = 0.0;
		} else {
			fake_play_pos += play_frames;
			play_frames = 0.0;
		}
	}
	*dsp_accum += dt_sec * FAKE_DSP_RATE;
	while (*dsp_accum >= (double)FAKE_DSP_BLOCK) {
		*dsp_accum -= (double)FAKE_DSP_BLOCK;
		fake_ndsp_capture_block(fake_cap_blocks);
	}
}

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
