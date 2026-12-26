#!/usr/bin/env python3
"""Regression test: Navigable-sidebar Home keys/touch + Continue physical X/L/R under __3DS__."""
from pathlib import Path
import subprocess, sys, tempfile

root = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(root / 'tests/look_equivalence'))
from extract import function

home_src = (root / 'app/ui/home.c').read_text()
extracted = '\n'.join(function(home_src, fn) for fn in (
    'room_sfx', 'place_of', 'tile_of', 'room_vertical', 'room_next',
    'room_tabs', 'room_pos', 'room_moved', 'layout', 'room_actions',
    'home_r15_room_input', 'home_list_input', 'room_input',
))

extracted += '\n' + function((root / 'app/ui/r15_screens.c').read_text(), 'r15_home_draw_live')

worker = (root / 'app/ui/home_continue.inc').read_text()
extracted = function(worker, 'home_continue_ready') + '\n' + extracted

code = r'''#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#define BB_MENU_CODE
#define PSX3D_COLD
#include "3ds.h"
#include "app_config.h"
#include "ui.h"
#include "uisound.h"
#include "home_model.h"
#include "list_look.h"
#include "library_model.h"
#include "ui_format.h"
#define home_clean_title ui_clean_title
#include "home_view.h"
#include "bb_system.h"
#include "page_turn.h"

psx3d_config g_cfg;
#include "app/ui/theme.c"
#include "app/ui/look_theme.c"
#include "app/ui/home_model.c"
int list_look_home_hit(const bb_home_picture *h, int x, int y) { (void)h; (void)x; (void)y; return -1; }
int list_look_home_move(const bb_home_picture *h, int dir) { (void)h; (void)dir; return -1; }

#define __3DS__ 1
#include "r15_screens.h"
#include "bb_slot_ui.h"
#include "home_continue_worker.h"   /* HOME_SLOTS_FOLLOW, beside Home's other Continue slot macro */

static bool have_games = true, cont_ok = true, room_quit_on = false;
static bool home_slot_chosen = false;
#if R15_SAVE_SLOTS
static unsigned forgotten = 0, slots_epoch = 0;
void bb_save_slots_forget(void) { forgotten++; slots_epoch++; }
unsigned bb_save_slots_epoch(void) { return slots_epoch; }
#endif
static unsigned refreshes = 0;
static bool continue_pending = false;   /* home_continue.inc's Continue check: asked, running */
static void *continue_work = NULL, *continue_wait_catalog;
static int continue_job_mock;
static void cont_request_refresh(void) { refreshes++; continue_pending = true; }
HOME_SLOTS_SEEN;
static int sel_id = E_LIBRARY, ntiles = 0, home_slot = 1;
typedef struct { int id; } tile_t;
static tile_t tiles[6];
static room_file file;
static room_view room;
static const bb_system_t *continue_system = NULL;
static char cont_path[32] = "game.nes", continue_save[32] = "game";
static const char *cont_title(void) { return "Test Game"; }
static void draw_top(void *ud) { (void)ud; }
#define HOME_PLAY_TOGETHER 0

static int rescan_calls = 0;
void bb_index_start(const char *dir, bool force) { (void)dir; (void)force; rescan_calls++; }
static int sfx_errors = 0;
void sfx_play(int n) { if (n == SFX_ERROR) sfx_errors++; }
void hidTouchRead(touchPosition *p) { *p = (touchPosition){0, 0}; }
u32 ui_bar_input(const ui_button_t *b, int n, u32 k) { (void)b; (void)n; return k; }
u32 ui_moved(u32 k) { return k & ~KEY_A; }

typedef struct { void *tex; const Tex3DS_SubTexture *sub; } C2D_Image;
int osGetWifiStrength(void){return 0;}
int bb_system_total(void){return 0;}
int bb_system_total_shown(void){return 0;}
u32 playlog_seconds(const char *key){(void)key;return 0;}
static char drawn_title[128], drawn_sub[128];
static int drawn_rows;
void r15_draw_home_screen(const r15_home_page_view *v)
{
 snprintf(drawn_title,sizeof(drawn_title),"%s",v->cont_title?v->cont_title:"");
 snprintf(drawn_sub,sizeof(drawn_sub),"%s",v->cont_sub?v->cont_sub:"");
 drawn_rows=v->row_count;
}
static int mock_tab_hit = -1;
static uint32_t mock_touch_ret = 0;
static int mock_touch_calls = 0;
uint32_t r15_home_touch_dispatch(int active_tab, bool hc, uint32_t sec, float x, float y, int *th, bool *ch)
{
 (void)active_tab; (void)hc; (void)sec; (void)x; (void)y;
 mock_touch_calls++;
 if (th) *th = mock_tab_hit;
 if (ch) *ch = false;
 return mock_touch_ret;
}
uint32_t r15_continue_touch_dispatch(bool hs, float x, float y, int *pill, int *rh)
{ (void)hs; (void)x; (void)y; if (pill) *pill = -1; if (rh) *rh = -1; return 0; }
uint32_t r15_bar_card_touch(const struct ui_button *b, int n, bool hn, int nr, int *s, uint32_t k)
{ (void)b; (void)n; (void)hn; (void)nr; (void)s; return k & ~KEY_TOUCH; }

static int slots_opened = 0, slots_asked = -1;
bb_slot_ui_result bb_slot_ui_open_game(const char *sys, const char *path, const char *key,
                         const char *title, int active_slot, bool imp,
                         int (*earlier)(const char *), void (*top)(void *))
{
 (void)sys; (void)path; (void)key; (void)title; (void)imp; (void)earlier; (void)top;
 slots_opened++;
 slots_asked = active_slot;
 return BB_SLOT_UI_UNCHANGED;
}

static bb_home_picture home_list_picture(void)
{
 const bb_home_place *p = bb_home_place_at(room.focus);
 return (bb_home_picture){ .have_continue = cont_ok, .action = room_quit_on ? E_QUIT : p->action };
}

static ui_button_t room_at_tv[] = { { KEY_B, NULL, UI_ICON_BACK, false }, { KEY_A, "Continue", UI_ICON_PLAY, false } };
static ui_button_t room_at_cushions[] = { { KEY_B, NULL, UI_ICON_BACK, false }, { KEY_DLEFT, "Host", UI_ICON_PADS, false },
 { KEY_DRIGHT, "Join", UI_ICON_PADS, false }, { KEY_A, "Start", UI_ICON_OPEN, false } };
static ui_button_t room_at_wall[] = { { KEY_B, NULL, UI_ICON_BACK, false } };
const char *bb_app_version_tag(void) { return "v0.9.6"; }
''' + extracted + r'''

int main(void)
{
 g_cfg.theme = theme_from_saved_id("day");
 snprintf(g_cfg.games_dir, sizeof(g_cfg.games_dir), "sdmc:/Games");
 have_games = cont_ok = true;
 layout();

 /* Option B Home: D-pad Up/Down cycles Continue -> Collection -> Share -> Settings
    on the SAME page with ZERO page-turn animations. */
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_CONTINUE };
 room_quit_on = false;
 page_turn_host = (page_turn_host_t){0};
 assert(room_input(KEY_DDOWN) == -1 && room.focus == ROOM_LIBRARY && page_turn_host.opened == 0 && page_turn_host.closed == 0);
 assert(room_input(KEY_DDOWN) == -1 && room.focus == ROOM_SHARE && page_turn_host.opened == 0 && page_turn_host.closed == 0);
 assert(room_input(KEY_DDOWN) == -1 && room.focus == ROOM_SETTINGS && page_turn_host.opened == 0 && page_turn_host.closed == 0);
 assert(room_input(KEY_DDOWN) == -1 && room.focus == ROOM_CONTINUE && page_turn_host.opened == 0 && page_turn_host.closed == 0);
 assert(room_input(KEY_DUP) == -1 && room.focus == ROOM_SETTINGS && page_turn_host.opened == 0 && page_turn_host.closed == 0);
 assert(room_input(KEY_DUP) == -1 && room.focus == ROOM_SHARE && page_turn_host.opened == 0 && page_turn_host.closed == 0);
 assert(room_input(KEY_DDOWN) == -1 && room.focus == ROOM_SETTINGS && page_turn_host.opened == 0 && page_turn_host.closed == 0);

 /* Confirming each tab with KEY_A activates its place directly. */
 assert(room_input(KEY_A) == E_SETTINGS);
 room.focus = ROOM_SHARE;
 assert(room_input(KEY_A) == E_SHARE);
 room.focus = ROOM_CONTINUE;
 assert(room_input(KEY_A) == E_CONTINUE);
 room.focus = ROOM_LIBRARY;
 assert(room_input(KEY_A) == E_LIBRARY && room.mode == ROOM_GO);

 /* Rail prompts: (X) Slots on Continue enters Continue picker; (Y) Rescan works from any Home row; START Quit; B safe on Home. */
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_CONTINUE };
 assert(room_input(KEY_X) == -1 && room.mode == ROOM_GO && room.place == ROOM_CONTINUE);
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_CONTINUE };
 rescan_calls = 0;
 assert(room_input(KEY_Y) == -1 && rescan_calls == 1);
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_LIBRARY };
 assert(room_input(KEY_Y) == -1 && rescan_calls == 2);
 assert(room_input(KEY_X) == E_SETTINGS && room.focus == ROOM_SETTINGS);
 assert(room_input(KEY_B) == -1);
 assert(room_input(KEY_START) == E_QUIT);

 /* Touch: tapping another Home option focuses it; tapping active option activates it. */
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_CONTINUE };
 mock_tab_hit = R15_HOME_TAB_SHARE; mock_touch_ret = 0;
 assert(room_input(KEY_TOUCH) == -1 && room.focus == ROOM_SHARE);
 mock_tab_hit = R15_HOME_TAB_SHARE; mock_touch_ret = KEY_A;
 assert(room_input(KEY_TOUCH) == E_SHARE);

 /* Continue picker: physical X opens Save Slots; L/R cycles slots 1..3; A resumes. Without per-game
    folders there are no slots: X, L and R do nothing and the slot stays 1. */
 room = (room_view){ .file = &file, .mode = ROOM_AT, .place = ROOM_CONTINUE, .focus = ROOM_CONTINUE };
 home_slot = 1;
 slots_opened = 0;
#if R15_SAVE_SLOTS
 assert(room_input(KEY_A) == E_CONTINUE);
 room = (room_view){ .file = &file, .mode = ROOM_AT, .place = ROOM_CONTINUE, .focus = ROOM_CONTINUE };
 assert(room_input(KEY_X) == -1 && slots_opened == 1);
#if !HOME_SLOT_SWITCH
 assert(slots_asked == 0);   /* no slot picked on Home: the screen starts on the Active slot (its QUERY) */
#endif
 /* Home's Continue poll follows the slots' change epoch (any change: its screen, the Collection's card): a fresh
  * check is asked once per change; Continue keeps its place (nothing moves under the cursor) */
 HOME_SLOTS_FOLLOW();
 continue_pending = false;
 HOME_SLOTS_FRESH();       /* a check published this frame: not presented yet */
 refreshes = 0;
 assert(!home_continue_ready());
 HOME_SLOTS_FOLLOW();      /* the next frame: it was shown */
 assert(cont_ok && !refreshes && home_continue_ready());
 /* any check asked (Settings return, Home entry, a settled catalog), then running: not ready until it publishes and
  * is shown for a frame */
 cont_request_refresh();
 assert(!home_continue_ready());
 continue_pending = false, continue_work = &continue_job_mock;
 assert(!home_continue_ready());
 continue_work = NULL;
 HOME_SLOTS_FRESH();
 assert(!home_continue_ready());
 HOME_SLOTS_FOLLOW();
 assert(home_continue_ready() && refreshes == 1);
 /* the Active slot deleted in the Collection, back on Home, A pressed at once: the press is dropped with the "not
  * possible here" sound before any launch sound or dim; nothing launches (not another slot, not the bare game) */
 bb_save_slots_forget();
 HOME_SLOTS_FOLLOW();
 assert(cont_ok && refreshes == 2 && !home_continue_ready());
 room = (room_view){ .file = &file, .mode = ROOM_AT, .place = ROOM_CONTINUE, .focus = ROOM_CONTINUE };
 sfx_errors = 0;
 assert(HOME_CONT_GATE(room_input(KEY_A)) == -1 && sfx_errors == 1);
 /* the gate reads the key once: A on Collection opens it while Continue waits (a second read lost every press) */
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_LIBRARY };
 assert(HOME_CONT_GATE(room_input(KEY_A)) == E_LIBRARY && room.mode == ROOM_GO && sfx_errors == 1);
 HOME_SLOTS_FOLLOW();
 assert(refreshes == 2);   /* one check per change */
 continue_pending = false;
 HOME_SLOTS_FRESH();       /* it published, this frame: a press in the same frame is still dropped */
 room = (room_view){ .file = &file, .mode = ROOM_AT, .place = ROOM_CONTINUE, .focus = ROOM_CONTINUE };
 assert(HOME_CONT_GATE(room_input(KEY_A)) == -1 && sfx_errors == 2);
 HOME_SLOTS_FOLLOW();      /* shown for a frame: a new press is taken against it */
 room = (room_view){ .file = &file, .mode = ROOM_AT, .place = ROOM_CONTINUE, .focus = ROOM_CONTINUE };
 assert(HOME_CONT_GATE(room_input(KEY_A)) == E_CONTINUE && sfx_errors == 2);
 /* a press held through the launch's dim launches only against the check it was made on, while it offers Continue */
 HOME_CONT_PRESS();
 assert(HOME_CONT_SAME());
 HOME_SLOTS_FRESH();       /* another check published during the dim */
 assert(!HOME_CONT_SAME());
 HOME_CONT_PRESS();
 cont_ok = false;          /* the check found no Continue */
 assert(!HOME_CONT_SAME());
 cont_ok = true;
#if HOME_SLOT_SWITCH
 assert(room_input(KEY_R) == -1 && home_slot == 2);
 assert(room_input(KEY_R) == -1 && home_slot == 3);
 assert(room_input(KEY_R) == -1 && home_slot == 1);
 assert(room_input(KEY_L) == -1 && home_slot == 3 && home_slot_chosen);
 assert(forgotten >= 4);   /* every pick (and the screen) reads the game's slots again next time */
#else
 /* switching is off on Home (the owner's decision is pending): L/R and the screen's pick leave the slot shown */
 assert(room_input(KEY_R) == -1 && home_slot == 1);
 assert(room_input(KEY_L) == -1 && home_slot == 1 && !home_slot_chosen);
#endif
 room = (room_view){ .file = &file, .mode = ROOM_AT, .place = ROOM_CONTINUE, .focus = ROOM_CONTINUE };
#else
 assert(room_input(KEY_X) == -1 && slots_opened == 0);
 assert(room_input(KEY_R) == -1 && home_slot == 1);
 assert(room_input(KEY_L) == -1 && home_slot == 1);
 assert(room.mode == ROOM_AT && room.place == ROOM_CONTINUE);
#endif
 assert(room_input(KEY_A) == E_CONTINUE);

 /* The same live card in every look. The two empty-state lines appear only after an empty answer. */
 const char *looks[]={"day","simple","psx3d"};
 for(unsigned i=0;i<sizeof(looks)/sizeof(looks[0]);i++) {
  g_cfg.theme=theme_from_saved_id(looks[i]);
  r15_home_live_state view={.tab=R15_HOME_TAB_COLLECTION};
  r15_home_draw_live(&view);
  assert(!drawn_title[0] && !drawn_sub[0] && drawn_rows==R15_HOME_MENU_ROWS);
  view.continue_answered=true;
  r15_home_draw_live(&view);
  assert(!strcmp(drawn_title,"No recent game") && !strcmp(drawn_sub,"Open Collection to play"));
  view.has_continue=true;
  view.cont_title="Game A";
  continue_pending=true;
  r15_home_draw_live(&view);
  assert(!strcmp(drawn_title,"Game A") && drawn_rows==R15_HOME_MENU_ROWS);
  room=(room_view){.file=&file,.mode=ROOM_AT,.place=ROOM_CONTINUE,.focus=ROOM_CONTINUE};
  int opened=slots_opened;
  assert(HOME_CONT_GATE(room_input(KEY_A))==-1 && room_input(KEY_X)==-1 && slots_opened==opened);
  room=(room_view){.file=&file,.mode=ROOM_HOME,.focus=ROOM_CONTINUE};
  assert(HOME_CONT_GATE(room_input(KEY_A))==-1 && room_input(KEY_X)==-1 && room.mode==ROOM_HOME);
  HOME_SLOTS_FOLLOW();
  continue_pending=false;
  cont_ok=true;
  have_games=false;
  assert(HOME_CONT_GATE(room_input(KEY_A))==E_CONTINUE);
  have_games=true;
 }
 g_cfg.theme=theme_from_saved_id("day");

 /* Empty first-boot state: Continue -> Collection stays on same page (zero page turn), and confirming Continue
    syncs room.focus and sel_id to ROOM_LIBRARY / E_LIBRARY. */
 have_games = cont_ok = false;
 layout();
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_CONTINUE };
 sel_id = E_CONTINUE;
 page_turn_host = (page_turn_host_t){0};
 assert(room_input(KEY_DDOWN) == -1 && room.focus == ROOM_LIBRARY && page_turn_host.opened == 0 && page_turn_host.closed == 0);
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_CONTINUE };
 sel_id = E_CONTINUE;
 assert(room_input(KEY_A) == E_LIBRARY && room.focus == ROOM_LIBRARY && sel_id == E_LIBRARY && room.mode == ROOM_GO);
 have_games = cont_ok = true;
 layout();

 /* List-look theme (PSX3D): single dispatch per frame (no double call) and zero Room page-turn animations. */
 g_cfg.theme = theme_from_saved_id("psx3d");
 assert(!theme_is_room());
 room = (room_view){ .file = &file, .mode = ROOM_HOME, .focus = ROOM_CONTINUE };
 page_turn_host = (page_turn_host_t){0};
 mock_touch_calls = 0; mock_tab_hit = R15_HOME_TAB_SHARE; mock_touch_ret = 0;
 assert(room_input(KEY_TOUCH) == -1 && room.focus == ROOM_SHARE);
 assert(mock_touch_calls == 1);
 assert(page_turn_host.opened == 0 && page_turn_host.closed == 0);
 assert(room_input(KEY_DDOWN) == -1 && room.focus == ROOM_SETTINGS);
 assert(page_turn_host.opened == 0 && page_turn_host.closed == 0);
 g_cfg.theme = theme_from_saved_id("day");

 puts("PASS: Navigable-sidebar Home keys/touch and Continue physical X/L/R");
 return 0;
}
'''

for folders in ('0', '1'):
  with tempfile.TemporaryDirectory() as td:
    cfile = Path(td) / 'home_continue_keys.c'
    exe = Path(td) / 'home_continue_keys'
    cfile.write_text(code)
    subprocess.run([
        'cc', '-std=gnu11', '-w', '-g', '-fsanitize=address,undefined', '-fno-sanitize-recover=all',
        '-DBB_NEW_GAME_FOLDERS=' + folders,
        '-I' + str(root),
        '-I' + str(root / 'tests/app/host'),
        '-I' + str(root / 'app/ui'),
        '-I' + str(root / 'include/breadbox'),
        '-I' + str(root / 'platform/3ds'),
        '-I' + str(root / 'core/deps/libretro-common/include'),
        str(cfile),
        str(root / 'app/ui/home_view.c'),
        str(root / 'app/ui/room_bbr.c'),
        '-lm', '-o', str(exe),
    ], check=True)
    subprocess.run([str(exe)], check=True)
