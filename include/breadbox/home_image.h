/* Home menu image contract (0x0d200000, romfs:/modules/home.bbh, 1 MiB Home-only window):
 * loaded at boot and on return from a game, released at game launch together
 * with menu textures; NEVER loaded during gameplay. Imports app symbols directly
 * via the generated -R allowlist. GPL-2.0-or-later. */
#ifndef BB_HOME_IMAGE_H
#define BB_HOME_IMAGE_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "fixed_loader.h"
#include "menu_overlay.h"
#include "room.h"
#include "ui_button.h"
#include "welcome.h"
#include "whatsnew.h"

enum {
 BB_HOME_IMAGE_ABI = 5u,
 BB_HOME_IMAGE_IMPORT_BYTES = 12u,          /* sizeof(bb_home_imports) on ARM32 */
 BB_HOME_POISON_WORD = 0xe7f000f0u,         /* ARM permanently-undefined trap (udf #0) */
 BB_HOME_PERSIST_PATH_LEN = 512u,
 BB_HOME_PERSIST_SHELF_ROWS = 8u,
 BB_HOME_PERSIST_KEY_LEN = 256u,
};

typedef struct {
 uint32_t abi;
 uint32_t size;
 uint32_t flags;
} bb_home_imports;
#ifdef __arm__
_Static_assert(sizeof(bb_home_imports) == BB_HOME_IMAGE_IMPORT_BYTES, "ARM32 bb_home_imports ABI size");
#endif

/* Tiny boot/onboarding/Room/Home flags preserved in app BSS across home.bbh unload/reload
 * so game launches and poison lazy reloads never lose first-run, What's new, bookcase,
 * idle lightmap texture ownership, or the boot-pinned Continue picture buffer. */
typedef struct {
 uint32_t valid;
 unsigned welcome_boot_kinds;
 bool first_run_fresh;
 bool first_run_welcome_skipped;
 bool whatsnew_pending;
 bool whatsnew_had_data;
 bool whatsnew_undecided;
 bool whatsnew_deferred;
 bool whatsnew_confirming;
 char whatsnew_confirm_before[BB_SEEN_VERSION_CAP];
 /* Batch B4: Room, Hands & Home persistent state across home.bbh unload/reload */
 char room_want_id[9];
 room_section room_last_sec[ROOM_CUBBIES];
 int room_last_n;
 int room_last_total;
 void *room_light_ptr;
 float room_hands_prepare_ms;
 int home_sel_id;
 int home_slot;
 bool home_slot_chosen;
 bool home_cold;
 float home_room_intro;
 void *home_continue_pixels;
 bool home_continue_pixels_fixed;
 /* Continue card & TV picture snapshot preserved across unload/reload */
 bool cont_ok;
 uint32_t cont_saved;
 int cont_band;
 bool cont_picture;
 bool cont_answered;
 bool cont_same;
 unsigned cont_asked;
 unsigned cont_key;
 unsigned cont_slot;
 unsigned cont_slots_seen;
 unsigned cont_snap;
 unsigned cont_shown;
 unsigned cont_press_snap;
 const void *cont_system;
 char cont_path[BB_HOME_PERSIST_PATH_LEN];
 char cont_save[BB_HOME_PERSIST_PATH_LEN];
 char cont_title[BB_HOME_PERSIST_PATH_LEN];
 /* Batch B5: Shelf & return state preserved across home.bbh unload/reload */
 int shelf_view_level;
 int shelf_view_row;
 int shelf_view_hsel;
 int shelf_view_sort;
 int shelf_view_nrows;
 int shelf_view_sel[BB_HOME_PERSIST_SHELF_ROWS];
 const void *shelf_row_sys[BB_HOME_PERSIST_SHELF_ROWS];
 bool shelf_visit_shown;
 bool shelf_visit_fresh;
 bool shelf_visit_launched_here;
 bool shelf_first_started;
 const void *shelf_played_sys;
 unsigned shelf_played_scans;
 char shelf_played_path[BB_HOME_PERSIST_PATH_LEN];
 const void *shelf_stats_sys;
 char shelf_stats_path[BB_HOME_PERSIST_PATH_LEN];
 bool shelf_stats_stale;
 const void *shelf_launched_sys;
 char shelf_launched_path[BB_HOME_PERSIST_PATH_LEN];
 int shelf_nsel;
 const void *shelf_sel_sys[BB_HOME_PERSIST_SHELF_ROWS];
 int shelf_sel_box[BB_HOME_PERSIST_SHELF_ROWS];
 bool shelf_sel_clamped[BB_HOME_PERSIST_SHELF_ROWS];
 char shelf_sel_key[BB_HOME_PERSIST_SHELF_ROWS][BB_HOME_PERSIST_KEY_LEN];
 /* Batch B5: Browser back-selection preserved across failed launch unload/reload */
 char browser_back_sel[BB_HOME_PERSIST_PATH_LEN];
 /* Batch B5: shelf_colors kept metadata preserved across unload/reload */
 bool sc_kept_saved;
 int sc_kept_nboxes;
 int sc_kept_nrows;
 unsigned sc_kept_generation;
 uint64_t sc_kept_games;
} bb_home_persist;

typedef struct {
 uint32_t abi;
 uint32_t size;
 const void *const *import_table;
 uint32_t import_count;
 /* Release all Home-image-owned GPU/heap resources before unmap/poison. */
 void (*release_resources)(void);
 void (*save_persist)(bb_home_persist *out);
 void (*restore_persist)(const bb_home_persist *in);
 /* Welcome (welcome.c, welcome_card.c) */
 void (*welcome_boot)(bool had_config, unsigned brought);
 unsigned (*welcome_boot_kinds)(void);
 void (*welcome_seen)(void);
 int (*welcome_pages)(unsigned brought);
 int (*welcome_step)(int page, int pages, unsigned keys);
 int (*welcome_games)(int count, const char *games_dir, char *title, size_t title_cap,
                      char *l1, char *l2, size_t cap, bb_welcome_measure measure, void *ud, float box);
 int (*welcome_brought)(char *l1, char *l2, size_t cap, unsigned kinds,
                        bb_welcome_measure measure, void *ud, float box);
 float (*welcome_card_measure)(const char *s, void *ud);
 float (*welcome_card_width)(void);
 uint32_t (*welcome_card_keys)(const ui_button_t *bar, int n, uint32_t keys);
 void (*welcome_card_draw)(const void *card, const ui_button_t *bar, int n);
 void (*welcome_card_systems)(void *card);
 /* What's new (whatsnew.c, whatsnew_ui.c) */
 void (*whatsnew_boot)(bool had_config);
 void (*whatsnew_prepare)(void);
 void (*whatsnew_exit)(void);
 void (*whatsnew_open)(void);
 void (*whatsnew_room)(int screen, bool ready, void (*present)(void (*)(void *)));
 /* Setup & Home presentation (bb_setup_view.c, home_setup.c) */
 void (*setup_draw_selected_cover)(int game);
 float (*home_boot_progress)(void);
 void (*background_work_open)(void (*top)(void *), void *context);
 bool (*home_setup_frame)(bool *setup_seen, bool *first_frame, void (*present)(void (*bottom)(void *)));
 bool (*home_refresh_game_list)(void);
 void (*home_welcome_collection_poll)(void);
 /* Info & Credits (breadbox_credits.c) */
 void (*credits_run)(void);
 void (*install_help_run)(void);
 /* First-run hold (first_run.c) */
 void (*first_run_set_fresh)(bool fresh);
 bool (*welcome_pending)(void);
 bool (*first_run_browse)(bool room_ready);
 bool (*first_run_hold)(bool browse);
 /* Batch B4: Home, Empty, Presentation */
 int (*home_run)(bool have_games, char *path, size_t len, void *out);
 int (*home_empty_library_run)(void);
 const char *(*home_empty_help)(bool at_library);
 void (*home_storage_frame)(bool setup);
 void (*home_startup_picture)(bool setup);
 void (*home_slow_banner)(void);
 bool (*home_release_cache)(void);
 void (*cont_request_refresh)(void);
 /* Batch B4: Room scene */
 const void *(*room_scene_file)(void);
 const void *(*room_scene_camera_file)(void);
 const void *(*room_scene_case_plan)(void);
 void (*room_scene_set_path)(const char *path);
 bool (*room_scene_path_differs)(const char *path);
 bool (*room_scene_open)(void);
 bool (*room_scene_style)(const char *id);
 void (*room_scene_release)(void);
 void (*room_scene_exit)(void);
 void (*room_scene_library)(void);
 void (*room_scene_library_follow)(bool now);
 void (*room_scene_tv)(const uint16_t *px);
 void (*room_scene_tv_tex)(void *t, const void *sub);
 void (*room_scene_tv_poll)(void);
 void (*room_scene_tv_upload)(const uint16_t *tiled, bool snow);
 bool (*room_scene_picture_upload)(void *t, const uint16_t *tiled);
 bool (*room_scene_picture_tex)(void *t, const uint16_t *px);
 void (*room_scene_draw)(const void *v, const void *hands, float hands_t);
 void (*room_scene_draw_library)(const void *p, float t, const void *lib);
 void (*room_scene_hands_light)(const float pos[3], const float to_cam[3]);
 void (*room_scene_overlay_begin)(void);
 void (*room_scene_overlay_end)(void);
 bool (*room_scene_anchor_screen)(const char *name, float *x, float *y, float *w);
 /* Batch B4: Room BBR & View */
 void (*room_camera)(const void *p, float eye, float out[16], float right[3], float up[3], float at[3]);
 void (*room_case_plan_make)(const void *f, const void *s, int n, void *p);
 bool (*room_case_section)(const void *f, int i, void *g);
 int (*room_case_sections)(const void *f);
 const float *(*room_anchor)(const void *f, const char *name);
 bool (*room_probe_light)(const void *f, const float pos[3], const float dir[3], float out[3]);
 float (*room_light_unit)(const void *f);
 void (*room_mix)(const void *a, const void *b, float u, void *out);
 void (*room_section_pose)(const void *f, float camx, float base, float hmax, float pk, float speed, void *out);
 void (*room_shelf_texture)(uint16_t *px);
 void (*room_wall_pose)(const void *f, int owned, float hy, void *out);
 void (*room_view_go)(void *v, int place);
 void (*room_view_back)(void *v);
 void (*room_view_step)(void *v, float dt);
 /* Batch B4: Room hands & Hands */
 const void *(*hands_clip_for)(const void *f, const char *action, int box, bool mitten);
 void (*hands_for_shelf)(const void *f, int box, bool mitten, const void *s, void *out);
 void (*hands_track_set)(void *k, const void *c, float t, float now);
 bool (*room_hands_camera)(const void *c, float t, float cam[7], float foot[3]);
 bool (*room_hands_case_warm)(const void *box, uint64_t budget);
 float (*room_hands_draw)(const void *c, float t, const float place[12], const float proj[16], const void *box);
 bool (*room_hands_failed)(void);
 const void *(*room_hands_file)(void);
 bool (*room_hands_late)(void);
 void (*room_hands_late_clear)(void);
 void (*room_hands_light)(const float rgb[3]);
 bool (*room_hands_loaded)(void);
 bool (*room_hands_open)(void);
 bool (*room_hands_preload_step)(void);
 void (*room_hands_prepare_ms)(float ms);
 void (*room_hands_pull)(bool with);
 void (*room_hands_release)(void);
 void (*room_hands_set_late)(void);
 void (*room_hands_use_track)(const void *k, float now);
 /* Batch B4: Room walls (GPU/UI half; after-game scan worker stays in app) */
 void (*room_walls_open)(const void *f);
 void (*room_walls_release)(void);
 void (*room_walls_restyle)(const void *f);
 void (*room_walls_frame)(void);
 void (*room_walls_draw)(int u_texscale);
 /* Batch B4: Doodle UI (doodle_model.c + load_worker stay in app) */
 void (*doodle_layer)(float ink_z);
 uint32_t (*doodle_page_input)(uint32_t keys, const char *key, const void *page);
 void (*doodle_page_next)(void);
 int (*doodle_pencil_shown)(void);
 void (*doodle_release)(void);
 void (*doodle_release_menu)(void);
 void (*doodle_load_wait)(void);
 void (*doodle_cleared)(void);
 /* Batch B5: Shelf, List, Browser */
 int (*shelf_run)(char *path, size_t cap, unsigned *slot);
 int (*shelf_run_destination)(char *path, size_t cap, const void *entry, unsigned *slot);
 void (*shelf_played)(const void *sys, const char *path);
 void (*shelf_show)(const void *sys, const char *path);
 void (*shelf_release)(void);
 void (*shelf_restore_request)(void);
 bool (*shelf_scene_prepare)(void);
 void (*shelf_scene_release)(void);
 void (*shelf_scene_backdrop)(bool bottom);
 void (*shelf_scene_desk)(void);
 bool (*shelf_scene_in_room)(void);
 int (*shelf_scene_keep_colors)(void *out, int cap, const void **sys);
 void (*shelf_scene_library_targets)(const void *v);
 void (*list_look_backdrop)(bool bottom);
 void (*list_look_home_top)(const void *h);
 void (*list_look_home_bounds)(const void *h, int i, int r[4]);
 void (*list_look_library_targets)(const void *v);
 void (*list_look_release)(void);
 bool (*browser_run)(char *out_path, size_t out_len);
} bb_home_exports;

static inline bool bb_home_fn_in_code(uintptr_t fn, uint32_t base, size_t code_bytes)
{
 uintptr_t addr = fn & ~(uintptr_t)1u;
 return addr >= (uintptr_t)base + sizeof(bb_overlay_header) && addr < (uintptr_t)base + code_bytes;
}

static inline bool bb_home_imports_valid(const void *const *table, uint32_t count)
{
 if(!table || count == 0u || count > 2048u)
  return false;
 for(uint32_t i = 0; i < count; i++) {
  if(!table[i])
   return false;
 }
 return true;
}

static inline bool bb_home_data_in_slot(const void *ptr, size_t bytes, uint32_t base, size_t slot_bytes)
{
 uintptr_t addr = (uintptr_t)ptr;
 uintptr_t lo = (uintptr_t)base + sizeof(bb_overlay_header);
 uintptr_t hi = (uintptr_t)base + slot_bytes;
 return ptr && bytes > 0u && bytes <= slot_bytes && addr >= lo && addr <= hi - bytes;
}

static inline bool bb_home_exports_valid(const bb_home_exports *exp, uint32_t base, size_t code_bytes)
{
 if(!exp || exp->abi != BB_HOME_IMAGE_ABI || exp->size != sizeof(*exp))
  return false;
 if(!bb_home_imports_valid(exp->import_table, exp->import_count))
  return false;
 const uintptr_t fns[] = {
  (uintptr_t)exp->release_resources,
  (uintptr_t)exp->save_persist,
  (uintptr_t)exp->restore_persist,
  (uintptr_t)exp->welcome_boot,
  (uintptr_t)exp->welcome_boot_kinds,
  (uintptr_t)exp->welcome_seen,
  (uintptr_t)exp->welcome_pages,
  (uintptr_t)exp->welcome_step,
  (uintptr_t)exp->welcome_games,
  (uintptr_t)exp->welcome_brought,
  (uintptr_t)exp->welcome_card_measure,
  (uintptr_t)exp->welcome_card_width,
  (uintptr_t)exp->welcome_card_keys,
  (uintptr_t)exp->welcome_card_draw,
  (uintptr_t)exp->welcome_card_systems,
  (uintptr_t)exp->whatsnew_boot,
  (uintptr_t)exp->whatsnew_prepare,
  (uintptr_t)exp->whatsnew_exit,
  (uintptr_t)exp->whatsnew_open,
  (uintptr_t)exp->whatsnew_room,
  (uintptr_t)exp->setup_draw_selected_cover,
  (uintptr_t)exp->home_boot_progress,
  (uintptr_t)exp->background_work_open,
  (uintptr_t)exp->home_setup_frame,
  (uintptr_t)exp->home_refresh_game_list,
  (uintptr_t)exp->home_welcome_collection_poll,
  (uintptr_t)exp->credits_run,
  (uintptr_t)exp->install_help_run,
  (uintptr_t)exp->first_run_set_fresh,
  (uintptr_t)exp->welcome_pending,
  (uintptr_t)exp->first_run_browse,
  (uintptr_t)exp->first_run_hold,
  (uintptr_t)exp->home_run,
  (uintptr_t)exp->home_empty_library_run,
  (uintptr_t)exp->home_empty_help,
  (uintptr_t)exp->home_storage_frame,
  (uintptr_t)exp->home_startup_picture,
  (uintptr_t)exp->home_slow_banner,
  (uintptr_t)exp->home_release_cache,
  (uintptr_t)exp->cont_request_refresh,
  (uintptr_t)exp->room_scene_file,
  (uintptr_t)exp->room_scene_camera_file,
  (uintptr_t)exp->room_scene_case_plan,
  (uintptr_t)exp->room_scene_set_path,
  (uintptr_t)exp->room_scene_path_differs,
  (uintptr_t)exp->room_scene_open,
  (uintptr_t)exp->room_scene_style,
  (uintptr_t)exp->room_scene_release,
  (uintptr_t)exp->room_scene_exit,
  (uintptr_t)exp->room_scene_library,
  (uintptr_t)exp->room_scene_library_follow,
  (uintptr_t)exp->room_scene_tv,
  (uintptr_t)exp->room_scene_tv_tex,
  (uintptr_t)exp->room_scene_tv_poll,
  (uintptr_t)exp->room_scene_tv_upload,
  (uintptr_t)exp->room_scene_picture_upload,
  (uintptr_t)exp->room_scene_picture_tex,
  (uintptr_t)exp->room_scene_draw,
  (uintptr_t)exp->room_scene_draw_library,
  (uintptr_t)exp->room_scene_hands_light,
  (uintptr_t)exp->room_scene_overlay_begin,
  (uintptr_t)exp->room_scene_overlay_end,
  (uintptr_t)exp->room_scene_anchor_screen,
  (uintptr_t)exp->room_camera,
  (uintptr_t)exp->room_case_plan_make,
  (uintptr_t)exp->room_case_section,
  (uintptr_t)exp->room_case_sections,
  (uintptr_t)exp->room_anchor,
  (uintptr_t)exp->room_probe_light,
  (uintptr_t)exp->room_light_unit,
  (uintptr_t)exp->room_mix,
  (uintptr_t)exp->room_section_pose,
  (uintptr_t)exp->room_shelf_texture,
  (uintptr_t)exp->room_wall_pose,
  (uintptr_t)exp->room_view_go,
  (uintptr_t)exp->room_view_back,
  (uintptr_t)exp->room_view_step,
  (uintptr_t)exp->hands_clip_for,
  (uintptr_t)exp->hands_for_shelf,
  (uintptr_t)exp->hands_track_set,
  (uintptr_t)exp->room_hands_camera,
  (uintptr_t)exp->room_hands_case_warm,
  (uintptr_t)exp->room_hands_draw,
  (uintptr_t)exp->room_hands_failed,
  (uintptr_t)exp->room_hands_file,
  (uintptr_t)exp->room_hands_late,
  (uintptr_t)exp->room_hands_late_clear,
  (uintptr_t)exp->room_hands_light,
  (uintptr_t)exp->room_hands_loaded,
  (uintptr_t)exp->room_hands_open,
  (uintptr_t)exp->room_hands_preload_step,
  (uintptr_t)exp->room_hands_prepare_ms,
  (uintptr_t)exp->room_hands_pull,
  (uintptr_t)exp->room_hands_release,
  (uintptr_t)exp->room_hands_set_late,
  (uintptr_t)exp->room_hands_use_track,
  (uintptr_t)exp->room_walls_open,
  (uintptr_t)exp->room_walls_release,
  (uintptr_t)exp->room_walls_restyle,
  (uintptr_t)exp->room_walls_frame,
  (uintptr_t)exp->room_walls_draw,
  (uintptr_t)exp->doodle_layer,
  (uintptr_t)exp->doodle_page_input,
  (uintptr_t)exp->doodle_page_next,
  (uintptr_t)exp->doodle_pencil_shown,
  (uintptr_t)exp->doodle_release,
  (uintptr_t)exp->doodle_release_menu,
  (uintptr_t)exp->doodle_load_wait,
  (uintptr_t)exp->doodle_cleared,
  (uintptr_t)exp->shelf_run,
  (uintptr_t)exp->shelf_run_destination,
  (uintptr_t)exp->shelf_played,
  (uintptr_t)exp->shelf_show,
  (uintptr_t)exp->shelf_release,
  (uintptr_t)exp->shelf_restore_request,
  (uintptr_t)exp->shelf_scene_prepare,
  (uintptr_t)exp->shelf_scene_release,
  (uintptr_t)exp->shelf_scene_backdrop,
  (uintptr_t)exp->shelf_scene_desk,
  (uintptr_t)exp->shelf_scene_in_room,
  (uintptr_t)exp->shelf_scene_keep_colors,
  (uintptr_t)exp->shelf_scene_library_targets,
  (uintptr_t)exp->list_look_backdrop,
  (uintptr_t)exp->list_look_home_top,
  (uintptr_t)exp->list_look_home_bounds,
  (uintptr_t)exp->list_look_library_targets,
  (uintptr_t)exp->list_look_release,
  (uintptr_t)exp->browser_run,
 };
 for(size_t i = 0; i < sizeof(fns) / sizeof(fns[0]); i++) {
  if(!bb_home_fn_in_code(fns[i], base, code_bytes))
   return false;
 }
 return true;
}

/* Home-only image (1 MiB window) must never load during an active game session. */
static inline bool bb_home_image_allowed(bool in_game)
{
 return !in_game;
}

/* In debug poison builds, skip eager reload at menu restore so the image reloads
 * lazily on first use and any stale app-held pointer faults instead of hitting
 * the same file reloaded at the same address. */
static inline bool bb_home_image_should_eager_restore(bool poison_on)
{
 return !poison_on;
}

/* Refuse unloading/poisoning home.bbh while a trampoline call is still live on the stack
 * (e.g. Shelf -> HOME Menu shortcut -> sound capture starts a temporary game session). */
static inline bool bb_home_image_can_release(unsigned active_depth)
{
 return active_depth == 0u;
}

/* Boot, reload, release, and query the Home menu image (platform/3ds/bb_home_image.c). */
bool bb_home_image_boot(void);
void bb_home_image_log_boot(void);
bool bb_home_image_load(void);
void bb_home_image_restore(void);
void bb_home_image_release(void);
void bb_home_image_enter(void);
void bb_home_image_leave(void);
unsigned bb_home_image_active_depth(void);
bool bb_home_image_loaded(void);
const bb_home_exports *bb_home_image_exports(void);
void bb_home_image_set_continue_pixels(void *px, bool fixed);
#endif
