/* The PlayStation launch's save-folder steps, as call-for-call swaps inside the
 * pinned frame code (run_game, emu_run_game, make_path, the Continue writer).
 * Each folder-build call takes the same arguments and returns the same type as
 * the release call it replaces, so the pinned functions keep their size and
 * only their call words change (ps1_launch_route.c holds the bodies). Folders
 * off: the release calls themselves. */
#pragma once
#include "bb_progress_build.h"
#if BB_PS1_FOLDERS
#include "ps1_progress_paths.h"
#include "ps1_launch_route.h"
#define PS1_ROUTE_PATH(out, cap, dir, key, ext) ps1_format_progress(out, cap, "%s/%s%s", dir, key, ext)
#define PS1_SAVEID_BEGIN ps1_launch_saveid_begin
#define PS1_SETTINGS_BEGIN ps1_launch_settings
#define PS1_SAVEID_CONFIRM ps1_launch_saveid_confirm
#define PS1_CARDS_QUESTION ps1_launch_cards_question
#define PS1_FORMAT_GROUP ps1_format_backup_group
#define PS1_GAME_ENDED ps1_launch_ended
#else
#define PS1_ROUTE_PATH(out, cap, dir, key, ext) BBP_FORMAT_LOOSE_PROGRESS(out, cap, dir, key, ext)
#define PS1_SAVEID_BEGIN saveid_begin
#define PS1_SETTINGS_BEGIN config_game_begin
#define PS1_SAVEID_CONFIRM saveid_confirm
#define PS1_CARDS_QUESTION cards_question
#define PS1_FORMAT_GROUP snprintf
#define PS1_GAME_ENDED dev_game_ended
#endif
