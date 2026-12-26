/* Game Boy layered 3D: the two eyes are mirror images around the picture's center. For a known row and every slider
 * strength: the shifts are half of each layer's disparity each way (the odd pixel to one eye), slider 0 gives two
 * identical flat pictures, and at full strength the pictures are exactly the layers moved 2 / 1 / -1 px each way with
 * the background past either edge taken from the edge strips. */
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include "bb_stereo_row.h"

using namespace gambatte;
enum { W = BB_GB_STEREO_WIDTH, E = BB_GB_STEREO_EDGE };

static bb_gb_stereo_row row;

static uint16_t bg(int x) { return (uint16_t)(0x1000 + x); }   /* background column x, also outside 0..159 */
static uint16_t sprite(int x) { return (uint16_t)(0x8000 + x); }

static void fill(bool window, bool objects)
{
	memset(&row, 0, sizeof row);
	for (int x = 0; x < W; ++x) {
		row.base[x] = bg(x);
		row.flags[x] = (x % 7) ? 0 : BB_GB_BG_BLOCKS;   /* some opaque background pixels */
		row.object[x] = sprite(x);
	}
	for (int i = 0; i < E; ++i) {
		row.edge[i] = bg(i - E);
		row.edge_right[i] = bg(W + i);
	}
	if (window)
		for (int x = 100; x < W; ++x) row.flags[x] |= BB_GB_WINDOW;
	if (objects) {
		for (int x = 20; x < 28; ++x) row.flags[x] = BB_GB_OBJ | BB_GB_OBJ_BEHIND;   /* far sprite */
		for (int x = 40; x < 48; ++x) row.flags[x] = BB_GB_OBJ;                      /* near sprite, on color zero */
	}
}

static void eyes(unsigned strength, bool window, bool objects, uint16_t *l, uint16_t *r)
{
	unsigned features = (window ? BB_GB_WINDOW : 0) | (objects ? BB_GB_OBJ : 0);
	StereoShifts const rs = stereoShifts(strength, true), ls = stereoShifts(strength, false);
	stereoRow(row, r, rs.bg, rs.scenery, rs.actor, features, objects ? 20 : W, objects ? 47 : -1);
	stereoRow(row, l, ls.bg, ls.scenery, ls.actor, features, objects ? 20 : W, objects ? 47 : -1);
}

int main(void)
{
	uint16_t l[W], r[W];
	/* The shifts: mirrored, and together the layer's whole disparity, at every strength; edges fill both ends. */
	for (unsigned s = 0; s <= 256; ++s) {
		StereoShifts const rs = stereoShifts(s, true), ls = stereoShifts(s, false);
		int const bgd = (4 * s + 128) / 256, objd = (2 * s + 128) / 256;
		assert(rs.bg - ls.bg == bgd && rs.scenery - ls.scenery == objd && rs.actor - ls.actor == -objd);
		assert(rs.bg >= 0 && ls.bg <= 0 && rs.scenery >= 0 && ls.scenery <= 0 && rs.actor <= 0 && ls.actor >= 0);
		assert(rs.bg + ls.bg >= 0 && rs.bg + ls.bg <= 1 && rs.bg <= 2 && -ls.bg <= 2);   /* centered to half a pixel */
		assert(rs.scenery + ls.scenery >= 0 && rs.scenery + ls.scenery <= 1);
		assert(rs.actor + ls.actor >= 0 && rs.actor + ls.actor <= 1);
		if (bgd % 2 == 0) assert(rs.bg == -ls.bg);
		if (objd % 2 == 0) assert(rs.scenery == -ls.scenery && rs.actor == -ls.actor);
		fill(false, false);
		eyes(s, false, false, l, r);
		for (int x = 0; x < W; ++x) {
			assert(r[x] == bg(x - rs.bg));
			assert(l[x] == bg(x - ls.bg));
		}
	}
	StereoShifts const full = stereoShifts(256, true), fullLeft = stereoShifts(256, false);
	assert(full.bg == 2 && fullLeft.bg == -2 && full.scenery == 1 && fullLeft.scenery == -1);
	assert(full.actor == -1 && fullLeft.actor == 1);

	/* Slider 0: two identical pictures, the flat one, centered. */
	fill(true, true);
	eyes(0, true, true, l, r);
	assert(!memcmp(l, r, sizeof l));
	fill(false, false);
	eyes(0, false, false, l, r);
	assert(!memcmp(l, r, sizeof l) && !memcmp(l, row.base, sizeof l));

	/* Full strength, background only: right = background moved 2 right, left = 2 left; edges fill both ends. */
	fill(false, false);
	eyes(256, false, false, l, r);
	for (int x = 0; x < W; ++x) {
		assert(r[x] == bg(x - 2));   /* x < 2 reads the left strip: bg(-2..-1) */
		assert(l[x] == bg(x + 2));   /* x >= 158 reads the right strip: bg(160..161) */
	}
	/* Mirror: the left eye is the right eye reflected about the picture's center (columns 2..157 match). */
	for (int x = 2; x < W - 2; ++x) assert(l[x - 2] == r[x + 2]);

	/* Full strength with sprites: far sprite moves +1 / -1, near sprite -1 / +1; where nothing blocks them. */
	fill(false, true);
	for (int x = 0; x < W; ++x) row.flags[x] &= BB_GB_OBJ | BB_GB_OBJ_BEHIND;   /* transparent background */
	eyes(256, false, true, l, r);
	assert(r[21] == sprite(20) && l[19] == sprite(20));   /* far: scenery */
	assert(r[28] == sprite(27) && l[26] == sprite(27));
	assert(r[39] == sprite(40) && l[41] == sprite(40));   /* near: actor */
	assert(r[46] == sprite(47) && l[48] == sprite(47));

	/* A window stays where it is in both eyes, including the last column; the background beside it moves. */
	fill(true, false);
	eyes(256, true, false, l, r);
	for (int x = 100; x < W; ++x) assert(l[x] == bg(x) && r[x] == bg(x));
	assert(r[50] == bg(48) && l[50] == bg(52));

	/* Left eye next to a window: the background that would slide in from under the window (x 100..101) is not shown;
	 * the columns before the window keep their own background. */
	fill(true, false);
	eyes(256, true, false, l, r);
	for (int x = 98; x < 100; ++x) assert(l[x] == bg(x));
	assert(l[97] == bg(99));   /* the first column the shift can still take from outside the window */

	/* Opaque background in the strip past column 159 hides a far sprite there in the left eye, a clear one does not. */
	fill(false, false);
	for (int x = 0; x < W; ++x) row.flags[x] = 0;
	row.flags[158] = row.flags[159] = BB_GB_OBJ | BB_GB_OBJ_BEHIND;
	row.edge_right_flags[0] = BB_GB_BG_BLOCKS;   /* background column 160, shown at x 158 in the left eye */
	{
		unsigned features = BB_GB_OBJ;
		StereoShifts const ls = stereoShifts(256, false);
		stereoRow(row, l, ls.bg, ls.scenery, ls.actor, features, 158, 159);
		assert(l[158] == row.edge_right[0] && l[158] != sprite(159));   /* the sprite pixel for x 158 is hidden */
		assert(l[157] == sprite(158));                                  /* the one over clear background shows */
		row.edge_right_flags[0] = 0;
		stereoRow(row, l, ls.bg, ls.scenery, ls.actor, features, 158, 159);
		assert(l[158] == sprite(159));                                  /* clearing the strip pixel reveals it */
		/* The strip is the real next background: column 160 is not column 0. */
		for (int i = 0; i < 2; ++i) assert(row.edge_right[i] == bg(W + i) && row.edge_right[i] != row.base[i]);
	}

	puts("Game Boy layered 3D eyes: mirrored shifts at every strength, slider 0 flat and centered, edges filled both sides, window fixed: PASS");
	return 0;
}
