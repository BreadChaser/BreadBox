#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bb_forwarder_app.h"
#include "bb_forwarder_icon.h"
#include "bb_forwarder_identity.h"

#include "forwarder_context.h"
#include "forwarder_banner.h"
#include "forwarder_spine.h"
#include "covers_pack.h"

#define IO (bb_forwarder_io)
#define FAIL(at, result) return (bb_forwarder_failed_at = (at), (result))
#define MENU (IO->menu)

// NULL with *memory set: the buffer could not be had; NULL otherwise: no usable template.
static uint8_t *read_template(const char *id, size_t *size, bool *memory)
{
	char path[48];
	int len = IO->format(path, sizeof(path), "romfs:/forwarder/%s.cia", id);
	if (len < 0 || (size_t)len >= sizeof(path))
		return NULL;
	FILE *file = MENU->open(path, "rb");
	if (!file)
		return NULL;
	uint8_t *data = NULL;
	if (!MENU->seek(file, 0, SEEK_END)) {
		long length = MENU->tell(file);
		if (length > 0 && length <= BB_FORWARDER_CIA_MAX && !MENU->seek(file, 0, SEEK_SET)) {
			*size = (size_t)length;
			data = bb_forwarder_io->alloc(*size);
			*memory = !data;
			if (data && (MENU->read(data, 1, *size, file) != *size || MENU->getc(file) != EOF || MENU->error(file))) {
				bb_forwarder_io->dealloc(data);
				data = NULL;
			}
		}
	}
	if (MENU->close(file)) {
		bb_forwarder_io->dealloc(data);
		data = NULL;
	}
	return data;
}

unsigned bb_forwarder_cover_edge;

typedef struct {
	uint16_t icon[BB_FORWARDER_ICON_PIXELS]; // Cover worker passes this address back
	bb_forwarder_picture front;
	uint16_t *pixels;
	uint16_t *strip;
	const char *system;
	bool printed, need_front;
} forwarder_cover;

static bool read_cover(const uint16_t *tiled, unsigned w, unsigned h, uint16_t *output,
		       const bb_forwarder_logo_cover *logo)
{
	forwarder_cover *cover = (forwarder_cover *)output;
	if (cover->strip && logo && logo->data) {
		spine_logo_pixels art = {.data = logo->data, .w = logo->w, .h = logo->h,
					 .light = logo->light, .publisher = logo->publisher};
		cover->printed = bb_forwarder_logo(cover->strip, cover->system, &art);
	}
	if (!bb_forwarder_cover_pixels(tiled, w, h, output))
		return false;
	if (!cover->need_front)
		return true;
	// Allocate only after the worker has its tiled image. A speculative
	// large buffer must never crowd the source out of the heap.
	cover->pixels = IO->alloc(COVER_PACK_BYTES);
	unsigned width = w, height = h;
	bool compact = !cover->pixels;
	if (compact) {
		const unsigned edge = BB_BANNER_COMPACT, max = w > h ? w : h;
		cover->pixels = IO->alloc(edge * edge * sizeof(*cover->pixels));
		if (!cover->pixels)
			return true; // the icon was already converted
		width = (w * edge + max - 1) / max;
		height = (h * edge + max - 1) / max;
	}
	for (unsigned y = 0; y < height; ++y) {
		unsigned sy = compact ? (2 * y + 1) * h / (2 * height) : y;
		for (unsigned x = 0; x < width; ++x) {
			unsigned sx = compact ? (2 * x + 1) * w / (2 * width) : x;
			cover->pixels[y * width + x] = tiled[bb_forwarder_tile_index(sx, sy, COVER_TEX)];
		}
	}
	cover->front = (bb_forwarder_picture){cover->pixels, width, height,
		compact ? BB_FW_RGB565_COMPACT : BB_FW_RGB565, bb_forwarder_banner_crop(cover->system)};
	bb_forwarder_cover_edge = compact ? 126 : 222;
	return true;
}

// --- Fallback 48x48 icon (clean neutral cover placeholder when game has no downloaded art) ---
static void fill_fallback_icon(uint16_t icon[BB_FORWARDER_ICON_PIXELS])
{
 for (unsigned y = 0; y < BB_FORWARDER_ICON_WIDTH; ++y) {
  for (unsigned x = 0; x < BB_FORWARDER_ICON_WIDTH; ++x) {
   bool border = x < 3 || x >= 45 || y < 3 || y >= 45;
   icon[y * BB_FORWARDER_ICON_WIDTH + x] = border ? 0x39e7u : 0xce59u;
  }
 }
}

bb_forwarder_result bb_forwarder_add(const bb_system_t *system, int row,
	const char *short_title, const char *long_title, const char *publisher,
	const uint16_t fallback[BB_FORWARDER_ICON_PIXELS], const bb_forwarder_banner *input)
{
	bb_forwarder_failed_at = BB_FW_AT_NONE;
	bb_forwarder_cover_edge = 0;
	if (IO->homebrew() || MENU->session_active() || IO->closing() || !system)
		FAIL(BB_FW_AT_APP, BB_FW_UNAVAILABLE);
	bb_catalog_item item;
	if (!MENU->item(system, row, &item))
		FAIL(BB_FW_AT_ITEM, BB_FW_UNREADABLE);
	uint8_t arg[BB_FORWARDER_ARG_SIZE] = "BBFW\1";
	const char *id = MENU->system_id(system);
	size_t len = strlen(id);
	if (!len || len >= BB_FORWARDER_SYSTEM_SIZE ||
	    !bb_forwarder_identity(system, row, &item, arg + BB_FORWARDER_ID_OFFSET, bb_forwarder_identity_ps1, NULL))
		FAIL(BB_FW_AT_IDENTITY, BB_FW_UNREADABLE);
	memcpy(arg + BB_FORWARDER_SYSTEM_OFFSET, id, len);

	char *hint = (char *)arg + BB_FORWARDER_PATH_OFFSET;
	const char *device = item.path[0] == '/' ? "sdmc:" : "";
	int bytes = bb_forwarder_io->format(hint, BB_FORWARDER_PATH_SIZE, "%s%s", device, item.path);
	if (bytes < 0 || bytes >= BB_FORWARDER_PATH_SIZE || !bb_forwarder_arg_valid(arg, sizeof(arg)))
		memset(hint, 0, BB_FORWARDER_PATH_SIZE);

	bool retail_case = bb_forwarder_banner_system(id);
	if (input && !retail_case)
		FAIL(BB_FW_AT_ART, BB_FW_BAD_PACKAGE);
	bb_forwarder_banner art = input ? *input : (bb_forwarder_banner){0};
	art.system = id;
	size_t size = 0;
	bool memory = false;
	uint8_t *cia = read_template(retail_case ? id : "template", &size, &memory);
	if (!cia)
		FAIL(memory ? BB_FW_AT_MEMORY : BB_FW_AT_TEMPLATE, memory ? BB_FW_NO_MEMORY : BB_FW_BAD_PACKAGE);

	forwarder_cover *cover = IO->alloc(sizeof(*cover));
	if (!cover) {
		IO->dealloc(cia);
		FAIL(BB_FW_AT_MEMORY, BB_FW_NO_MEMORY);
	}
	cover->front = (bb_forwarder_picture){0};
	cover->pixels = NULL;
	cover->need_front = retail_case && !art.front.pixels;
	if (cover->need_front)
		bb_forwarder_cover_edge = BB_FORWARDER_ICON_WIDTH;
	cover->system = id;
	cover->printed = false;
	cover->strip = retail_case && !art.spine.pixels ? IO->alloc(BB_FW_STRIP_BYTES) : NULL;
	const uint16_t *cover_icon = MENU->cover(item.cover_id, cover->icon, read_cover) ? cover->icon : fallback;
	if (!cover_icon) {
		fill_fallback_icon(cover->icon);
		cover_icon = cover->icon;
	}
	if (cover->strip && (cover->printed || bb_forwarder_title(cover->strip, id, short_title, IO))) {
		art.spine = (bb_forwarder_picture){
			cover->strip, BB_BANNER_SPINE_WIDTH, BB_BANNER_SPINE_HEIGHT, BB_FW_RGB565, false,
		};
	}
	const uint16_t *pixels = art.icon ? art.icon : cover_icon;
	if (!art.front.pixels) {
		art.front = cover->front.pixels ? cover->front : (bb_forwarder_picture){
			cover_icon, BB_FORWARDER_ICON_WIDTH, BB_FORWARDER_ICON_WIDTH, BB_FW_RGB565,
			bb_forwarder_banner_crop(id),
		};
	}
	bb_forwarder_spec spec = {
		.old_mib = bb_forwarder_old_mib(MENU),
		.short_title = short_title, .long_title = long_title, .publisher = publisher,
		.icon = pixels, .icon_pixels = BB_FORWARDER_ICON_PIXELS,
		.arg = arg, .arg_size = sizeof(arg), .banner = retail_case ? &art : NULL,
	};
	bb_forwarder_result result = bb_forwarder_install_sd(cia, size, &spec);
	IO->dealloc(cover->strip);
	IO->dealloc(cover->pixels);
	IO->dealloc(cover);
	IO->dealloc(cia);
	return result;
}

static bool canceled(void *flag)
{
	return __atomic_load_n((bool *)flag, __ATOMIC_ACQUIRE);
}

bb_forwarder_status bb_forwarder_status_query(const bb_system_t *system, int row, bool *cancel)
{
	if (!system || !cancel || canceled(cancel) || IO->homebrew() || MENU->session_active() || IO->closing())
		return BB_FW_STATUS_UNAVAILABLE;
	bb_forwarder_inventory *titles = IO->alloc(sizeof(*titles));
	if (!titles)
		return BB_FW_STATUS_UNAVAILABLE;
	// Repair the ledger first, exactly as at open before. Reuse the verified
	// inventory even when the card was too full to save the repaired cache.
	bb_catalog_item item;
	uint8_t identity[BB_FORWARDER_ID_SIZE];
	bb_forwarder_poll poll = {canceled, cancel};
	bool installed;
	bool ok = bb_forwarder_refresh_sd(titles, cancel) && !canceled(cancel) &&
	          MENU->item(system, row, &item) &&
	          bb_forwarder_identity(system, row, &item, identity, bb_forwarder_identity_ps1, &poll) &&
	          bb_forwarder_status_from_inventory(titles, identity, &installed);
	IO->dealloc(titles);
	if (!ok || canceled(cancel))
		return BB_FW_STATUS_UNAVAILABLE;
	return installed ? BB_FW_STATUS_INSTALLED : BB_FW_STATUS_NONE;
}
