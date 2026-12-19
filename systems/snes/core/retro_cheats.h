/* Bounded cheat state owned by the SNES libretro session. GPL-2.0-or-later. */
#ifndef SNES_RETRO_CHEATS_H
#define SNES_RETRO_CHEATS_H

extern bool SNESCheatsChanged;
void SNESCheatsApply();
void SNESCheatsClear();
void SNESCheatsReset();
void SNESCheatsSet(unsigned index, bool enabled, const char* code);
#endif
