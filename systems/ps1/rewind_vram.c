// GPUfreeze still writes CPU VRAM into the usual stream. A completed GPU
// copy supplies only the tiles that CPU VRAM did not have at that boundary.
#include <stdlib.h>
#include <string.h>
#include <citro3d.h>
#include "cold_code.h"
#include "statefile.h"
#include "movie.h"
#include "rewind_vram.h"
#include "../../core/plugins/gpu_pica/gpu_pica.h"
#include "../../core/plugins/gpu_pica/gpu_pica_debug.h"
#include "../../core/plugins/gpu_pica/pica_drawn_state.h"

extern C3D_Tex pica_vram_target;
extern void renderer_flush_queues(void);
void pica_readback_all_sync(void);

BB_LATE_BSS static rewind_vram *capturing;

#if defined(__3DS__) || defined(BB_REWIND_VRAM_TEST)
#ifdef __3DS__
#include "platform_video.h"
#else
void video_hold(void);
bool video_gpu_wait_readers(void);
#endif
#include "video_close.h"

BB_LATE_BSS static rewind_vram *staging;

BB_FRONTEND_COLD PS1_REWIND_CONTROL rewind_vram *rewind_vram_alloc(void)
{
	rewind_vram_free(staging);
	if (staging)
		return NULL;   // previous GPU ownership could not be retired
	rewind_vram *c = calloc(1, sizeof(*c));
	if (!c)
		return NULL;
	c->tiles = linearAlloc(REWIND_VRAM_BYTES);
	if (!c->tiles || GSPGPU_FlushDataCache(c->tiles, REWIND_VRAM_BYTES) < 0) {
		if (c->tiles)
			linearFree(c->tiles);
		free(c);
		return NULL;
	}
	return staging = c;
}

BB_FRONTEND_COLD bool rewind_vram_pending(const rewind_vram *c)
{
	return c && __atomic_load_n(&c->status, __ATOMIC_ACQUIRE) == VIDEO_COPY_PENDING;
}

BB_FRONTEND_COLD PS1_REWIND_CONTROL static void retire_on_renderer(void *data)
{
	const rewind_vram *c = data;
	if (!rewind_vram_pending(c))
		return;
	if (video_gpu_accepting())
		video_hold();
	while (rewind_vram_pending(c)) {
		// A long GPU frame can outlast the shutdown helper's 80 ms wait.
		// Keep waiting while the GPU can make progress.
		if (video_gpu_wait_readers() || !video_gpu_accepting())
			break;
	}
}

BB_FRONTEND_COLD PS1_REWIND_CONTROL bool rewind_vram_submit(rewind_vram *c)
{
	if (rewind_vram_pending(c) &&
	    (!pica_thread_call || !pica_thread_call(retire_on_renderer, c)))
		retire_on_renderer(c);
	return !rewind_vram_pending(c);
}

BB_FRONTEND_COLD PS1_REWIND_CONTROL void rewind_vram_free(rewind_vram *c)
{
	if (!c || !rewind_vram_submit(c))
		return;   // the queue may still write to it
	linearFree(c->tiles);
	free(c);
	staging = NULL;
}
#endif

BB_FRONTEND_COLD void rewind_vram_begin(rewind_vram *capture)
{
	if (capture)
		capture->status = VIDEO_COPY_IDLE;
	capturing = capture;
}

BB_FRONTEND_COLD void rewind_vram_end(void)
{
	capturing = NULL;
}

static bool renderer_has_debt(const rewind_vram *c)
{
	if (c->coarse) {
		uint16_t bits = 0;
		for (unsigned y = 0; y < 32; ++y)
			bits |= c->debt.blocks[y];
		return bits != 0;
	}
	uint32_t bits = 0;
	for (unsigned y = 0; y < 64; ++y)
		for (unsigned i = 0; i < 4; ++i)
			bits |= c->debt.tiles[y][i];
	return bits != 0;
}

BB_FRONTEND_COLD static void capture_on_renderer(void *data)
{
	rewind_vram *c = data;
#if defined(__3DS__) || defined(BB_REWIND_VRAM_TEST)
	if (!video_gpu_accepting()) {
		__atomic_store_n(&c->status, VIDEO_COPY_CANCELLED, __ATOMIC_RELEASE);
		return;
	}
#endif
	if (pica_pending_uploads && pica_open_frame)
		pica_open_frame();
	c->coarse = (pica_debug & PICA_DEBUG_RTT_OLD) ||
		(!pica_rtt_detected && !(pica_debug & PICA_DEBUG_RTT_NEW));
	if (c->coarse)
		memcpy(c->debt.blocks, pica_drawn_blocks, sizeof(c->debt.blocks));
	else
		memcpy(c->debt.tiles, pica_drawn_tiles, sizeof(c->debt.tiles));
	if (!renderer_has_debt(c))
		return;
	if (pica_open_frame)
		pica_open_frame();
	renderer_flush_queues();
	if (!video_gpu_snapshot_copy(c->tiles, pica_vram_target.data, REWIND_VRAM_BYTES, &c->status))
		pica_readback_all_sync();
}

BB_FRONTEND_COLD void __wrap_pica_readback_all(void)
{
	movie_before_readback();
	rewind_vram *c = capturing;
	if (!c || !c->tiles || !pica_vram_target.data || (pica_debug & PICA_DEBUG_FLIP_READBACK)) {
		pica_readback_all_sync();
		return;
	}
	if (!pica_thread_call || !pica_thread_call(capture_on_renderer, c))
		capture_on_renderer(c);
}

static void untile(void *dst, const uint16_t *src)
{
	BB_LATE_CONST static const uint8_t row[8] = {0, 2, 8, 10, 32, 34, 40, 42};
	BB_LATE_CONST static const uint8_t pair[4] = {0, 4, 16, 20};
	uint8_t *out = dst;
	for (unsigned y = 0; y < 8; ++y) {
		for (unsigned x = 0; x < 4; ++x) {
			// Each adjacent pair is also adjacent inside the Morton tile.
			uint32_t p;
			memcpy(&p, src + row[y] + pair[x], sizeof(p));
			uint32_t value = ((p >> 11) & 0x001f001fu) | ((p >> 1) & 0x03e003e0u) |
				((p << 9) & 0x7c007c00u) | ((p & 0x00010001u) << 15);
			memcpy(out + x * 4, &value, sizeof(value));
		}
		out += 1024 * 2;
	}
}

BB_FRONTEND_COLD bool rewind_vram_finish(const rewind_vram *c, void *state)
{
	if (!c)
		return true;
	video_gpu_copy_status status = __atomic_load_n(&c->status, __ATOMIC_ACQUIRE);
	if (status == VIDEO_COPY_IDLE)
		return true;
	if (status != VIDEO_COPY_READY || GSPGPU_InvalidateDataCache(c->tiles, REWIND_VRAM_BYTES) < 0)
		return false;
	uint8_t *vram = (uint8_t *)state + state_vram_offset();
	for (unsigned y = 0; y < 64; ++y) {
		for (unsigned i = 0; i < 4; ++i) {
			uint32_t bits;
			if (c->coarse) {
				unsigned block = c->debt.blocks[y >> 1] >> (i * 4);
				bits = ((block & 1) ? 0xffu : 0) | ((block & 2) ? 0xff00u : 0) |
					((block & 4) ? 0xff0000u : 0) | ((block & 8) ? 0xff000000u : 0);
			} else
				bits = c->debt.tiles[y][i];
			while (bits) {
				unsigned x = i * 32 + __builtin_ctz(bits);
				bits &= bits - 1;
				untile(vram + (y * 8 * 1024 + x * 8) * 2, c->tiles + (y * 128 + x) * 64);
			}
		}
	}
	return true;
}
