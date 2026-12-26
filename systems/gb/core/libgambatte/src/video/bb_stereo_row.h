#ifndef GAMBATTE_BB_STEREO_ROW_H
#define GAMBATTE_BB_STEREO_ROW_H

#include "bb_gb_stereo.h"
#include <cstring>

namespace gambatte {

/* How far each layer moves in one eye at a slider strength (0..256). Each layer has a disparity (right eye minus left
 * eye: 4 px background, 2 px far sprites, -2 px near sprites at full strength) and the two eyes share it evenly, half
 * each way, so the pair is centered on the picture at every slider position. A disparity that is odd in whole pixels
 * gives its extra pixel to the right eye for far layers and to the left eye for near ones. The window stays on the
 * screen plane. */

/* GB has a single playfield BG scaled 1.67x-2.5x on the 3DS top screen, so 4 GB px BG + -2 GB px actor = 6 GB px
 * (10.0 3DS px at Fit / 15.0 3DS px at Stretch), staying cleanly inside comfortable 3DS binocular fusion at max
 * slider. BB_GB_STEREO_EDGE stays 8 so the stereo row ABI is unchanged. */
enum { BB_GB_STEREO_BG_MAX = 4 };

struct StereoShifts {
	int bg, scenery, actor;
};

static inline StereoShifts stereoShifts(unsigned strength, bool rightEye) {
	int const bg = (BB_GB_STEREO_BG_MAX * strength + 128) / 256;
	int const object = (2 * strength + 128) / 256;
	StereoShifts s;
	if (rightEye) {
		s.bg = (bg + 1) / 2, s.scenery = (object + 1) / 2, s.actor = -(object / 2);
	} else {
		s.bg = -(bg / 2), s.scenery = -(object / 2), s.actor = (object + 1) / 2;
	}
	return s;
}

/* One eye's row. bg, scenery and actor are this eye's shifts in pixels (positive moves right); the background beyond
 * the picture's left or right edge comes from the edge strips the PPU read from the tile map. */
static inline void stereoRow(const bb_gb_stereo_row &row, uint16_t *out,
                             int bg, int scenery, int actor,
                             unsigned features, int firstObject, int lastObject) {
	const int width = BB_GB_STEREO_WIDTH;
	uint8_t baseFlags[BB_GB_STEREO_WIDTH];
	if (!(features & BB_GB_WINDOW)) {
		/* No window: the background is one shifted copy. */
		int const lead = bg > 0 ? bg : 0, trail = bg < 0 ? -bg : 0, body = width - lead - trail;
		if (lead) {
			std::memcpy(out, row.edge + BB_GB_STEREO_EDGE - lead, lead * sizeof(*out));
			std::memcpy(baseFlags, row.edge_flags + BB_GB_STEREO_EDGE - lead, lead);
		}
		std::memcpy(out + lead, row.base + trail, body * sizeof(*out));
		std::memcpy(baseFlags + lead, row.flags + trail, body);
		if (trail) {
			std::memcpy(out + width - trail, row.edge_right, trail * sizeof(*out));
			std::memcpy(baseFlags + width - trail, row.edge_right_flags, trail);
		}
	} else for (int x = 0; x < width; ++x) {
		int src = x - bg;
		if ((row.flags[x] & BB_GB_WINDOW) || (src >= 0 && src < width && (row.flags[src] & BB_GB_WINDOW)))
			src = x;
		if (src < 0) {
			out[x] = row.edge[BB_GB_STEREO_EDGE + src];
			baseFlags[x] = row.edge_flags[BB_GB_STEREO_EDGE + src];
		} else if (src >= width) {
			out[x] = row.edge_right[src - width];
			baseFlags[x] = row.edge_right_flags[src - width];
		} else {
			out[x] = row.base[src];
			baseFlags[x] = row.flags[src];
		}
	}

	if (!(features & BB_GB_OBJ))
		return;
	for (int layer = 0; layer < 2; ++layer) {
		int const shift = layer ? actor : scenery;
		unsigned const object = BB_GB_OBJ | (layer ? 0 : BB_GB_OBJ_BEHIND);
		for (int x = firstObject; x <= lastObject; ++x) {
			int const dst = x + shift;
			if ((row.flags[x] & (BB_GB_OBJ | BB_GB_OBJ_BEHIND)) != object
					|| static_cast<unsigned>(dst) >= static_cast<unsigned>(width))
				continue;
			unsigned const base = baseFlags[dst];
			if ((base & BB_GB_BG_BLOCKS) && (!layer || (base & BB_GB_BG_PRIORITY)))
				continue;
			out[dst] = row.object[x];
		}
	}
}

}
#endif
