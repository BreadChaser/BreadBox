/* Which way writing runs down a spine (menu thread, pure). North American boxes read from the top of the spine
 * down, letter tops toward the front cover (the right edge of the quad). The lettering (a quarter turn clockwise)
 * and a logo picture both use these, and tests/spine_direction pins them. SPDX-License-Identifier: GPL-2.0-or-later */
#ifndef BB_SPINE_DIRECTION_H
#define BB_SPINE_DIRECTION_H
#include <math.h>

#define BB_SPINE_TEXT_TURN 1.57079632679f   /* C2D_ViewRotate angle of the lettering: a quarter turn clockwise */

/* End the oval crop at its final texel center to keep linear filtering
 * from pulling in the lettering below it in a cached maker mark. */
static inline float bb_spine_oval_bottom(int oval_rows, int texture_height)
{
	return 1 - (oval_rows - .5f) / texture_height;
}

/* The shelf lip covers the bottom of the carton in close-up. */
static inline float bb_spine_oval_top(float y, float height, float length)
{
	return roundf(y + height * .85f - length);
}

/* Allow room around automatic ink for the carton's side bevels. */
static inline float bb_spine_title_width(float width)
{
	return fmaxf(1, width - 6);
}

/* A wide title is turned head to foot. A tall carton can give width-limited
 * lettering up to 15% extra length, within the title area above its foot mark. */
static inline float bb_spine_logo_length(float width, float height, float scale, float room, int tall_carton)
{
	const float length = width * scale;
	if (!tall_carton || width < 1.5f * height) return length;
	return fminf(room, fminf(2 * width, 1.15f * length));
}

/* Compact artwork that cannot read down the spine gets the typeset title. */
static inline int bb_spine_logo_readable(float natural_length, float title_width)
{
	return natural_length >= 1.85f * title_width;
}

/* The logo quad's corners, in the order top-left, top-right, bottom-right, bottom-left of the rotated quad on the
 * spine: texture u runs down the spine, v (the picture's top) points right. */
static inline void bb_spine_logo_uv(float left, float bottom, float right, float top, float uv[4][2])
{
	const float c[4][2] = { { left, bottom }, { left, top }, { right, top }, { right, bottom } };
	for (int i = 0; i < 4; i++) { uv[i][0] = c[i][0]; uv[i][1] = c[i][1]; }
}
#endif
