/* App-side trampolines, APT hook, and color-restore worker for the Home-only
 * Shelf, List & Browser UI screens in romfs:/modules/home.bbh (Batch B5).
 * Keeps aptHook, bb_index_defer_visible, and shelf_scene_launch_settled in
 * BreadBox.elf so home.bbh never registers callbacks that could outlive unmap.
 * GPL-2.0-or-later. */
#include "shelf.h"
#include "shelf_color_cache.h"
#include "shelf_workers.h"
#include "box_faces.h"
#include "app_paths.h"
#include "app_main.h"
#include "covers_pack.h"
#include "covers_png.h"
#include <string.h>
#include "list_look.h"
#include "browser.h"
#include "spine_kept.h"
#include "bb_index.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "home_image.h"

#ifdef __3DS__
#include <3ds.h>
#include <stdlib.h>

BB_MENU_OBJECT_TEXT_CONST;

// The callback and its argument survive unmapping the Home image. Cancellation
// transfers ownership to the worker without waiting for an SD read on the UI.
typedef struct {
 char game[PATH_LEN];
 int state, w, h;
 uint8_t *packed;
} back_job;
static back_job *reading_back BB_LATE_BSS;
enum { BACK_BUSY, BACK_READY, BACK_DROP };

static void read_back(void *arg)
{
 back_job *j = arg;
 char file[PATH_LEN];
 if (!bb_index_cancelled() && __atomic_load_n(&j->state, __ATOMIC_ACQUIRE) == BACK_BUSY &&
     box_face_find(j->game, BOX_BACK, file, sizeof(file))) {
  uint32_t *px = box_scan(file, g_new3ds ? COVER_TEX : COVER_TEX / 2, &j->w, &j->h, &j->state);
  if (px && !bb_index_cancelled()) {
   j->packed = malloc(COVER_PACK_BYTES);
   if (j->packed) covers_pack(px, j->w, j->h, j->packed);
  }
  free(px);
 }
 if (__atomic_exchange_n(&j->state, BACK_READY, __ATOMIC_ACQ_REL) == BACK_DROP) {
  free(j->packed);
  free(j);
 }
}

bool bb_shelf_back_poll(const char *game, uint8_t **packed, int *width, int *height)
{
 back_job *j = reading_back;
 if (j && (!game || strcmp(game, j->game))) {
  reading_back = NULL;
  if (__atomic_exchange_n(&j->state, BACK_DROP, __ATOMIC_ACQ_REL) == BACK_READY) {
   free(j->packed);
   free(j);
  }
  return false;
 }
 if (!game) return false;
 if (j) {
  if (__atomic_load_n(&j->state, __ATOMIC_ACQUIRE) != BACK_READY) return false;
  reading_back = NULL;
  bool same = !strcmp(game, j->game);
  if (same) {
   *packed = j->packed;
   *width = j->w;
   *height = j->h;
  } else free(j->packed);
  free(j);
  return same;
 }
 if (strlen(game) >= PATH_LEN || !(j = calloc(1, sizeof(*j)))) return false;
 strcpy(j->game, game);
 if (bb_index_defer_visible(read_back, j)) reading_back = j;
 else free(j);
 return false;
}

/* App-owned launch-settled flag read by spine_kept.c in BreadBox.elf. */
bool shelf_scene_launch_settled BB_LATE_BSS;

void bb_shelf_set_launch_settled(bool settled)
{
 shelf_scene_launch_settled = settled;
}

/* App-owned APT suspend/sleep hook (replaces shelf.c aptHook). */
static aptHookCookie shelf_apt_cookie BB_LATE_BSS;
static bool shelf_apt_hooked BB_LATE_BSS;
static bool shelf_apt_suspended BB_LATE_BSS;

static void shelf_apt_cb(APT_HookType hook, void *param)
{
 (void)param;
 if (hook == APTHOOK_ONSUSPEND || hook == APTHOOK_ONSLEEP)
  __atomic_store_n(&shelf_apt_suspended, true, __ATOMIC_RELEASE);
}

void bb_shelf_apt_hook_ensure(void)
{
 if (!shelf_apt_hooked) {
  aptHook(&shelf_apt_cookie, shelf_apt_cb, NULL);
  shelf_apt_hooked = true;
 }
}

bool bb_shelf_apt_suspended_take(void)
{
 return __atomic_exchange_n(&shelf_apt_suspended, false, __ATOMIC_ACQ_REL);
}

/* App-owned shelf color restore worker (replaces shelf_colors.c bb_index_defer_visible). */
static int sc_restore_done BB_LATE_BSS;
static int sc_restore_n BB_LATE_BSS;
static box_color *sc_restore_data BB_LATE_BSS;

static BB_MENU_CODE void sc_restore_work(void *unused)
{
 (void)unused;
 int n = 0;
 box_color *data = bb_index_cancelled() ? NULL : shelf_color_cache_read(&n);
 if (bb_index_cancelled()) {
  free(data);
  data = NULL;
  n = 0;
 }
 sc_restore_n = n;
 sc_restore_data = data;
 __atomic_store_n(&sc_restore_done, 2, __ATOMIC_RELEASE);
}

BB_MENU_CODE bool bb_shelf_colors_defer_restore(void)
{
 if (__atomic_load_n(&sc_restore_done, __ATOMIC_ACQUIRE) != 0)
  return false;
 __atomic_store_n(&sc_restore_done, 1, __ATOMIC_RELEASE);
 if (!bb_index_defer_visible(sc_restore_work, NULL)) {
  __atomic_store_n(&sc_restore_done, 0, __ATOMIC_RELEASE);
  return false;
 }
 return true;
}

BB_MENU_CODE int bb_shelf_colors_restore_poll(void **out_data, int *out_n)
{
 int st = __atomic_load_n(&sc_restore_done, __ATOMIC_ACQUIRE);
 if (st == 2) {
  if (out_data) *out_data = sc_restore_data;
  if (out_n) *out_n = sc_restore_n;
  sc_restore_data = NULL;
  sc_restore_n = 0;
  __atomic_store_n(&sc_restore_done, 0, __ATOMIC_RELEASE);
 }
 return st;
}

BB_MENU_CODE void bb_shelf_colors_restore_cancel(void)
{
 free(sc_restore_data);
 sc_restore_data = NULL;
 sc_restore_n = 0;
 __atomic_store_n(&sc_restore_done, 0, __ATOMIC_RELEASE);
}

/* App-owned shelf_colors kept metadata so spine colours survive home.bbh unload/reload. */
static bool sc_kept_valid BB_LATE_BSS;
static bool sc_kept_saved BB_LATE_BSS;
static int sc_kept_nboxes BB_LATE_BSS;
static int sc_kept_nrows BB_LATE_BSS;
static unsigned sc_kept_generation BB_LATE_BSS;
static uint64_t sc_kept_games BB_LATE_BSS;

BB_MENU_CODE void bb_shelf_colors_kept_save(bool saved, int nboxes, int nrows, unsigned generation, uint64_t games)
{
 sc_kept_valid = true;
 sc_kept_saved = saved;
 sc_kept_nboxes = nboxes;
 sc_kept_nrows = nrows;
 sc_kept_generation = generation;
 sc_kept_games = games;
}

BB_MENU_CODE bool bb_shelf_colors_kept_load(bool *saved, int *nboxes, int *nrows, unsigned *generation, uint64_t *games)
{
 if (!sc_kept_valid)
  return false;
 sc_kept_valid = false;
 if (saved) *saved = sc_kept_saved;
 if (nboxes) *nboxes = sc_kept_nboxes;
 if (nrows) *nrows = sc_kept_nrows;
 if (generation) *generation = sc_kept_generation;
 if (games) *games = sc_kept_games;
 return true;
}

/* App-owned pending shelf_played/shelf_show buffer: main.c calls breadbox_played_system()
 * before bb_session_end(), so home.bbh cannot be loaded yet during the call. */
static bool pending_played_valid BB_LATE_BSS;
static bool pending_played_show BB_LATE_BSS;
static const bb_system_t *pending_played_sys BB_LATE_BSS;
static char *pending_played_path BB_LATE_BSS;

static void pending_played_record(const bb_system_t *s, const char *path, bool show)
{
 if (!pending_played_path)
  pending_played_path = malloc(BB_HOME_PERSIST_PATH_LEN);
 if (!pending_played_path)
  return;
 pending_played_valid = true;
 pending_played_sys = s;
 pending_played_show |= show;
 snprintf(pending_played_path, BB_HOME_PERSIST_PATH_LEN, "%s", path ? path : "");
}

static void pending_played_flush(const bb_home_exports *e)
{
 if (!pending_played_valid || !e)
  return;
 const bb_system_t *s = pending_played_sys;
 bool show = pending_played_show;
 char *path = pending_played_path;
 pending_played_valid = false;
 pending_played_show = false;
 pending_played_sys = NULL;
 pending_played_path = NULL;
 if (show && e->shelf_show)
  e->shelf_show(s, path ? path : "");
 else if (e->shelf_played)
  e->shelf_played(s, path ? path : "");
 free(path);
}

void bb_shelf_flush_pending_played(void)
{
 if (bb_home_image_loaded())
  pending_played_flush(bb_home_image_exports());
}

/* Safe accessors into home.bbh (never load during gameplay). */
static const bb_home_exports *loaded_home(void)
{
 return bb_home_image_loaded() ? bb_home_image_exports() : NULL;
}

static const bb_home_exports *ensure_home(void)
{
 if (bb_session_active())
  return NULL;
 if (!bb_home_image_loaded() && !bb_home_image_load())
  return NULL;
 const bb_home_exports *e = bb_home_image_exports();
 pending_played_flush(e);
 return e;
}

/* --- Trampolines for external callers in BreadBox.elf / ingame.bbp --- */

BB_MENU_CODE int shelf_run(char *path, size_t cap SHELF_SLOT_OUT)
{
 const bb_home_exports *e = ensure_home();
 if (!e || !e->shelf_run)
  return 0;
 bb_home_image_enter();
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 int rc = e->shelf_run(path, cap, slot);
#else
 int rc = e->shelf_run(path, cap, NULL);
#endif
 bb_home_image_leave();
 return rc;
}

BB_MENU_CODE int shelf_run_destination(char *path, size_t cap, const ui_destination *entry SHELF_SLOT_OUT)
{
 const bb_home_exports *e = ensure_home();
 if (!e || !e->shelf_run_destination)
  return 0;
 bb_home_image_enter();
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 int rc = e->shelf_run_destination(path, cap, entry, slot);
#else
 int rc = e->shelf_run_destination(path, cap, entry, NULL);
#endif
 bb_home_image_leave();
 return rc;
}

void shelf_played(const bb_system_t *s, const char *path)
{
 const bb_home_exports *e = ensure_home();
 if (e && e->shelf_played)
  e->shelf_played(s, path);
 else
  pending_played_record(s, path, false);
}

void shelf_show(const bb_system_t *s, const char *path)
{
 const bb_home_exports *e = ensure_home();
 if (e && e->shelf_show)
  e->shelf_show(s, path);
 else
  pending_played_record(s, path, true);
}

BB_MENU_CODE void shelf_release(void)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->shelf_release)
  e->shelf_release();
}

BB_MENU_CODE void shelf_restore_request(void)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->shelf_restore_request)
  e->shelf_restore_request();
}

bool shelf_scene_prepare(void)
{
 const bb_home_exports *e = ensure_home();
 return e && e->shelf_scene_prepare ? e->shelf_scene_prepare() : false;
}

BB_MENU_CODE void shelf_scene_release(void)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->shelf_scene_release)
  e->shelf_scene_release();
}

void shelf_scene_backdrop(bool bottom)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->shelf_scene_backdrop)
  e->shelf_scene_backdrop(bottom);
}

void shelf_scene_desk(void)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->shelf_scene_desk)
  e->shelf_scene_desk();
}

bool shelf_scene_in_room(void)
{
 const bb_home_exports *e = loaded_home();
 return e && e->shelf_scene_in_room ? e->shelf_scene_in_room() : false;
}

BB_MENU_CODE int shelf_scene_keep_colors(spine_kept_color *out, int cap, const bb_system_t **sys)
{
 const bb_home_exports *e = loaded_home();
 if (!e || !e->shelf_scene_keep_colors) {
  if (sys) *sys = NULL;
  return 0;
 }
 return e->shelf_scene_keep_colors(out, cap, (const void **)sys);
}

PSX3D_COLD void shelf_scene_library_targets(const shelf_view *v)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->shelf_scene_library_targets)
  e->shelf_scene_library_targets(v);
}

void list_look_backdrop(bool bottom)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->list_look_backdrop)
  e->list_look_backdrop(bottom);
}

void list_look_home_top(const bb_home_picture *h)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->list_look_home_top)
  e->list_look_home_top(h);
}

PSX3D_COLD void list_look_home_bounds(const bb_home_picture *h, int i, int r[4])
{
 const bb_home_exports *e = loaded_home();
 if (e && e->list_look_home_bounds)
  e->list_look_home_bounds(h, i, r);
 else if (r)
  r[0] = r[1] = r[2] = r[3] = 0;
}

PSX3D_COLD void list_look_library_targets(const shelf_view *v)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->list_look_library_targets)
  e->list_look_library_targets(v);
}

PSX3D_COLD void list_look_release(void)
{
 const bb_home_exports *e = loaded_home();
 if (e && e->list_look_release)
  e->list_look_release();
}

bool browser_run(char *out_path, size_t out_len)
{
 const bb_home_exports *e = ensure_home();
 if (!e || !e->browser_run)
  return false;
 bb_home_image_enter();
 bool ok = e->browser_run(out_path, out_len);
 bb_home_image_leave();
 return ok;
}

#endif
