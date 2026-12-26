// Movies on the GPU renderer (docs/building.md).
//
// A 24-bit picture is shown from software VRAM; the GPU renderer cannot
// display one. What the renderer does for ordinary pictures is then wasted:
//
// 1. Every strip a movie uploads was converted to the renderer's format and
//    copied into its render target, 20 strips a picture, more work than
//    drawing the picture on the screen. Nothing reads that copy before the
//    game draws again or leaves the 24-bit mode, so the rectangles only
//    wait: "software VRAM is newer than the render target in these places".
//    Strips next to each other join into one rectangle, and the next picture
//    in the same buffer adds nothing. They are handed over
//    (renderer_update_caches, as before) ahead of everything that uses the
//    render target or what the renderer knows about VRAM: a drawing command,
//    the end of the 24-bit mode, a VRAM copy, and a readback while GPU drawing
//    overlaps a waiting rectangle (it would put the older pixels back).
// 2. Black bars around the picture (Final Fantasy VII draws three rectangles
//    per picture) were drawn by the GPU and read back at once, with a wait.
//    Software VRAM takes them directly.
// 3. The display is refreshed whenever anything was uploaded, also into the
//    buffer that is not on the screen: Final Fantasy VII converted every
//    third picture twice. While nothing touches the shown rows, the picture
//    on the screen stays.
// 4. The top screen was composed again at every refresh, although most
//    movies have 15 pictures a second. It now is when a picture arrives.
//
// The core keeps its code: gpulib's calls come here through --wrap in the
// core's partial link, like uploadskip.c. 1 and 2 without the GPU thread only
// (the Old 3DS): the order of these calls is the renderer's order there.
// Nothing waits any more when that thread starts, and its calls pass straight
// through: all of this belongs to the emulation thread.
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include "../../core/plugins/gpulib/gpu.h"
#include "../../core/plugins/gpulib/gpu_timing.h"
#include "../../core/frontend/plugin_lib.h"
#undef noinline   // the core's macro; cold_code.h spells the attribute
#include "cold_code.h"
#include "movie.h"
#include "pica_drawn.h"

BB_MENU_OBJECT;   // in the gap room: a few calls a frame, nothing measured moves

void pica_settle_rect(int x, int y, int w, int h);
void pica_readback_rect(int x, int y, int w, int h);
void pica_prepare_cpu_scanout(int offset, int w, int h);
int pica_vram_copy(int sx, int sy, int dx, int dy, int w, int h, unsigned mask);

typedef struct { int16_t x, y, w, h; } area;
#define AREAS 16

// Everything but three words is on the heap (late zeroed room is short):
// made with the first game, kept until the app ends.
static struct movie {
	area held[AREAS];
	// The 24-bit picture on the screen: where it was converted from
	struct field {
		const void *vram;
		int offset, x, y, w, h;
	} shown;
	area shown_rows;         // the VRAM it covers
	int place[7];            // on the screen, at the last present
	struct rearmed_cbs cbs;
	const struct rearmed_cbs *next;
} *movie;
static int nheld;
static bool shown_valid;     // nothing in shown_rows changed since

static bool touch(const area *a, const area *b)
{
	return a->x < b->x + b->w && a->x + a->w > b->x && a->y < b->y + b->h && a->y + a->h > b->y;
}

static void vram_changed(area r)
{
	if (shown_valid && touch(&r, &movie->shown_rows))
		shown_valid = false;
}

static void send_held(void)
{
	int n = nheld;
	nheld = 0;
	for (int i = 0; i < n; i++)
		renderer_update_caches(movie->held[i].x, movie->held[i].y, movie->held[i].w, movie->held[i].h, 0);
}

static bool inside(const area *in, const area *out)
{
	return in->x >= out->x && in->y >= out->y &&
		in->x + in->w <= out->x + out->w && in->y + in->h <= out->y + out->h;
}

// Joins b into a when the two together are exactly one rectangle: a larger
// one could cover pixels the GPU drew.
static bool join(area *a, const area *b)
{
	if (inside(b, a))
		return true;
	if (inside(a, b)) {
		*a = *b;
		return true;
	}
	if (a->y == b->y && a->h == b->h && b->x <= a->x + a->w && a->x <= b->x + b->w) {
		int x0 = a->x < b->x ? a->x : b->x;
		int x1 = a->x + a->w > b->x + b->w ? a->x + a->w : b->x + b->w;
		a->x = x0;
		a->w = x1 - x0;
		return true;
	}
	if (a->x == b->x && a->w == b->w && b->y <= a->y + a->h && a->y <= b->y + b->h) {
		int y0 = a->y < b->y ? a->y : b->y;
		int y1 = a->y + a->h > b->y + b->h ? a->y + a->h : b->y + b->h;
		a->y = y0;
		a->h = y1 - y0;
		return true;
	}
	return false;
}

static void hold(area r)
{
	for (int i = 0; i < nheld; )
		if (join(&movie->held[i], &r)) {   // it may now reach another one
			r = movie->held[i];
			movie->held[i] = movie->held[--nheld];
			i = 0;
		} else
			i++;
	if (nheld == AREAS)
		send_held();
	movie->held[nheld++] = r;
}

// A 24-bit picture is on, and the renderer works on this thread
static bool movie_alone(void)
{
	return !gpu.async && !pica_thread_call && movie && (gpu.status & PSX_GPU_STATUS_RGB24) && !(pica_debug & MOVIE_OFF);
}

bool movie_no_snapshot(int x, int y, int w, int h)
{
	return movie_alone() || gpu_newer(x, y, w, h);
}

void movie_update_caches(int x, int y, int w, int h, int state_changed)
{
	if (!gpu.vram)
		return;   // gpulib closes the last game's transfer: this one has no VRAM yet
	if (gpu.async) {   // maybe the GPU thread: nothing here is its own
		renderer_update_caches(x, y, w, h, state_changed);
		return;
	}
	if (x + w > 1024 || y + h > 512)
		shown_valid = false;   // continues at the other edge
	vram_changed((area){ x, y, w, h });
	if (movie_alone() && !state_changed && w > 0 && h > 0 && x + w <= 1024 && y + h <= 512) {
		hold((area){ x, y, w, h });
		return;
	}
	if (nheld)
		send_held();
	renderer_update_caches(x, y, w, h, state_changed);
}

static int sext11(uint32_t v) { return (int32_t)(v << 21) >> 21; }

// The place of an opaque untextured rectangle, clipped to the drawing area
// (regs: E3 to E5 as they are at that command). False: nothing visible.
static bool bar_area(const uint32_t *cmd, const uint32_t *regs, area *out)
{
	int x = sext11(sext11(cmd[1]) + sext11(regs[5]));
	int y = sext11(sext11(cmd[1] >> 16) + sext11(regs[5] >> 11));
	int x1 = x + (cmd[2] & 0x3ff), y1 = y + ((cmd[2] >> 16) & 0x1ff);
	int cx0 = regs[3] & 0x3ff, cy0 = (regs[3] >> 10) & 0x1ff;
	int cx1 = (regs[4] & 0x3ff) + 1, cy1 = ((regs[4] >> 10) & 0x1ff) + 1;
	if (x < cx0) x = cx0;
	if (y < cy0) y = cy0;
	if (x1 > cx1) x1 = cx1;
	if (y1 > cy1) y1 = cy1;
	*out = (area){ x, y, x1 - x, y1 - y };
	return x < x1 && y < y1;
}

// A black bar straight into software VRAM. False: the renderer has to draw
// it (it drew there before, so its copy of those pixels is the newer one).
static bool black_bar(const area *r)
{
	pica_settle_rect(r->x, r->y, r->w, r->h);   // older clears go first
	if (gpu_newer(r->x, r->y, r->w, r->h))
		return false;
	bool changed = false;
	for (int row = r->y; row < r->y + r->h; row++) {
		uint16_t *p = gpu.vram + row * 1024 + r->x;
		int i = 0;
		while (i < r->w && !p[i])
			i++;
		if (i < r->w) {
			memset(p + i, 0, (r->w - i) * 2);
			changed = true;
		}
	}
	if (changed)   // the same bars again every picture: nothing to show or send
		movie_update_caches(r->x, r->y, r->w, r->h, 0);
	return true;
}

// A command list during a movie: drawing settings and black bars are done
// with software VRAM alone. Returns the words handled; the renderer gets the
// rest, after the waiting rectangles.
static int movie_list(uint32_t *list, int len, uint32_t *regs, int *sum, int *last_cycles, int *last_cmd)
{
	int done = 0;
	for (int i = 0; i < len; ) {
		uint32_t cmd = list[i] >> 24;
		if (cmd == 0 || (cmd >= 0xe1 && cmd <= 0xe6)) {
			i++;
			continue;
		}
		if ((cmd & 0xfe) != 0x60 || i + 3 > len || (list[i] & 0xffffff))
			break;
		if (i > done) {   // the settings before it
			int n = renderer_do_cmd_list(list + done, i - done, regs, sum, last_cycles, last_cmd);
			done += n;
			if (done != i)
				return done;   // the renderer stopped: gpulib calls again
		}
		area r;
		if ((regs[6] & 3) || (bar_area(list + i, regs, &r) && !black_bar(&r)))
			break;
		gput_sum(*sum, *last_cycles, gput_sprite(list[i + 2] & 0x3ff, (list[i + 2] >> 16) & 0x1ff));
		*last_cmd = cmd;
		i = done = i + 3;
	}
	return done;
}

static bool only_settings(const uint32_t *list, int len)
{
	for (int i = 0; i < len; i++) {
		uint32_t cmd = list[i] >> 24;
		if (cmd && (cmd < 0xe1 || cmd > 0xe6))
			return false;
	}
	return true;
}

// (Not while a skip is on: the renderer then returns after some E3 commands,
// for gpulib to decide again whether the rest is drawn.)
static __attribute__((__noinline__)) int list_in_movie(uint32_t *list, int len, uint32_t *regs, int *sum, int *last_cycles, int *last_cmd)
{
	int done = movie_alone() && !gpu.frameskip.active ? movie_list(list, len, regs, sum, last_cycles, last_cmd) : 0;
	if (done && done == len)
		return done;
	if (!only_settings(list + done, len - done)) {
		shown_valid = false;
		send_held();
	}
	return done + renderer_do_cmd_list(list + done, len - done, regs, sum, last_cycles, last_cmd);
}

int __wrap_renderer_do_cmd_list(uint32_t *list, int len, uint32_t *regs, int *sum, int *last_cycles, int *last_cmd)
{
	if (!gpu.async && __builtin_expect(nheld | shown_valid, 0))
		return list_in_movie(list, len, regs, sum, last_cycles, last_cmd);
	return renderer_do_cmd_list(list, len, regs, sum, last_cycles, last_cmd);
}

void movie_before_readback(void)
{
	for (int i = 0; i < nheld; i++)
		if (gpu_newer(movie->held[i].x, movie->held[i].y, movie->held[i].w, movie->held[i].h)) {
			send_held();
			return;
		}
}

void __wrap_pica_readback_rect(int x, int y, int w, int h)
{
	if (nheld)
		movie_before_readback();
	pica_readback_rect(x, y, w, h);
}

void __wrap_pica_prepare_cpu_scanout(int offset, int w, int h)
{
	if (nheld)
		movie_before_readback();
	pica_prepare_cpu_scanout(offset, w, h);
}

int __wrap_pica_vram_copy(int sx, int sy, int dx, int dy, int w, int h, unsigned mask)
{
	shown_valid = false;
	if (nheld)
		send_held();
	return pica_vram_copy(sx, sy, dx, dy, w, h, mask);
}

// The display's mode or place changed. After the 24-bit mode the renderer's
// picture is the one to show, at once: the pause menu, a state's thumbnail
// and Rewind can look at it before the game's next flip.
void __wrap_renderer_notify_screen_change(const struct psx_gpu_screen *screen)
{
	if (!gpu.async && !(gpu.status & PSX_GPU_STATUS_RGB24)) {
		shown_valid = false;
		if (nheld)
			send_held();
	}
	renderer_notify_screen_change(screen);
}

// ------------------------------------------------------------------ the picture on the screen

static void movie_flip(const void *vram, int offset, int rgb24, int x, int y, int w, int h, int dims_changed)
{
	struct field f = { vram, offset, x, y, w, h };
	// a transfer in progress writes rows and tells nobody before its end
	bool writing = gpu.dma.h && !gpu.dma.is_read;
	if (shown_valid && !writing && vram && rgb24 && !dims_changed && !memcmp(&f, &movie->shown, sizeof(f))) {
		pl_rearmed_cbs.flip_cnt++;   // counted as before
		return;
	}
	movie->next->pl_vout_flip(vram, offset, rgb24, x, y, w, h, dims_changed);
	int x0 = (offset & 2047) >> 1, y0 = offset >> 11, halfwords = (w * 3 + (offset & 1) + 1) >> 1;
	shown_valid = vram && rgb24 && !writing && w > 0 && h > 0 && y0 + h <= 512 && x0 + halfwords <= 1024 &&
		!gpu.async && !pica_thread_call && !(pica_debug & MOVIE_OFF);
	movie->shown = f;
	movie->shown_rows = (area){ x0, y0, halfwords, h };
}

static void movie_set_mode(int w, int h, int raw_w, int raw_h, int bpp)
{
	shown_valid = false;
	movie->next->pl_vout_set_mode(w, h, raw_w, raw_h, bpp);
}

// A game starts or its settings change; the GPU thread is started after this
void __wrap_vout_set_config(const struct rearmed_cbs *cbs)
{
	shown_valid = false;
	uploadskip_rows = 0;
	if (nheld)
		send_held();
	if (!movie)
		movie = calloc(1, sizeof(*movie));
	if (movie) {
		movie->next = cbs;
		movie->cbs = *cbs;
		movie->cbs.pl_vout_flip = movie_flip;
		movie->cbs.pl_vout_set_mode = movie_set_mode;
		cbs = &movie->cbs;
	}
	vout_set_config(cbs);
}

// The game ends: its VRAM goes away, and with it what waits
int __wrap_vout_finish(void)
{
	shown_valid = false;
	nheld = uploadskip_rows = 0;
	return vout_finish();
}

// The renderer always asks for a new picture in the 24-bit mode. A converted
// one is announced by the frontend itself (video_display_changed), so only
// what the frontend reads at drawing time is left: the place on the screen.
bool __real_pica_display_changed(void);
bool __wrap_pica_display_changed(void)
{
	bool changed = __real_pica_display_changed();
	int now[7] = { gpu.status & (PSX_GPU_STATUS_RGB24 | PSX_GPU_STATUS_BLANKING),
		gpu.screen.x, gpu.screen.y, gpu.screen.w, gpu.screen.h, gpu.screen.hres, gpu.screen.vres };
	if (!movie)
		return changed;
	bool same = !memcmp(now, movie->place, sizeof(now));
	memcpy(movie->place, now, sizeof(now));
	if (!(gpu.status & PSX_GPU_STATUS_RGB24) || (pica_debug & MOVIE_OFF))
		return changed;
	return !same || pica_pending_uploads;
}
