/* Model libctru's BGR8 slots. GSP only sees writes after a cache flush. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef enum { GFX_TOP, GFX_BOTTOM } gfxScreen_t;
typedef enum { GFX_LEFT, GFX_RIGHT } gfx3dSide_t;
#define BB_MENU_SECTION(kind) __unused__
#define BB_LATE_BSS
#define BB_MENU_DATA
enum { GSP_SCREEN_TOP, GSP_SCREEN_BOTTOM };   // libctru's numbers: the same as GFX_TOP, GFX_BOTTOM
static uint64_t clock_now;
static uint64_t svcGetSystemTick(void) { return clock_now; }

enum { STRIDE = 240 * 3, TOP_SIZE = STRIDE * 400, BOTTOM_SIZE = STRIDE * 320 };
static u8 top[2][2 * TOP_SIZE], bottom[2][BOTTOM_SIZE];
static u8 gpu_top[2][2 * TOP_SIZE], gpu_bottom[2][BOTTOM_SIZE];
static unsigned front[2], presented;
static bool stereo, double_buffer[2];

static u8 *gfxGetFramebuffer(gfxScreen_t screen, gfx3dSide_t eye, u16 *width, u16 *height)
{
	unsigned slot = front[screen] ^ double_buffer[screen];
	*width = 240;
	*height = screen == GFX_TOP ? 400 : 320;
	return screen == GFX_TOP ? top[slot] + (stereo && eye == GFX_RIGHT ? TOP_SIZE : 0)
		: bottom[slot];
}

static void gfxSet3D(bool enabled) { stereo = enabled; }
static void gfxSetDoubleBuffering(gfxScreen_t screen, bool enabled)
{
	double_buffer[screen] = enabled;
}

static void GSPGPU_FlushDataCache(const void *pixels, u32 size)
{
	for (unsigned slot = 0; slot < 2; slot++) {
		if (pixels == top[slot] || pixels == top[slot] + TOP_SIZE) {
			unsigned offset = pixels == top[slot] ? 0 : TOP_SIZE;
			assert(size == TOP_SIZE);
			memcpy(gpu_top[slot] + offset, pixels, size);
			return;
		}
		if (pixels == bottom[slot]) {
			assert(size == BOTTOM_SIZE);
			memcpy(gpu_bottom[slot], pixels, size);
			return;
		}
	}
	assert(!"unexpected flush");
}

#include "../../../platform/3ds/video_scanout.inc"

static void expect_pixels(const u8 *pixels, unsigned size, u8 value)
{
	for (unsigned i = 0; i < size; i++)
		assert(pixels[i] == value);
}

static u8 expected;

bool __real_gspPresentBuffer(unsigned screen, unsigned swap,
	const void *fb_a, const void *fb_b, u32 stride, u32 mode)
{
	(void)mode;
	assert(stride == STRIDE);
	assert(swap < 2);
	if (screen == GFX_TOP) {
		assert(fb_a == top[swap]);
		assert(fb_b == (stereo ? top[swap] + TOP_SIZE : fb_a));
		expect_pixels(gpu_top[swap], stereo ? 2 * TOP_SIZE : TOP_SIZE, expected);
	} else {
		assert(fb_a == bottom[swap] && fb_b == fb_a);
		expect_pixels(gpu_bottom[swap], BOTTOM_SIZE, expected);
	}
	presented++;
	return false;
}

static void present(gfxScreen_t screen)
{
	unsigned slot = front[screen];
#ifndef TEST_WITHOUT_FIX
	u32 swaps = video_top_swaps, tick = video_top_swap_tick;
	clock_now += 4481136;
#endif
	const u8 *left = screen == GFX_TOP ? top[slot] : bottom[slot];
	const u8 *right = screen == GFX_TOP && stereo ? left + TOP_SIZE : left;
#ifdef TEST_WITHOUT_FIX
	(void)__wrap_gspPresentBuffer;
	__real_gspPresentBuffer(screen, slot, left, right, STRIDE, 0);
#else
	__wrap_gspPresentBuffer(screen, slot, left, right, STRIDE, 0);
	/* The refresh pacer counts the top screen's pictures and when the last one was handed over; the bottom's change neither. */
	assert(video_top_swaps == swaps + (screen == GFX_TOP));
	assert(video_top_swap_tick == (screen == GFX_TOP ? (u32)clock_now : tick));
#endif
}

static void gfxInitDefault(void)
{
	/* Allocate both dirty slots before either screen is submitted. */
	for (unsigned slot = 0; slot < 2; slot++) {
		for (unsigned i = 0; i < 2 * TOP_SIZE; i++)
			top[slot][i] = (u8)(1 + (i * 71u + slot * 19u) % 255u);
		for (unsigned i = 0; i < BOTTOM_SIZE; i++)
			bottom[slot][i] = (u8)(1 + (i * 31u + slot * 53u) % 255u);
	}
	memcpy(gpu_top, top, sizeof(top));
	memcpy(gpu_bottom, bottom, sizeof(bottom));
	front[GFX_TOP] = front[GFX_BOTTOM] = 0;
	double_buffer[GFX_TOP] = double_buffer[GFX_BOTTOM] = true;
	stereo = false;
	present(GFX_TOP);
	present(GFX_BOTTOM);
}

static void boot(void)
{
	unsigned before = presented;
	expected = 0;
	scanout_seeded = 0;  // each boot is a fresh process
	gfxInitDefault();
	assert(presented == before + 2);
	assert(!stereo && double_buffer[GFX_TOP] && double_buffer[GFX_BOTTOM]);
	for (unsigned slot = 0; slot < 2; slot++) {
		expect_pixels(gpu_top[slot], 2 * TOP_SIZE, 0);
		expect_pixels(gpu_bottom[slot], BOTTOM_SIZE, 0);
	}
}

static void draw_and_present(bool two_eyes, u8 color)
{
	stereo = two_eyes;
	expected = color;
	front[GFX_TOP] ^= 1;
	front[GFX_BOTTOM] ^= 1;
	memset(gpu_top[front[GFX_TOP]], color, stereo ? 2 * TOP_SIZE : TOP_SIZE);
	memset(gpu_bottom[front[GFX_BOTTOM]], color, BOTTOM_SIZE);
	present(GFX_TOP);
	present(GFX_BOTTOM);
}

int main(void)
{
	boot();
	draw_and_present(false, 8);   // first loading picture
	draw_and_present(true, 21);   // game
	draw_and_present(false, 48);  // return to the menu
	present(GFX_TOP);             // HOME restores the last displayed slots
	present(GFX_BOTTOM);
	present(GFX_TOP);             // wake reveals the retained slots
	present(GFX_BOTTOM);
	draw_and_present(true, 82);   // first stereo frame after resume
	boot();                       // forwarder launches a fresh process
	draw_and_present(false, 67);
	puts("Boot scanout: both slots and eyes cleared before presentation");
}
