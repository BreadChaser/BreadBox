/* Unified Round 15 bottom-screen layouts, touch dispatchers, and renderers are resident. */
#include "r15_screens.h"
#include "home.h"
#include "bb_loading.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "cold_code.h"
#include "resident_module.h"

#ifdef __3DS__
#include <citro2d.h>
_Static_assert(KEY_A == (1u << 0) && KEY_B == (1u << 1) &&
               KEY_SELECT == (1u << 2) && KEY_START == (1u << 3) &&
               KEY_DRIGHT == (1u << 4) && KEY_DLEFT == (1u << 5) &&
               KEY_DUP == (1u << 6) && KEY_DDOWN == (1u << 7) &&
               KEY_R == (1u << 8) && KEY_L == (1u << 9) &&
               KEY_X == (1u << 10) && KEY_Y == (1u << 11) &&
               KEY_TOUCH == (1u << 20) &&
               KEY_CPAD_RIGHT == (1u << 28) && KEY_CPAD_LEFT == (1u << 29) &&
               KEY_CPAD_UP == (1u << 30) && KEY_CPAD_DOWN == (1u << 31) &&
               KEY_RIGHT == ((1u << 4) | (1u << 28)) &&
               KEY_LEFT == ((1u << 5) | (1u << 29)) &&
               KEY_UP == ((1u << 6) | (1u << 30)) &&
               KEY_DOWN == ((1u << 7) | (1u << 31)),
               "R15_KEY_* resident bit layout must match libctru");
#endif

BB_MENU_OBJECT_TEXT_CONST;

extern const bb_r15_ui_api *bb_r15_ui_mod;

#include <string.h>
static struct { bool active, shown; unsigned short depth; } request BB_MENU_BSS;

#include "ui_pause.h"
#include "ui_style.h"
#include "platform_video.h"
typedef void (*paint)(void *);
void __real_video_present(bool, paint, paint, void *);
void __real_video_present_screens(bool, bool, paint, paint, void *);

void ui_begin_text(void);


/* Leave Collection on the LCD. Retire the transfer before releasing its textures. */
void ui_swap_launch_cover(void)
{
 if(!aptMainLoop() || !gspHasGpuRight())return;
 ui_swap_enter();
 video_gpu_idle();
 if(gspHasGpuRight())gspWaitForVBlank();
}

/* Share one resident dispatch sequence for every event except phase reports. */
static BB_MENU_CODE unsigned load_event(unsigned event, const char *title, unsigned at)
{
 return bb_r15_ui_mod->loading(event, title, osGetTime(), at, 0, 0);
}

bool bb_loading_visible(void)
{
 return request.shown && !request.depth;
}

bool bb_loading_active(void) { return request.active; }

void bb_loading_begin(const char *title, const char *path)
{
 if (request.active) return;
 const char *base = strrchr(path, '/');
 char name[96];
 home_clean_title(title && *title ? title : base ? base + 1 : path, name, sizeof(name));
 load_event(R15_LOAD_BEGIN, *name ? name : path, 0);
 request.active = true;
}

void bb_loading_end(void)
{
 if (request.active) load_event(R15_LOAD_END, NULL, 0);
 request = (__typeof__(request)){0};
}

void bb_loading_pause(bool pause)
{
 if (!request.active || (!pause && !request.depth)) return;
 if (pause) request.depth++; else request.depth--;
 load_event(pause ? R15_LOAD_PAUSE : R15_LOAD_RESUME, NULL, 0);
 /* Retire both question surfaces before returning to blocking startup work.
  * Before the threshold leave the normal opaque cover ready to fade in. */
 if (!request.depth && !video_gpu_frame_open()) {
  ui_swap_cover();
  bb_loading_tick(false);
 }
}

void bb_loading_bottom(void *cancel)
{
 request.shown = true;
 load_event(R15_LOAD_DRAW, NULL, cancel != NULL);
}

void bb_loading_tick(bool cancel)
{
 if (!request.active || !load_event(R15_LOAD_DUE, NULL, cancel)) return;
 if (video_gpu_frame_open() || !gspHasGpuRight() || aptShouldClose() || !aptIsActive()) return;
 /* The transition into a question may leave a fade pending. A bottom-only
  * frame must never recompose the top from a released scene. */
 __atomic_store_n(&ui_resume_pending, 0, __ATOMIC_RELEASE);
 ui_begin_text();
 __real_video_present_screens(false, false, NULL, bb_loading_bottom, cancel ? &request : NULL);
}

void bb_loading_report(unsigned at, unsigned ceiling, unsigned ms, bool cancel)
{
 if (!request.active || request.depth) return;
 bb_r15_ui_mod->loading(R15_LOAD_REPORT, NULL, osGetTime(), at, ceiling, ms);
 bb_loading_tick(cancel);
}

/* Only the two cartridge runners call video_present across object files.
 * video.c's own menu and flush calls resolve locally. The PS runner is
 * the only external screens caller presenting a game on the top LCD. */
enum picture_action { NORMAL, HELD, FIRST };
static enum picture_action launch_picture(bool picture)
{
 if (!request.active || request.depth || !gspHasGpuRight()) return NORMAL;
 u32 state = __atomic_load_n(&ui_resume_pending, __ATOMIC_ACQUIRE);
 if ((state >> UI_MOTION_PHASE_SHIFT) == UI_MOTION_PHASE_HOLD) {
  video_hold();
  bb_loading_tick(false);
  /* Only boot_step may release this hold, including on skipped frames. */
  __atomic_store_n(&ui_resume_pending, state, __ATOMIC_RELEASE);
  return HELD;
 }
 if (!picture) return NORMAL;
 if (request.shown) {
  unsigned hold = load_event(R15_LOAD_HOLD, NULL, 0);
  if (hold && !aptShouldClose()) svcSleepThread(hold * 1000000);
 } else if (!state) ui_swap_release();
 return FIRST;
}

void __wrap_video_present(bool game, paint top, paint bottom, void *ud)
{
 enum picture_action action = launch_picture(top != NULL);
 if (action == HELD) return;
 __real_video_present(game, top, bottom, ud);
 if (action == FIRST) bb_loading_end();
}

void __wrap_video_present_screens(bool game, bool repaint, paint top, paint bottom, void *ud)
{
 enum picture_action action = launch_picture(game && repaint);
 if (action == HELD) return;
 __real_video_present_screens(game, repaint, top, bottom, ud);
 if (action == FIRST) bb_loading_end();
}

void r15_canvas_layout(const r15_frame_geo *frame, r15_rect *canvas_out)
{
 bb_r15_ui_mod->canvas_layout(frame, canvas_out);
}

uint32_t r15_home_touch_dispatch(int active_tab, bool has_continue,
                                 uint32_t secondary_key, float x, float y,
                                 int *tab_hit_out, bool *continue_hit_out)
{
 return bb_r15_ui_mod->home_touch_dispatch(active_tab, has_continue, secondary_key, x, y, tab_hit_out, continue_hit_out);
}

uint32_t r15_continue_touch_dispatch(bool has_selection, float x, float y,
                                     int *slot_pill_out, int *row_hit_out)
{
 return bb_r15_ui_mod->continue_touch_dispatch(has_selection, x, y, slot_pill_out, row_hit_out);
}

uint32_t r15_shelf_touch_dispatch(bool has_game, bool is_favorite, bool can_sort,
                                  bool has_az, int active_letter, uint32_t populated_mask,
                                  int total_rows, int selected_row, float x, float y,
                                  int *az_letter_out, bool *card_hit_out, int *row_hit_out)
{
 return bb_r15_ui_mod->shelf_touch_dispatch(has_game, is_favorite, can_sort, has_az, active_letter, populated_mask, total_rows, selected_row, x, y, az_letter_out, card_hit_out, row_hit_out);
}

uint32_t r15_game_card_touch_dispatch(bool is_favorite, float x, float y,
                                      int *slot_pill_out, int *row_hit_out)
{
 return bb_r15_ui_mod->game_card_touch_dispatch(is_favorite, x, y, slot_pill_out, row_hit_out);
}

uint32_t r15_pause_touch_dispatch(bool can_load, bool rewind_available,
                                  bool fast_forward_active, bool has_cheats,
                                  float x, float y, int *rail_idx_out, int *row_hit_out)
{
 return bb_r15_ui_mod->pause_touch_dispatch(can_load, rewind_available, fast_forward_active, has_cheats, x, y, rail_idx_out, row_hit_out);
}

uint32_t r15_settings_touch_dispatch(const char *primary_label, bool can_clear,
                                     const char *clear_label, bool can_reset,
                                     float x, float y, int *row_hit_out)
{
 return bb_r15_ui_mod->settings_touch_dispatch(primary_label, can_clear, clear_label, can_reset, x, y, row_hit_out);
}

int r15_doodle_touch_dispatch(int active_tool, bool can_undo, bool has_ink,
                              bool notes_mode, float x, float y)
{
 return bb_r15_ui_mod->doodle_touch_dispatch(active_tool, can_undo, has_ink, notes_mode, x, y);
}

void r15_draw_home_screen(const r15_home_page_view *view)
{
 bb_r15_ui_mod->draw_home_screen(view);
}

void r15_draw_continue_screen(const char *title, const void *cont_img, int active_slot,
                              const bool occupied[R15_SLOT_PILL_COUNT],
                              const r15_row_view *rows, int row_count, int selected_row)
{
 bb_r15_ui_mod->draw_continue_screen(title, cont_img, active_slot, occupied, rows, row_count, selected_row);
}

void r15_draw_shelf_screen(const char *header_title, const char *eyebrow,
                           r15_art_source art_src, const void *art_img, int active_slot,
                           const char *game_title, const char *meta_line,
                           bool has_game, bool is_favorite, bool can_sort,
                           bool has_az, int active_letter, uint32_t populated_mask,
                           const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                           int row_count, int selected_row)
{
 bb_r15_ui_mod->draw_shelf_screen(header_title, eyebrow, art_src, art_img, active_slot, game_title, meta_line, has_game, is_favorite, can_sort, has_az, active_letter, populated_mask, rows, row_cb, ud, row_count, selected_row);
}

void r15_draw_game_card_screen(const char *title, r15_art_source art_src, const void *art_img,
                               int active_slot, const bool occupied[R15_SLOT_PILL_COUNT],
                               bool is_favorite, const r15_row_view *rows, int row_count,
                               int selected_row)
{
 bb_r15_ui_mod->draw_game_card_screen(title, art_src, art_img, active_slot, occupied, is_favorite, rows, row_count, selected_row);
}

void r15_draw_pause_screen(const char *title, const char *notice_line,
                           bool can_load, bool rewind_available,
                           bool fast_forward_active, bool has_cheats,
                           r15_row_fn row_cb, void *ud, int row_count,
                           int scroll_row, int selected_row)
{
 bb_r15_ui_mod->draw_pause_screen(title, notice_line, can_load, rewind_available, fast_forward_active, has_cheats, row_cb, ud, row_count, scroll_row, selected_row);
}

void r15_draw_settings_screen(const char *title, const char *eyebrow,
                              const char *primary_label, bool can_clear,
                              const char *clear_label, bool can_reset,
                              const r15_row_view *rows, int row_count,
                              int scroll_row, int selected_row)
{
 bb_r15_ui_mod->draw_settings_screen(title, eyebrow, primary_label, can_clear, clear_label, can_reset, rows, row_count, scroll_row, selected_row);
}

void r15_draw_doodle_screen(int active_tool, bool can_undo, bool has_ink, bool notes_mode)
{
 bb_r15_ui_mod->draw_doodle_screen(active_tool, can_undo, has_ink, notes_mode);
}

void r15_play_panel_draw(const r15_play_panel *panel)
{
 bb_r15_ui_mod->play_panel_draw(panel);
}

void r15_play_panel_geometry(const r15_play_panel *panel, r15_play_panel_geo *out)
{
 bb_r15_ui_mod->play_panel_geometry(panel, out);
}

uint32_t r15_bar_card_touch_dispatch(const r15_bar_button *bar, int nbar,
                                     bool has_notice, int nrows, int *sel,
                                     int max_visible, float x, float y)
{
 return bb_r15_ui_mod->bar_card_touch_dispatch(bar, nbar, has_notice, nrows, sel, max_visible, x, y);
}

void r15_draw_bar_card_screen(const char *title, const char *eyebrow,
                              const char *notice,
                              const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                              int nrows, int scroll_row, int sel,
                              int max_visible,
                              const r15_bar_button *bar, int nbar)
{
 bb_r15_ui_mod->draw_bar_card_screen(title, eyebrow, notice, rows, row_cb, ud, nrows, scroll_row, sel, max_visible, bar, nbar);
}

void r15_draw_progress_screen(const char *title, const char *message,
                              int percent, bool can_cancel)
{
 bb_r15_ui_mod->draw_progress_screen(title, message, percent, can_cancel);
}

int r15_confirm_popup_hit(float x, float y) { return bb_r15_ui_mod->confirm_popup_hit(x, y); }
void r15_draw_confirm_popup(const char *title, const char *message,
                            const char *yes_label, const char *no_label,
                            int lit, bool has_bg)
{
#ifdef __3DS__
 C2D_Flush();
 C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
#endif
 bb_r15_ui_mod->draw_confirm_popup(title, message, yes_label, no_label, lit, has_bg);
#ifdef __3DS__
 C2D_Flush();
 C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
#endif
}

#else
#include "../../modules/resident/r15_screens.c"
#endif

#ifdef __3DS__
#include "ui.h"
#include "ui_pause.h"
#include "ui_format.h"
#include "app_config.h"
#include "app_version.h"
#include "bb_memory_mode.h"
#include "bb_registry.h"
#include "bb_slot_ui.h"
#include "bb_update.h"
#include "library_model.h"
#include "playlog.h"
#include "theme.h"
#include "theme_assets.h"
#include "theme_pack.h"
#include "ui_font.h"
#include <stdio.h>
#include <string.h>

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Save Slots: the occupied slots the Continue check read (0x80 | bits; 0: not a slot folder's), never a disk guess. */
static unsigned continue_used;
void r15_continue_occupied(unsigned used) { continue_used = used; }
#endif

void r15_continue_draw_live(const char *title, void *cont_tex, int active_slot,
                            const char *sys_id, const char *save_name, bool has_continue)
{
	static const Tex3DS_SubTexture thumb = { 256, 192, 0, 1, 1, 1 - 192 / 256.0f };
	C2D_Image ci = { (C3D_Tex *)cont_tex, &thumb };
	bool occ[R15_SLOT_PILL_COUNT] = { false, false, false };
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	(void)sys_id; (void)save_name;
	for (int i = 0; i < R15_SLOT_PILL_COUNT; i++) occ[i] = (continue_used & 0x80) ? (continue_used >> i) & 1u : i == 0 && has_continue;
#else
	bb_slot_ui_probe_cached(sys_id, save_name, occ);
#endif
	r15_row_view cr = { has_continue && title ? title : "No saved game", has_continue ? ">" : "", false, !has_continue, false };
	r15_draw_continue_screen("Continue", cont_tex ? &ci : NULL, active_slot, occ, &cr, 1, 0);
}

void r15_home_draw_live(const r15_home_live_state *st)
{
	if (!st) return;
	static const Tex3DS_SubTexture thumb = { 256, 192, 0, 1, 1, 1 - 192 / 256.0f };
	C2D_Image ci = { (C3D_Tex *)st->cont_tex, &thumb };
	char total_buf[32], coll_val[40], title_buf[BB_LIBRARY_TITLE], sub_buf[64];
	r15_home_page_view v;
	memset(&v, 0, sizeof(v));
	v.active_tab = st->tab;
	v.has_continue = st->has_continue;
	v.active_slot = (st->home_slot >= 1 && st->home_slot <= R15_SLOT_PILL_COUNT) ? st->home_slot : 1;
	v.heading = "BreadBox";
	ui_format_games(total_buf, sizeof(total_buf), bb_system_total_shown());
	v.right_meta = bb_app_version_tag();
	bool wifi_on = osGetWifiStrength() > 0;
	home_clean_title(st->cont_title ? st->cont_title : "", title_buf, sizeof(title_buf));

	if (v.has_continue) {
		v.cont_img = st->cont_tex ? &ci : NULL;
		v.cont_title = title_buf;
		u32 secs = (st->cont_save && st->cont_save[0]) ? playlog_seconds(st->cont_save) : 0;
		const char *sys_lbl = (st->cont_stamp && st->cont_stamp[0]) ? st->cont_stamp : "";
		if (sys_lbl[0] && secs >= 3600u)
			snprintf(sub_buf, sizeof(sub_buf), "%s · S%d · %luh %lum", sys_lbl, v.active_slot, (unsigned long)(secs / 3600u), (unsigned long)((secs / 60u) % 60u));
		else if (sys_lbl[0] && secs >= 60u)
			snprintf(sub_buf, sizeof(sub_buf), "%s · S%d · %lum", sys_lbl, v.active_slot, (unsigned long)(secs / 60u));
		else if (sys_lbl[0])
			snprintf(sub_buf, sizeof(sub_buf), "%s · Slot %d", sys_lbl, v.active_slot);
		else
			snprintf(sub_buf, sizeof(sub_buf), "Slot %d", v.active_slot);
		v.cont_sub = sub_buf;
	} else if (st->continue_answered) {
		v.cont_title = "No recent game";
		v.cont_sub = "Open Collection to play";
	}

	snprintf(coll_val, sizeof(coll_val), "%s >", total_buf);
	v.rows[0] = (r15_row_view){ "Collection", coll_val, false, false, false };
	v.rows[1] = (r15_row_view){ "Share", wifi_on ? "Wi-Fi >" : "Offline >", false, false, wifi_on };
	v.rows[2] = (r15_row_view){ "Settings", ">", false, false, false };
	v.row_count = R15_HOME_MENU_ROWS;
	r15_draw_home_screen(&v);
}

static int r15_bar_from_ui(const ui_button_t *bar, int nbar,
                           r15_bar_button out[R15_BAR_MAX_BUTTONS])
{
 if (!bar || nbar <= 0) return 0;
 if (nbar > R15_BAR_MAX_BUTTONS) nbar = R15_BAR_MAX_BUTTONS;
 for (int i = 0; i < nbar; i++) {
  out[i] = (r15_bar_button){ bar[i].key, bar[i].label, bar[i].icon, bar[i].on };
 }
 return nbar;
}

static void r15_bar_card_draw_common(const void *flist, const char *title, const char *eyebrow,
                                     const char *notice, const r15_row_view *rows,
                                     r15_row_fn row_cb, void *ud, int nrows, int sel,
                                     int max_visible,
                                     const struct ui_button *bar, int nbar)
{
 r15_bar_button rbar[R15_BAR_MAX_BUTTONS];
 int n = r15_bar_from_ui(bar, nbar, rbar);
 int scroll_row = (sel < 0 && flist) ? (int)(((const flist_t *)flist)->scroll + 0.5f) : 0;
 r15_draw_bar_card_screen(title, eyebrow, notice, rows, row_cb, ud, nrows, scroll_row, sel, max_visible, rbar, n);
 if (flist) ui_card_mark_drawn((const flist_t *)flist, nrows, sel);
}

void r15_tag_bar_draw(const struct ui_button *bar, int nbar)
{
 r15_bar_button buttons[R15_BAR_MAX_BUTTONS];
 int n = r15_bar_from_ui(bar, nbar, buttons);
 if (!n) return;
 for (int i = 0; i < n; i++) buttons[i].flags |= R15_BAR_TAG;
 r15_draw_bar_card_screen(NULL, NULL, NULL, NULL, NULL, NULL, 0, 0, -1, 0, buttons, n);
}

void r15_bar_card_draw(const void *flist, const char *title, const char *eyebrow,
                       const char *notice, const r15_row_view *rows, int nrows, int sel,
                       const struct ui_button *bar, int nbar)
{
 r15_bar_card_draw_common(flist, title, eyebrow, notice, rows, NULL, NULL, nrows, sel, 0, bar, nbar);
}

void r15_bar_card_draw_cb(const void *flist, const char *title, const char *eyebrow,
                          const char *notice, int nrows, int sel,
                          r15_row_fn row_cb, void *ud,
                          const struct ui_button *bar, int nbar)
{
 r15_bar_card_draw_common(flist, title, eyebrow, notice, NULL, row_cb, ud, nrows, sel, 0, bar, nbar);
}

void r15_bar_card_draw_cb_max(const void *flist, const char *title, const char *eyebrow,
                              const char *notice, int nrows, int sel, int max_visible,
                              r15_row_fn row_cb, void *ud,
                              const struct ui_button *bar, int nbar)
{
 r15_bar_card_draw_common(flist, title, eyebrow, notice, NULL, row_cb, ud, nrows, sel, max_visible, bar, nbar);
}

uint32_t r15_bar_card_touch_max(const struct ui_button *bar, int nbar, bool has_notice,
                                int nrows, int *sel, int max_visible, uint32_t keys)
{
 if (!(keys & KEY_TOUCH)) return keys;
 touchPosition tp;
 hidTouchRead(&tp);
 r15_bar_button rbar[R15_BAR_MAX_BUTTONS];
 int n = r15_bar_from_ui(bar, nbar, rbar);
 int before = sel ? *sel : -1;
 uint32_t rk = r15_bar_card_touch_dispatch(rbar, n, has_notice, nrows, sel, max_visible, (float)tp.px, (float)tp.py);
 uint32_t out = (keys & ~KEY_TOUCH) | rk;
 if (sel && *sel != before && !(rk & KEY_A))
  out = ui_moved(out);
 return out;
}

uint32_t r15_bar_card_touch(const struct ui_button *bar, int nbar, bool has_notice,
                            int nrows, int *sel, uint32_t keys)
{
 return r15_bar_card_touch_max(bar, nbar, has_notice, nrows, sel, 0, keys);
}

uint32_t r15_progress_touch(uint32_t keys)
{
 static const ui_button_t cancel[] = {{KEY_B, "Cancel", UI_ICON_BACK, false}};
 return r15_bar_card_touch(cancel, 1, false, 0, NULL, keys);
}

uint32_t r15_bar_card_touch_rail(const struct ui_button *bar, int nbar, float x, float y)
{
 r15_bar_button rbar[R15_BAR_MAX_BUTTONS];
 int n = r15_bar_from_ui(bar, nbar, rbar);
 return r15_bar_card_touch_dispatch(rbar, n, false, 0, NULL, 0, x, y);
}

#endif

/* ---- Dialog text ---- */
#if defined(__3DS__) || defined(BB_DIALOG_HOST)
#include <stdio.h>
#include <string.h>
enum { DIALOG_SIDE_PAD = 28, DIALOG_SCRATCH = 96, DIALOG_COUNTER = 16 };

float r15_dialog_text_width(void)
{
 r15_frame_geo frame;
 r15_frame_active(&frame);
 return frame.content.w - DIALOG_SIDE_PAD;
}

#ifdef __3DS__
float r15_dialog_measure(const char *s)
{
 C2D_Font bf = theme_assets_body_font();
 return ui_text_width(bf, R15_SCR_ROW_FONT * (bf ? ui_face_body_scale() : 1.0f), s);
}

#endif

typedef struct { char *out; int stride, first, max, total; } dialog_sink;

static void dialog_emit(dialog_sink *s, const char *line)
{
 int i = s->total++ - s->first;
 if (s->out && s->max > 0 && i >= 0 && i < s->max) snprintf(s->out + (size_t)i * (size_t)s->stride, (size_t)s->stride, "%s", line);
}

int r15_dialog_wrap(const char *text, char *out, int stride, int first, int max)
{
 dialog_sink sink = { out, stride, first, max, 0 };
 const float room = r15_dialog_text_width();
 const size_t cap = (size_t)(stride > 0 && stride < DIALOG_SCRATCH ? stride : DIALOG_SCRATCH) - 1;
 char line[DIALOG_SCRATCH] = "", trial[DIALOG_SCRATCH];
 size_t len = 0;
 const char *p = text ? text : "";
 for (;;) {
  if (max >= 0 && sink.total >= first + max) break;   /* the rows asked for are in */
  while (*p == ' ') p++;
  if (*p == '\n') { dialog_emit(&sink, line); line[0] = 0; len = 0; p++; continue; }   /* a break starts a new row */
  if (!*p) break;
  size_t w = strcspn(p, " \n");
  if (len) {
   if (len + 1 + w > cap) {
    dialog_emit(&sink, line); line[0] = 0; len = 0;
    continue;
   }
   memcpy(trial, line, len);
   trial[len] = ' ';
   memcpy(trial + len + 1, p, w);
   trial[len + 1 + w] = 0;
   if (r15_dialog_measure(trial) > room) {   /* this word starts the next row */
    dialog_emit(&sink, line); line[0] = 0; len = 0;
    continue;
   }
  } else {
   size_t full_w = w;
   if (w > cap) {   /* one word longer than a row buffer: cut between whole UTF-8 characters */
    w = cap;
    while (w > 0 && ((unsigned char)p[w] & 0xc0) == 0x80) w--;
    if (!w) w = 1;
   }
   size_t min_w = 1;
   while (min_w < w && ((unsigned char)p[min_w] & 0xc0) == 0x80) min_w++;
   snprintf(trial, sizeof(trial), "%.*s", (int)w, p);
   while (w > min_w && r15_dialog_measure(trial) > room) {   /* single word wider than row width */
    w--;
    while (w > min_w && ((unsigned char)p[w] & 0xc0) == 0x80) w--;
    snprintf(trial, sizeof(trial), "%.*s", (int)w, p);
   }
   if (w < full_w) {
    dialog_emit(&sink, trial);
    p += w;
    continue;
   }
  }
  memcpy(line, trial, strlen(trial) + 1);
  len = strlen(line);
  p += w;
 }
 if (len && (max < 0 || sink.total < first + max)) dialog_emit(&sink, line);
 return sink.total;
}

void r15_dialog_goto(r15_dialog_t *d, const char *text, int page)
{
 if (page < 0) page = 0;
 if (page >= d->pages) page = d->pages - 1;
 d->page = page;
 d->n = r15_dialog_wrap(text, &d->line[0][0], R15_DIALOG_LINE_CHARS, page * R15_DIALOG_LINES, R15_DIALOG_LINES) - page * R15_DIALOG_LINES;
 if (d->n > R15_DIALOG_LINES) d->n = R15_DIALOG_LINES;
 if (d->n < 0) d->n = 0;
}

void r15_dialog_open(r15_dialog_t *d, const char *text)
{
 const int rows = r15_dialog_wrap(text, NULL, R15_DIALOG_LINE_CHARS, 0, -1);
 d->pages = rows > 0 ? (rows + R15_DIALOG_LINES - 1) / R15_DIALOG_LINES : 1;
 r15_dialog_goto(d, text, 0);
}

#endif

#ifdef __3DS__
void r15_dialog_draw(const r15_dialog_t *d, const char *title, const struct ui_button *bar, int nbar)
{
 r15_row_view rows[R15_DIALOG_LINES];
 char counter[DIALOG_COUNTER];
 for (int i = 0; i < d->n; i++) rows[i] = (r15_row_view){ d->line[i], NULL, false, false, false };
 snprintf(counter, sizeof(counter), "%d / %d", d->page + 1, d->pages);
 r15_bar_card_draw(NULL, title, d->pages > 1 ? counter : NULL, NULL, rows, d->n, -1, bar, nbar);
}
#endif
