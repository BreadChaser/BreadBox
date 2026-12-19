/* Save Slots state machine, disk probe, and live runner are resident. The app supplies SDK I/O. */
#include "bb_slot_ui.h"
#include "bb_setup.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "app_input.h"
#include "app_paths.h"
#include "bb_paths.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_progress_owner.h"
#endif
#include "bb_slot_ui_io.h"
#include "cold_code.h"
#include "devtools.h"
#include "page_turn.h"
#include "resident_module.h"
#include "ui.h"
#include "uisound.h"
#include <3ds.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

BB_MENU_OBJECT_TEXT_CONST;

static const bb_slot_ui_api *su_mod;

/* Folder cards use the worker's manifest, never the loose save probes. */
#if !defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS
static bool su_io_path_exists(const char *path)
{
 struct stat sb;
 return path && path[0] && stat(path, &sb) == 0;
}

static int su_io_game_path(char *out, size_t cap, int kind, const char *system_id, const char *game_key)
{
 bbp_game g;
 memset(&g, 0, sizeof(g));
 g.system = system_id;
 g.key = game_key;
 bbp_kind k = BBP_BATTERY;
 if (kind == BB_SLOT_IO_PATH_CONTINUE) k = BBP_CONTINUE;
 else if (kind == BB_SLOT_IO_PATH_FOLDER_SAVES) k = BBP_FOLDER_SAVES;
 return bbp_path(out, cap, k, &g, 0, NULL);
}
#else
#define su_io_path_exists NULL
#define su_io_game_path NULL
#endif

static bool su_io_apt_loop(void)
{
 if (!aptMainLoop()) return false;
 return !dev_tick(false) && !dev_ui_pending();
}
static bool su_io_gpu_right(void) { return gspHasGpuRight(); }
static uint32_t su_io_keys_down(void) { return input_keys_down(); }

static bool su_io_touch_read(float *x, float *y)
{
 touchPosition tp;
 hidTouchRead(&tp);
 *x = (float)tp.px;
 *y = (float)tp.py;
 return true;
}

static void su_io_sfx(int kind)
{
 if (kind == BB_SLOT_IO_SFX_SELECT) sfx_play(SFX_SELECT);
 else if (kind == BB_SLOT_IO_SFX_BACK) sfx_play(SFX_BACK);
 else sfx_play(SFX_MOVE);
}

static bool su_io_prompt_rename(const char *initial, char *out, size_t cap)
{
 SwkbdState swkbd;
 swkbdInit(&swkbd, SWKBD_TYPE_NORMAL, 2, (int)(cap > 1 ? cap - 1 : 1));
 swkbdSetHintText(&swkbd, "Save slot name");
 swkbdSetInitialText(&swkbd, initial ? initial : "");
 out[0] = '\0';
 return swkbdInputText(&swkbd, out, cap) == SWKBD_BUTTON_RIGHT;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static int su_io_slots_manage(void *req)
{
 return (int)bb_save_slots_manage((bb_slot_request *)req);
}

static int su_io_visit_owner(int (*shell_op)(const char *path), const char *path,
                             bbp_owner_job job, void *ctx)
{
 return bbp_visit_owner(shell_op, path, job, ctx, false);
}
static int su_io_visit_owner_mode(int (*shell_op)(const char *path), const char *path,
                                  bbp_owner_job job, void *ctx, unsigned mode)
{
 return bbp_visit_owner_ex(shell_op, path, job, ctx, false, mode);
}
void bb_save_slots_forget(void);   /* bb_slot_look.c */
int ui_confirm_pick_x(const char *title, const char *message, const char *const *answers, int n, int lit);   /* ui_questions.c */
#endif

static const bb_slot_ui_io io = {
 .snprintf = snprintf,
 .path_exists = su_io_path_exists,
 .game_path = su_io_game_path,
 .apt_main_loop = su_io_apt_loop,
 .gsp_has_gpu_right = su_io_gpu_right,
 .input_poll = input_poll,
 .input_keys_down = su_io_keys_down,
 .touch_read = su_io_touch_read,
 .sfx_play = su_io_sfx,
 .ui_begin = ui_begin,
 .ui_page_present = ui_page_present,
 .ui_menu_top = ui_menu_top,
 .confirm_destructive = ui_confirm_destructive_action,
 .prompt_rename = su_io_prompt_rename,
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 .slots_manage = su_io_slots_manage,
 .visit_owner = su_io_visit_owner,
 .alert = ui_confirm_ok,
 .pick = ui_confirm_pick_n,
 .pick_x = ui_confirm_pick_x,
 .changed = bb_save_slots_forget,
 .visit_owner_mode = su_io_visit_owner_mode,
#endif
};

void bb_slot_ui_bind(void)
{
 su_mod = bb_resident_exports_get()->slot_ui;
 su_mod->bind(&io);
}

void bb_slot_ui_probe_cached(const char *system_id, const char *game_key,
                             bool occupied_out[BB_SLOT_UI_COUNT])
{
 su_mod->probe_cached(system_id, game_key, occupied_out);
}

bb_slot_ui_result bb_slot_ui_open_game(const char *system_id, const char *game_path,
                         const char *game_key, const char *game_title,
                         int active_slot, bool start_on_import,
                         int (*earlier_saves_fn)(const char *path),
                         void (*draw_top)(void *ud))
{
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 extern void bb_menu_saves_hold(bool on) __attribute__((weak));   /* bb_setup.c; host suites without it: no hold */
 if (bb_menu_saves_hold) bb_menu_saves_hold(true);   /* the slot engine's files: Setup's move waits until the list closes */
 ui_menu_read_frame(bb_save_slots_label, draw_top, NULL);
 bb_slot_ui_result r = su_mod->open_game(system_id, game_path, game_key, game_title, active_slot, start_on_import, earlier_saves_fn, draw_top);
 if (bb_menu_saves_hold) bb_menu_saves_hold(false);
 return r;
#else
 return su_mod->open_game(system_id, game_path, game_key, game_title, active_slot, start_on_import, earlier_saves_fn, draw_top);
#endif
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
const char *bb_slot_ui_failure(int result) { return su_mod->failure(result); }
#endif

#else
#include "../../modules/resident/bb_slot_ui.c"
#endif
