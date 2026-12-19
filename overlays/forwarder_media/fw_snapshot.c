#include <string.h>

#include "fw_snapshot.h"

static uint16_t le16(const uint8_t *p)
{
	return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

bool fw_snapshot_decode(const uint8_t *data, size_t size, unsigned max_dim,
	bb_fw_alloc_fn alloc, uint16_t **out_pixels, unsigned *out_w, unsigned *out_h)
{
	if (!data || !alloc || !out_pixels || !out_w || !out_h || !max_dim || max_dim > 256)
		return false;

	unsigned sw = 0, sh = 0;
	size_t hdr_size = 0;
	if (size >= 24 && !memcmp(data, "BBTHUMB1", 8)) {
		// struct { char magic[8]; uint32_t crc, saved, played; uint16_t w, h; }
		sw = le16(data + 20);
		sh = le16(data + 22);
		hdr_size = 24;
	} else if (size >= 12 && le32(data) == 0x48543350u) {
		// struct { uint32_t magic; uint16_t w, h; uint32_t saved; } ("P3TH")
		sw = le16(data + 4);
		sh = le16(data + 6);
		hdr_size = 12;
	} else {
		return false;
	}

	if (!sw || !sh || sw > 256u || sh > 256u)
		return false;
	size_t need = hdr_size + (size_t)sw * sh * 2u;
	if (size < need)
		return false;

	unsigned ow = sw, oh = sh;
	if (ow > max_dim || oh > max_dim) {
		if (ow >= oh) {
			oh = (oh * max_dim + ow / 2u) / ow;
			ow = max_dim;
		} else {
			ow = (ow * max_dim + oh / 2u) / oh;
			oh = max_dim;
		}
		if (!ow) ow = 1;
		if (!oh) oh = 1;
	}

	uint16_t *dst = alloc((size_t)ow * oh * sizeof(uint16_t));
	if (!dst)
		return false;
	const uint8_t *px = data + hdr_size;
	for (unsigned y = 0; y < oh; ++y) {
		unsigned sy = (2u * y + 1u) * sh / (2u * oh);
		if (sy >= sh) sy = sh - 1u;
		for (unsigned x = 0; x < ow; ++x) {
			unsigned sx = (2u * x + 1u) * sw / (2u * ow);
			if (sx >= sw) sx = sw - 1u;
			dst[y * ow + x] = le16(px + ((size_t)sy * sw + sx) * 2u);
		}
	}
	*out_pixels = dst;
	*out_w = ow;
	*out_h = oh;
	return true;
}
