// systems/ps1/movie.c against a small model of the GPU renderer: random
// uploads, drawing, display flips, copies and mode changes run twice, once
// with every call going straight through (as before) and once through
// movie.c. What a player sees and what software VRAM holds must agree at
// every step. The model tracks GPU drawing in tiles like gpu_pica.c: a
// readback copies whole tiles from the render target.
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define renderer_update_caches model_update_caches
#define renderer_do_cmd_list model_do_cmd_list
#define renderer_notify_screen_change model_notify
#define vout_finish model_finish
#define pica_vram_copy model_vram_copy
#define pica_readback_rect model_readback_rect
#define pica_prepare_cpu_scanout model_prepare_scanout
#define pica_settle_rect model_settle_rect
#define vout_set_config model_set_config
#include "../../systems/ps1/movie.c"

enum { W = 1024, H = 512, STEPS = 60000 };
struct psx_gpu gpu;
struct rearmed_cbs pl_rearmed_cbs;
int (*pica_thread_call)(void (*call)(void *), void *data);
int pica_debug;
int pica_pending_uploads;
int uploadskip_rows;
// the renderer's tables, which it changes all the time
#define tiles pica_drawn_tiles
#define blocks pica_drawn_blocks
#define fine pica_rtt_detected
uint32_t pica_drawn_tiles[64][4];
uint16_t pica_drawn_blocks[32];
bool pica_rtt_detected;

// one machine: software VRAM, the render target, what the GPU drew, a clear
// that software VRAM has not seen, the picture on the screen
typedef struct {
	uint16_t vram[W * H], target[W * H], screen[W * H];
	uint32_t drawn_tiles[64][4];
	uint16_t drawn_blocks[32];
	bool by_tile;
	area clear;
	uint16_t clear_colour;
	uint32_t regs[8];
	int screen_w, screen_h;
	unsigned uploads, readbacks, converted;
} machine;
static machine old, new, *m;
static bool through;   // calls go through movie.c
static const struct rearmed_cbs *config;

static void enter(machine *to)
{
	m = to;
	through = to == &new;
	gpu.vram = to->vram;
	memcpy(tiles, to->drawn_tiles, sizeof(tiles));
	memcpy(blocks, to->drawn_blocks, sizeof(blocks));
	fine = to->by_tile;
}
static void leave(void)
{
	memcpy(m->drawn_tiles, tiles, sizeof(tiles));
	memcpy(m->drawn_blocks, blocks, sizeof(blocks));
	m->by_tile = fine;
}

static void mark(int x, int y, int w, int h)
{
	for (int by = y >> 3; by <= (y + h - 1) >> 3; by++)
		for (int bx = x >> 3; bx <= (x + w - 1) >> 3; bx++)
			if (fine)
				tiles[by][bx >> 5] |= 1u << (bx & 31);
			else
				blocks[by >> 1] |= 1u << (bx >> 3);
}

void model_settle_rect(int x, int y, int w, int h)
{
	area r = { x, y, w, h };
	if (!m->clear.w || !touch(&r, &m->clear))
		return;
	for (int j = 0; j < m->clear.h; j++)
		for (int i = 0; i < m->clear.w; i++)
			m->vram[(m->clear.y + j) * W + m->clear.x + i] = m->clear_colour;
	m->clear.w = 0;
}

void model_update_caches(int x, int y, int w, int h, int state_changed)
{
	(void)state_changed;
	m->uploads++;
	for (int j = 0; j < h; j++)
		memcpy(m->target + (y + j) * W + x, m->vram + (y + j) * W + x, w * 2);
}

void model_readback_rect(int x, int y, int w, int h)
{
	bool any = false;
	if (!fine) {
		for (int by = y >> 4; by <= (y + h - 1) >> 4; by++)
			for (int bx = x >> 6; bx <= (x + w - 1) >> 6; bx++)
				any |= blocks[by] >> bx & 1;
		if (!any)
			return;
		for (int by = 0; by < 64; by++)
			for (int bx = 0; bx < 128; bx++)
				if (blocks[by >> 1] >> (bx >> 3) & 1)
					tiles[by][bx >> 5] |= 1u << (bx & 31);
		memset(blocks, 0, sizeof(blocks));
		fine = true;
	}
	for (int by = y >> 3; by <= (y + h - 1) >> 3; by++)
		for (int bx = x >> 3; bx <= (x + w - 1) >> 3; bx++) {
			if (!(tiles[by][bx >> 5] >> (bx & 31) & 1))
				continue;
			if (!any)
				model_settle_rect(x & ~7, y & ~7, (w + 15) & ~7, (h + 15) & ~7);
			any = true;
			tiles[by][bx >> 5] &= ~(1u << (bx & 31));
			for (int j = 0; j < 8; j++)
				memcpy(m->vram + (by * 8 + j) * W + bx * 8, m->target + (by * 8 + j) * W + bx * 8, 16);
		}
	m->readbacks += any;
}

static int clamped(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }

int model_do_cmd_list(uint32_t *list, int len, uint32_t *regs, int *sum, int *last_cycles, int *last_cmd)
{
	int i = 0;
	while (i < len) {
		uint32_t cmd = list[i] >> 24;
		*last_cmd = cmd;
		if (cmd >= 0xe1 && cmd <= 0xe6) {
			regs[cmd & 7] = list[i++];
			continue;
		}
		if (cmd == 0) {
			i++;
			continue;
		}
		uint32_t c = list[i];
		uint16_t colour = (c >> 3 & 31) | (c >> 11 & 31) << 5 | (c >> 19 & 31) << 10;
		int x, y, x1, y1;
		if (cmd == 2) {
			x = list[i + 1] & 0x3f0; y = list[i + 1] >> 16 & 0x1ff;
			x1 = clamped(x + (((list[i + 2] & 0x3ff) + 15) & ~15), 0, W);
			y1 = clamped(y + (list[i + 2] >> 16 & 0x1ff), 0, H);
			gput_sum(*sum, *last_cycles, 5);
		} else {
			assert((cmd & 0xfc) == 0x60);
			x = sext11(sext11(list[i + 1]) + sext11(regs[5]));
			y = sext11(sext11(list[i + 1] >> 16) + sext11(regs[5] >> 11));
			x1 = x + (list[i + 2] & 0x3ff);
			y1 = y + (list[i + 2] >> 16 & 0x1ff);
			int cx = regs[3] & 0x3ff, cy = regs[3] >> 10 & 0x1ff;
			int cx1 = (regs[4] & 0x3ff) + 1, cy1 = (regs[4] >> 10 & 0x1ff) + 1;
			x = x < cx ? cx : x; y = y < cy ? cy : y;
			x1 = x1 > cx1 ? cx1 : x1; y1 = y1 > cy1 ? cy1 : y1;
			colour |= (regs[6] & 1) << 15;
			gput_sum(*sum, *last_cycles, gput_sprite(list[i + 2] & 0x3ff, (list[i + 2] >> 16) & 0x1ff));
		}
		i += 3;
		if (x >= x1 || y >= y1)
			continue;
		bool blend = cmd != 2 && (cmd & 2), keep = cmd != 2 && (regs[6] & 2);
		for (int j = y; j < y1; j++)
			for (int k = x; k < x1; k++) {
				uint16_t *p = &m->target[j * W + k];
				if (!keep || !(*p & 0x8000))
					*p = blend ? (uint16_t)(*p + colour) : colour;
			}
		if (cmd == 2) {   // as defer_fill: software VRAM gets it later
			if (m->clear.w)
				model_settle_rect(m->clear.x, m->clear.y, 1, 1);
			m->clear = (area){ x, y, x1 - x, y1 - y };
			m->clear_colour = colour;
		} else
			mark(x, y, x1 - x, y1 - y);
	}
	return len;
}

int model_vram_copy(int sx, int sy, int dx, int dy, int w, int h, unsigned mask)
{
	(void)mask;
	static uint16_t t[W * H];
	model_settle_rect(0, 0, W, H);
	for (int j = 0; j < h; j++)
		memcpy(t + j * w, m->target + (sy + j) * W + sx, w * 2);
	for (int j = 0; j < h; j++)
		memcpy(m->target + (dy + j) * W + dx, t + j * w, w * 2);
	mark(dx, dy, w, h);
	return 1;
}

static void show(const uint16_t *from, int x, int y, int w, int h)
{
	m->screen_w = w; m->screen_h = h;
	for (int j = 0; j < h; j++)
		memcpy(m->screen + j * w, from + (y + j) * W + x, w * 2);
}
void model_flip(void) { show(m->target, gpu.screen.src_x, gpu.screen.src_y, 320, 240); }
void model_prepare_scanout(int offset, int w, int h)
{
	model_settle_rect(0, 0, W, H);
	model_readback_rect((offset & 2047) >> 1, offset >> 11, (w * 3 + 1) >> 1, h);
}
static void convert(const void *vram, int offset, int rgb24, int x, int y, int w, int h, int changed)
{
	(void)rgb24; (void)x; (void)y; (void)changed;
	m->converted++;
	pl_rearmed_cbs.flip_cnt++;
	show(vram, (offset & 2047) >> 1, offset >> 11, (w * 3 + 1) >> 1, h);
}
static void set_mode(int w, int h, int raw_w, int raw_h, int bpp) { (void)w; (void)h; (void)raw_w; (void)raw_h; (void)bpp; }
void model_set_config(const struct rearmed_cbs *cbs) { config = cbs; }
void model_notify(const struct psx_gpu_screen *place) { (void)place; }
int model_finish(void) { return 0; }
static bool changed_answer = true;
bool __real_pica_display_changed(void) { return changed_answer; }

// ------------------------------------------------------------------ both sides of every call

static uint32_t rnd(void)
{
	static uint32_t s = 12345;
	s ^= s << 13; s ^= s >> 17; s ^= s << 5;
	return s;
}
static int upto(int n) { return rnd() % n; }

static void upload(int x, int y, int w, int h, uint32_t seed)
{
	model_settle_rect(x, y, w, h);
	for (int j = 0; j < h; j++)
		for (int i = 0; i < w; i++)
			m->vram[(y + j) * W + x + i] = (seed + i * 7 + j * 131) & 0x7fff;
	if (through) movie_update_caches(x, y, w, h, 0);
	else model_update_caches(x, y, w, h, 0);
}

static void list(uint32_t *l, int n, int out[3])
{
	uint32_t copy[64];
	memcpy(copy, l, n * 4);
	out[0] = out[1] = out[2] = 0;
	int pos = 0;
	while (pos < n)
		pos += (through ? __wrap_renderer_do_cmd_list : model_do_cmd_list)(copy + pos, n - pos, m->regs, &out[0], &out[1], &out[2]);
	assert(pos == n);
}

static const struct rearmed_cbs plain = { .pl_vout_flip = convert, .pl_vout_set_mode = set_mode };

static void scan(int x, int y, int w, int h)
{
	int offset = (y * W + x) * 2;
	(through ? __wrap_pica_prepare_cpu_scanout : model_prepare_scanout)(offset, w, h);
	(through ? config : &plain)->pl_vout_flip(m->vram, offset, 1, 0, 0, w, h, 0);
}

static void compare(int step, const char *what)
{
	assert(old.screen_w == new.screen_w && old.screen_h == new.screen_h);
	if (memcmp(old.screen, new.screen, old.screen_w * old.screen_h * 2)) {
		printf("step %d (%s): another picture\n", step, what);
		exit(1);
	}
}

#define BOTH(code) do { for (int side = 0; side < 2; side++) { enter(side ? &new : &old); code; leave(); } } while (0)

int main(void)
{
	__wrap_vout_set_config(&plain);
	for (machine *k = &old; k; k = k == &old ? &new : NULL) {
		k->regs[3] = 0xe3000000;
		k->regs[4] = 0xe4000000 | 1023 | 511 << 10;
		k->regs[5] = 0xe5000000;
		k->regs[6] = 0xe6000000;
	}
	bool movie = false;
	unsigned seen[12] = { 0 };
	int buffer = 0;
	for (int step = 0; step < STEPS; step++) {
		if (upto(400) == 0 || !step) {
			movie = !movie;
			gpu.status = movie ? PSX_GPU_STATUS_RGB24 : 0;
			BOTH((through ? __wrap_renderer_notify_screen_change : model_notify)(&gpu.screen));
			if (!movie)   // the menu may open now and look at the renderer's picture
				assert(!memcmp(old.target, new.target, sizeof(old.target)));
		}
		uint32_t seed = rnd();
		int kind = upto(100), x = upto(60) * 16, y = upto(500), w = 1 + upto(64), h = 1 + upto(12);
		const char *what;
		if (kind < 45) {   // a movie's strips, next to each other
			what = "strips";
			int n = 1 + upto(20), y0 = buffer ? 264 : 8;
			BOTH(for (int i = 0; i < n; i++) upload(i * 24, y0, 24, 224, seed + i));
			seen[0]++;
		} else if (kind < 60) {
			what = "upload anywhere";
			if (x + w > W) w = W - x;
			if (y + h > H) h = H - y;
			BOTH(upload(x, y, w, h, seed));
			seen[1]++;
		} else if (kind < 85) {   // settings, bars, other drawing, clears
			what = "drawing";
			uint32_t l[64];
			int n = 0, commands = 1 + upto(5), a[2][3];
			if (upto(2))   // where the bars are
				y = (buffer ? 256 : 0) + upto(10);
			for (int i = 0; i < commands; i++)
				switch (upto(8)) {
				case 0: l[n++] = 0xe3000000 | upto(300) | upto(200) << 10; break;
				case 1: l[n++] = 0xe4000000 | (300 + upto(724)) | (200 + upto(312)) << 10; break;
				case 2: l[n++] = 0xe5000000 | (upto(200) & 0x7ff) | (upto(200) & 0x7ff) << 11; break;
				case 3: l[n++] = 0xe6000000 | (upto(6) ? 0 : upto(4)); break;
				case 4: l[n++] = 0x60000000; l[n++] = (buffer ? 256 : 0) << 16; l[n++] = 480 | 8 << 16; break;
				case 5: l[n++] = 0x60000000 | (upto(2) ? 0 : seed & 0xffffff); l[n++] = x | y << 16; l[n++] = w | h << 16; break;
				case 6: l[n++] = 0x62000000 | (seed & 0xffffff); l[n++] = x | y << 16; l[n++] = w | h << 16; break;
				default: if (upto(4)) l[n++] = 0; else { l[n++] = 0x02000000 | (seed & 0xffffff); l[n++] = x | y << 16; l[n++] = w | h << 16; }
				}
			BOTH(list(l, n, a[side]));
			assert(!memcmp(a[0], a[1], sizeof(a[0])) || a[0][2] != a[1][2]);
			assert(a[0][0] + a[0][1] == a[1][0] + a[1][1]);   // the same emulated time
			assert(!memcmp(old.regs, new.regs, sizeof(old.regs)));
			seen[2]++;
		} else if (kind < 94) {
			what = "display";
			if (upto(3)) buffer ^= 1;
			gpu.screen.src_x = 0; gpu.screen.src_y = buffer ? 256 : 0;
			unsigned flips = pl_rearmed_cbs.flip_cnt;
			if (movie)
				BOTH(scan(0, buffer ? 256 : 0, 320, 240));
			else
				BOTH(model_flip());
			assert(!movie || pl_rearmed_cbs.flip_cnt == flips + 2);
			compare(step, what);
			seen[3 + movie]++;
		} else if (kind < 97) {
			what = "copy";
			int dx = upto(60) * 16, dy = upto(480);
			w = 1 + upto(32); h = 1 + upto(16); y = upto(480);
			BOTH((through ? __wrap_pica_vram_copy : model_vram_copy)(x, y, dx, dy, w, h, 0));
			seen[5]++;
		} else {   // the game reads VRAM, or a state is saved: all of it
			what = "read";
			if (x + w > W) w = W - x;
			if (y + h > H) h = H - y;
			bool all = upto(2);
			if (all) { x = y = 0; w = W; h = H; }
			BOTH(model_settle_rect(x, y, w, h); (through ? __wrap_pica_readback_rect : model_readback_rect)(x, y, w, h));
			for (int j = y; j < y + h; j++)
				assert(!memcmp(old.vram + j * W + x, new.vram + j * W + x, w * 2));
			seen[6]++;
		}
	}
	for (int i = 0; i < 7; i++)
		assert(seen[i] > 100);
	printf("movie: %d random steps agree; uploads %u -> %u, read-backs %u -> %u, conversions %u -> %u\n",
		STEPS, old.uploads, new.uploads, old.readbacks, new.readbacks, old.converted, new.converted);

	// a plain movie: 20 strips and three black bars a picture, two buffers,
	// the display refreshed twice a picture; then the game's own pictures
	gpu.status = PSX_GPU_STATUS_RGB24;
	uint32_t setup[] = { 0xe3000000, 0xe4000000 | 1023 | 511 << 10, 0xe5000000, 0xe6000000 };
	int cycles[3];
	BOTH(list(setup, 4, cycles); scan(0, 0, 320, 240); scan(0, 256, 320, 240));
	old.uploads = new.uploads = old.readbacks = new.readbacks = old.converted = new.converted = 0;
	for (int picture = 0; picture < 100; picture++) {
		int y0 = picture & 1 ? 256 : 0;
		uint32_t bars[] = { 0x60000000, 0, 480 | 8 << 16, 0x60000000, 232 << 16, 480 | 8 << 16, 0x60000000, 488 << 16, 480 | 8 << 16 };
		BOTH(list(bars, 9, cycles); for (int i = 0; i < 20; i++) upload(i * 24, y0 + 8, 24, 224, picture * 20 + i));
		BOTH(scan(0, y0, 320, 240); upload(700, 300, 32, 32, picture); scan(0, y0, 320, 240));
		compare(STEPS + picture, "a movie");
	}
	printf("movie: 100 pictures: uploads %u -> %u, read-backs %u -> %u, conversions %u -> %u\n",
		old.uploads, new.uploads, old.readbacks, new.readbacks, old.converted, new.converted);
	assert(old.uploads == 2100 && new.uploads == 0);
	assert(old.readbacks >= 100 && new.readbacks == 0);
	assert(old.converted == 200 && new.converted == 100);
	gpu.status = 0;
	BOTH((through ? __wrap_renderer_notify_screen_change : model_notify)(&gpu.screen); model_flip());
	compare(STEPS, "after the movie");
	assert(!memcmp(old.target, new.target, sizeof(old.target)));

	// the screen is composed again for a new place, not for the mode alone
	gpu.status = PSX_GPU_STATUS_RGB24;
	enter(&new);
	__wrap_pica_display_changed();
	assert(!__wrap_pica_display_changed());
	gpu.screen.y = 9;
	assert(__wrap_pica_display_changed() && !__wrap_pica_display_changed());
	pica_pending_uploads = 1;
	assert(__wrap_pica_display_changed());
	pica_pending_uploads = 0;
	gpu.status = 0;
	assert(__wrap_pica_display_changed());
	changed_answer = false;
	assert(!__wrap_pica_display_changed());
	return 0;
}
