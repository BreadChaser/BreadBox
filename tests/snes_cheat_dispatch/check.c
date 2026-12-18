#include <assert.h>
#include <string.h>
#include "bb_paths.h"
#include "bb_system.h"
#include "bb_snes_cheat_menu.h"

extern const bb_cheat_ops bb_snes_cheat_pause;

static bb_cheats expected_view;
static const bbp_game *forwarded_game;
static const char *forwarded_db;
static const uint8_t *forwarded_db_key;
static unsigned forwarded_limit, snes_opens, game_opens;
static bool (*forwarded_valid)(const char *);
static void (*forwarded_reset)(void);
static void (*forwarded_set)(unsigned, bool, const char *);

void bb_cheats_open_game(bb_cheats *view, const bbp_game *game,
                         void (*reset)(void), void (*set)(unsigned, bool, const char *),
                         const char *db, const uint8_t *db_key, unsigned max_active,
                         bool (*valid)(const char *))
{
    assert(view == &expected_view);
    ++game_opens;
    forwarded_game = game;
    forwarded_reset = reset;
    forwarded_set = set;
    forwarded_db = db;
    forwarded_db_key = db_key;
    forwarded_limit = max_active;
    forwarded_valid = valid;
}

void bb_cheats_open_with(bb_cheats *view, const char *system, const char *key,
                         void (*reset)(void), void (*set)(unsigned, bool, const char *),
                         const char *db, const uint8_t *db_key, unsigned max_active,
                         bool (*valid)(const char *))
{
    (void)view; (void)system; (void)key; (void)reset; (void)set;
    (void)db; (void)db_key; (void)max_active; (void)valid;
}

void bb_cheats_open_snes(bb_cheats *view, const char *system, const char *key,
                         void (*reset)(void), void (*set)(unsigned, bool, const char *))
{
    assert(view == &expected_view);
    assert(!strcmp(system, "snes"));
    assert(!strcmp(key, "snes-key"));
    assert(reset && set);
    ++snes_opens;
}

unsigned bb_cheats_count(const bb_cheats *view)
{
    return view == &expected_view ? 7 : 0;
}

const char *bb_cheats_label(bb_cheats *view, unsigned row)
{ (void)view; (void)row; return ""; }
bool bb_cheats_snes_enabled(bb_cheats *view, unsigned row)
{ (void)view; (void)row; return false; }
const char *bb_cheats_snes_note(bb_cheats *view, unsigned row)
{ (void)view; (void)row; return NULL; }
bool bb_cheats_snes_toggle(bb_cheats *view, unsigned row)
{ (void)view; (void)row; return false; }
const char *bb_cheats_refusal(const bb_cheats *view) { (void)view; return NULL; }
const char *bb_cheats_keyboard(bb_cheats *view) { (void)view; return NULL; }
void bb_cheats_leave(bb_cheats *view) { (void)view; }

bool gspHasGpuRight(void) { return true; }

static void reset(void) { }
static void set(unsigned row, bool enabled, const char *code)
{ (void)row; (void)enabled; (void)code; }
static bool valid(const char *code) { return code && *code; }

int main(void)
{
    char progress[] = "/sdmc/snes-game";
    const uint8_t gb_db_key[] = { 'g', 'b', '!', '!' };
    bbp_game snes = { .system = "snes", .key = "snes-key", .progress_dir = progress };
    bb_cheats_open_game_for_retro(&expected_view, &snes, reset, set,
                                  "snes-cheats", (const uint8_t *)"key!", 3, valid);
    assert(snes_opens == 1 && game_opens == 0);
    assert(bb_snes_cheat_pause.count() == 7); /* proves the SNES pause view was installed */

    bbp_game gb = { .system = "gb", .key = "gb-key", .progress_dir = progress };
    bb_cheats_open_game_for_retro(&expected_view, &gb, reset, set,
                                  "gb-cheats", gb_db_key, 5, valid);
    assert(game_opens == 1 && snes_opens == 1);
    assert(forwarded_game == &gb && forwarded_game->progress_dir == progress);
    assert(forwarded_reset == reset && forwarded_set == set);
    assert(!strcmp(forwarded_db, "gb-cheats") && forwarded_db_key == gb_db_key);
    assert(forwarded_limit == 5 && forwarded_valid == valid);
    return 0;
}
