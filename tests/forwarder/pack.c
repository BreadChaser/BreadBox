#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bb_forwarder.h"
#include "banner_layout.h"
#include "forwarder_banner.h"

static bb_forwarder_slot slots[BB_FORWARDER_TITLE_SLOTS];

static uint64_t slot_id(unsigned slot)
{
	return BB_FORWARDER_TITLE_FIRST + (uint64_t)slot * 0x100;
}

static void test_allocation(void)
{
	uint8_t id[32] = {255, 3, 1}; // Hash starts at the last slot.
	uint8_t second[32] = {255, 3, 2};
	assert(bb_forwarder_title_id(id, slots) == slot_id(1023));
	slots[1023] = BB_FORWARDER_SLOT_OCCUPIED;
	assert(bb_forwarder_title_id(second, slots) == slot_id(0));
	slots[1023] = BB_FORWARDER_SLOT_FREE;
	slots[0] = BB_FORWARDER_SLOT_OWNED;
	assert(bb_forwarder_title_id(second, slots) == slot_id(0));
	slots[2] = BB_FORWARDER_SLOT_OWNED;
	assert(!bb_forwarder_title_id(second, slots));
	slots[2] = BB_FORWARDER_SLOT_CONFLICT;
	slots[0] = BB_FORWARDER_SLOT_FREE;
	assert(!bb_forwarder_title_id(second, slots));
	slots[2] = BB_FORWARDER_SLOT_FREE;
	for (unsigned i = 0; i < BB_FORWARDER_TITLE_SLOTS; ++i) {
		assert(bb_forwarder_title_id(id, slots) == slot_id((i + 1023) % 1024));
		slots[(i + 1023) % 1024] = BB_FORWARDER_SLOT_OCCUPIED;
	}
	assert(!bb_forwarder_title_id(id, slots));
	slots[10] = BB_FORWARDER_SLOT_OWNED;
	assert(bb_forwarder_title_id(id, slots) == slot_id(10));
	assert(!bb_forwarder_title_id(NULL, slots));
	assert(!bb_forwarder_title_id(id, NULL));
	assert(!bb_forwarder_title_id((uint8_t[32]){0}, slots));
}

static void expect_refused(uint8_t *cia, size_t size, const bb_forwarder_spec *spec)
{
	uint8_t *before = malloc(size ? size : 1);
	assert(before);
	memcpy(before, cia, size);
	assert(!bb_forwarder_pack(cia, size, spec));
	assert(!memcmp(cia, before, size));
	free(before);
}

static void bad_args(uint8_t *cia, size_t size, const bb_forwarder_spec *spec)
{
	bb_forwarder_spec bad = *spec;
	uint8_t arg[BB_FORWARDER_ARG_SIZE];
	const unsigned bad_offsets[] = {0, 4, 5, 6, 7, 8, 12, 23, 56, 60, 567, 568, 767};
	for (size_t i = 0; i < sizeof(bad_offsets) / sizeof(*bad_offsets); ++i) {
		memcpy(arg, spec->arg, sizeof(arg));
		arg[bad_offsets[i]] = 0x80;
		bad.arg = arg;
		expect_refused(cia, size, &bad);
	}
	memcpy(arg, spec->arg, sizeof(arg));
	memset(arg + BB_FORWARDER_ID_OFFSET, 0, BB_FORWARDER_ID_SIZE);
	expect_refused(cia, size, &bad);
	memcpy(arg, spec->arg, sizeof(arg));
	memcpy(arg + BB_FORWARDER_SYSTEM_OFFSET, "PS1", 4);
	expect_refused(cia, size, &bad);
	memcpy(arg + BB_FORWARDER_SYSTEM_OFFSET, "ps-1", 5);
	expect_refused(cia, size, &bad);
	memcpy(arg, spec->arg, sizeof(arg));
	memset(arg + BB_FORWARDER_SYSTEM_OFFSET, 'a', BB_FORWARDER_SYSTEM_SIZE);
	expect_refused(cia, size, &bad);
	memcpy(arg, spec->arg, sizeof(arg));
	memset(arg + BB_FORWARDER_PATH_OFFSET + 6, 'a', BB_FORWARDER_PATH_SIZE - 6);
	expect_refused(cia, size, &bad);
	memcpy(arg, spec->arg, sizeof(arg));
	memset(arg + BB_FORWARDER_PATH_OFFSET, 0, BB_FORWARDER_PATH_SIZE);
	assert(bb_forwarder_arg_valid(arg, sizeof(arg))); // A pathless hint is valid.
	const char *paths[] = {"sdmc:/", "romfs:/game.chd", "sdmc:/a\xc3",
		"sdmc:/Games/../game.chd", "sdmc:/Games/./game.chd", "sdmc:/Games//game.chd",
		"sdmc:/Games/game/", "sdmc:/Games/dir\\game.chd"};
	char *path = (char *)arg + BB_FORWARDER_PATH_OFFSET;
	for (size_t i = 0; i < sizeof(paths) / sizeof(*paths); ++i) {
		memset(path, 0, BB_FORWARDER_PATH_SIZE);
		strcpy(path, paths[i]);
		expect_refused(cia, size, &bad);
	}
	memcpy(path, "sdmc:/", 6);
	memset(path + 6, 'a', BB_FORWARDER_PATH_SIZE - 7);
	path[BB_FORWARDER_PATH_SIZE - 1] = 0;
	assert(bb_forwarder_arg_valid(arg, sizeof(arg)));
	bad.arg_size--;
	expect_refused(cia, size, &bad);
	bad.arg_size += 2;
	expect_refused(cia, size, &bad);
	bad = *spec;
	bad.arg = NULL;
	expect_refused(cia, size, &bad);
}

/* SMDH title field `field` (0 short, 1 long, 2 publisher) of a packed CIA, read
 * from the meta copy at its end; returns its UTF-16 units up to the first NUL. */
static size_t title_units(const uint8_t *cia, size_t size, unsigned field, uint16_t *out)
{
	static const unsigned at[] = {0, 0x80, 0x180}, units[] = {64, 128, 64};
	const uint8_t *smdh = cia + size - 0x36c0;
	assert(!memcmp(smdh, "SMDH", 4));
	size_t n = 0;
	for (; n < units[field]; ++n) {
		out[n] = (uint16_t)(smdh[8 + at[field] + 2 * n] | smdh[9 + at[field] + 2 * n] << 8);
		if (!out[n])
			break;
	}
	assert(n < units[field]);   /* always terminated */
	for (size_t i = n; i < units[field]; ++i)
		assert(!smdh[8 + at[field] + 2 * i] && !smdh[9 + at[field] + 2 * i]);
	for (size_t i = 0; i < n; ++i) {   /* never half a surrogate pair */
		if ((out[i] & 0xfc00) == 0xd800)
			assert(i + 1 < n && (out[i + 1] & 0xfc00) == 0xdc00);
		if ((out[i] & 0xfc00) == 0xdc00)
			assert(i && (out[i - 1] & 0xfc00) == 0xd800);
	}
	return n;
}

static size_t pack_title(uint8_t *copy, const uint8_t *cia, size_t size, const bb_forwarder_spec *spec,
			 unsigned field, uint16_t *units)
{
	memcpy(copy, cia, size);
	assert(bb_forwarder_pack(copy, size, spec));
	return title_units(copy, size, field, units);
}

/* A title too long for a field is shortened on a character boundary, never
 * refused: the long field keeps as much as fits. */
static void text_limits(uint8_t *cia, size_t size, const bb_forwarder_spec *spec)
{
	const unsigned limits[] = {64, 128, 64};
	uint8_t *copy = malloc(size);
	uint16_t units[128];
	assert(copy);
	for (unsigned field = 0; field < 3; ++field) {
		bb_forwarder_spec trial = *spec;
		const char **fields[] = {&trial.short_title, &trial.long_title, &trial.publisher};
		char text[400];
		*fields[field] = text;
		memset(text, 'a', sizeof(text));
		text[limits[field] - 1] = 0;
		assert(pack_title(copy, cia, size, &trial, field, units) == limits[field] - 1);
		text[limits[field] - 1] = 'a';
		text[limits[field]] = 0;
		assert(pack_title(copy, cia, size, &trial, field, units) == limits[field] - 1);
		text[limits[field]] = 'a';
		text[sizeof(text) - 1] = 0;
		assert(pack_title(copy, cia, size, &trial, field, units) == limits[field] - 1);
		/* a surrogate pair that just fits stays; one unit short drops it whole */
		memset(text, 'a', sizeof(text));
		memcpy(text + limits[field] - 3, "\xf0\x9f\x9a\x80", 5);
		assert(pack_title(copy, cia, size, &trial, field, units) == limits[field] - 1);
		assert(units[limits[field] - 3] == 0xd83d && units[limits[field] - 2] == 0xde80);
		text[limits[field] - 3] = 'a';
		memcpy(text + limits[field] - 2, "\xf0\x9f\x9a\x80" "bbb", 8);
		assert(pack_title(copy, cia, size, &trial, field, units) == limits[field] - 2);
		assert(units[limits[field] - 3] == 'a');
	}

	bb_forwarder_spec trial = *spec;
	/* long Latin */
	const char latin[] = "The Legend of the Extremely Long Subtitle: Director's Cut Special Edition Volume Two";
	trial.short_title = trial.long_title = latin;
	assert(pack_title(copy, cia, size, &trial, 0, units) == 63 && units[62] == latin[62]);
	assert(pack_title(copy, cia, size, &trial, 1, units) == sizeof(latin) - 1);
	/* long accented: precomposed letters, and a decomposed e + U+0301 across the cut */
	char accented[200] = "";
	for (unsigned i = 0; i < 30; ++i)
		strcat(accented, "\xc3\xa9");   /* é, one unit each */
	strcat(accented, "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOP");
	memcpy(accented + 60 + 32, "e\xcc\x81" "end", 7);   /* e at unit 62, its accent would be unit 63 */
	trial.short_title = trial.long_title = accented;
	assert(pack_title(copy, cia, size, &trial, 0, units) == 62 && units[0] == 0xe9 && units[61] == 'F');
	assert(pack_title(copy, cia, size, &trial, 1, units) == 30 + 32 + 2 + 3 && units[63] == 0x301);
	/* long Japanese: kana (one unit) and a supplementary ideograph (two) at the cut */
	char japanese[400] = "";
	for (unsigned i = 0; i < 62; ++i)
		strcat(japanese, "\xe3\x81\x82");   /* あ */
	strcat(japanese, "\xf0\xa0\x80\x8b");      /* U+2000B: units 62-63 do not fit the short field */
	for (unsigned i = 0; i < 40; ++i)
		strcat(japanese, "\xe3\x82\xa2");   /* ア */
	trial.short_title = trial.long_title = japanese;
	assert(pack_title(copy, cia, size, &trial, 0, units) == 62 && units[61] == 0x3042);
	assert(pack_title(copy, cia, size, &trial, 1, units) == 62 + 2 + 40);
	assert(units[62] == 0xd840 && units[63] == 0xdc0b && units[64] == 0x30a2);
	free(copy);
}

static void bad_inputs(uint8_t *cia, size_t size, const bb_forwarder_spec *spec)
{
	bb_forwarder_spec bad = *spec;
	const uint64_t ids[] = {0, BB_FORWARDER_BREADBOX_TITLE, BB_FORWARDER_TITLE_FIRST - 0x100,
		slot_id(1024), slot_id(10) | 1, UINT64_MAX};
	for (size_t i = 0; i < sizeof(ids) / sizeof(*ids); ++i) {
		bad.title_id = ids[i];
		expect_refused(cia, size, &bad);
	}
	bad = *spec;
	bad.icon = NULL;
	expect_refused(cia, size, &bad);
	bad = *spec;
	bad.icon_pixels--;
	expect_refused(cia, size, &bad);
	bad.icon_pixels += 2;
	expect_refused(cia, size, &bad);
	bad = *spec;

	const char *bad_text[] = {NULL, "", "\x7f", "line\nbreak", "\xc0\x80", "\xe0\x80\x81",
		"\xed\xa0\x80", "\xf0\x9f", "\xf4\x90\x80\x80", "\xf5\x80\x80\x80"};
	for (size_t i = 0; i < sizeof(bad_text) / sizeof(*bad_text); ++i) {
		bad = *spec;
		bad.short_title = bad_text[i];
		expect_refused(cia, size, &bad);
		bad = *spec;
		bad.long_title = bad_text[i];
		expect_refused(cia, size, &bad);
		bad = *spec;
		bad.publisher = bad_text[i];
		expect_refused(cia, size, &bad);
	}
	bad_args(cia, size, spec);
	text_limits(cia, size, spec);
	expect_refused(cia, size, NULL);
	expect_refused(cia, size - 1, spec);
	assert(!bb_forwarder_pack(NULL, size, spec));
	assert(!bb_forwarder_pack(cia, BB_FORWARDER_CIA_MAX + 1, spec));
}

static void pack_banner(uint8_t *data, size_t size, bb_forwarder_spec *spec, const char *system,
			const char *mode)
{
	static const uint8_t front[] = {255, 0, 0, 255, 0, 255, 0, 255};
	static const uint16_t spine[] = {0x001f};
	static int16_t samples[66150];
	samples[0] = -32768;
	samples[66149] = 32767;
	bb_forwarder_banner art = {
		.system = system,
		.front = {front, 2, 1, BB_FW_RGBA8888, false},
		.spine = {spine, 1, 1, BB_FW_RGB565, true},
		.sound = BB_FW_SOUND_PCM16, .samples = samples, .frames = 66151, .rate = 22050,
	};
	// Exercise a real shelf-sized buffer and a crop with two odd sides.
	static uint16_t cover[256 * 256];
	if (!strcmp(mode, "crop") || !strcmp(mode, "full")) {
		bool crop = !strcmp(mode, "crop");
		for (unsigned i = 0; i < 256 * 256; ++i)
			cover[i] = (uint16_t)(i * 7919u);
		art.front = (bb_forwarder_picture){cover, crop ? 255 : 256, crop ? 173 : 256, BB_FW_RGB565, crop};
	}
	spec->banner = &art;
	spec->version = 2;
	expect_refused(data, size, spec);
	if (!strcmp(mode, "silent")) {
		art.frames = 0;
		art.rate = 0;
		art.samples = NULL;
		art.sound = BB_FW_SOUND_NONE;
	} else if (!strcmp(mode, "odd")) {
		art.frames = 1;
		art.rate = 16000;
	} else {
		art.frames = 66150;
		art.rate = 22050;
	}
	assert(bb_forwarder_pack(data, size, spec));
	spec->banner = NULL;
}

static uint16_t banner_texel(const uint8_t *banner, unsigned x, unsigned y)
{
	unsigned at = 2 * bb_forwarder_tile_index(x, y, 256);
	unsigned off = BB_BANNER_COMMON + 4 + BB_BANNER_TEXTURE / 8 * 9 + at + at / 8 + 1;
	return (uint16_t)(banner[off] | (banner[off + 1] << 8));
}

static void init_dummy_banner(uint8_t *banner, size_t size, unsigned audio_offset)
{
	memset(banner, 0, size);
	memcpy(banner, "CBMD", 4);
	banner[8] = BB_BANNER_COMMON & 0xff;
	banner[9] = BB_BANNER_COMMON >> 8;
	unsigned lz = BB_BANNER_CGFX_SIZE << 8 | 0x11;
	for (unsigned i = 0; i < 4; ++i)
		banner[BB_BANNER_COMMON + i] = (uint8_t)(lz >> (8 * i));
	for (unsigned i = 0; i < 4; ++i)
		banner[0x84 + i] = (uint8_t)(audio_offset >> (8 * i));
	memcpy(banner + audio_offset, "CWAV", 4);
}

static void test_cover_crop(void)
{
	const unsigned audio_offset = (BB_BANNER_COMMON + 4 + BB_BANNER_CGFX_SIZE / 8 * 9 + 31) & ~31;
	const size_t size = audio_offset + BB_BANNER_AUDIO_SLOT;
	uint8_t *banner = malloc(size);
	assert(banner);

	/* Rectangular green cover (240x120): center-crop must fill every carton texel
	 * with zero tint letterbox bars, while PS1 crop=false preserves tint framing. */
	static uint16_t rect_green[240 * 120];
	for (unsigned i = 0; i < 240 * 120; ++i)
		rect_green[i] = 0x07e0; /* pure green RGB565 -> 0x0f0f RGBA4444 */
	/* 3-band tall compact cover (80x160): top/bottom red, middle green.
	 * Compact center-crop on a square/landscape carton must sample only green. */
	static uint16_t tall_bands[80 * 160];
	for (unsigned y = 0; y < 160; ++y)
		for (unsigned x = 0; x < 80; ++x)
			tall_bands[y * 80 + x] = (y >= 40 && y < 120) ? 0x07e0 : 0xf800;

	assert(!bb_forwarder_banner_crop("unknown"));
#define CHECK_CASE(id, w, h, d, x, y, tw, th, tint) \
	do { \
		bool is_ps1 = !strcmp(#id, "ps1"); \
		assert(bb_forwarder_banner_crop(#id) == !is_ps1); \
		init_dummy_banner(banner, size, audio_offset); \
		bb_forwarder_banner art = { \
			.system = #id, \
			.front = {rect_green, 240, 120, BB_FW_RGB565, !is_ps1}, \
			.sound = BB_FW_SOUND_DEFAULT, \
		}; \
		assert(bb_forwarder_banner_patch(banner, size, &art)); \
		if (is_ps1) { \
			assert(banner_texel(banner, (x) + (tw) / 2, (y)) == (tint)); \
			assert(banner_texel(banner, (x) + (tw) / 2, (y) + (th) - 1) == (tint)); \
			assert(banner_texel(banner, (x) + (tw) / 2, (y) + (th) / 2) == 0x0f0f); \
		} else { \
			for (unsigned py = 0; py < (th); ++py) \
				for (unsigned px = 0; px < (tw); ++px) \
					assert(banner_texel(banner, (x) + px, (y) + py) == 0x0f0f); \
		} \
		if (!is_ps1 && (tw) >= (th)) { \
			init_dummy_banner(banner, size, audio_offset); \
			bb_forwarder_banner compact_art = { \
				.system = #id, \
				.front = {tall_bands, 80, 160, BB_FW_RGB565_COMPACT, true}, \
				.sound = BB_FW_SOUND_DEFAULT, \
			}; \
			assert(bb_forwarder_banner_patch(banner, size, &compact_art)); \
			unsigned cw = 126, ch = (th) < (tw) ? 90 : 126; \
			unsigned cx = (128 - cw) / 2, cy = (128 - ch) / 2; \
			for (unsigned py = 0; py < ch; ++py) \
				for (unsigned px = 0; px < cw; ++px) \
					assert(banner_texel(banner, cx + px, cy + py) == 0x0f0f); \
		} \
	} while (0);
	BB_BANNER_CASES(CHECK_CASE)
#undef CHECK_CASE
	free(banner);
}

int main(int argc, char **argv)
{
	if (argc == 2 && !strcmp(argv[1], "--capacity")) {
		printf("%u\n", BB_FORWARDER_CIA_MAX);
		return 0;
	}
	assert(argc >= 3);
	bool refuse = !strcmp(argv[1], "--reject");
	test_allocation();
	test_cover_crop();
	uint16_t icon[BB_FORWARDER_ICON_PIXELS];
	for (unsigned y = 0; y < 48; ++y)
		for (unsigned x = 0; x < 48; ++x)
			icon[y * 48 + x] = (uint16_t)((x & 31) << 11 | (x + y) % 64 << 5 | (y & 31));

	uint8_t arg[BB_FORWARDER_ARG_SIZE] = "BBFW\1";
	memcpy(arg + BB_FORWARDER_SYSTEM_OFFSET, "ps1", 4);
	for (unsigned i = 0; i < BB_FORWARDER_ID_SIZE; ++i)
		arg[BB_FORWARDER_ID_OFFSET + i] = (uint8_t)i;
	const char path[] = "sdmc:/Games/PlayStation/Caf\xc3\xa9.chd";
	memcpy(arg + BB_FORWARDER_PATH_OFFSET, path, sizeof(path));
	bb_forwarder_spec spec = {
		.old_mib = !refuse && argc == 4 && !strcmp(argv[3], "64MB") ? 64 : 80,
		.title_id = slot_id(0x1cd), .short_title = "Caf\xc3\xa9",
		.long_title = "Caf\xc3\xa9 \xf0\x9f\x9a\x80", .publisher = "BreadChaser",
		.icon = icon, .icon_pixels = BB_FORWARDER_ICON_PIXELS, .arg = arg, .arg_size = sizeof(arg),
	};

	for (int i = 2; i < (refuse ? argc : 3); ++i) {
		const char *path = refuse ? argv[i] : argv[1];
		uint8_t *data = malloc(BB_FORWARDER_CIA_MAX);
		assert(data);
		FILE *file = fopen(path, "rb");
		assert(file);
		size_t size = fread(data, 1, BB_FORWARDER_CIA_MAX, file);
		assert(fgetc(file) == EOF && feof(file) && !fclose(file));
		if (refuse) {
			expect_refused(data, size, &spec);
		} else {
			bad_inputs(data, size, &spec);
			if (argc == 5) {
				pack_banner(data, size, &spec, argv[3], argv[4]);
			} else if (!bb_forwarder_pack(data, size, &spec)) {
				fprintf(stderr, "Could not pack %s\n", path);
				return 1;
			}
			file = fopen(argv[2], "wb");
			assert(file && fwrite(data, 1, size, file) == size && !fclose(file));
		}
		free(data);
	}
}
