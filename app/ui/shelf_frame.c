/* Resident trampolines for shelf_frame box/title rules (implementation lives in
 * modules/resident/shelf_frame.c on 3DS and is included directly for host tests).
 * Menu/shelf callers only (shelf_geometry, shelf_scene, shelf_scene_title, spine_caps).
 * GPL-2.0-or-later. */
#include "shelf_frame.h"
#include "cold_code.h"

BB_MENU_OBJECT;

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"

static inline const bb_shelf_frame_api *sf_api(void)
{
	const bb_resident_exports *e = bb_resident_exports_get();
	return e ? e->shelf_frame : NULL;
}

void shelf_frame_title(char *title, size_t cap, const char *const *types)
{
	const bb_shelf_frame_api *a = sf_api();
	if (a) a->title(title, cap, types);
}

float shelf_frame_scale(const float box_thw[3], const float clip_thw[3])
{
	const bb_shelf_frame_api *a = sf_api();
	return a ? a->scale(box_thw, clip_thw) : 1.0f;
}

void shelf_frame_rig(float cam[6], const float pivot[3], float k)
{
	const bb_shelf_frame_api *a = sf_api();
	if (a) a->rig(cam, pivot, k);
}

void shelf_frame_cover(float rect[4], float picture_w, float picture_h, float front_w, float front_h)
{
	const bb_shelf_frame_api *a = sf_api();
	if (a) a->cover(rect, picture_w, picture_h, front_w, front_h);
}

int shelf_frame_cells(int boxes, float thinnest, float cubby, int most)
{
	const bb_shelf_frame_api *a = sf_api();
	return a ? a->cells(boxes, thinnest, cubby, most) : 1;
}

int shelf_frame_title_set(const char *title, float mid, float y0, float len, float across, float most,
                          shelf_frame_measure measure, void *ctx, shelf_frame_set *out)
{
	const bb_shelf_frame_api *a = sf_api();
	return a ? a->title_set(title, mid, y0, len, across, most, measure, ctx, out) : 0;
}

int shelf_frame_jewel_title_set(const char *title, float mid, float y0, float len, float across, float most, float least,
                                float narrow, float track, shelf_frame_measure measure, void *ctx, shelf_frame_set *out)
{
	const bb_shelf_frame_api *a = sf_api();
	return a ? a->jewel_title_set(title, mid, y0, len, across, most, least, narrow, track, measure, ctx, out) : 0;
}

int shelf_frame_jewel_steps_set(const char *title, float mid, float y0, float len, int sizes,
                                shelf_frame_step_measure measure, void *ctx, shelf_frame_set *out)
{
	const bb_shelf_frame_api *a = sf_api();
	return a ? a->jewel_steps_set(title, mid, y0, len, sizes, measure, ctx, out) : 0;
}
#else
BB_MENU_TEXT_STRINGS;
#include "../../modules/resident/shelf_frame.c"
#endif
