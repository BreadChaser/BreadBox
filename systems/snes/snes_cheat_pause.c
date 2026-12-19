/* Resident pause table gateways. GPL-2.0-or-later. */
#include <3ds.h>
#include <string.h>
#include "bb_feature_ui.h"
#include "bb_paths.h"
#include "bb_snes_cheat_menu.h"
#include "cold_code.h"

BB_MENU_OBJECT;
BB_MENU_TEXT_STRINGS;

/* The view belongs to the shared runner's arena slot. It closes the view
 * before unloading the core, and the next arena claim clears this pointer. */
static bb_cheats *cheat_view BB_SESSION_BSS;

BB_MENU_CODE void bb_cheats_open_for_retro(
    bb_cheats *view, const char *system, const char *key,
    void (*reset)(void), void (*set)(unsigned, bool, const char *),
    const char *db, const uint8_t *db_key, unsigned max_active, bool (*valid)(const char *))
{
    if (strcmp(system, "snes") != 0) {
        bb_cheats_open_with(view, system, key, reset, set, db, db_key, max_active, valid);
        return;
    }
    cheat_view = view;
    bb_cheats_open_snes(view, system, key, reset, set);
}

#if BB_PROGRESS_PATHS
BB_MENU_CODE void bb_cheats_open_game_for_retro(
    bb_cheats *view, const bbp_game *game,
    void (*reset)(void), void (*set)(unsigned, bool, const char *),
    const char *db, const uint8_t *db_key, unsigned max_active, bool (*valid)(const char *))
{
    if (!game)
        return;
    if (!game->system || strcmp(game->system, "snes") != 0) {
        bb_cheats_open_game(view, game, reset, set, db, db_key, max_active, valid);
        return;
    }
    cheat_view = view;
    bb_cheats_open_snes(view, game->system, game->key, reset, set);
}
#endif

static int count(void)
{
    return gspHasGpuRight() ? (int)bb_cheats_count(cheat_view) : 0;
}

static const char *label(int row) { return bb_cheats_label(cheat_view, (unsigned)row); }
static const char *value(int row) { return bb_cheats_snes_enabled(cheat_view, (unsigned)row) ? "On" : "Off"; }
static const char *note(int row) { return bb_cheats_snes_note(cheat_view, (unsigned)row); }

static const char *toggle(int row)
{
    if (!gspHasGpuRight())
        return NULL;
    bb_cheats *view = cheat_view;
    return bb_cheats_snes_toggle(view, (unsigned)row) ? NULL : bb_cheats_refusal(view);
}

static const char *add(void)
{
    return gspHasGpuRight() ? bb_cheats_keyboard(cheat_view) : NULL;
}

static void leave(void) { bb_cheats_leave(cheat_view); }

BB_MENU_CONST const bb_cheat_ops bb_snes_cheat_pause = {
    .count = count, .label = label, .value = value, .note = note,
    .toggle = toggle, .add = add, .leave = leave,
};
