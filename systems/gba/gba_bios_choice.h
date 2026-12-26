#pragma once
#include <stdbool.h>
#include <stdint.h>
/* The Game Boy Advance BIOS choice per system and per game (bb_bios.h values), kept in the shared profile store
 * (config/gba-bios.ini, games/gba/<game>-bios.ini). gba_bios_choice.c. */
void gba_bios_choice_open(const char *identity);   /* settings: a game's identity, NULL for the system page; holds the catalogue */
void gba_bios_choice_close(void);
const char *gba_bios_choice_label(void);
bool gba_bios_choice_change(int direction);
bool gba_bios_choice_clear(void);
#include "bb_settings.h"
void gba_bios_choice_row(bool game, bb_settings_row *out);   /* the Settings row's fields */
bool gba_bios_choice_changed(void);                /* this game's own choice (game scope) or a changed system value (system scope) */
/* Read the launch choice and check a file choice against the image the core loaded. */
void gba_bios_choice_begin(const char *identity);
uint32_t gba_bios_choice_at_launch(void);
const char *gba_bios_choice_file_at_launch(void);   /* its file under the BIOS folder when not gba_bios.bin, else NULL; read before any scan */
void gba_bios_prepare_session(const char *identity);
const unsigned char *gba_bios_finish_launch(const unsigned char *owner);
