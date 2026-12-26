/* libctru's first submission for each screen comes from gfxInitDefault.
 * Seed both linear-memory slots before forwarding that submission. */
static u8 scanout_seeded BB_LATE_BSS;

static __attribute__((__noinline__, BB_MENU_SECTION("text"))) void scanout_clear_slot(gfxScreen_t screen, gfx3dSide_t side)
{
	u16 width, height;
	u8 *pixels = gfxGetFramebuffer(screen, side, &width, &height);
	u32 size = (u32)width * height * 3;   // gfxInitDefault uses BGR8
	memset(pixels, 0, size);
	GSPGPU_FlushDataCache(pixels, size);
}

static __attribute__((__noinline__, BB_MENU_SECTION("text"))) void scanout_clear_screen(gfxScreen_t screen)
{
	if (screen == GFX_TOP)
		gfxSet3D(true);   // address the backing storage for both eyes
	for (unsigned back = 0; back < 2; back++) {
		gfxSetDoubleBuffering(screen, back != 0);
		scanout_clear_slot(screen, GFX_LEFT);
		if (screen == GFX_TOP)
			scanout_clear_slot(screen, GFX_RIGHT);
	}
	if (screen == GFX_TOP)
		gfxSet3D(false);
}

BB_MENU_DATA u32 video_top_swaps;
BB_MENU_DATA u32 video_top_swap_tick;

bool __real_gspPresentBuffer(unsigned screen, unsigned swap,
	const void *fb_a, const void *fb_b, u32 stride, u32 mode);

__attribute__((__noinline__, BB_MENU_SECTION("text"))) bool __wrap_gspPresentBuffer(unsigned screen, unsigned swap,
	const void *fb_a, const void *fb_b, u32 stride, u32 mode)
{
	unsigned mask = 1u << screen;
	if (!(scanout_seeded & mask)) {
		scanout_clear_screen(screen);
		scanout_seeded |= mask;
	}
	bool replaced = __real_gspPresentBuffer(screen, swap, fb_a, fb_b, stride, mode);
	if (screen == GSP_SCREEN_TOP) {
		__atomic_store_n(&video_top_swap_tick, (u32)svcGetSystemTick(), __ATOMIC_RELAXED);
		__atomic_store_n(&video_top_swaps, video_top_swaps + 1, __ATOMIC_RELEASE);
	}
	return replaced;
}
