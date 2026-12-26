/* Worker-safe CPU TV bake, curved-glass lookup maps, cover resampling, and
 * deferred bb_index job entry point. Kept permanently in BreadBox.elf so both
 * home_continue_worker.c and home.bbh's room_scene.c share one implementation
 * with zero home.bbh function pointers queued on bb_index. GPL-2.0-or-later. */
#include <3ds.h>
#include <citro3d.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include <tex3ds.h>
#include "app_log.h"
#include "bb_index.h"
#include "cold_code.h"
#include "room.h"
#include "room_workers.h"

BB_MENU_OBJECT_TEXT_CONST;

static u16 *tv_map BB_LATE_BSS;   /* the TV's glass (room_scene_tv_bake) */
static u8 *tv_k BB_LATE_BSS;
static int tv_active BB_LATE_BSS; /* count of deferred tv_worker jobs still running */

/* RGBA5551/RGB565, rows top first -> PICA 8x8 tiles in Morton order (first row
 * in memory = the top, t = 1, as savestates.c uploads its thumbnails). */
void room_tv_tile16(u16 *dst, const u16 *src, int w, int h)
{
	for (int y = 0; y < h; y++)
		for (int x = 0; x < w; x++) {
			u32 i = (((y >> 3) * (w >> 3) + (x >> 3)) << 6) |
				(x & 1) | ((y & 1) << 1) | ((x & 2) << 1) | ((y & 2) << 2) | ((x & 4) << 2) | ((y & 4) << 3);
			dst[i] = src[y * w + x];
		}
}

static bool tv_maps(void)
{
	if (tv_map) return true;
	u64 start = svcGetSystemTick();
	tv_map = malloc(256 * 192 * 2);
	tv_k = malloc(256 * 192);
	if (!tv_map || !tv_k) { free(tv_map); free(tv_k); tv_map = NULL; tv_k = NULL; return false; }
	for (int y = 0; y < 192; y++)
		for (int x = 0; x < 256; x++) {
			float u = (x + .5f) / 128 - 1, v = (y + .5f) / 96 - 1;
			float cu = u * (1 + .07f * v * v), cv = v * (1 + .09f * u * u);
			int i = y * 256 + x;
			if (fabsf(cu) > 1 || fabsf(cv) > 1) tv_map[i] = 0xffff;
			else {
				int sx = (int)((cu + 1) * 128), sy = (int)((cv + 1) * 96);
				tv_map[i] = (u16)((sy > 191 ? 191 : sy) * 256 + (sx > 255 ? 255 : sx));
			}
			float k = (y & 1 ? .8f : 1) * (1 - .32f * (u * u + v * v) * .5f);
			tv_k[i] = (u8)(k * 255);
		}
	log_printf("room: tv_maps worker %lu us\n", (unsigned long)((svcGetSystemTick() - start) / (SYSCLOCK_ARM11 / 1000000)));
	return true;
}

static u16 rgb565i(int r, int g, int b)
{
	r = r > 255 ? 255 : r; g = g > 255 ? 255 : g; b = b > 255 ? 255 : b;
	return (u16)((r >> 3) << 11 | (g >> 2) << 5 | b >> 3);
}

/* Worker-only CPU bake; the single index worker initializes immutable maps.
 * Both the Continue probe and cover/snow jobs use the identical pixel operations. */
bool room_scene_tv_bake(const u16 *px, u16 *tiled, u16 *card)
{
	if (!tv_maps()) return false;
	u16 *out = calloc(256 * 256, 2);
	if (!out) return false;
	uint32_t seed = 0x2545f491u;
	for (int i = 0; i < 256 * 192; i++) {
		int k = tv_k[i], r, g, b;
		if (px) {
			u16 m = tv_map[i];
			if (m == 0xffff) continue;
			u16 c = px[m];
			r = (c >> 11) * 527 >> 6; g = ((c >> 5) & 63) * 259 >> 6; b = (c & 31) * 527 >> 6;
			int avg = (r + g + b) / 3, glow = avg > 140 ? (avg - 140) * 57 >> 8 : 0;
			r = (r * 271 >> 8) + glow; g = (g * 271 >> 8) + glow; b = (b * 271 >> 8) + glow;
		} else {
			seed = seed * 1664525u + 1013904223u;
			r = g = b = 31 + (int)(140 * (seed >> 24) >> 8);
		}
		out[i] = rgb565i(r * k >> 8, g * k >> 8, (b * k >> 8) * 264 >> 8);
	}
	for (int i = 0; i < 64 * 256 && !px; i++) out[192 * 256 + i] = out[i];
	room_tv_tile16(tiled, out, 256, 256);

	if (card && px) {
		memset(out, 0, 256 * 256 * 2);
		memcpy(out, px, 256 * 192 * 2);
		room_tv_tile16(card, out, 256, 256);
	}
	free(out);
	return true;
}

static void tv_resample(const C3D_Tex *t, const Tex3DS_SubTexture *sub, u16 *px)
{
	const u16 *d = t->data;
	float aspect = sub->height ? (float)sub->width / sub->height : 4 / 3.0f, w = fminf(256, 192 * aspect), x0 = (256 - w) / 2;
	for (int y = 0; y < 192; y++)
		for (int x = 0; x < 256; x++) {
			if (x < x0 || x >= x0 + w) { px[y * 256 + x] = 0; continue; }
			float tu = sub->left + (sub->right - sub->left) * (x - x0 + .5f) / w, tv = sub->top + (sub->bottom - sub->top) * (y + .5f) / 192;
			int sx = (int)(tu * t->width), sy = (int)((1 - tv) * t->height);
			sx = sx < 0 ? 0 : sx >= t->width ? t->width - 1 : sx;
			sy = sy < 0 ? 0 : sy >= t->height ? t->height - 1 : sy;
			px[y * 256 + x] = d[(((sy >> 3) * (t->width >> 3) + (sx >> 3)) << 6) | (sx & 1) | ((sy & 1) << 1) | ((sx & 2) << 1) | ((sy & 2) << 2) | ((sx & 4) << 2) | ((sy & 4) << 3)];
		}
}

static void tv_worker(void *arg)
{
	bb_room_tv_job *j = arg;
	if (!bb_index_cancelled()) {
		if (j->source) tv_resample(&j->tex, &j->sub, j->pixels);
		j->ok = room_scene_tv_bake(j->snow ? NULL : j->pixels, j->tiled, NULL);
	}
	__atomic_store_n(&j->done, 1, __ATOMIC_RELEASE);
	__atomic_sub_fetch(&tv_active, 1, __ATOMIC_RELEASE);
}

bool bb_room_tv_defer(bb_room_tv_job *j)
{
	if (!j) return false;
	__atomic_add_fetch(&tv_active, 1, __ATOMIC_ACQUIRE);
	if (bb_index_defer_visible(tv_worker, j))
		return true;
	__atomic_sub_fetch(&tv_active, 1, __ATOMIC_RELEASE);
	return false;
}

void room_scene_tv_maps_release(void)
{
	if (__atomic_load_n(&tv_active, __ATOMIC_ACQUIRE) != 0)
		return; /* still owned by a cancelled worker after a timed join */
	free(tv_map);
	free(tv_k);
	tv_map = NULL;
	tv_k = NULL;
}
