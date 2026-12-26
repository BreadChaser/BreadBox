/* App-side trampolines and worker-safe doodle defer helper for Home, Room,
 * Hands & Doodle UI living in romfs:/modules/home.bbh (0x0d200000, 1 MiB
 * Home-only window). Every trampoline refuses to load home.bbh during play
 * and degrades safely when home.bbh is unavailable. GPL-2.0-or-later. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bb_index.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "doodle.h"
#include "hands.h"
#include "home.h"
#include "home_image.h"
#include "home_presentation.h"
#include "last_picture.h"
#include "question_text.h"
#include "room.h"
#include "room_walls.h"
#include "room_workers.h"
#include "ui.h"
#include "ui_pause.h"
#include "uisound.h"

BB_MENU_OBJECT_TEXT_CONST;

/* ---- Worker-safe doodle load callback (runs on bb_index; never in home.bbh) ---- */
static void app_doodle_load_worker(void *arg)
{
 bb_doodle_job *j = arg;
 int st = -1;
 if(!bb_index_cancelled()) {
  if(doodle_index_count() < 0)
   doodle_index_scan();
  st = 1 + (doodle_index_maybe(j->key) && doodle_load(&j->d, j->key));
  if(j->d.blocked)
   st = -2;
  if(bb_index_cancelled())
   st = -1;
 }
 __atomic_store_n(&j->st, st, __ATOMIC_RELEASE);
}

BB_MENU_CODE bool bb_doodle_load_defer(bb_doodle_job *j)
{
 return j && bb_index_defer_visible(app_doodle_load_worker, j);
}

/* ---- Boot-pinned Continue picture buffer (kept low in heap across games) ---- */
static u16 *app_continue_pixels BB_LATE_BSS;

BB_MENU_CODE void home_continue_init(void)
{
 if(!app_continue_pixels)
  app_continue_pixels = malloc(BB_PICTURE_W * BB_PICTURE_H * 2);
 if(app_continue_pixels)
  bb_home_image_set_continue_pixels(app_continue_pixels, true);
}

/* ---- App .rodata doodle label/name helpers (zero dangling pointers into home.bbh) ---- */
static const char *const settings_pages[] = {
 "top", "customize", "hands", "systems", "system", "advanced", "collection", "about"
};

BB_MENU_CODE const char *doodle_settings_name(char *out, size_t size, const char *game, int page, const char *system)
{
 const char *name = page >= 0 && page < (int)(sizeof(settings_pages) / sizeof(*settings_pages)) ? settings_pages[page] : "page";
 const char *sys = system ? system : "";
 if(game)
  snprintf(out, size, "game-settings/%s/%s%s%s", game, name, *sys ? "/" : "", sys);
 else
  snprintf(out, size, "settings/%s%s%s", name, *sys ? "/" : "", sys);
 return out;
}

BB_MENU_CODE const char *doodle_shelf_name(char *out, size_t size, bool room, bool systems, const char *game, const char *system)
{
 if(systems)
  return room ? "collection" : "shelf";
 if(room) {
  if(!game)
   return NULL;
  snprintf(out, size, "game/%s", game);
 } else {
  snprintf(out, size, "shelf/%s", system ? system : "favorites");
 }
 return out;
}

BB_MENU_CODE const char *doodle_clear_all_label(void) { return "Clear all drawings"; }
BB_MENU_CODE const char *doodle_clear_all_desc_key(void) { return "app.clear_drawings"; }

/* ---- Trampoline helpers ---- */
static BB_MENU_CODE const bb_home_exports *ensure_home(void)
{
 if(!bb_home_image_loaded()) {
  if(!bb_home_image_allowed(bb_session_active()))
   return NULL;
  if(!bb_home_image_load())
   return NULL;
 }
 return bb_home_image_exports();
}

static BB_MENU_CODE const bb_home_exports *loaded_home(void)
{
 return bb_home_image_loaded() ? bb_home_image_exports() : NULL;
}

/* Home, Empty, Presentation */
BB_MENU_CODE int home_run(bool have_games, char *path, size_t len, home_launch_t *out)
{
 const bb_home_exports *exp = ensure_home();
 if(!exp)
  return HOME_QUIT;
 bb_home_image_enter();
 int rc = exp->home_run(have_games, path, len, out);
 bb_home_image_leave();
 return rc;
}

BB_MENU_CODE int home_empty_library_run(void)
{
 const bb_home_exports *exp = ensure_home();
 if(!exp)
  return 0;
 bb_home_image_enter();
 int rc = exp->home_empty_library_run();
 bb_home_image_leave();
 return rc;
}

BB_MENU_CODE const char *home_empty_help(bool at_library)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->home_empty_help(at_library) : "";
}

BB_MENU_CODE void home_storage_frame(bool setup)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->home_storage_frame(setup);
}

BB_MENU_CODE void home_startup_picture(bool setup)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->home_startup_picture(setup);
}

BB_MENU_CODE void home_slow_banner(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->home_slow_banner();
}

BB_MENU_CODE bool home_release_cache(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->home_release_cache() : true;
}

BB_MENU_CODE void cont_request_refresh(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->cont_request_refresh();
}

/* Room scene */
BB_MENU_CODE const room_file *room_scene_file(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? (const room_file *)exp->room_scene_file() : NULL;
}

BB_MENU_CODE const room_file *room_scene_camera_file(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? (const room_file *)exp->room_scene_camera_file() : NULL;
}

BB_MENU_CODE const room_case_plan *room_scene_case_plan(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? (const room_case_plan *)exp->room_scene_case_plan() : NULL;
}

BB_MENU_CODE void room_scene_set_path(const char *path)
{
 const bb_home_exports *exp = ensure_home();
 if(exp)
  exp->room_scene_set_path(path);
}

BB_MENU_CODE bool room_scene_path_differs(const char *path)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_scene_path_differs(path) : false;
}

BB_MENU_CODE bool room_scene_open(void)
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->room_scene_open() : false;
}

BB_MENU_CODE bool room_scene_style(const char *id)
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->room_scene_style(id) : true;
}

BB_MENU_CODE void room_scene_release(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_release();
}

BB_MENU_CODE void room_scene_exit(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_exit();
}

BB_MENU_CODE void room_scene_library(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_library();
}

BB_MENU_CODE void room_scene_library_follow(bool now)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_library_follow(now);
}

BB_MENU_CODE void room_scene_tv(const u16 *px)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_tv(px);
}

BB_MENU_CODE void room_scene_tv_tex(C3D_Tex *t, const Tex3DS_SubTexture *sub)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_tv_tex(t, sub);
}

BB_MENU_CODE void room_scene_tv_poll(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_tv_poll();
}

BB_MENU_CODE void room_scene_tv_upload(const u16 *tiled, bool snow)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_tv_upload(tiled, snow);
}

BB_MENU_CODE bool room_scene_picture_upload(C3D_Tex *t, const u16 *tiled)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_scene_picture_upload(t, tiled) : false;
}

BB_MENU_CODE bool room_scene_picture_tex(C3D_Tex *t, const u16 *px)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_scene_picture_tex(t, px) : false;
}

BB_MENU_CODE void room_scene_draw(const room_view *v, const hands_clip *hands, float hands_t)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_draw(v, hands, hands_t);
}

BB_MENU_CODE void room_scene_draw_library(const room_pose *p, float t, const room_library *lib)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_draw_library(p, t, lib);
}

BB_MENU_CODE void room_scene_hands_light(const float pos[3], const float to_cam[3])
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_hands_light(pos, to_cam);
}

BB_MENU_CODE void room_scene_overlay_begin(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_overlay_begin();
}

BB_MENU_CODE void room_scene_overlay_end(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_scene_overlay_end();
}

BB_MENU_CODE bool room_scene_anchor_screen(const char *name, float *x, float *y, float *w)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_scene_anchor_screen(name, x, y, w) : false;
}

/* Room BBR & View */
BB_MENU_CODE void room_camera(const room_pose *p, float eye, float out[16], float right[3], float up[3], float at[3])
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_camera(p, eye, out, right, up, at);
 else {
  memset(out, 0, 16 * sizeof(float));
  memset(right, 0, 3 * sizeof(float));
  memset(up, 0, 3 * sizeof(float));
  memset(at, 0, 3 * sizeof(float));
 }
}

BB_MENU_CODE void room_case_plan_make(const room_file *f, const room_section *s, int n, room_case_plan *p)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_case_plan_make(f, s, n, p);
 else if(p)
  memset(p, 0, sizeof(*p));
}

BB_MENU_CODE bool room_case_section(const room_file *f, int i, room_case_geo *g)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_case_section(f, i, g) : false;
}

BB_MENU_CODE int room_case_sections(const room_file *f)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_case_sections(f) : 0;
}

BB_MENU_CODE const float *room_anchor(const room_file *f, const char *name)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_anchor(f, name) : NULL;
}

BB_MENU_CODE bool room_probe_light(const room_file *f, const float pos[3], const float dir[3], float out[3])
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  return exp->room_probe_light(f, pos, dir, out);
 if(out) { out[0] = out[1] = out[2] = 1.0f; }
 return false;
}

BB_MENU_CODE float room_light_unit(const room_file *f)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_light_unit(f) : 128.0f;
}

BB_MENU_CODE room_pose room_mix(const room_pose *a, const room_pose *b, float u)
{
 room_pose out = {0};
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_mix(a, b, u, &out);
 else if(a)
  out = *a;
 return out;
}

BB_MENU_CODE room_pose room_section_pose(const room_file *f, float camx, float base, float hmax, float pk, float speed)
{
 room_pose out = {0};
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_section_pose(f, camx, base, hmax, pk, speed, &out);
 return out;
}

BB_MENU_CODE void room_shelf_texture(uint16_t *px)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_shelf_texture(px);
}

BB_MENU_CODE room_pose room_wall_pose(const room_file *f, int owned, float hy)
{
 room_pose out = {0};
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_wall_pose(f, owned, hy, &out);
 return out;
}

BB_MENU_CODE void room_view_go(room_view *v, int place)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_view_go(v, place);
}

BB_MENU_CODE void room_view_back(room_view *v)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_view_back(v);
}

BB_MENU_CODE void room_view_step(room_view *v, float dt)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_view_step(v, dt);
}

/* Room hands & Hands */
BB_MENU_CODE const hands_clip *hands_clip_for(const hands_file *f, const char *action, int box, bool mitten)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? (const hands_clip *)exp->hands_clip_for(f, action, box, mitten) : NULL;
}

BB_MENU_CODE hands_shelf_clip hands_for_shelf(const hands_file *f, int box, bool mitten, const hands_shelf_state *s)
{
 hands_shelf_clip out = {0};
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->hands_for_shelf(f, box, mitten, s, &out);
 return out;
}

BB_MENU_CODE void hands_track_set(hands_track *k, const hands_clip *c, float t, float now)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->hands_track_set(k, c, t, now);
}

BB_MENU_CODE bool room_hands_camera(const hands_clip *c, float t, float cam[7], float foot[3])
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_hands_camera(c, t, cam, foot) : false;
}

BB_MENU_CODE bool room_hands_case_warm(const room_hands_case *box, u64 budget)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_hands_case_warm(box, budget) : false;
}

BB_MENU_CODE float room_hands_draw(const hands_clip *c, float t, const float place[12], const float proj[16], const room_hands_case *box)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_hands_draw(c, t, place, proj, box) : 0.0f;
}

BB_MENU_CODE bool room_hands_failed(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_hands_failed() : false;
}

BB_MENU_CODE const hands_file *room_hands_file(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? (const hands_file *)exp->room_hands_file() : NULL;
}

BB_MENU_CODE bool room_hands_late(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_hands_late() : false;
}

BB_MENU_CODE void room_hands_late_clear(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_hands_late_clear();
}

BB_MENU_CODE void room_hands_light(const float rgb[3])
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_hands_light(rgb);
}

BB_MENU_CODE bool room_hands_loaded(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->room_hands_loaded() : false;
}

BB_MENU_CODE bool room_hands_open(void)
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->room_hands_open() : false;
}

BB_MENU_CODE bool room_hands_preload_step(void)
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->room_hands_preload_step() : false;
}

BB_MENU_CODE void room_hands_prepare_ms(float ms)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_hands_prepare_ms(ms);
}

BB_MENU_CODE void room_hands_pull(bool with)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_hands_pull(with);
}

BB_MENU_CODE void room_hands_release(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_hands_release();
}

BB_MENU_CODE void room_hands_set_late(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_hands_set_late();
}

BB_MENU_CODE void room_hands_use_track(const hands_track *k, float now)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_hands_use_track(k, now);
}

/* Room walls (GPU/UI half) */
BB_MENU_CODE void room_walls_open(const room_file *f)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_walls_open(f);
}

BB_MENU_CODE void room_walls_release(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_walls_release();
}

BB_MENU_CODE void room_walls_restyle(const room_file *f)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_walls_restyle(f);
}

BB_MENU_CODE void room_walls_frame(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_walls_frame();
}

BB_MENU_CODE void room_walls_draw(int u_texscale)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->room_walls_draw(u_texscale);
}

/* Doodle UI */
BB_MENU_CODE void doodle_layer(float ink_z)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->doodle_layer(ink_z);
}

BB_MENU_CODE u32 doodle_page_input(u32 keys, const char *key, const doodle_page_draw *page)
{
 const bb_home_exports *exp = ensure_home();
 return exp ? exp->doodle_page_input(keys, key, page) : keys;
}

BB_MENU_CODE void doodle_page_next(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->doodle_page_next();
}

BB_MENU_CODE int doodle_pencil_shown(void)
{
 const bb_home_exports *exp = loaded_home();
 return exp ? exp->doodle_pencil_shown() : 0;
}

BB_MENU_CODE void doodle_release(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->doodle_release();
}

BB_MENU_CODE void doodle_release_menu(void)
{
 const bb_home_exports *exp = loaded_home();
 if(exp)
  exp->doodle_release_menu();
}

BB_MENU_CODE void doodle_clear_all_ask(bool show_game)
{
 if(!doodle_store_ready())
  return;
 const bb_home_exports *exp = loaded_home();
 if(exp && exp->doodle_load_wait)
  exp->doodle_load_wait();
 if(doodle_index_count() < 0)
  doodle_index_scan();
 const int n = doodle_index_count();
 if(!aptMainLoop() || !gspHasGpuRight())
  return;
 if(n == 0) { ui_confirm_ok("No drawings", "", show_game); return; }
 static const char *const answers[] = { Q_ERASE_ALL, Q_KEEP };
 if(ui_confirm_pick_n(Q_ERASE_ALL_TITLE, "", answers, 2, 1) != 0)
  return;
 doodle_clear_all();
 if(exp && exp->doodle_cleared)
  exp->doodle_cleared();
 sfx_cancel();
 sfx_now(SFX_TOSS);
}
