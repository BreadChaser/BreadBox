// The movie code inside the real thing: gpulib's parser, skip walker, transfers
// and session handling (gpu.c, vout_pl.c) with the GPU renderer (gpu_pica.c)
// and a software rasterizer behind it, linked like the product: a partial link
// of the core with --wrap, the frontend's files outside (run.sh).
//
// "As before" is the same program with the switch MOVIE_OFF.
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define renderer_update_caches renderer_door   // the two files' way out to the renderer, counted below
#include "systems/ps1/movie.c"
#include "systems/ps1/uploadskip.c"
#undef renderer_update_caches
#include "core/plugins/gpulib/psx3d_frameskip.h"
#include "core/plugins/gpulib/gpu_async.h"
#include "core/plugins/gpu_pica/gpu_pica_thread.h"
#include "tools/gpu-compare/citro3d.h"

bool pica_init(const void *shader, unsigned size);
bool pica_game_begin(bool small);
void pica_game_end(void);
void pica_frame_started(void);
void pica_frame_ended(void);
void pica_prepare_present(void);
void pica_settle_vram(void);
void pica_readback_all(void);
void renderer_update_caches(int x, int y, int w, int h, int state_changed);
void __wrap_GPUwriteDataMem(uint32_t *mem, int count);
extern C3D_Tex pica_vram_target;
extern void (*pica_open_frame)(void);

enum { W = 1024, H = 512, GUARD = 4096 };
#define XY(x, y) ((uint32_t)(x) | (uint32_t)(y) << 16)
#define AREA(x, y) ((uint32_t)(x) | (uint32_t)(y) << 10)

// ------------------------------------------------------------------ what the core expects around it

unsigned sim_c3d_draws;
int psx3d_prof_on;
unsigned psx3d_prof_c[64];
unsigned long long psx3d_prof_t[64];
struct rearmed_cbs pl_rearmed_cbs;
void SysPrintf(const char *fmt, ...) { (void)fmt; }

// The drawing thread, seen from gpulib: what is queued and how often it waits
static unsigned queued, queued_words, waits, sent_before_start;
static unsigned long uploads;
void renderer_door(int x, int y, int w, int h, int state_changed)
{
	uploads++;
	renderer_update_caches(x, y, w, h, state_changed);
}
// vram_rows.c's way out to gpulib (run.sh gives it this name)
static unsigned gpulib_transfers, gpulib_words;
void gpulib_door(uint32_t *mem, int count)
{
	gpulib_transfers++;
	gpulib_words += count;
	GPUwriteDataMem(mem, count);
}
void __wrap_pica_readback_all(void)   // rewind_vram.c
{
	movie_before_readback();
	pica_readback_all();
}
int gpu_async_try_dma(struct psx_gpu *g, const uint32_t *data, int words)
{
	(void)g; (void)data;
	queued++;
	queued_words += words;
	return 1;
}
void gpu_async_sync(struct psx_gpu *g) { if (g->async) waits++; }
int gpu_async_sync_scanout(struct psx_gpu *g) { gpu_async_sync(g); return 0; }
void gpu_async_sync_ecmds(struct psx_gpu *g) { (void)g; }
void gpu_async_try_delayed_flip(struct psx_gpu *g, int force) { (void)g; (void)force; }
void gpu_async_notify_screen_change(struct psx_gpu *g) { (void)g; }
void gpu_async_set_interlace(struct psx_gpu *g, int enable, int odd) { (void)g; (void)enable; (void)odd; }
int gpu_async_do_cmd_list(struct psx_gpu *g, const uint32_t *list, int n, int *sum, int *last, int *cmd, int *dirty)
{
	(void)sum; (void)last; (void)dirty;
	*cmd = 0;
	for (int i = 0; i < n; i++)
		if (list[i] >> 24 >= 0xe1 && list[i] >> 24 <= 0xe6)
			g->ex_regs[list[i] >> 24 & 7] = list[i];
	return n;
}
void gpu_async_stop(struct psx_gpu *g) { g->async = NULL; }
void gpu_async_enable(struct psx_gpu *g, int enable)
{
	sent_before_start = uploads;
	g->async = enable ? (void *)&queued : NULL;
}

// ------------------------------------------------------------------ a game session

static uint16_t memory[GUARD + 2 * W * H + GUARD];   // the app's one block for VRAM, reused by the next game
static const uint16_t *vram(void) { return gpu.vram; }
static void *map_vram(unsigned size) { assert(size <= sizeof(memory)); return memory; }
static void unmap_vram(void *p, unsigned size) { (void)p; (void)size; }
static uint16_t screen[640 * 512];
static unsigned converted;
static void set_mode(int w, int h, int raw_w, int raw_h, int bpp) { (void)w; (void)h; (void)raw_w; (void)raw_h; (void)bpp; }
static void convert(const void *from, int offset, int rgb24, int x, int y, int w, int h, int changed)
{
	(void)x; (void)y; (void)changed;
	converted++;
	assert(rgb24);
	for (int j = 0; from && j < h; j++)
		memcpy(screen + j * 480, (const uint8_t *)from + ((offset + j * 2048) & 0xfffff), w * 3);
}
static struct rearmed_cbs cbs;
static unsigned frame_count, hcnt;

static void start_game(int frameskip, uint16_t left_over)
{
	assert(pica_game_begin(true));
	pica_frame_started();
	assert(!GPUinit());
	for (size_t i = 0; i < sizeof(memory) / 2; i++)
		memory[i] = left_over;
	memset(&cbs, 0, sizeof(cbs));
	cbs.pl_vout_set_mode = set_mode;
	cbs.pl_vout_flip = convert;
	cbs.mmap = map_vram;
	cbs.munmap = unmap_vram;
	cbs.frameskip = frameskip;
	cbs.gpu_frame_count = &frame_count;
	cbs.gpu_hcnt = &hcnt;
	GPUrearmedCallbacks(&cbs);
}
static void end_game(void)
{
	pica_prepare_present();
	C3D_FrameEnd(0);
	pica_frame_ended();
	GPUshutdown();
	pica_game_end();
}

static void send(const uint32_t *words, int n)
{
	uint32_t copy[8192];
	assert(n <= 8192);
	memcpy(copy, words, n * 4);
	__wrap_GPUwriteDataMem(copy, n);   // as the core's DMA
}
#define SEND(...) send((const uint32_t[]){ __VA_ARGS__ }, sizeof((const uint32_t[]){ __VA_ARGS__ }) / 4)
static void port(uint32_t word) { GPUwriteData(word); }

static void video_mode(bool rgb24, int y)
{
	GPUwriteStatus(0x03000000);
	GPUwriteStatus(0x05000000 | AREA(0, y));
	GPUwriteStatus(0x06000000 | 0x260 | (0x260 + 320 * 8) << 12);
	GPUwriteStatus(0x07000000 | 16 | (16 + 240) << 10);
	GPUwriteStatus(0x08000001 | rgb24 << 4);
}
static void upload(int x, int y, int w, int h, uint16_t colour)
{
	port(0xa0000000); port(XY(x, y)); port(XY(w, h));
	uint32_t data[4096];
	int n = w * h / 2;
	assert(n <= 4096);
	for (int i = 0; i < n; i++)
		data[i] = colour * 0x10001u;
	send(data, n);
}
#define EVERYWHERE 0xe3000000, 0xe4000000 | AREA(1023, 511), 0xe5000000, 0xe6000000

static uint16_t target(int x, int y)   // the GPU's copy of VRAM as PS1 colour
{
	renderer_flush_queues();
	uint16_t p = ((uint16_t *)pica_vram_target.data)[sim_tiled(x, y, W)];
	return p >> 11 | (p >> 6 & 31) << 5 | (p >> 1 & 31) << 10 | (p & 1) << 15;
}

bool __real_pica_display_changed(void) { return true; }

// ------------------------------------------------------------------ the cases

// A skip is on, but the game draws to the shown buffer, so gpulib draws. The
// list moves to the other buffer: from there on it is skipped, bar and all.
static void skipped_frame(int switches, uint16_t out[2][2])
{
	pica_debug = switches;
	start_game(1, 0);
	video_mode(true, 0);
	SEND(EVERYWHERE);
	SEND(0x02004000, XY(0, 0), XY(1008, 511));   // both buffers green
	target(0, 0);
	GPUreadStatus();
	upload(0, 8, 24, 160, 0x1234);
	gpu.frameskip.active = 1;
	gpu.frameskip.frame_ready = 0;
	SEND(0xe3000000 | AREA(0, 1));               // decides: drawn, it is on the screen
	assert(!gpu.frameskip.allow);
	SEND(0xe3000000 | AREA(0, 256), 0x60000000, XY(0, 260), XY(100, 8), 0x600000ff, XY(0, 300), XY(100, 8));
	assert(gpu.frameskip.allow);
	gpu.frameskip.active = 0;
	SEND(0xe1000000, 0x60ff0000, XY(900, 500), XY(8, 8));   // the next drawn frame
	out[0][0] = target(4, 262); out[0][1] = target(4, 302);
	pica_settle_vram();
	pica_readback_all();
	out[1][0] = vram()[262 * W + 4]; out[1][1] = vram()[302 * W + 4];
	assert(target(4, 20) == 0x1234);
	end_game();
	pica_debug = 0;
}
static void test_skipped_frame(void)
{
	uint16_t before[2][2], now[2][2];
	skipped_frame(MOVIE_OFF, before);
	skipped_frame(0, now);
	assert(before[0][0] == 0x0100 && before[0][1] == 0x0100);
	if (memcmp(before, now, sizeof(now))) {
		printf("a skipped frame: the other buffer has %04x %04x, not %04x %04x\n", now[0][0], now[0][1], before[0][0], before[0][1]);
		exit(1);
	}
}

// Queued for the drawing thread as one transfer, or not at all
static void threaded_transfer(int switches, unsigned out[4])
{
	pica_debug = switches;
	start_game(0, 0);
	cbs.thread_rendering = 1;
	GPUrearmedCallbacks(&cbs);
	assert(gpu.async);
	video_mode(true, 0);
	queued = queued_words = waits = 0;
	upload(0, 8, 24, 160, 0x1234);
	out[0] = queued; out[1] = queued_words; out[2] = waits;
	upload(24, 8, 24, 160, 0x1234);
	out[3] = queued;
	end_game();
	pica_debug = 0;
}
static void test_threaded_transfer(void)
{
	unsigned before[4], now[4];
	threaded_transfer(MOVIE_OFF, before);
	threaded_transfer(0, now);
	if (now[0] != 1 || now[1] != 24 * 160 / 2 || now[2] || now[3] != 2 || memcmp(before, now, sizeof(now))) {
		printf("drawing thread: %u transfers, %u words queued, %u waits; switched off %u, %u, %u\n", now[0], now[1], now[2], before[0], before[1], before[2]);
		exit(1);
	}
}

// With the switch, a mask or the right eye's VRAM nothing is split either
static void test_unsplit(void)
{
	static uint16_t right[W * H];
	for (int special = 0; special < 4; special++) {
		start_game(0, 0);
		video_mode(true, 0);
		SEND(EVERYWHERE);
		if (special == 1) SEND(0xe6000001);
		if (special == 2) psx3d_vram2 = right;
		if (special == 3) pica_debug = MOVIE_OFF;
		gpulib_transfers = 0;
		upload(0, 8, 24, 160, 0x1234);
		if (gpulib_transfers != (special ? 1 : 2)) {   // a plain one: its first and its last row
			printf("transfer of kind %d: gpulib was called %u times\n", special, gpulib_transfers);
			exit(1);
		}
		assert(vram()[100 * W + 5] == (special == 1 ? 0x9234 : 0x1234));
		psx3d_vram2 = NULL;
		end_game();
		pica_debug = 0;
	}
}

// The menu opens at the very frame that ends the movie, and that frame was
// skipped: no display flip came, but the menu shows the renderer's picture.
static void test_menu_at_the_end(void)
{
	start_game(1, 0);
	video_mode(true, 0);
	SEND(EVERYWHERE);
	GPUreadStatus();
	for (int x = 0; x < 480; x += 24)
		upload(x, 8, 24, 160, 0x2345);
	assert(nheld && target(100, 50) == 0);
	GPUwriteStatus(0x05000000 | AREA(0, 256));
	assert(nheld);   // the movie goes on: they still wait
	video_mode(false, 0);
	if (target(100, 50) != 0x2345) {
		printf("the menu over the movie's last picture shows %04x\n", target(100, 50));
		exit(1);
	}
	end_game();
}

// Rectangles that wait when a game ends mean nothing to the next one
static void test_two_games(void)
{
	start_game(0, 0);
	video_mode(true, 0);
	SEND(EVERYWHERE);
	GPUreadStatus();
	upload(0, 264, 24, 160, 0x1234);
	upload(24, 264, 24, 160, 0x1234);
	assert(nheld == 1);
	end_game();
	uploads = 0;
	start_game(0, 0x7777);         // memory the last user left behind
	video_mode(false, 0);
	SEND(EVERYWHERE, 0x02000000, XY(0, 0), XY(320, 240));   // only the first buffer is drawn
	extern void pica_flip(void);
	pica_flip();
	uint16_t p = target(10, 300);
	if (p || uploads) {
		printf("the second game's other buffer shows %04x, %lu uploads\n", p, uploads);
		exit(1);
	}
	end_game();
	// ... and neither does a small upload that was cut in the middle
	start_game(0, 0);
	video_mode(false, 0);
	SEND(EVERYWHERE);
	port(0xa0000000); port(XY(0, 264)); port(XY(24, 16));
	SEND(0x11111111, 0x11111111, 0x11111111);
	assert(gpu.dma.h && uploadskip_rows == 16);
	end_game();
	start_game(0, 0x7777);
	assert(!nheld && !gpu.dma.h);
	video_mode(false, 0);
	SEND(EVERYWHERE, 0x02000000, XY(0, 0), XY(320, 240));
	extern void pica_flip(void);
	pica_flip();
	end_game();
}

// The PS1's reset and new settings keep VRAM: what waits must still arrive
static void test_kept(void)
{
	for (int way = 0; way < 2; way++) {
		start_game(0, 0);
		video_mode(true, 0);
		SEND(EVERYWHERE);
		GPUreadStatus();
		upload(0, 264, 24, 160, 0x1234);
		assert(nheld);
		if (way) GPUrearmedCallbacks(&cbs);
		else GPUwriteStatus(0);
		video_mode(false, 0);
		SEND(EVERYWHERE, 0x02000000, XY(0, 0), XY(320, 240));
		assert(target(10, 300) == 0x1234);
		end_game();
	}
}

// The drawing thread is switched on with rectangles waiting: they go first.
// After that its calls touch nothing of the movie code.
static void test_thread_starts(void)
{
	start_game(0, 0);
	video_mode(true, 0);
	SEND(EVERYWHERE);
	GPUreadStatus();
	upload(0, 264, 24, 160, 0x1234);
	assert(nheld);
	uploadskip_rows = 160;   // as if a small upload were on its way
	uploads = 0;
	cbs.thread_rendering = 1;
	GPUrearmedCallbacks(&cbs);
	assert(gpu.async);
	if (nheld || uploadskip_rows || sent_before_start != 1) {
		printf("the drawing thread started with %d rectangles waiting, %u sent\n", nheld, sent_before_start);
		exit(1);
	}
	nheld = 1; shown_valid = true;   // if it looked, it would act on these
	movie->shown_rows = movie->held[0] = (area){ 0, 264, 24, 160 };
	uint32_t list[] = { 0x600000ff, XY(0, 264), XY(8, 8) }, regs[8] = { 0 };
	int sum = 0, last = 0, cmd = 0;
	__wrap_renderer_do_cmd_list(list, 3, regs, &sum, &last, &cmd);
	__wrap_renderer_update_caches(0, 264, 24, 160, 0);
	if (nheld != 1 || !shown_valid || uploads != 2) {
		printf("the drawing thread's calls changed the movie's state\n");
		exit(1);
	}
	nheld = 0; shown_valid = false;
	gpu.async = NULL;
	end_game();
}

// Pixels that wait in gpulib's buffer can look like the start of a transfer
static void test_pixels_like_a_command(void)
{
	start_game(0, 0);
	video_mode(false, 256);
	SEND(EVERYWHERE);
	port(0xa0000000); port(XY(200, 100)); port(XY(8, 1));
	GPUreadStatus();
	assert(gpu.dma.h == 1);
	port(0xa0000000); port(0); port(4);          // six of the eight pixels
	SEND(0x00050006, 0x020000ff, XY(0, 0), XY(16, 1), 0, 0, 0, 0, 0);
	assert(vram()[100 * W + 200 + 1] == 0xa000 && vram()[100 * W + 200 + 4] == 4 && vram()[100 * W + 200 + 7] == 5);
	if (target(3, 0) != 0x1f) {
		printf("the fill after those pixels is lost: %04x\n", target(3, 0));
		exit(1);
	}
	end_game();
}

// A movie as such: 20 strips and three bars a picture
static void test_movie(bool on)
{
	start_game(0, 0);
	video_mode(true, 0);
	SEND(EVERYWHERE);
	GPUreadStatus();
	for (int picture = 0; picture < 7; picture++) {
		if (picture == 1)   // the first one's bars are still drawn: nothing told of a movie yet
			uploads = converted = gpulib_words = 0;
		int y = picture & 1 ? 256 : 0;
		SEND(EVERYWHERE, 0x60000000, XY(0, y), XY(480, 8), 0x60000000, XY(0, y + 168), XY(480, 72));
		for (int x = 0; x < 480; x += 24)
			upload(x, y + 8, 24, 160, 0x1000 + picture * 32 + x / 24);
		GPUwriteStatus(0x05000000 | AREA(0, y));
		frame_count++;
		GPUvBlank(1, 0);
		GPUvBlank(0, 0);
		assert(screen[20 * 480 + 24 * 7] == 0x1000 + picture * 32 + 7 && !screen[0] && !screen[239 * 480]);
	}
	if (on ? uploads || gpulib_words > 6 * 20 * 40 : uploads < 100 || gpulib_words < 6 * 20 * 1920) {
		printf("a movie, module %s: %lu uploads to the renderer, %u words through gpulib\n", on ? "on" : "off", uploads, gpulib_words);
		exit(1);
	}
	end_game();
}

static void test_movies(void)
{
	test_movie(true);
	pica_debug = MOVIE_OFF;
	test_movie(false);
	pica_debug = 0;
}

static const struct { const char *name; void (*run)(void); } tests[] = {
	{ "skipped-frame", test_skipped_frame }, { "threaded-transfer", test_threaded_transfer },
	{ "unsplit", test_unsplit }, { "menu-at-the-end", test_menu_at_the_end },
	{ "two-games", test_two_games }, { "kept", test_kept }, { "thread-starts", test_thread_starts },
	{ "pixels-like-a-command", test_pixels_like_a_command }, { "movie", test_movies } };

int main(int argc, char **argv)   // without a name: the names
{
	const size_t n = sizeof(tests) / sizeof(tests[0]);
	size_t i = 0;
	if (argc < 2) {
		while (i < n)
			puts(tests[i++].name);
		return 0;
	}
	while (i < n && strcmp(argv[1], tests[i].name))
		i++;
	assert(i < n);
	unsigned shader = 0;
	renderer_init();
	assert(pica_init(&shader, 4));
	tests[i].run();
	printf("movie session: %s ok\n", argv[1]);
	return 0;
}
