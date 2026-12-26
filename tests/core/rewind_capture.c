// The real app state stream, PICA freeze and rewind capture with a simulated
// queue. Patterned CPU VRAM and tiled GPU pixels make every debt bit observable.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "libretro.h"
#include "libpcsxcore/r3000a.h"
#include "plugins/gpu_pica/gpu_pica.h"
#include "plugins/gpu_pica/gpu_pica_debug.h"
#include "plugins/gpu_pica/pica_drawn_state.h"
#include "statefile.h"
#include "rewind_vram.h"
#include "../common/ps1_init_reports.h"

extern C3D_Tex pica_vram_target;
void renderer_update_caches(int x, int y, int w, int h, int state_changed);
extern unsigned char gpu[];
void renderer_flush_queues(void);
void log_printf(const char *fmt, ...) { (void)fmt; }
void log_soon(void) {}
void video_game_end(void) {}
// A movie's waiting uploads get their chance before every readback (movie.c).
static unsigned movie_calls;
void movie_before_readback(void) { ++movie_calls; }

static struct {
	void *dst;
	const void *src;
	video_gpu_copy_status *status;
} queued;
static bool reject_copy;
static unsigned copy_requests, frame_opens;
static bool on_renderer, gpu_right = true, lose_right;
static unsigned waits, hold_calls;
static rewind_vram *retiring;

bool aptShouldClose(void) { return false; }
bool gspHasGpuRight(void) { return gpu_right; }
void video_hold(void) { assert(on_renderer); ++hold_calls; }
bool video_gpu_wait_readers(void)
{
	assert(on_renderer);
	++waits;
	if (lose_right) {
		gpu_right = false;
		return false;
	}
	if (waits <= 2)
		return false;   // two timeouts while the GPU retains ownership
	retiring->status = VIDEO_COPY_READY;
	return true;
}

static int call_renderer(void (*call)(void *), void *data)
{
	if (on_renderer)
		return 0;
	on_renderer = true;
	call(data);
	on_renderer = false;
	return 1;
}

static void open_frame(void)
{
	++frame_opens;
	pica_frame_started();
}

static void test_retirement(void)
{
	rewind_vram c = {.status = VIDEO_COPY_PENDING};
	pica_thread_call = call_renderer;
	retiring = &c;
	assert(rewind_vram_submit(&c));
	assert(waits == 3 && hold_calls == 1 && c.status == VIDEO_COPY_READY);
	c.status = VIDEO_COPY_PENDING;
	lose_right = true;
	assert(!rewind_vram_submit(&c));
	assert(waits == 4 && hold_calls == 2 && rewind_vram_pending(&c));
	gpu_right = true;
	pica_thread_call = NULL;
	retiring = NULL;
}

bool video_gpu_snapshot_copy(void *dst, const void *src, unsigned size, video_gpu_copy_status *status)
{
	assert(size == REWIND_VRAM_BYTES && !queued.status);
	++copy_requests;
	if (reject_copy)
		return false;
	queued.dst = dst;
	queued.src = src;
	queued.status = status;
	*status = VIDEO_COPY_PENDING;
	return true;
}

static void complete_copy(video_gpu_copy_status status)
{
	assert(queued.status);
	if (status == VIDEO_COPY_READY)
		memcpy(queued.dst, queued.src, REWIND_VRAM_BYTES);
	*queued.status = status;
	queued.status = NULL;
}

static void normalize(unsigned char *state, size_t size)
{
	// SaveState increments this each time. The trailer has the save time and ID.
	const size_t count = 32 + 4 + sizeof(boolean) + 128 * 96 * 3 + 0x200000 + 0x80000 + 0xf024;
	memset(state + count, 0, 4);
	state_trailer_t trailer;
	assert(state_trailer_read(state, size, NULL, &trailer));
	trailer.saved = trailer.id = 0;
	memcpy(state + size - sizeof(trailer), &trailer, sizeof(trailer));
}

static unsigned digest(const void *data, size_t size)
{
	return state_crc32(data, size, 0);
}

static void pattern(unsigned point)
{
	uint16_t *software;
	memcpy(&software, gpu + 16 * sizeof(uint32_t), sizeof(software));
	assert(software && pica_vram_target.data);
	uint16_t *native = pica_vram_target.data;
	for (unsigned i = 0; i < REWIND_VRAM_BYTES / 2; ++i) {
		software[i] = (uint16_t)(i * 31 + point);
		native[i] = (uint16_t)(i * 131 + point * 1237 + (i >> 10));
	}
	pica_debug = point & 1 ? PICA_DEBUG_RTT_OLD : PICA_DEBUG_RTT_NEW;
	uint16_t *blocks = pica_drawn_blocks;
	uint32_t *tiles = &pica_drawn_tiles[0][0];
	memset(blocks, 0, sizeof(pica_drawn_blocks));
	memset(tiles, 0, sizeof(pica_drawn_tiles));
	for (unsigned i = 0; i < 32; ++i) {
		blocks[i] = (i + point) % 3 ? 0 : (1u << ((i + point) % 16));
		tiles[i * 8 + (i + point) % 8] = 0x80000001u | (1u << ((i * 5 + point) % 32));
	}
}

static unsigned restored_digest(unsigned char *saved, unsigned char *again, size_t size)
{
	assert(retro_unserialize(saved, size));
	assert(retro_serialize(again, size));
	normalize(again, size);
	return digest(again, size);
}

static void test_fallbacks(rewind_vram *c, unsigned char *fast, unsigned char *old, size_t size)
{
	for (unsigned flip = 0; flip < 2; ++flip) {
		pattern(12);
		if (flip)
			pica_debug |= PICA_DEBUG_FLIP_READBACK;
		reject_copy = true;
		unsigned before = copy_requests;
		rewind_vram_begin(c);
		assert(retro_serialize(fast, size));
		rewind_vram_end();
		assert(copy_requests == before + !flip && !queued.status);
		assert(c->status == VIDEO_COPY_IDLE && rewind_vram_finish(c, fast));
		pattern(12);
		if (flip)
			pica_debug |= PICA_DEBUG_FLIP_READBACK;
		assert(retro_serialize(old, size));
		normalize(fast, size);
		normalize(old, size);
		assert(!memcmp(fast, old, size));
	}
	reject_copy = false;
	pica_debug = PICA_DEBUG_RTT_NEW;

	// With no GPU debt, queued CPU uploads still need a frame opened.
	pica_frame_ended();
	pica_open_frame = open_frame;
	memset(pica_drawn_tiles, 0, sizeof(pica_drawn_tiles));
	renderer_update_caches(0, 0, 16, 8, 0);
	assert(pica_pending_uploads > 0);
	unsigned before = copy_requests;
	gpu_right = false;
	rewind_vram_begin(c);
	assert(retro_serialize(fast, size));
	rewind_vram_end();
	assert(c->status == VIDEO_COPY_CANCELLED && !frame_opens && pica_pending_uploads > 0);
	gpu_right = true;
	rewind_vram_begin(c);
	assert(retro_serialize(fast, size));
	rewind_vram_end();
	assert(frame_opens == 1 && pica_pending_uploads == 0 && copy_requests == before);
	pica_open_frame = NULL;
	pica_frame_ended();
}

void dynarec_microtest(void)
{
	static const unsigned shader;
	assert(pica_init(&shader, sizeof(shader)) && pica_game_begin(false));
	state_stream_install();
	size_t size = retro_serialize_size();
	unsigned char *old = malloc(size), *aligned = malloc(size + 3), *again = malloc(size);
	rewind_vram c = {.tiles = malloc(REWIND_VRAM_BYTES)};
	assert(old && aligned && again && c.tiles);
	unsigned char *fast = aligned + 3;
	unsigned combined = 0;
	for (unsigned point = 0; point < 32; ++point) {
		pica_frame_started();
		retro_run();
		renderer_flush_queues();
		pattern(point);
		rewind_vram_begin(&c);
		assert(retro_serialize(fast, size));
		rewind_vram_end();
		assert(c.status == VIDEO_COPY_PENDING && !rewind_vram_finish(&c, fast));
		complete_copy(VIDEO_COPY_READY);
		assert(retro_serialize(old, size));
		pica_frame_ended();
		// Writes after the transfer and before the worker runs must be invisible.
		memset(pica_vram_target.data, 0xb7, REWIND_VRAM_BYTES);
		assert(rewind_vram_finish(&c, fast));
		normalize(old, size);
		normalize(fast, size);
		assert(!memcmp(old, fast, size));
		memmove(aligned, fast, size);   // rewind_step aligns the stream at restore
		unsigned legacy = restored_digest(old, again, size);
		unsigned current = restored_digest(aligned, again, size);
		assert(legacy == current);
		combined = (combined << 1 | combined >> 31) ^ current;
	}

	pattern(89);
	rewind_vram_begin(&c);
	assert(retro_serialize(fast, size));
	rewind_vram_end();
	complete_copy(VIDEO_COPY_CANCELLED);
	assert(!rewind_vram_finish(&c, fast));
	test_retirement();
	test_fallbacks(&c, fast, old, size);
	free(c.tiles);
	free(again);
	free(aligned);
	free(old);
	puts("PASS: renderer-owned wait retries timeouts, and pending uploads and readback fallbacks preserve capture");
	printf("PASS: 32 complete rewind states and restore hashes match legacy readback (%08x)\n", combined);
	assert(movie_calls);
}
