/* A PlayStation launch's save folder, step by step (folder builds). Each call
 * stands in for the release call named beside it inside the pinned run_game and
 * emu_run_game (ps1_launch_routes.h), with the same arguments and result. A
 * folder that cannot be checked or settled refuses the start the way an
 * unreadable owner record does (saveid_refuse): nothing is read or written. */
#pragma once
#include <stdbool.h>
#include <stddef.h>

/* saveid_begin, then a read-only look at the game's folder. */
void ps1_launch_saveid_begin(const char *path, const char *base, char *name, size_t len);
/* config_game_begin, with the settings of a moved game read from its folder. */
void ps1_launch_settings(const char *game);
/* saveid_confirm, then the move or resync and the verified folder bound for the session. */
bool ps1_launch_saveid_confirm(const char *serial, char *name, size_t len, bool *created);
/* cards_question, or the refusal when the folder could not be checked. */
bool ps1_launch_cards_question(void);
/* dev_game_ended, after the session's folder binding is dropped. */
void ps1_launch_ended(bool ok);
