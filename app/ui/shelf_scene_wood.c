#ifdef __3DS__
#pragma GCC optimize("Oz")
#endif
#include "cold_code.h"
#include "shelf_scene_internal.h"
#include "shelf_workers.h"

const short shelf_scene_grain_region[G_COUNT][4] = {
	{ 0, 0, 512, 64 }, { 0, 64, 512, 32 }, { 0, 96, 512, 32 }, { 0, 128, 256, 256 }, { 256, 128, 64, 256 },
	{ 320, 128, 192, 128 }, { 320, 256, 192, 128 }, { 0, 384, 256, 128 }, { 256, 384, 128, 32 } };

/* The finished grain reaches the texture in 32 KiB slices, one per frame (a whole 256 KiB copy and cache
 * store took ~4-7 ms of one Old 3DS menu frame, over its ~1.5 ms step budget).
 * Worker execution lives permanently in app/ui/shelf_grain_worker.c (BreadBox.elf). */
enum { GRAIN_SLICE = 32 * 1024 };
static size_t grain_upload_off;

BB_MENU_CODE void shelf_scene_grain_step(void)
{
	int state = bb_shelf_grain_state();
	if (!shelf_scene_state.grain.data) return;
	const uint8_t *buf = bb_shelf_grain_buffer();
	if (state == 2 && buf) {
		size_t total = shelf_scene_state.grain.size, at = grain_upload_off;
		size_t n = total - at < GRAIN_SLICE ? total - at : GRAIN_SLICE;
		memcpy((u8 *)shelf_scene_state.grain.data + at, buf + at, n);
		svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)shelf_scene_state.grain.data + at, n);
		grain_upload_off = at + n;
		if (at + n >= total) {
			bb_shelf_grain_done_upload();
			grain_upload_off = 0;
		}
		return;
	}
	if (state || !buf) return;
	bb_shelf_grain_step_worker();
}

void shelf_scene_grain_start(C3D_Tex *t)
{
	memset(t->data, 128, t->size);
	grain_upload_off = 0;
	bb_shelf_grain_init(t->size);
	shelf_scene_grain_step();
}

// White radial light (LA8) and the matching darkness away from a light (A8).
bool shelf_scene_radial(C3D_Tex *t, bool dark)
{
	if (!C3D_TexInit(t, 64, 64, dark ? GPU_A8 : GPU_LA8)) return false;
	u8 *d = t->data;
	for (int y = 0; y < 64; y++)
		for (int x = 0; x < 64; x++) {
			float r = sqrtf((x - 31.5f) * (x - 31.5f) + (y - 31.5f) * (y - 31.5f)) / 32;
			if (dark) d[texel(x, y, 64)] = (u8)(255 * clampf(r < .06f ? 0 : r < .55f ? (r - .06f) / .49f * .35f : .35f + (r - .55f) / .45f * .65f, 0, 1));
			else {
				float a = r >= 1 ? 0 : (1 - r) * (1 - r);
				u32 i = texel(x, y, 64);
				d[2 * i] = (u8)(255 * a);   // alpha
				d[2 * i + 1] = 255;         // luminance
			}
		}
	C3D_TexSetFilter(t, GPU_LINEAR, GPU_LINEAR);
	C3D_TexSetWrap(t, GPU_CLAMP_TO_EDGE, GPU_CLAMP_TO_EDGE);
	svcStoreProcessDataCache(CUR_PROCESS_HANDLE, (u32)t->data, t->size);
	return true;
}
