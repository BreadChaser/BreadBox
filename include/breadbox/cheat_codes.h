// PS1 cheat codes and widescreen patches (cheats.c)
#pragma once
#include <stdbool.h>

// cheats.c
void cheats_load(const char *game);
void cheats_unload(void);
int cheats_count(void);
const char *cheats_desc(int i);
bool cheats_on(int i);
void cheats_toggle(int i);
void cheats_enter(void);   /* the cheats screen opens: the bundled lists are read from the packed file as rows are shown */
void cheats_leave(void);
bool cheats_widescreen(bool on);
void cheats_disc_changed(void);
void cheats_game_reset(void);   /* the game restarted: what the cheats wrote over is not put back */

const char *cheats_add_dialog(void);
bool cheats_forced(int i);
