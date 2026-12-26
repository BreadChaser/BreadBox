// Add and Edit both rebuild from the template. Intercept the install to
// exercise the actual cover callback, label selection and ownership lifetime.
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include "bb_packages.h"
#include "box_faces.h"
#include "forwarder_spine.h"
#include "forwarder_banner.h"
#include "forwarder_context.h"

unsigned bb_forwarder_failed_at;
static bb_system_t game = {.id = "gba"};
static uint16_t fallback[BB_FORWARDER_ICON_PIXELS];
static uint16_t label[BB_FW_STRIP_BYTES / 2], logo[128 * 32];
static bool cached, no_memory, full_cover;
static unsigned reject, attempts;
static const char *template_path;

static FILE *open_asset(const char *path, const char *mode)
{
	if (!strcmp(path, "romfs:/forwarder/old-mib"))
		return NULL;
	if (template_path && strstr(path, ".cia"))
		return fopen(template_path, mode);
	assert(!strcmp(path, "romfs:/font/spine_caps.cov") || !strcmp(path, "romfs:/forwarder/gba.cia"));
	return fopen("assets/romfs/font/spine_caps.cov", mode);
}

static bool no(void) { return false; }
static const char *system_id(const bb_system_t *s) { return s->id; }
static void *allocate(size_t n)
{
	if (n == 131072 || n == 32768) {
		assert(n == (!attempts ? 131072u : 32768u));
		if (++attempts <= reject)
			return NULL;
	}
	return no_memory && n == BB_FW_STRIP_BYTES ? NULL : malloc(n);
}

static bool item(const bb_system_t *s, int row, bb_catalog_item *out)
{
	assert(s == &game && row == 0);
	*out = (bb_catalog_item){.title = "Test", .path = "/Test.gba", .cover_id = 9};
	return true;
}

bool bb_forwarder_identity(const bb_system_t *s, int row, const bb_catalog_item *it, uint8_t out[32],
			   bb_forwarder_system_identity ps1, const bb_forwarder_poll *poll)
{
	(void)s; (void)row; (void)it; (void)ps1; (void)poll;
	memset(out, 1, 32);
	return true;
}

bool bb_forwarder_identity_ps1(int row, const char *path, uint8_t out[32], const bb_forwarder_poll *poll)
{
	(void)row; (void)path; (void)out; (void)poll;
	return false;
}

static bool cover(int id, uint16_t *out, bb_forwarder_icon_convert convert)
{
	assert(id == 9);
	bb_forwarder_logo_cover art = {.data = (uint8_t *)logo, .w = 80, .h = 12};
	for (unsigned y = 1; y <= art.h; ++y)
		for (unsigned x = 1; x <= art.w; ++x)
			logo[bb_forwarder_tile_index(x, y, 128)] = x <= 40 ? 0xf00f : 0x00ff;
	if (full_cover) {
		static uint16_t tiled[256 * 256];
		assert(!attempts); // the worker gets the source before either allocation
		if (template_path) {
			for (unsigned y = 0; y < 255; ++y)
				for (unsigned x = 0; x < 173; ++x)
					tiled[bb_forwarder_tile_index(x, y, 256)] = (uint16_t)(x << 8 | y);
			return convert(tiled, 173, 255, out, NULL);
		}
		tiled[bb_forwarder_tile_index(200, 144, 256)] = 0xabc1;
		return convert(tiled, 256, 220, out, NULL);
	}
	// A logo can exist even with a missing cover.
	return convert(NULL, 0, 0, out, cached ? &art : NULL);
}

bb_forwarder_result bb_forwarder_install_sd(uint8_t *cia, size_t size, const bb_forwarder_spec *spec)
{
	assert(cia && size && spec->icon);
	if (full_cover) {
		const bb_forwarder_picture *front = &spec->banner->front;
		assert(front->crop == (strcmp(game.id, "ps1") != 0));
		assert(attempts == (reject ? 2u : 1u));
		assert(bb_forwarder_cover_edge == (reject == 0 ? 222u : reject == 1 ? 126u : 48u));
		if (reject == 2) {
			assert(front->pixels == spec->icon && front->width == 48 && front->height == 48);
			assert(spec->icon != fallback);
		} else if (reject == 1) {
			assert(front->format == BB_FW_RGB565_COMPACT);
			assert(front->width == (template_path ? 87u : 128u));
			assert(front->height == (template_path ? 128u : 110u));
		} else if (!template_path) {
			assert(front->width == 256 && front->height == 220 && front->format == BB_FW_RGB565);
			assert(((const uint16_t *)front->pixels)[144 * 256 + 200] == 0xabc1);
		}
		if (template_path) {
			assert(bb_forwarder_banner_patch(cia, size, spec->banner));
			assert(fwrite(cia, 1, size, stdout) == size);
		}
	} else if (no_memory) {
		for (unsigned y = 0; y < 48; ++y)
			for (unsigned x = 0; x < 48; ++x)
				assert(spec->icon[y * 48 + x] == ((x < 3 || y < 3 || x >= 45 || y >= 45) ? 0x39e7 : 0xce59));
	} else {
		assert(spec->icon == fallback);
	}
	const bb_forwarder_picture *spine = &spec->banner->spine;
	if (no_memory) {
		assert(!spine->pixels);
	} else {
		assert(spine->width == 32 && spine->height == 128 && spine->format == BB_FW_RGB565);
		memcpy(label, spine->pixels, sizeof(label));
	}
	return BB_FW_OK;
}

static const bb_forwarder_menu_io menu = {
	.open = open_asset, .seek = fseek, .tell = ftell, .close = fclose, .read = fread,
	.getc = fgetc, .error = ferror, .item = item, .system_id = system_id, .cover = cover, .session_active = no,
};
static const bb_forwarder_platform io = {
	.menu = &menu, .format = snprintf, .alloc = allocate, .dealloc = free, .homebrew = no, .closing = no,
};
const bb_forwarder_platform *bb_forwarder_io = &io;

static void check_retail_boxes(void)
{
#define CASE(id, w, h, d, x, y, tw, th, color) const bb_package id = {.width = w, .height = h, .depth = d};
	BB_BANNER_CASES(CASE)
#undef CASE
	// SNES has a landscape shortcut template but no dedicated shelf row.
	const bb_package banners[] = {ps1, gba, gb, nes};
	const bb_package shelf[] = {
		BB_PACKAGE_JEWEL_CASE, BB_PACKAGE_GBA_CARTON, BB_PACKAGE_GB_CARTON, BB_PACKAGE_NES_CARTON,
	};
	assert(snes.width > snes.height);
	for (unsigned i = 0; i < sizeof(shelf) / sizeof(*shelf); ++i) {
		assert(banners[i].width == shelf[i].width);
		assert(banners[i].height == shelf[i].height);
		assert(banners[i].depth == shelf[i].depth);
	}
}

int main(int argc, char **argv)
{
	if (argc == 4) {
		game.id = argv[1];
		template_path = argv[2];
		reject = (unsigned)atoi(argv[3]);
		full_cover = true;
		assert(bb_forwarder_add(&game, 0, "Test", "Test", "Studio", fallback, NULL) == BB_FW_OK);
		return 0;
	}
	check_retail_boxes();
	for (unsigned i=0;i<sizeof logo/sizeof logo[0];i++) logo[i]=0xf00f;
	spine_logo_pixels scan={.data=(uint8_t *)logo,.w=96,.h=8,.publisher=BOX_SCAN_ART};
	assert(bb_forwarder_logo(label,"ps1",&scan));
	assert(label[64*BB_BANNER_SPINE_WIDTH+16]==0xf800 && label[0]==0x1083);
	memset(logo,0,sizeof logo);
	bb_forwarder_banner art = {0};
	assert(bb_forwarder_add(&game, 0, "Test", "Test", "Studio", fallback, &art) == BB_FW_OK);
	unsigned ink = 0;
	for (unsigned i = 0; i < sizeof(label) / 2; ++i)
		ink += (label[i] >> 11) >= 22;
	assert(ink > 100);
	full_cover = true;
	for (reject = 0; reject <= 2; ++reject) {
		attempts = 0;
		assert(bb_forwarder_add(&game, 0, "Pokémon Emerald", "Test", "Studio", fallback, &art) == BB_FW_OK);
	}
	full_cover = false;
	cached = true;
	assert(bb_forwarder_add(&game, 0, "Test", "Test", "Studio", fallback, &art) == BB_FW_OK);
	assert(label[32 * 30 + 16] == 0xf800 && label[32 * 90 + 16] == 0x001f);
	no_memory = true;
	assert(bb_forwarder_add(&game, 0, "Test", "Test", "Studio", NULL, &art) == BB_FW_OK);
	spine_logo_pixels bad = {.data = (uint8_t *)logo, .w = 177, .h = 12};
	assert(!bb_forwarder_logo(label, "ps1", &bad));
	bad.w = 12;
	assert(!bb_forwarder_logo(label, "gba", &bad));
	assert(bb_forwarder_title(label, "ps1", "Éclair - A very long subtitle", &io));
	return 0;
}
