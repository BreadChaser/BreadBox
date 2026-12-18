#include "shelf_scene_internal.h"
#include "spine_finish.h"

BB_MENU_OBJECT;

enum {
	GRAIN_SIZE = 32,
	GRAIN_NEUTRAL = 243,
	GRAIN_SPREAD = 12,
	INLAY_GRAIN_ALPHA = 32,
	TOP_RETURN_LIGHT = 16,
};
#define FOLD_WIDTH .025f
#define FOLD_SHADE .90f
#define CUT_EDGE_SHADE .56f
#define TOP_RETURN_HEIGHT .0125f

static C3D_Tex grain BB_LATE_BSS;

bool spine_finish_open(void)
{
	if (grain.data) return true;
	// C3D_TexInit uses linear memory, so the CPU can fill this texture directly.
	if (!C3D_TexInit(&grain, GRAIN_SIZE, GRAIN_SIZE, GPU_L8)) return false;
	u8 *data = grain.data;
	u32 rng = 0x04255815;
	for (unsigned y = 0; y < GRAIN_SIZE; y++)
		for (unsigned x = 0; x < GRAIN_SIZE / 2; x++) {
			rng ^= rng << 13;
			rng ^= rng >> 17;
			rng ^= rng << 5;
			int n = (int)(rng % (2 * GRAIN_SPREAD + 1)) - GRAIN_SPREAD;
			data[texel(x, y, GRAIN_SIZE)] = GRAIN_NEUTRAL + n;
			// Pair the offsets to keep the tile neutral, with the complement well away.
			data[texel(x ^ 17, y ^ 13, GRAIN_SIZE)] = GRAIN_NEUTRAL - n;
		}
	C3D_TexSetFilter(&grain, GPU_NEAREST, GPU_NEAREST);
	C3D_TexSetWrap(&grain, GPU_REPEAT, GPU_REPEAT);
	C3D_TexFlush(&grain);
	return true;
}

void spine_finish_close(void)
{
	if (grain.data) C3D_TexDelete(&grain);
	memset(&grain, 0, sizeof(grain));
}

static int grain_ink(int c)
{
	return (c * 255 + GRAIN_NEUTRAL / 2) / GRAIN_NEUTRAL;
}

void spine_finish(float x, float y, float w, float h, int kind, u32 stock, u32 seed)
{
	if (!grain.data) return;
	bool inlay = kind == SPINE_FINISH_INLAY;
	if (inlay) {
		// Keep the existing rails and end caps clear of the paper texture.
		x += K; y += K; w -= 2 * K; h -= 2 * K;
	}
	if (w <= 0 || h <= 0) return;

	seed ^= seed >> 16;
	float u = (float)(seed & (GRAIN_SIZE - 1)) / GRAIN_SIZE;
	float v = 1 - (float)((seed >> 5) & (GRAIN_SIZE - 1)) / GRAIN_SIZE;
	// Carton fibres span two bake texels so they survive perspective sampling.
	float pitch = GRAIN_SIZE * (inlay ? 1.f : 2.f);
	float u1 = u + w / pitch, v1 = v - h / pitch;
	const float p[4][2] = { { x, y }, { x + w, y }, { x + w, y + h }, { x, y + h } };
	const float uv[4][2] = { { u, v }, { u1, v }, { u1, v1 }, { u, v1 } };
	// Cancel the tile's neutral level when modulating the stock. White clips
	// the compensation by at most twelve 8-bit steps.
	u32 tint = shelf_scene_rgba(grain_ink(ch(stock, 0)), grain_ink(ch(stock, 1)),
		grain_ink(ch(stock, 2)), inlay ? INLAY_GRAIN_ALPHA : 255);
	const u32 c[4] = { tint, tint, tint, tint };
	shelf_scene_tquad(&grain, p, uv, c);
	if (inlay) return;

	float side = fmaxf(1, roundf(w * FOLD_WIDTH));
	if (w > 2 * side) {
		rect(x, y, side, h, shelf_scene_shade(stock, FOLD_SHADE));
		rect(x + w - side, y, side, h, shelf_scene_shade(stock, CUT_EDGE_SHADE));
		// A little exposed paper at the tucked corner, clear of the print.
		float wear = fminf(h, K * (2 + ((seed >> 10) & 3)));
		rect(x, y, side, wear, shelf_scene_mix(stock, 0xffd8e4e9, .38f));
		x += side; w -= 2 * side;
	}
	float top = fmaxf(1, roundf(h * TOP_RETURN_HEIGHT));
	u32 lit = shelf_scene_rgba(ch(stock, 0) + TOP_RETURN_LIGHT, ch(stock, 1) + TOP_RETURN_LIGHT,
		ch(stock, 2) + TOP_RETURN_LIGHT, 255);
	rect(x, y, w, top, lit);
}
