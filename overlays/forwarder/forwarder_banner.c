#include <string.h>

#include "banner_layout.h"
#include "forwarder_banner.h"

enum {
	LITERAL_BASE = BB_BANNER_COMMON + 4,
	AUDIO_OFFSET = (LITERAL_BASE + BB_BANNER_CGFX_SIZE / 8 * 9 + 31) & ~31,
};

#define CASE_ROW(id, w, h, depth, x, y, tw, th, tint) {#id, x, y, tw, th, tint},
static const struct {
	const char *system;
	unsigned x, y, w, h;
	uint16_t tint;
} cases[] = { BB_BANNER_CASES(CASE_ROW) };
#undef CASE_ROW

_Static_assert(BB_BANNER_AUDIO_HEADER + 2 * ((2 * BB_BANNER_MAX_FRAMES + 31u) & ~31u) <=
	       BB_BANNER_AUDIO_SLOT,
	       "Maximum PCM clip must fit the fixed audio slot");

static unsigned system_index(const char *id)
{
	unsigned i = 0;
	while (i < sizeof(cases) / sizeof(cases[0]) && strcmp(id, cases[i].system))
		++i;
	return i;
}

bool bb_forwarder_banner_system(const char *id)
{
	return system_index(id) < sizeof(cases) / sizeof(cases[0]);
}

bool bb_forwarder_banner_crop(const char *id)
{
	unsigned system = system_index(id);
	return system < sizeof(cases) / sizeof(cases[0]) && strcmp(cases[system].system, "ps1") != 0;
}

unsigned bb_forwarder_tile_index(unsigned x, unsigned y, unsigned width)
{
	unsigned texel = (x & 1) | (y & 1) << 1 | (x & 2) << 1 |
		(y & 2) << 2 | (x & 4) << 2 | (y & 4) << 3;
	return ((y / 8) * (width / 8) + x / 8) * 64 + texel;
}

static uint32_t get32(const uint8_t *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t value)
{
	for (unsigned i = 0; i < 4; ++i)
		p[i] = (uint8_t)(value >> (8 * i));
}

static bool picture_valid(const bb_forwarder_picture *picture)
{
	if (!picture->pixels)
		return !picture->width && !picture->height;
	return picture->width && picture->width <= 4096 &&
		picture->height && picture->height <= 4096 &&
		(picture->format == BB_FW_RGBA8888 || picture->format == BB_FW_RGB565 ||
		 picture->format == BB_FW_RGB565_COMPACT);
}

static uint16_t picture_pixel(const bb_forwarder_picture *picture, unsigned x, unsigned y,
			      uint16_t background)
{
	size_t pixel = y * picture->width + x;
	if (picture->format != BB_FW_RGBA8888) {
		unsigned rgb = ((const uint16_t *)picture->pixels)[pixel];
		return (uint16_t)((rgb & 0xf000) | (rgb & 0x0780) << 1 | (rgb & 0x001e) << 3 | 15);
	}
	const uint8_t *rgba = (const uint8_t *)picture->pixels + 4 * pixel;
	unsigned color = 15;
	for (unsigned i = 0; i < 3; ++i) {
		unsigned shift = 12 - 4 * i;
		unsigned base = (background >> shift & 15) * 17;
		unsigned value = (rgba[i] * rgba[3] + base * (255 - rgba[3]) + 127) / 255;
		color |= (value >> 4) << shift;
	}
	return (uint16_t)color;
}

// Pixel centres in 8.8 fixed point. Clamp before taking neighbours so
// even a one-pixel crop never borrows colour from the surrounding image.
static unsigned centre(unsigned pos, unsigned src, unsigned dst)
{
	unsigned v = (2 * pos + 1) * src * 128 / dst;
	if (v < 128)
		return 0;
	return v - 128 < (src - 1) * 256 ? v - 128 : (src - 1) * 256;
}

static uint16_t filtered(const bb_forwarder_picture *picture, unsigned u, unsigned v, uint16_t bg)
{
	unsigned x = u >> 8, y = v >> 8, fx = u & 255, fy = v & 255;
	unsigned a = picture_pixel(picture, x, y, bg);
	if (!(fx | fy))
		return (uint16_t)a;
	unsigned b = picture_pixel(picture, x + !!fx, y, bg);
	unsigned c = picture_pixel(picture, x, y + !!fy, bg);
	unsigned d = picture_pixel(picture, x + !!fx, y + !!fy, bg);
	unsigned color = 15;
	for (unsigned shift = 4; shift <= 12; shift += 4) {
		unsigned top = ((a >> shift) & 15) * (256 - fx) + ((b >> shift) & 15) * fx;
		unsigned bottom = ((c >> shift) & 15) * (256 - fx) + ((d >> shift) & 15) * fx;
		color |= ((top * (256 - fy) + bottom * fy + 32768) >> 16) << shift;
	}
	return (uint16_t)color;
}

static uint8_t *texel(uint8_t *literal, unsigned x, unsigned y)
{
	unsigned at = 2 * bb_forwarder_tile_index(x, y, 256);
	return literal + at + at / 8 + 1;
}

static void paint(uint8_t *literal, const bb_forwarder_picture *picture, unsigned left,
		  unsigned top, unsigned width, unsigned height, uint16_t background)
{
	if (!picture->pixels)
		return;
	unsigned src_w = picture->width, src_h = picture->height;
	unsigned dst_w = width, dst_h = height;
	if (src_w * height > src_h * width) {
		if (picture->crop)
			src_w = (src_h * width + height - 1) / height;
		else
			dst_h = (src_h * width + src_w - 1) / src_w;
	} else {
		if (picture->crop)
			src_h = (src_w * height + width - 1) / width;
		else
			dst_w = (src_w * height + src_h - 1) / src_h;
	}
	unsigned x0 = (width - dst_w) / 2, y0 = (height - dst_h) / 2;
	for (unsigned y = 0; y < height; ++y) {
		for (unsigned x = 0; x < width; ++x) {
			uint16_t color = background;
			if (x >= x0 && x - x0 < dst_w && y >= y0 && y - y0 < dst_h) {
				if (picture->format == BB_FW_RGB565_COMPACT) {
					unsigned sx = (picture->width - src_w) / 2 + (2 * (x - x0) + 1) * src_w / (2 * dst_w);
					unsigned sy = (picture->height - src_h) / 2 + (2 * (y - y0) + 1) * src_h / (2 * dst_h);
					color = picture_pixel(picture, sx, sy, background);
				} else {
					unsigned u = (picture->width - src_w) / 2 * 256 + centre(x - x0, src_w, dst_w);
					unsigned v = (picture->height - src_h) / 2 * 256 + centre(y - y0, src_h, dst_h);
					color = filtered(picture, u, v, background);
				}
			}
			uint8_t *dst = texel(literal, left + x, top + y);
			dst[0] = (uint8_t)color;
			dst[1] = (uint8_t)(color >> 8);
		}
	}
}

// Reproduce the original insert and its half-texel inset. Change only the
// four front UV pairs in the fixed literal stream, never the 3D positions.
static void compact_front(uint8_t *stream, uint8_t *literal, unsigned system,
			  const bb_forwarder_picture *picture)
{
	bool jewel = !strcmp(cases[system].system, "ps1");
	unsigned w = cases[system].w < cases[system].h ? 90 : 126;
	unsigned h = cases[system].h < cases[system].w ? 90 : 126;
	unsigned x = (128 - w) / 2, y = (128 - h) / 2;
	if (jewel) {
		// Undo the template's stock enlargement before painting the insert.
		// Each source lies at or beyond its destination on both axes.
		for (unsigned row = 7; row < 121; ++row)
			for (unsigned col = 0; col < 128; ++col)
				memcpy(texel(literal, col, row),
				       texel(literal, (col * 7 + 3) / 4, (row * 7 + 3) / 4), 2);
		x = 0;
		y = 7;
		w = 128;
		h = 114;
	}
	paint(literal, picture, jewel ? 9 : x, jewel ? 8 : y, jewel ? 117 : w,
	      jewel ? 112 : h, cases[system].tint);
	for (unsigned i = 0; i < 4; ++i) {
		float uv[] = {(x + (i & 1 ? w - 1 : 0) + 0.5f) / 256,
			      (255 - y - (i & 2 ? 0 : h - 1) + 0.5f) / 256};
		unsigned at = BB_BANNER_VERTICES + i * 20 + 12;
		for (unsigned j = 0; j < sizeof(uv); ++j, ++at)
			stream[at + at / 8 + 1] = ((const uint8_t *)uv)[j];
	}
}

static bool sound_valid(const bb_forwarder_banner *art)
{
	switch (art->sound) {
	case BB_FW_SOUND_DEFAULT:
	case BB_FW_SOUND_NONE:
		return !art->samples && !art->frames && !art->rate;
	case BB_FW_SOUND_PCM16:
		return art->samples && (art->rate == 22050 || art->rate == 16000) &&
			art->frames && art->frames <= 3 * art->rate;
	}
	return false;
}

static void write_sound(uint8_t *banner, const bb_forwarder_banner *art)
{
	if (art->sound == BB_FW_SOUND_DEFAULT)
		return;
	uint8_t *cwav = banner + AUDIO_OFFSET;
	memset(cwav, 0, BB_BANNER_AUDIO_SLOT);
	if (art->sound == BB_FW_SOUND_NONE) {
		put32(banner + 0x84, 0);
		return;
	}

	// CWAV v2.1, non-looping PCM16. Offsets in reference tables are
	// relative to the containing table, channel or DATA payload.
	static const uint32_t header[] = {
		0x56415743, 0x0040feff, 0x02010000, 0, 2,
		0x7000, 0x40, 0x60, 0x7001, 0xa0, 0,
	};
	static const uint32_t info[] = {
		0x4f464e49, 0x60, 1, 0, 0, 0, 0, 2, 0x7100, 20, 0x7100, 40,
		0x1f00, 24, 0, UINT32_MAX, 0, 0x1f00, 0, 0, UINT32_MAX, 0,
	};
	unsigned bytes = 2 * art->frames;
	unsigned stride = (bytes + 31u) & ~31u;
	unsigned data_size = 0x20 + 2 * stride;
	for (unsigned i = 0; i < sizeof(header) / sizeof(header[0]); ++i)
		put32(cwav + 4 * i, header[i]);
	for (unsigned i = 0; i < sizeof(info) / sizeof(info[0]); ++i)
		put32(cwav + 0x40 + 4 * i, info[i]);
	put32(cwav + 0x0c, 0xa0 + data_size);
	put32(cwav + 0x28, data_size);
	put32(cwav + 0x4c, art->rate);
	put32(cwav + 0x54, art->frames);
	put32(cwav + 0x88, 24 + stride);
	memcpy(cwav + 0xa0, "DATA", 4);
	put32(cwav + 0xa4, data_size);
	uint8_t *samples = cwav + BB_BANNER_AUDIO_HEADER;
	for (unsigned i = 0; i < art->frames; ++i) {
		unsigned sample = (uint16_t)art->samples[i];
		samples[2 * i] = (uint8_t)sample;
		samples[2 * i + 1] = (uint8_t)(sample >> 8);
	}
	memcpy(samples + stride, samples, bytes);
}

bool bb_forwarder_banner_patch(uint8_t *banner, size_t size, const bb_forwarder_banner *art)
{
	if (!art || !art->system || !picture_valid(&art->front) ||
	    !picture_valid(&art->spine) || !sound_valid(art) ||
	    size != AUDIO_OFFSET + BB_BANNER_AUDIO_SLOT ||
	    memcmp(banner, "CBMD", 4) || get32(banner + 8) != BB_BANNER_COMMON ||
	    get32(banner + BB_BANNER_COMMON) != (BB_BANNER_CGFX_SIZE << 8 | 0x11) ||
	    get32(banner + 0x84) != AUDIO_OFFSET || memcmp(banner + AUDIO_OFFSET, "CWAV", 4))
		return false;
	for (unsigned i = 12; i < 0x84; ++i)
		if (banner[i])
			return false;

	unsigned system = system_index(art->system);
	if (system == sizeof(cases) / sizeof(cases[0]))
		return false;

	for (unsigned i = 0; i < BB_BANNER_CGFX_SIZE / 8; ++i)
		if (banner[LITERAL_BASE + i * 9])
			return false;

	uint8_t *literal = banner + LITERAL_BASE + BB_BANNER_TEXTURE / 8 * 9;
	if (art->front.format == BB_FW_RGB565_COMPACT)
		compact_front(banner + LITERAL_BASE, literal, system, &art->front);
	else
		paint(literal, &art->front, cases[system].x, cases[system].y, cases[system].w,
		      cases[system].h, cases[system].tint);
	paint(literal, &art->spine, BB_BANNER_SPINE_LEFT, 0, BB_BANNER_SPINE_WIDTH,
	      BB_BANNER_SPINE_HEIGHT, cases[system].tint);
	write_sound(banner, art);
	return true;
}
