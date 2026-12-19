/* NES spine direction and fit. SPDX-License-Identifier: GPL-2.0-or-later */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "spine_direction.h"

int main(void)
{
	/* At the crop boundary, a bilinear sample hits the final oval row
	 * exactly. The following row can contain the old caption. */
	assert((1 - bb_spine_oval_bottom(32, 64)) * 64 - .5f == 31);
	assert((1 - bb_spine_oval_bottom(64, 64)) * 64 - .5f == 63);
	/* Even the longest mark sits above the lip and below the title. */
	assert(bb_spine_oval_top(20, 220, 46) == 161);
	assert(bb_spine_title_width(32) == 26);
	assert(bb_spine_title_width(4) == 1);
	/* A near-square print falls back to text. A turnable wordmark survives. */
	assert(!bb_spine_logo_readable(26, bb_spine_title_width(32)));
	assert(!bb_spine_logo_readable(48, bb_spine_title_width(32)));
	assert(bb_spine_logo_readable(49, bb_spine_title_width(32)));
	assert(bb_spine_logo_readable(80, bb_spine_title_width(32)));
	/* writing runs down the spine, letter tops toward the front: the lettering's quarter turn clockwise and the logo quad */
	{
		/* lettering: text +x turned by the angle; screen y grows down, rotation by a clockwise angle: (1,0) -> (cos,sin) */
		const float ax = cosf(BB_SPINE_TEXT_TURN), ay = sinf(BB_SPINE_TEXT_TURN);   /* advance direction */
		const float tx = sinf(BB_SPINE_TEXT_TURN), ty = -cosf(BB_SPINE_TEXT_TURN);   /* the letters' up (0,-1) turned: (-sin... ) */
		assert(fabsf(ax) < 1e-4f && ay > .99f);        /* advance runs down the spine */
		assert(-ty < 1e-4f && fabsf(tx) > .99f);
		/* the up of a letter, (0,-1) rotated: (sin, -cos) -> (+1, 0): toward the right (front) edge */
		assert(tx > .99f);
		/* logo: corners TL TR BR BL; picture left/right = u, picture top = v */
		float uv[4][2];
		bb_spine_logo_uv(.0f, .25f, .5f, .75f, uv);   /* left bottom right top */
		/* the picture's right edge (u = right) sits on the lower corners of the quad: it ends at the foot */
		assert(uv[2][0] == .5f && uv[3][0] == .5f && uv[0][0] == .0f && uv[1][0] == .0f);
		/* the picture's top (v = top) sits on the right corners (TR, BR): letter tops toward the front */
		assert(uv[1][1] == .75f && uv[2][1] == .75f && uv[0][1] == .25f && uv[3][1] == .25f);

		/* A wide, asymmetric 84 × 24 cut, fit into a 20 × 100 title panel.
		 * Its upper-left mark reaches the upper-right of the printed title. */
		const float width = 84, height = 24, across = 20, room = 100;
		const float scale = fminf(across / height, room / width);
		assert(roundf(scale * height) == 20);
		assert(roundf(bb_spine_logo_length(width, height, scale, room, 1)) == 81);
		assert(uv[1][0] == .0f && uv[1][1] == .75f);
		assert(bb_spine_logo_length(width, height, .5f, 42, 1) == 42);
		assert(bb_spine_logo_length(width, height, scale, room, 0) == width * scale);
		assert(bb_spine_logo_length(30, 24, scale, room, 1) == 30 * scale);
	}
	puts("nes spine fit: PASS");
	return 0;
}
