/* Gambatte configuration shared by the device adapter and host tests. GPL-2.0-or-later. */
#ifndef BB_GB_RETRO_H
#define BB_GB_RETRO_H

#include "retro_host.h"

enum { BB_GB_PALETTES = 12, BB_GB_RTC_BYTES = 24 };   /* Gray, Green, Pocket, Auto, SGB, GB Light, Pastel, Brown, Blue, Red, Yellow, Inverted */

void bb_gb_retro_config(bb_retro_desc *, const bb_retro_core *);
/* The launch the next session belongs to: before the core starts, the bytes it will run are checked against
 * launch->id.key (a file swapped since identification fails) and their full CRC32 becomes launch->id.crc, the
 * identity the save service records in states. NULL: no check (tests). */
void bb_gb_retro_session(bb_launch *);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "gb_cart.h"
bool bb_gb_loaded_caption(bb_gb_caption *);
#endif
/* Pick the original Game Boy look (0 = black and white). Call after config. */
/* The settings card's header names where a value comes from in one short word (the long "Source: ..." line was cut off):
 * "This game", "System" or "Default", from the shared profile's own wording. */
const char *bb_gb_source_label(const char *profile_source);
void bb_gb_retro_palette(bb_retro_desc *, unsigned palette);
/* The same look for a session already running (the pause menu's Palette): what the core reads next changes. */
void bb_gb_retro_look(unsigned palette);
/* The Palette setting changed: a Game Boy Color cartridge ignores it (and keeps what it has), an original one shows it. */
void bb_gb_retro_apply(bool color_game, unsigned palette);
/* Gray is a palette file in the core's system folder (white must be full white): write it there once. */
bool bb_gb_retro_gray_file(const char *system_dir);
const char *bb_gb_retro_gray_text(void);

#endif
