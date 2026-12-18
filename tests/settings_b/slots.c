/* The real app adapter, with the resident entry point replaced by a counter. */
#include <assert.h>
#include <string.h>
#ifndef BB_NEW_GAME_FOLDERS
#define BB_NEW_GAME_FOLDERS 1
#endif
#include "bb_slot_ui.h"
#include "bb_system.h"
#include "bb_slot_ui_io.h"
#include "../../modules/resident/parts/18_slot_ui.h"
#define BB_USE_RESIDENT_MODULE
#define BB_RESIDENT_MODULE_H
typedef struct { const bb_slot_ui_api *slot_ui; } bb_resident_exports;
const bb_resident_exports *bb_resident_exports_get(void);
typedef int SwkbdState;
enum { SWKBD_TYPE_NORMAL, SWKBD_BUTTON_RIGHT };
bool gspHasGpuRight(void);
void swkbdInit(SwkbdState *, int, int, int);
void swkbdSetHintText(SwkbdState *, const char *);
void swkbdSetInitialText(SwkbdState *, const char *);
int swkbdInputText(SwkbdState *, char *, size_t);
void ui_page_present(bool, void (*)(void *), void (*)(void *), void *);
#include "../../app/ui/bb_slot_ui.c"

static unsigned frames, visits;
static bool held;
void bb_menu_saves_hold(bool on) { assert(on != held); held = on; }
static void slot_top(void *ud) { assert(!ud); }
static int slot_earlier(const char *path) { assert(!strcmp(path, "game")); return 1; }
void ui_menu_read_frame(const char *title, void (*top)(void *), void *ud)
{
 assert(top == slot_top && !ud && held && !strcmp(title, "Save slots") && !visits);
 frames++;
}
static bb_slot_ui_result visit(const char *system, const char *path, const char *key, const char *title, int slot,
                 bool importing, int (*earlier)(const char *), void (*top)(void *))
{
 assert(top == slot_top && held && frames == 1 && slot == 2 && !importing);
 assert(!strcmp(system, "test") && !strcmp(path, "game") && !strcmp(key, "key") && !strcmp(title, "Title"));
 assert(earlier == slot_earlier && earlier(path) == 1);
 visits++;
 return BB_SLOT_UI_CHOSE_3;
}
int main(void)
{
 const bb_slot_ui_api api = {.open_game = visit};
 su_mod = &api;
 assert(!io.path_exists && !io.game_path);
 const bb_shell_ops shell = {.earlier_saves = slot_earlier};
 const bb_system_t system = {.id = "test", .shell = &shell};
 assert(bb_save_slots_open(&system, "game", "key", "Title", 2, false, slot_top) == BB_SLOT_UI_CHOSE_3);
 assert(!held && frames == 1 && visits == 1);
 return 0;
}
