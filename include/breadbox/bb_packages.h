/* Every system's retail box, as it stands on the shelf: one row per kind of box, all in this table.
 * A new system adds its row here and points its descriptor's .package at it (bb_system.h bb_package);
 * the shelf, the held box, the spine and the camera read only these numbers (tests/shelf_frame).
 *
 * Sizes are the North American retail item, outer size in mm (cover width, cover height, spine):
 *   jewel case         142 x 125 x 10.5   the standard CD case, lying as it stands on a shelf; the shelf makes
 *                                         PAL cases 17 mm and cases of two or more discs 25 mm (shelf_geometry.c)
 *   Game Boy carton    125 x 125 x 24     one carton format from 1989 to 2008: Game Boy, Game Boy Color and
 *   Game Boy Advance   125 x 125 x 23     Game Boy Advance games share it (measured boxes 125 x 125 x 22.7-25)
 *   NES carton         127 x 178 x 34     5 x 7 in, upright
 * The picture on the front is the game's own cover, fetched like every cover: nothing of a maker's artwork is here.
 * A row with a label prints the system's name in plain letters on the spine's foot and on a band down the
 * generated back (the Game Boy Advance boxes, as released in 0.9); a row without one prints neither. */
#ifndef BB_PACKAGES_H
#define BB_PACKAGES_H
#include "bb_system.h"

#define BB_PACKAGE_JEWEL_CASE \
	{ .width = 142, .height = 125, .depth = 10.5f, .style = BB_PACKAGE_CASE, .fallback_front = BOX_FRONT_JEWEL, .spine_head = 0xff100d0d, .band = 0xff1b1716 }

#define BB_PACKAGE_GBA_CARTON \
	{ .width = 125, .height = 125, .depth = 23, .style = BB_PACKAGE_CARTON, .fallback_front = BOX_FRONT_CARTON, \
	  .spine_head = 0xff5c1f2a, .band = 0xff8e3a4a, .band_label = "GAME BOY ADVANCE" }

/* Game Boy and Game Boy Color games share one carton. No system name and no band: the retail spine is the
 * art's colour with the game's logo and nothing else, the retail back has no band (the silver strip with the
 * system's name is part of the printed front, so it comes with the cover picture). */
#define BB_PACKAGE_GB_CARTON \
	{ .width = 125, .height = 125, .depth = 24, .style = BB_PACKAGE_CARTON, .spine_head = 0xff2a2a2a, .band = 0xff2a2a2a }

#define BB_PACKAGE_NES_CARTON \
	{ .width = 127, .height = 178, .depth = 25, .style = BB_PACKAGE_CARTON, .upright_spine = true, \
	  .spine_head = 0xff2a2a2e, .band = 0xff2a2a2e }

/* A system without a row of its own: a plain carton of the Game Boy format. */
#define BB_PACKAGE_PLAIN_CARTON \
	{ .width = 125, .height = 125, .depth = 24, .style = BB_PACKAGE_CARTON, .spine_head = 0xff2a2a2a, .band = 0xff2a2a2a }

/* Every row, for checks that walk the table (X(name, rows, initializer)). */
#define BB_PACKAGE_TABLE(X) \
	X(jewel_case, 1, { BB_PACKAGE_JEWEL_CASE }) \
	X(advance_carton, 1, { BB_PACKAGE_GBA_CARTON }) \
	X(pocket_carton, 1, { BB_PACKAGE_GB_CARTON }) \
	X(upright_carton, 1, { BB_PACKAGE_NES_CARTON }) \
	X(plain_carton, 1, { BB_PACKAGE_PLAIN_CARTON })

#endif
