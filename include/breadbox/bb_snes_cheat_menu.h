/* SNES cheat-list policy for launch and pause. GPL-2.0-or-later. */
#ifndef BB_SNES_CHEAT_MENU_H
#define BB_SNES_CHEAT_MENU_H
#include "bb_cheats.h"

/* Same signature as the runner's shared open, with a different policy for SNES. */
void bb_cheats_open_for_retro(bb_cheats *, const char *system, const char *key,
                             void (*reset)(void), void (*set)(unsigned, bool, const char *),
                             const char *db, const uint8_t *db_key, unsigned max_active,
                             bool (*valid)(const char *));
#if BB_PROGRESS_PATHS
struct bbp_game;
void bb_cheats_open_game_for_retro(bb_cheats *, const struct bbp_game *,
                                  void (*reset)(void), void (*set)(unsigned, bool, const char *),
                                  const char *db, const uint8_t *db_key, unsigned max_active,
                                  bool (*valid)(const char *));
#endif
bool bb_cheats_snes_valid(const char *);
void bb_cheats_open_snes(bb_cheats *, const char *system, const char *key,
                        void (*reset)(void), void (*set)(unsigned, bool, const char *));
bool bb_cheats_snes_enabled(bb_cheats *, unsigned row);
const char *bb_cheats_snes_note(bb_cheats *, unsigned row);
bool bb_cheats_snes_toggle(bb_cheats *, unsigned row);
#endif
