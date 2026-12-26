/* Run the resident shortcut entry with the real cover and spine readers.
 * The host SDK has already supplied the platform types above. */
#include "../../app/services/covers_worker_io.h"
#include "bb_forwarder_icon.h"
#define __arm__ 1
#include "../../modules/resident/cover_forwarder.c"
#undef __arm__

const bb_cover_worker_io *mod_cover_worker_io;

static bool shortcut_pixels(const uint16_t *front, unsigned w, unsigned h, uint16_t *icon,
                            const bb_forwarder_logo_cover *side)
{
	assert(covers_paused && library_changes && !covers_lane_read_stopped());
	assert(front && w == 32 && h == 32);
	assert(side && side->data && side->publisher == BOX_SCAN_ART);
	assert(side->w == 32 && side->h == 32);
	const uint16_t *tex = (const uint16_t *)side->data;
	assert(tex[tiled(1, 1, spine_logo_extent(side->w + 2))] == 0x26ef); // fix.bmp
	return bb_forwarder_cover_pixels(front, w, h, icon);
}

static void shortcut_check(const char *front, const char *side)
{
	static const bb_cover_worker_io io = {
		.covers_core = &covers_core, .cover_game = cover_game, .covers_spine_load = covers_spine_load,
		.covers_buf_free = covers_buf_free, .free = free,
	};
	const game_t saved = game;
	game = (game_t){.title = "Sun", .cover_key = "Sun", .ndiscs = 1, .discs = {"roms/ps1/Sun.cue"}};
	copy_f(front, "roms/ps1/Sun.png");
	assert(box_face_save(game.discs[0], BOX_SPINE, side));
	own_pngs_scan();
	mod_cover_worker_io = &io;
	covers_paused = true;
	library_changes++;
	uint16_t icon[BB_FORWARDER_ICON_PIXELS] = {0};
	assert(mod_covers_forwarder_icon(0, icon, shortcut_pixels));
	// The red PNG is dithered to RGB565. Every channel stays within one level.
	for (unsigned i = 0; i < BB_FORWARDER_ICON_PIXELS; i++) {
		unsigned r = icon[i] >> 11, g = (icon[i] >> 5) & 63, b = icon[i] & 31;
		assert(r >= 27 && r <= 28 && g >= 15 && g <= 16 && b >= 3 && b <= 4);
	}
	library_changes--;
	covers_paused = false;
	mod_cover_worker_io = NULL;
	game = saved;
	puts("PASS paused shortcut converter receives front and chosen spine");
}
