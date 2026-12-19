#include "bb_forwarder_icon.h"
#include "covers_pack.h"


static uint16_t pixel(const uint16_t *tiled, unsigned x, unsigned y)
{
	unsigned tx = x & 7, ty = y & 7;
	unsigned z = (tx & 1) | (ty & 1) << 1 | (tx & 2) << 1 | (ty & 2) << 2 |
		     (tx & 4) << 2 | (ty & 4) << 3;
	return tiled[((y / 8) * (COVER_TEX / 8) + x / 8) * 64 + z];
}

bool bb_forwarder_cover_pixels(const uint16_t *tiled, unsigned w, unsigned h,
			       uint16_t icon[BB_FORWARDER_ICON_PIXELS])
{
	if (!tiled || !icon || !w || !h || w > COVER_TEX || h > COVER_TEX)
		return false;

	const unsigned n = BB_FORWARDER_ICON_WIDTH;
	const unsigned max = w > h ? w : h;
	unsigned fit_w = (w * n + max - 1) / max, fit_h = (h * n + max - 1) / max;
	unsigned left = (n - fit_w) / 2, top = (n - fit_h) / 2;
	for (unsigned y = 0; y < n; ++y) {
		for (unsigned x = 0; x < n; ++x) {
			unsigned col = x < left ? 0 : x - left;
			unsigned row = y < top ? 0 : y - top;
			if (col >= fit_w)
				col = fit_w - 1;
			if (row >= fit_h)
				row = fit_h - 1;
			unsigned sx = (2 * col + 1) * w / (2 * fit_w);
			unsigned sy = (2 * row + 1) * h / (2 * fit_h);
			icon[y * n + x] = pixel(tiled, sx, sy);
		}
	}
	return true;
}
