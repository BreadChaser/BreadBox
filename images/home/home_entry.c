/* Home-only menu image entry point (0x0d200000, romfs:/modules/home.bbh, 1 MiB window).
 * Never loaded during gameplay. Exports Onboarding & Info (Batch B1) and Home,
 * Room, Hands & Doodle UI (Batch B4), plus the single release_resources() teardown
 * hook invoked before unmap/poison. GPL-2.0-or-later. */
#include "bb_setup_view.h"
#include "breadbox_credits.h"
#include "browser.h"
#include "doodle.h"
#include "hands.h"
#include "home.h"
#include "home_image.h"
#include "home_presentation.h"
#include "list_look.h"
#include "list_scene.h"
#include "page_turn.h"
#include "room.h"
#include "room_walls.h"
#include "room_workers.h"
#include "shelf.h"
#include "spine_kept.h"
#include "ui_pause.h"
#include "welcome_card.h"

extern const void *const bb_home_import_table[];
extern const uint32_t bb_home_import_count;

extern void bb_welcome_state_save(unsigned *kinds);
extern void bb_welcome_state_restore(unsigned kinds);
extern void bb_first_run_state_save(bool *fresh, bool *skipped);
extern void bb_first_run_state_restore(bool fresh, bool skipped);
extern void bb_whatsnew_state_save(bool *p_pending, bool *p_had, bool *p_undecided, bool *p_deferred,
                                   bool *p_confirming, char p_before[BB_SEEN_VERSION_CAP]);
extern void bb_whatsnew_state_restore(bool p_pending, bool p_had, bool p_undecided, bool p_deferred,
                                      bool p_confirming, const char p_before[BB_SEEN_VERSION_CAP]);
extern void bb_background_work_open(void (*top)(void *), void *context);

extern void room_scene_state_save(char out_want_id[9], room_section out_sec[ROOM_CUBBIES],
                                  int *out_n, int *out_total, void **out_light);
extern void room_scene_state_restore(const char in_want_id[9], const room_section in_sec[ROOM_CUBBIES],
                                     int in_n, int in_total, void *in_light);
extern void room_hands_state_save(float *out_prepare_ms);
extern void room_hands_state_restore(float in_prepare_ms);
extern void home_ui_state_save(bb_home_persist *out);
extern void home_ui_state_restore(const bb_home_persist *in);
extern void doodle_load_wait(void);
extern void doodle_cleared(void);
extern void shelf_state_save(bb_home_persist *out);
extern void shelf_state_restore(const bb_home_persist *in);
extern void browser_state_save(char out_back_sel[BB_HOME_PERSIST_PATH_LEN]);
extern void browser_state_restore(const char in_back_sel[BB_HOME_PERSIST_PATH_LEN]);
extern void shelf_colors_state_restore(void);
extern void shelf_scene_library_targets(const shelf_view *v);
extern void list_look_home_bounds(const bb_home_picture *h, int i, int r[4]);
extern void list_look_library_targets(const shelf_view *v);

static void home_release_resources(void)
{
 bb_whatsnew_exit();
 ui_page_turn_release();
 ui_confirm_set_bg(NULL, NULL);
 doodle_release_menu();
 shelf_release();
 list_scene_release();
 room_scene_release();
 room_hands_release();
 if(home_release_cache())
  room_scene_tv_maps_release();
}

static void home_save_persist(bb_home_persist *out)
{
 if(!out)
  return;
 bb_welcome_state_save(&out->welcome_boot_kinds);
 bb_first_run_state_save(&out->first_run_fresh, &out->first_run_welcome_skipped);
 bb_whatsnew_state_save(&out->whatsnew_pending, &out->whatsnew_had_data,
                        &out->whatsnew_undecided, &out->whatsnew_deferred,
                        &out->whatsnew_confirming, out->whatsnew_confirm_before);
 room_scene_state_save(out->room_want_id, out->room_last_sec, &out->room_last_n,
                       &out->room_last_total, &out->room_light_ptr);
 room_hands_state_save(&out->room_hands_prepare_ms);
 home_ui_state_save(out);
 shelf_state_save(out);
 browser_state_save(out->browser_back_sel);
}

static void home_restore_persist(const bb_home_persist *in)
{
 if(!in || !in->valid)
  return;
 bb_welcome_state_restore(in->welcome_boot_kinds);
 bb_first_run_state_restore(in->first_run_fresh, in->first_run_welcome_skipped);
 bb_whatsnew_state_restore(in->whatsnew_pending, in->whatsnew_had_data,
                           in->whatsnew_undecided, in->whatsnew_deferred,
                           in->whatsnew_confirming, in->whatsnew_confirm_before);
 room_scene_state_restore(in->room_want_id, in->room_last_sec, in->room_last_n,
                          in->room_last_total, in->room_light_ptr);
 room_hands_state_restore(in->room_hands_prepare_ms);
 home_ui_state_restore(in);
 shelf_state_restore(in);
 browser_state_restore(in->browser_back_sel);
 shelf_colors_state_restore();
}

/* Type-erased wrappers matching home_image.h host-safe signatures */
static void welcome_card_draw_wrap(const void *card, const ui_button_t *bar, int n)
{
 welcome_card_draw((const shelf_card *)card, bar, n);
}
static void welcome_card_systems_wrap(void *card)
{
 welcome_card_systems((shelf_card *)card);
}
static int home_run_wrap(bool games, char *path, size_t len, void *out)
{
 return home_run(games, path, len, (home_launch_t *)out);
}
static const void *room_scene_file_wrap(void) { return room_scene_file(); }
static const void *room_scene_camera_file_wrap(void) { return room_scene_camera_file(); }
static const void *room_scene_case_plan_wrap(void) { return room_scene_case_plan(); }
static void room_scene_tv_tex_wrap(void *t, const void *sub)
{
 room_scene_tv_tex((C3D_Tex *)t, (const Tex3DS_SubTexture *)sub);
}
static bool room_scene_picture_upload_wrap(void *t, const uint16_t *tiled)
{
 return room_scene_picture_upload((C3D_Tex *)t, tiled);
}
static bool room_scene_picture_tex_wrap(void *t, const uint16_t *px)
{
 return room_scene_picture_tex((C3D_Tex *)t, px);
}
static void room_scene_draw_wrap(const void *v, const void *hands, float hands_t)
{
 room_scene_draw((const room_view *)v, (const hands_clip *)hands, hands_t);
}
static void room_scene_draw_library_wrap(const void *p, float t, const void *lib)
{
 room_scene_draw_library((const room_pose *)p, t, (const room_library *)lib);
}
static void room_camera_wrap(const void *p, float eye, float out[16], float right[3], float up[3], float at[3])
{
 room_camera((const room_pose *)p, eye, out, right, up, at);
}
static void room_case_plan_make_wrap(const void *f, const void *s, int n, void *p)
{
 room_case_plan_make((const room_file *)f, (const room_section *)s, n, (room_case_plan *)p);
}
static bool room_case_section_wrap(const void *f, int i, void *g)
{
 return room_case_section((const room_file *)f, i, (room_case_geo *)g);
}
static int room_case_sections_wrap(const void *f)
{
 return room_case_sections((const room_file *)f);
}
static const float *room_anchor_wrap(const void *f, const char *name)
{
 return room_anchor((const room_file *)f, name);
}
static bool room_probe_light_wrap(const void *f, const float pos[3], const float dir[3], float out[3])
{
 return room_probe_light((const room_file *)f, pos, dir, out);
}
static float room_light_unit_wrap(const void *f)
{
 return room_light_unit((const room_file *)f);
}
static void room_mix_wrap(const void *a, const void *b, float u, void *out)
{
 *(room_pose *)out = room_mix((const room_pose *)a, (const room_pose *)b, u);
}
static void room_section_pose_wrap(const void *f, float camx, float base, float hmax, float pk, float speed, void *out)
{
 *(room_pose *)out = room_section_pose((const room_file *)f, camx, base, hmax, pk, speed);
}
static void room_wall_pose_wrap(const void *f, int owned, float hy, void *out)
{
 *(room_pose *)out = room_wall_pose((const room_file *)f, owned, hy);
}
static void room_view_go_wrap(void *v, int place) { room_view_go((room_view *)v, place); }
static void room_view_back_wrap(void *v) { room_view_back((room_view *)v); }
static void room_view_step_wrap(void *v, float dt) { room_view_step((room_view *)v, dt); }
static const void *hands_clip_for_wrap(const void *f, const char *action, int box, bool mitten)
{
 return hands_clip_for((const hands_file *)f, action, box, mitten);
}
static void hands_for_shelf_wrap(const void *f, int box, bool mitten, const void *s, void *out)
{
 *(hands_shelf_clip *)out = hands_for_shelf((const hands_file *)f, box, mitten, (const hands_shelf_state *)s);
}
static void hands_track_set_wrap(void *k, const void *c, float t, float now)
{
 hands_track_set((hands_track *)k, (const hands_clip *)c, t, now);
}
static bool room_hands_camera_wrap(const void *c, float t, float cam[7], float foot[3])
{
 return room_hands_camera((const hands_clip *)c, t, cam, foot);
}
static bool room_hands_case_warm_wrap(const void *box, uint64_t budget)
{
 return room_hands_case_warm((const room_hands_case *)box, budget);
}
static float room_hands_draw_wrap(const void *c, float t, const float place[12], const float proj[16], const void *box)
{
 return room_hands_draw((const hands_clip *)c, t, place, proj, (const room_hands_case *)box);
}
static const void *room_hands_file_wrap(void) { return room_hands_file(); }
static void room_hands_use_track_wrap(const void *k, float now) { room_hands_use_track((const hands_track *)k, now); }
static void room_walls_open_wrap(const void *f) { room_walls_open((const room_file *)f); }
static void room_walls_restyle_wrap(const void *f) { room_walls_restyle((const room_file *)f); }
static uint32_t doodle_page_input_wrap(uint32_t keys, const char *key, const void *page)
{
 return doodle_page_input(keys, key, (const doodle_page_draw *)page);
}
static int shelf_run_wrap(char *path, size_t cap, unsigned *slot)
{
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 return shelf_run(path, cap, slot);
#else
 (void)slot;
 return shelf_run(path, cap);
#endif
}
static int shelf_run_dest_wrap(char *path, size_t cap, const void *entry, unsigned *slot)
{
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 return shelf_run_destination(path, cap, (const ui_destination *)entry, slot);
#else
 (void)slot;
 return shelf_run_destination(path, cap, (const ui_destination *)entry);
#endif
}
static void shelf_played_wrap(const void *sys, const char *path)
{
 shelf_played((const bb_system_t *)sys, path);
}
static void shelf_show_wrap(const void *sys, const char *path)
{
 shelf_show((const bb_system_t *)sys, path);
}
static int shelf_scene_keep_colors_wrap(void *out, int cap, const void **sys)
{
 return shelf_scene_keep_colors((spine_kept_color *)out, cap, (const bb_system_t **)sys);
}
static void shelf_scene_library_targets_wrap(const void *v)
{
#if defined(BB_UI_FIXTURES) || defined(BB_UI_TRACE_HOST)
 shelf_scene_library_targets((const shelf_view *)v);
#else
 (void)v;
#endif
}
static void list_look_home_top_wrap(const void *h)
{
 list_look_home_top((const bb_home_picture *)h);
}
static void list_look_home_bounds_wrap(const void *h, int i, int r[4])
{
#if defined(BB_UI_FIXTURES) || defined(BB_UI_TRACE_HOST)
 list_look_home_bounds((const bb_home_picture *)h, i, r);
#else
 (void)h; (void)i;
 if (r) r[0] = r[1] = r[2] = r[3] = 0;
#endif
}
static void list_look_library_targets_wrap(const void *v)
{
#if defined(BB_UI_FIXTURES) || defined(BB_UI_TRACE_HOST)
 list_look_library_targets((const shelf_view *)v);
#else
 (void)v;
#endif
}

unsigned bb_home_image_entry(const bb_overlay_imports *imp, void *arg)
{
 if(!imp || !arg || imp->abi != BB_HOME_IMAGE_ABI || imp->size != sizeof(bb_home_imports) || !imp->table)
  return 0u;
 const bb_home_imports *in = (const bb_home_imports *)imp->table;
 if(in->abi != BB_HOME_IMAGE_ABI || in->size != sizeof(*in))
  return 0u;
 if(!bb_home_imports_valid(bb_home_import_table, bb_home_import_count))
  return 0u;

 bb_home_exports *out = (bb_home_exports *)arg;
 if(out->size != sizeof(*out))
  return 0u;

 out->abi = BB_HOME_IMAGE_ABI;
 out->size = sizeof(*out);
 out->import_table = bb_home_import_table;
 out->import_count = bb_home_import_count;
 out->release_resources = home_release_resources;
 out->save_persist = home_save_persist;
 out->restore_persist = home_restore_persist;
 out->welcome_boot = bb_welcome_boot;
 out->welcome_boot_kinds = bb_welcome_boot_kinds;
 out->welcome_seen = bb_welcome_seen;
 out->welcome_pages = bb_welcome_pages;
 out->welcome_step = bb_welcome_step;
 out->welcome_games = bb_welcome_games;
 out->welcome_brought = bb_welcome_brought;
 out->welcome_card_measure = welcome_card_measure;
 out->welcome_card_width = welcome_card_width;
 out->welcome_card_keys = welcome_card_keys;
 out->welcome_card_draw = welcome_card_draw_wrap;
 out->welcome_card_systems = welcome_card_systems_wrap;
 out->whatsnew_boot = bb_whatsnew_boot;
 out->whatsnew_prepare = bb_whatsnew_prepare;
 out->whatsnew_exit = bb_whatsnew_exit;
 out->whatsnew_open = bb_whatsnew_open;
 out->whatsnew_room = bb_whatsnew_room;
 out->setup_draw_selected_cover = bb_setup_draw_selected_cover;
 out->home_boot_progress = home_boot_progress;
 out->background_work_open = bb_background_work_open;
 out->home_setup_frame = home_setup_frame;
 out->home_refresh_game_list = home_refresh_game_list;
 out->home_welcome_collection_poll = home_welcome_collection_poll;
 out->credits_run = bb_credits_run;
 out->install_help_run = bb_install_help_run;
 out->first_run_set_fresh = bb_first_run_set_fresh;
 out->welcome_pending = bb_welcome_pending;
 out->first_run_browse = bb_first_run_browse;
 out->first_run_hold = bb_first_run_hold;
 out->home_run = home_run_wrap;
 out->home_empty_library_run = home_empty_library_run;
 out->home_empty_help = home_empty_help;
 out->home_storage_frame = home_storage_frame;
 out->home_startup_picture = home_startup_picture;
 out->home_slow_banner = home_slow_banner;
 out->home_release_cache = home_release_cache;
 out->cont_request_refresh = cont_request_refresh;
 out->room_scene_file = room_scene_file_wrap;
 out->room_scene_camera_file = room_scene_camera_file_wrap;
 out->room_scene_case_plan = room_scene_case_plan_wrap;
 out->room_scene_set_path = room_scene_set_path;
 out->room_scene_path_differs = room_scene_path_differs;
 out->room_scene_open = room_scene_open;
 out->room_scene_style = room_scene_style;
 out->room_scene_release = room_scene_release;
 out->room_scene_exit = room_scene_exit;
 out->room_scene_library = room_scene_library;
 out->room_scene_library_follow = room_scene_library_follow;
 out->room_scene_tv = room_scene_tv;
 out->room_scene_tv_tex = room_scene_tv_tex_wrap;
 out->room_scene_tv_poll = room_scene_tv_poll;
 out->room_scene_tv_upload = room_scene_tv_upload;
 out->room_scene_picture_upload = room_scene_picture_upload_wrap;
 out->room_scene_picture_tex = room_scene_picture_tex_wrap;
 out->room_scene_draw = room_scene_draw_wrap;
 out->room_scene_draw_library = room_scene_draw_library_wrap;
 out->room_scene_hands_light = room_scene_hands_light;
 out->room_scene_overlay_begin = room_scene_overlay_begin;
 out->room_scene_overlay_end = room_scene_overlay_end;
 out->room_scene_anchor_screen = room_scene_anchor_screen;
 out->room_camera = room_camera_wrap;
 out->room_case_plan_make = room_case_plan_make_wrap;
 out->room_case_section = room_case_section_wrap;
 out->room_case_sections = room_case_sections_wrap;
 out->room_anchor = room_anchor_wrap;
 out->room_probe_light = room_probe_light_wrap;
 out->room_light_unit = room_light_unit_wrap;
 out->room_mix = room_mix_wrap;
 out->room_section_pose = room_section_pose_wrap;
 out->room_shelf_texture = room_shelf_texture;
 out->room_wall_pose = room_wall_pose_wrap;
 out->room_view_go = room_view_go_wrap;
 out->room_view_back = room_view_back_wrap;
 out->room_view_step = room_view_step_wrap;
 out->hands_clip_for = hands_clip_for_wrap;
 out->hands_for_shelf = hands_for_shelf_wrap;
 out->hands_track_set = hands_track_set_wrap;
 out->room_hands_camera = room_hands_camera_wrap;
 out->room_hands_case_warm = room_hands_case_warm_wrap;
 out->room_hands_draw = room_hands_draw_wrap;
 out->room_hands_failed = room_hands_failed;
 out->room_hands_file = room_hands_file_wrap;
 out->room_hands_late = room_hands_late;
 out->room_hands_late_clear = room_hands_late_clear;
 out->room_hands_light = room_hands_light;
 out->room_hands_loaded = room_hands_loaded;
 out->room_hands_open = room_hands_open;
 out->room_hands_preload_step = room_hands_preload_step;
 out->room_hands_prepare_ms = room_hands_prepare_ms;
 out->room_hands_pull = room_hands_pull;
 out->room_hands_release = room_hands_release;
 out->room_hands_set_late = room_hands_set_late;
 out->room_hands_use_track = room_hands_use_track_wrap;
 out->room_walls_open = room_walls_open_wrap;
 out->room_walls_release = room_walls_release;
 out->room_walls_restyle = room_walls_restyle_wrap;
 out->room_walls_frame = room_walls_frame;
 out->room_walls_draw = room_walls_draw;
 out->doodle_layer = doodle_layer;
 out->doodle_page_input = doodle_page_input_wrap;
 out->doodle_page_next = doodle_page_next;
 out->doodle_pencil_shown = doodle_pencil_shown;
 out->doodle_release = doodle_release;
 out->doodle_release_menu = doodle_release_menu;
 out->doodle_load_wait = doodle_load_wait;
 out->doodle_cleared = doodle_cleared;
 out->shelf_run = shelf_run_wrap;
 out->shelf_run_destination = shelf_run_dest_wrap;
 out->shelf_played = shelf_played_wrap;
 out->shelf_show = shelf_show_wrap;
 out->shelf_release = shelf_release;
 out->shelf_restore_request = shelf_restore_request;
 out->shelf_scene_prepare = shelf_scene_prepare;
 out->shelf_scene_release = shelf_scene_release;
 out->shelf_scene_backdrop = shelf_scene_backdrop;
 out->shelf_scene_desk = shelf_scene_desk;
 out->shelf_scene_in_room = shelf_scene_in_room;
 out->shelf_scene_keep_colors = shelf_scene_keep_colors_wrap;
 out->shelf_scene_library_targets = shelf_scene_library_targets_wrap;
 out->list_look_backdrop = list_look_backdrop;
 out->list_look_home_top = list_look_home_top_wrap;
 out->list_look_home_bounds = list_look_home_bounds_wrap;
 out->list_look_library_targets = list_look_library_targets_wrap;
 out->list_look_release = list_look_release;
 out->browser_run = browser_run;
 return 1u;
}
