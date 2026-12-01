#ifndef GAMBATTE_BB_STEREO_ROW_H
#define GAMBATTE_BB_STEREO_ROW_H

#include "bb_gb_stereo.h"
#include <cstring>

namespace gambatte {

static inline void stereoRow(const bb_gb_stereo_row &row, uint16_t *out,
                             int bg, int scenery, int actor,
                             unsigned features, int firstObject, int lastObject) {
	const int width = BB_GB_STEREO_WIDTH;
	uint8_t baseFlags[BB_GB_STEREO_WIDTH];
	for (int x = 0; x < width; ++x) {
		int src = x - bg;
		if ((row.flags[x] & BB_GB_WINDOW) || (src >= 0 && (row.flags[src] & BB_GB_WINDOW)))
			src = x;
		out[x] = src < 0 ? row.edge[BB_GB_STEREO_EDGE + src] : row.base[src];
		baseFlags[x] = src < 0 ? row.edge_flags[BB_GB_STEREO_EDGE + src] : row.flags[src];
	}

	if (!(features & BB_GB_OBJ))
		return;
	for (int layer = 0; layer < 2; ++layer) {
		int const shift = layer ? actor : scenery;
		unsigned const object = BB_GB_OBJ | (layer ? 0 : BB_GB_OBJ_BEHIND);
		for (int x = firstObject; x <= lastObject; ++x) {
			int const dst = x + shift;
			if ((row.flags[x] & (BB_GB_OBJ | BB_GB_OBJ_BEHIND)) != object
					|| static_cast<unsigned>(dst) >= width)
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
