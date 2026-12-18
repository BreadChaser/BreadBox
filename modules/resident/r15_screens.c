/* Unified bottom-screen layouts, rail action builders, and touch hit-testing.
 * Pure C99 geometry on host; C2D renderers included from components/r15_screens.inc. */
#include "r15_screens.h"
#include "cold_code.h"
#include "ui_fit.h"
#include <stddef.h>
#include <string.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#include "r15_mod_shim.h"
__attribute__((noinline)) const char *mod_r15_fit_ex(const void *font, const char *s, float size,
                                                     float min, float width, float *out)
{
 return mod_r15_io && mod_r15_io->fit_ex ? mod_r15_io->fit_ex(font, s, size, min, width, out) : s;
}
__attribute__((noinline)) float mod_r15_face_baseline(int face)
{
 return mod_r15_io && mod_r15_io->face_baseline ? mod_r15_io->face_baseline(face) : 24.0f;
}
__attribute__((noinline)) float mod_r15_text_width(const void *font, float size, const char *text)
{
 return mod_r15_io && mod_r15_io->text_width ? mod_r15_io->text_width(font, size, text) : 0.0f;
}
__attribute__((noinline)) const void *mod_r15_body_font(void)
{
 return mod_r15_io && mod_r15_io->body_font ? mod_r15_io->body_font() : NULL;
}
extern void mod_r15_chrome_draw_surface(const bb_theme_pack *pack, const r15_frame_geo *frame);
extern void mod_r15_chrome_draw_rail(const bb_theme_pack *pack, const r15_frame_geo *frame,
                                     const r15_rail_geo *rail, const r15_rail_action *actions,
                                     int action_count);
extern void mod_r15_chrome_draw_row_highlight(const bb_theme_pack *pack, const r15_rect *band);
extern void mod_r15_chrome_draw_key_badge(const bb_theme_pack *pack, float cx, float cy,
                                          float w, float h, float font_size, const char *label, float z);
extern void mod_r15_chrome_draw_sketch_frame(const bb_theme_pack *pack, const r15_rect *r, float z, uint32_t color);
extern void mod_r15_chrome_draw_grid(const bb_theme_pack *pack, const r15_frame_geo *frame, const r15_rect *clip);
extern void mod_r15_chrome_draw_scrollbar(const bb_theme_pack *pack, const r15_list_geo *list,
                                          int total_rows, int scroll_row);
extern void mod_r15_chrome_draw_az(const bb_theme_pack *pack, const r15_az_geo *az,
                                   int active_letter, uint32_t populated_mask);
extern void mod_r15_chrome_draw_play_panel(const bb_theme_pack *pack, const r15_play_panel *panel);
extern void mod_r15_az_window_layout(const r15_az_geo *az, int active_letter,
                                     uint32_t populated_mask, r15_az_window_geo *out);
extern int mod_r15_az_window_hit(const r15_az_window_geo *win, const r15_az_geo *az,
                                 float x, float y);
extern int mod_r15_bar_card_scroll(int nrows, int visible_rows, int sel, int scroll_override);
#else
#include <math.h>
#ifdef __3DS__
#include "theme.h"
#include "theme_assets.h"
#include "ui.h"
#include "ui_style.h"
#include "libui.h"
#include "doodle.h"
#include <citro2d.h>
#define r15_body_font() ((const void *)theme_assets_body_font())
#define r15_body_scale() (ui_face_body_scale())
BB_MENU_OBJECT_TEXT_CONST;
#endif
#endif

int r15_icon_to_ui(int icon)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	return (mod_r15_io && mod_r15_io->icon_to_ui) ? mod_r15_io->icon_to_ui(icon) : icon;
#elif defined(__3DS__)
	switch (icon) {
	case R15_ACT_ICON_OPEN:    return UI_ICON_OPEN;
	case R15_ACT_ICON_SHARE:   return UI_ICON_TOGETHER;
	case R15_ACT_ICON_RESCAN:  return UI_ICON_RESCAN;
	case R15_ACT_ICON_EXIT:    return UI_ICON_EXIT;
	case R15_ACT_ICON_PLAY:    return UI_ICON_PLAY;
	case R15_ACT_ICON_BACK:    return UI_ICON_BACK;
	case R15_ACT_ICON_STAR:    return UI_ICON_STAR;
	case R15_ACT_ICON_SORT:    return UI_ICON_SORT;
	case R15_ACT_ICON_SLIDERS: return UI_ICON_SLIDERS;
	case R15_ACT_ICON_SAVE:    return UI_ICON_SAVE;
	case R15_ACT_ICON_LOAD:    return UI_ICON_LOAD;
	case R15_ACT_ICON_REWIND:  return UI_ICON_REWIND;
	case R15_ACT_ICON_FF:      return UI_ICON_FF;
	case R15_ACT_ICON_PAUSE:   return UI_ICON_PAUSE;
	case R15_ACT_ICON_CHANGE:  return UI_ICON_CHANGE;
	case R15_ACT_ICON_RESET:   return UI_ICON_RESET;
	case R15_ACT_ICON_TRASH:   return UI_ICON_TRASH;
	case R15_ACT_ICON_PLUS:    return UI_ICON_PLUS;
	case R15_ACT_ICON_DISC:    return UI_ICON_DISC;
	case R15_ACT_ICON_FOLDER:  return UI_ICON_FOLDER;
	case R15_ACT_ICON_CHECK:   return UI_ICON_CHECK;
	case R15_ACT_ICON_CROSS:   return UI_ICON_CROSS;
	default:                   return UI_ICON_NONE;
	}
#else
	return icon;
#endif
}

#ifndef BB_RESIDENT_MODULE_BUILD
extern int theme_assets_icon_slot_by_name(const char *name) __attribute__((weak));
#endif

static int theme_icon_slot(const char *name)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	return name ? theme_assets_icon_slot_by_name(name) : -1;
#else
	return (name && theme_assets_icon_slot_by_name) ? theme_assets_icon_slot_by_name(name) : -1;
#endif
}

static r15_rail_action make_action(uint32_t key, const char *label, const char *badge,
                                   int icon, const char *theme_icon_name, bool is_back,
                                   bool active, bool disabled)
{
	r15_rail_action a;
	memset(&a, 0, sizeof(a));
	a.key = key;
	a.label = label;
	a.badge = badge;
	a.icon_id = r15_icon_to_ui(icon);
	a.theme_icon = theme_icon_slot(theme_icon_name);
	a.is_back = is_back;
	a.active = active;
	a.disabled = disabled;
	return a;
}

const char *r15_slot_badge(int slot_number)
{
	switch (slot_number) {
	case 2:  return "S2";
	case 3:  return "S3";
	default: return "S1";
	}
}

r15_art_source r15_shelf_art_source(bool has_snapshot, bool has_cover)
{
	if (has_snapshot) return R15_ART_SNAPSHOT;
	if (has_cover) return R15_ART_COVER;
	return R15_ART_SKETCH;
}

static int last_fitting_rule_line(const bb_theme_pack *pack, const r15_rect *content, float bottom_margin)
{
	float limit = content->y + content->h - bottom_margin;
	int last = 0;
	for (int line = 0; line < 16; line++) {
		if ((float)r15_rule_y(pack, line) <= limit) last = line;
		else break;
	}
	return last;
}

static void polaroid_inner_and_tag(const r15_rect *card, r15_rect *img, r15_rect *tag)
{
	float pad = R15_SCR_POLAROID_PAD;
	float bot = card->h > 44.0f ? R15_SCR_POLAROID_BOT : 6.0f;
	float iw = card->w - 2.0f * pad;
	float ih = card->h - pad - bot;
	if (iw < 8.0f) iw = 8.0f;
	if (ih < 8.0f) ih = 8.0f;
	*img = (r15_rect){ card->x + pad, card->y + pad, iw, ih };
	if (tag) {
		float tw = R15_SCR_TAG_W;
		float th = R15_SCR_TAG_H;
		if (tw > iw - 2.0f) tw = iw - 2.0f;
		if (th > ih - 2.0f) th = ih - 2.0f;
		float tx = img->x + img->w - tw - R15_SCR_BADGE_PAD;
		float ty = img->y + R15_SCR_BADGE_PAD;
		if (tx < img->x) tx = img->x;
		if (ty + th > img->y + img->h) ty = img->y;
		*tag = (r15_rect){ tx, ty, tw, th };
	}
}

static void layout_slot_pills(float right_edge, float top_y, float rule0,
                              r15_rect pills[R15_SLOT_PILL_COUNT])
{
	const float pill_w = 22.0f;
	const float gap = 3.0f;
	float h = rule0 - top_y - 4.0f;
	if (h > 16.0f) h = 16.0f;
	if (h < 12.0f) h = 12.0f;
	float y = top_y + 2.0f;
	if (y + h > rule0 - 1.0f) y = rule0 - 1.0f - h;
	if (y < top_y) y = top_y;
	float total_w = R15_SLOT_PILL_COUNT * pill_w + (R15_SLOT_PILL_COUNT - 1) * gap;
	float x = right_edge - total_w;
	for (int i = 0; i < R15_SLOT_PILL_COUNT; i++) {
		pills[i] = (r15_rect){ x + (float)i * (pill_w + gap), y, pill_w, h };
	}
}

int r15_slot_pills_hit(const r15_rect pills[R15_SLOT_PILL_COUNT], float x, float y)
{
	if (!R15_SAVE_SLOTS || !pills) return -1;
	for (int i = 0; i < R15_SLOT_PILL_COUNT; i++) {
		if (r15_rect_contains(&pills[i], x, y)) return i + 1;
	}
	return -1;
}

// The page's pencil (doodle.h) stands at the page's top-right while it shows: headers and slot pills keep
// R15_SCR_DOODLE_RESERVE clear of it. Same answer at input and draw time, so taps match what is shown.
static float r15_pencil_reserve(void)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	if (mod_r15_io && mod_r15_io->doodle_pencil_shown && mod_r15_io->doodle_pencil_shown())
		return R15_SCR_DOODLE_RESERVE;
#elif defined(__3DS__)
	if (doodle_pencil_shown()) return R15_SCR_DOODLE_RESERVE;
#endif
	return 0.0f;
}

/* 1. Home (Option B): pure button-prompt rail + hero Continue at top + 3 menu options below */
void r15_home_tab_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                          int active_tab, bool has_continue)
{
	if (!out) return;
	memset(out, 0, sizeof(r15_rail_action) * R15_RAIL_SLOTS_STANDARD);
	if (active_tab < 0 || active_tab >= R15_HOME_TAB_COUNT) active_tab = R15_HOME_TAB_COLLECTION;
	bool on_cont = (active_tab == R15_HOME_TAB_CONTINUE && has_continue);
	int n = 0;
	out[n++] = make_action(
		R15_KEY_A, on_cont ? "Play" : "Open", "A",
		on_cont ? R15_ACT_ICON_PLAY : R15_ACT_ICON_OPEN,
		on_cont ? "play" : "open", false, false, false);
	out[n++] = make_action(
		R15_KEY_Y, "Rescan", "Y",
		R15_ACT_ICON_RESCAN, "reset", false, false, false);
	if (on_cont) {
		out[n++] = make_action(
			R15_KEY_X, "Slots", "X",
			R15_ACT_ICON_SAVE, "slots", false, false, false);
	}
	out[n++] = make_action(
		R15_KEY_START, "Quit", "",
		R15_ACT_ICON_EXIT, "quit", true, false, false);
}

void r15_home_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                           bool can_open, bool can_share, bool can_scan)
{
	(void)can_open; (void)can_share; (void)can_scan;
	r15_home_tab_actions(out, R15_HOME_TAB_CONTINUE, true);
}

void r15_home_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                     bool has_continue, r15_home_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!pack) pack = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	if (!frame) return;

	out->has_continue = has_continue;
	int last_line = last_fitting_rule_line(pack, &frame->content, 4.0f);
	if (last_line < 5) last_line = 5;
	out->action_line = last_line;

	/* Bottom 3 selectable rows (Collection, Share, Settings) across ruled lines 5..7. */
	r15_list_layout(pack, &frame->content, R15_SCR_HOME_LIST_LINE, false, &out->list);
	if (out->list.visible_rows > R15_HOME_MENU_ROWS)
		out->list.visible_rows = R15_HOME_MENU_ROWS;

	/* Top hero Continue block between rule 0 and row 0 (lines 1..4):
	 * text on the left aligned with the red margin; snapshot on the right when a recent game exists. */
	float mx = frame->content.x + 8.0f;
	float py = (float)r15_rule_y(pack, 0) + 6.0f;
	float hero_bottom = out->list.visible_rows > 0
	                    ? (out->list.row_band[0].y - 4.0f)
	                    : ((float)r15_rule_y(pack, 4) - 4.0f);
	float ph = hero_bottom - py;
	if (ph > 74.0f) ph = 74.0f;
	if (ph < 36.0f) ph = 36.0f;
	float content_right = frame->content.x + frame->content.w - 8.0f;
	if (has_continue) {
		float pw = ph;
		float max_pw = floorf(frame->content.w * 0.36f);
		if (pw > max_pw) pw = max_pw;
		if (pw < 36.0f) pw = 36.0f;
		float px = content_right - pw;
		out->polaroid = (r15_rect){ px, py, pw, ph };
		polaroid_inner_and_tag(&out->polaroid, &out->polaroid_img, &out->slot_tag);
		out->meta_box = (r15_rect){ mx, py, px - mx - 8.0f, ph };
	} else {
		out->meta_box = (r15_rect){ mx, py, content_right - mx, ph };
	}
}

bool r15_home_continue_hit(const r15_home_geo *geo, float x, float y)
{
	if (!geo) return false;
	return r15_rect_contains(&geo->meta_box, x, y) ||
	       (geo->polaroid.w > 0.0f && r15_rect_contains(&geo->polaroid, x, y));
}

void r15_home_layout_active(int active_tab, bool has_continue, r15_frame_geo *frame,
                            r15_home_geo *home,
                            r15_rail_action actions[R15_RAIL_SLOTS_STANDARD])
{
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_active(frame);
	r15_home_layout(pack, frame, has_continue, home);
	r15_home_tab_actions(actions, active_tab, has_continue);
}

/* 2. Home -> Continue view */
void r15_continue_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                               bool has_selection)
{
	if (!out) return;
	out[0] = make_action(R15_KEY_A, "Play", "A", R15_ACT_ICON_PLAY, "play", false, false, !has_selection);
	out[1] = make_action(R15_KEY_Y, "Game", "Y", R15_ACT_ICON_DISC, "info", false, false, !has_selection);
#if R15_SAVE_SLOTS
	out[2] = make_action(R15_KEY_X, "Slots", "X", R15_ACT_ICON_SAVE, "slots", false, false, !has_selection);
#endif
	out[R15_CONTINUE_RAIL_COUNT - 1] = make_action(R15_KEY_B, "Back", "B", R15_ACT_ICON_BACK, "back", true, false, false);
#if !R15_SAVE_SLOTS
	memset(&out[R15_CONTINUE_RAIL_COUNT], 0, sizeof(out[0]) * (R15_RAIL_SLOTS_STANDARD - R15_CONTINUE_RAIL_COUNT));
#endif
}

void r15_continue_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                         r15_continue_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!pack) pack = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	if (!frame) return;

	float rule0 = (float)r15_rule_y(pack, 0);
	out->header = (r15_rect){
		frame->content.x + 8.0f, frame->content.y + 2.0f,
		frame->content.w - 16.0f, rule0 - frame->content.y - 2.0f
	};
	layout_slot_pills(frame->content.x + frame->content.w - 8.0f - r15_pencil_reserve(),
	                  frame->content.y + 2.0f, rule0, out->slot_pills);

	int last_line = last_fitting_rule_line(pack, &frame->content, 4.0f);
	int header_lines = last_line - 3;
	if (header_lines > 4) header_lines = 4;
	if (header_lines < 3) header_lines = 3;
	r15_list_layout(pack, &frame->content, header_lines, false, &out->list);

	float py = rule0 + 4.0f;
	float ceiling = out->list.visible_rows > 0
		? out->list.row_band[0].y - R15_SCR_SHADOW_OFF - 2.0f
		: frame->content.y + 96.0f;
	float ph = ceiling - py;
	if (ph > 64.0f) ph = 64.0f;
	if (ph < 28.0f) ph = 28.0f;
	float pw = floorf(ph * 1.40f);
	float max_pw = frame->content.w - 20.0f;
	if (pw > max_pw) pw = max_pw;
	float px = frame->content.x + 10.0f;
	out->preview = (r15_rect){ px, py, pw, ph };
	polaroid_inner_and_tag(&out->preview, &out->preview_img, &out->slot_tag);
}

void r15_continue_layout_active(bool has_selection, r15_frame_geo *frame,
                                r15_continue_geo *cont,
                                r15_rail_action actions[R15_RAIL_SLOTS_STANDARD])
{
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_active(frame);
	r15_continue_layout(pack, frame, cont);
	r15_continue_rail_actions(actions, has_selection);
}

/* 3. Shelf Hover */
void r15_shelf_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                            bool has_game, bool is_favorite, bool can_sort)
{
	if (!out) return;
	out[0] = make_action(R15_KEY_A, "Open", "A", R15_ACT_ICON_OPEN, "open", false, false, !has_game);
	out[1] = make_action(R15_KEY_Y, "Fav", "Y", R15_ACT_ICON_STAR, "fav", false, is_favorite, !has_game);
	out[2] = make_action(R15_KEY_X, "Sort", "X", R15_ACT_ICON_SORT, "sort", false, false, !can_sort);
	out[3] = make_action(R15_KEY_B, "Back", "B", R15_ACT_ICON_BACK, "back", true, false, false);
}

/* The System Shelf: header, the selected game's taped cover, its title and facts on the ruled lines
 * under the cover, then the row's games as a list, with the scrolling A-Z thumb index beside it.
 * The hero card fills the space between the first rule and the list's first row, so the two never
 * overlap at any theme metric; the list keeps at least four rows visible and never more than
 * R15_SHELF_VISIBLE_ROWS. */
void r15_shelf_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                      bool has_az_strip, r15_shelf_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!pack) pack = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	if (!frame) return;

	float rule0 = (float)r15_rule_y(pack, 0);
	out->has_az = has_az_strip;
	if (has_az_strip) {
		r15_rect az_area = {
			frame->content.x,
			rule0 + 2.0f,
			frame->content.w,
			frame->content.y + frame->content.h - (rule0 + 2.0f)
		};
		r15_az_layout(&az_area, &out->az);
	}

	r15_list_layout(pack, &frame->content, R15_SCR_SHELF_LIST_LINE, has_az_strip, &out->list);
	if (out->list.visible_rows > R15_SHELF_VISIBLE_ROWS)
		out->list.visible_rows = R15_SHELF_VISIBLE_ROWS;

	float row_h = (float)out->list.row_height;
	float az_reserve = has_az_strip ? (float)R15_AZ_W + R15_AZ_RAISE + 6.0f : 0.0f;
	float avail_w = frame->content.w - az_reserve;
	out->header = (r15_rect){
		frame->content.x + 8.0f, frame->content.y + 2.0f,
		frame->content.w - 16.0f, rule0 - frame->content.y - 2.0f
	};

	float card_y = rule0 + 5.0f;
	float card_h = (float)r15_rule_y(pack, R15_SCR_SHELF_LIST_LINE - 1) - card_y - 4.0f;
	if (card_h > 68.0f) card_h = 68.0f;
	if (card_h < 36.0f) card_h = 36.0f;
	float card_w = floorf(card_h * 1.15f);
	float max_cw = floorf(avail_w * 0.42f);
	if (card_w > max_cw) card_w = max_cw;
	float card_x = frame->content.x + 8.0f;
	out->photo_card = (r15_rect){ card_x, card_y, card_w, card_h };
	polaroid_inner_and_tag(&out->photo_card, &out->photo_img, &out->slot_tag);

	float mx = card_x + card_w + 8.0f;
	float mw = (frame->content.x + avail_w - 6.0f) - mx;
	if (mw < 0.0f) mw = 0.0f;
	out->title_band = (r15_rect){
		mx, (float)r15_rule_y(pack, R15_SCR_SHELF_TITLE_LINE) - row_h,
		mw, row_h
	};
	out->meta_band = (r15_rect){
		mx, (float)r15_rule_y(pack, R15_SCR_SHELF_META_LINE) - row_h,
		mw, row_h
	};
}

/* 4. Game Card */
void r15_game_card_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                                bool is_favorite)
{
	if (!out) return;
	out[0] = make_action(R15_KEY_A, "Play", "A", R15_ACT_ICON_PLAY, "play", false, false, false);
	out[1] = make_action(R15_KEY_Y, "Fav", "Y", R15_ACT_ICON_STAR, "fav", false, is_favorite, false);
	out[2] = make_action(R15_KEY_X, "Options", "X", R15_ACT_ICON_SLIDERS, "options", false, false, false);
	out[3] = make_action(R15_KEY_B, "Back", "B", R15_ACT_ICON_BACK, "back", true, false, false);
}

void r15_game_card_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                          r15_game_card_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!pack) pack = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	if (!frame) return;

	float rule0 = (float)r15_rule_y(pack, 0);
	out->header = (r15_rect){
		frame->content.x + 8.0f, frame->content.y + 2.0f,
		frame->content.w - 16.0f, rule0 - frame->content.y - 2.0f
	};
	layout_slot_pills(frame->content.x + frame->content.w - 8.0f - r15_pencil_reserve(),
	                  frame->content.y + 2.0f, rule0, out->slot_pills);

	int last_line = last_fitting_rule_line(pack, &frame->content, 4.0f);
	int header_lines = last_line - (R15_GAME_CARD_ROWS - 1);
	if (header_lines > 5) header_lines = 5;
	if (header_lines < 3) header_lines = 3;
	r15_list_layout(pack, &frame->content, header_lines, false, &out->list);
	if (out->list.visible_rows > R15_GAME_CARD_ROWS)
		out->list.visible_rows = R15_GAME_CARD_ROWS;

	float py = rule0 + 4.0f;
	float ceiling = out->list.visible_rows > 0
		? out->list.row_band[0].y - R15_SCR_SHADOW_OFF - 2.0f
		: frame->content.y + 92.0f;
	float ph = ceiling - py;
	if (ph > 72.0f) ph = 72.0f;
	if (ph < 28.0f) ph = 28.0f;
	float pw = floorf(ph * 1.38f);
	float max_pw = frame->content.w - 20.0f;
	if (pw > max_pw) pw = max_pw;
	float px = frame->content.x + floorf((frame->content.w - pw) * 0.5f);
	out->polaroid = (r15_rect){ px, py, pw, ph };
	polaroid_inner_and_tag(&out->polaroid, &out->polaroid_img, &out->slot_tag);
}

/* 6. Pause Screen (Option 2a compact 6-row rail; Resume locked at bottom slot 5) */
void r15_pause_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_COMPACT],
                            bool can_load, bool rewind_available,
                            bool fast_forward_active, bool has_cheats)
{
	if (!out) return;
	out[0] = make_action(R15_KEY_X, "Save", "X", R15_ACT_ICON_SAVE, "save", false, false, false);
	out[1] = make_action(R15_KEY_Y, "Load", "Y", R15_ACT_ICON_LOAD, "load", false, false, !can_load);
	out[2] = make_action(0, "Rewind", "", R15_ACT_ICON_REWIND, "rewind", false, false, !rewind_available);
	out[3] = make_action(0, "Faster", "", R15_ACT_ICON_FF, "ff", false, fast_forward_active, false);
	out[4] = make_action(0, "Cheats", "", R15_ACT_ICON_STAR, "cheats", false, false, !has_cheats);
	out[5] = make_action(R15_KEY_B, "Resume", "B", R15_ACT_ICON_PLAY, "resume", true, false, false);
}

void r15_pause_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                      r15_list_geo *list_out)
{
	if (!list_out || !frame) return;
	r15_list_layout(pack, &frame->content, 1, false, list_out);
	if (list_out->visible_rows > R15_PAUSE_VISIBLE_ROWS)
		list_out->visible_rows = R15_PAUSE_VISIBLE_ROWS;
}

/* 7. Settings / Customize / Cheats (Back ALWAYS locked at bottom slot 3) */
int r15_settings_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_STANDARD],
                              const char *primary_label, bool can_clear,
                              const char *clear_label, bool can_reset)
{
	if (!out) return 0;
	int n = 0;
	if (primary_label && primary_label[0]) {
		/* "Open" (a page or a picker of 4 or more choices) takes the chevron; a choice that changes in place keeps the arrows apart. */
		bool opens = !strcmp(primary_label, "Open");
		out[n++] = make_action(R15_KEY_A, primary_label, "A", opens ? R15_ACT_ICON_OPEN : R15_ACT_ICON_CHANGE,
		                       opens ? "open" : "change", false, false, false);
	}
	if (can_clear) {
		const char *lbl = (clear_label && clear_label[0]) ? clear_label : "Default";
		out[n++] = make_action(R15_KEY_X, lbl, "X", R15_ACT_ICON_RESET, "reset", false, false, false);
	}
	if (can_reset && n < R15_RAIL_SLOTS_STANDARD - 1) {
		out[n++] = make_action(R15_KEY_Y, "Reset", "Y", R15_ACT_ICON_TRASH, "trash", false, false, false);
	}
	out[n++] = make_action(R15_KEY_B, "Back", "B", R15_ACT_ICON_BACK, "back", true, false, false);
	return n;
}

void r15_settings_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                         r15_list_geo *list_out)
{
	if (!list_out || !frame) return;
	r15_list_layout(pack, &frame->content, 1, false, list_out);
	if (list_out->visible_rows > R15_SETTINGS_VISIBLE_ROWS)
		list_out->visible_rows = R15_SETTINGS_VISIBLE_ROWS;
}

/* 8. Notes & Doodle (Option 2a compact 6-row tool rail, Back locked at slot 5) */
void r15_notes_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_COMPACT],
                            int active_tool, bool can_undo, bool has_ink)
{
	if (!out) return;
	out[0] = make_action(0, "Pencil", "", R15_ACT_ICON_CHANGE, "pencil", false, active_tool == R15_NOTES_TOOL_PENCIL, false);
	out[1] = make_action(0, "Eraser", "", R15_ACT_ICON_CROSS, "eraser", false, active_tool == R15_NOTES_TOOL_ERASER, false);
	out[2] = make_action(R15_KEY_Y, "Undo", "Y", R15_ACT_ICON_RESET, "undo", false, false, !can_undo);
	out[3] = make_action(R15_KEY_X, "Clear", "", R15_ACT_ICON_TRASH, "trash", false, false, !has_ink);
	out[4] = make_action(R15_KEY_START, "Pause", "", R15_ACT_ICON_PAUSE, "pause", false, false, false);
	out[5] = make_action(R15_KEY_B, "Back", "B", R15_ACT_ICON_BACK, "back", true, false, false);
}

void r15_doodle_rail_actions(r15_rail_action out[R15_RAIL_SLOTS_COMPACT],
                             int active_tool, bool can_undo, bool has_ink)
{
	if (!out) return;
	out[0] = make_action(0, "Soft", "", R15_ACT_ICON_CHANGE, "pencil", false, active_tool == R15_DOODLE_TOOL_SOFT, false);
	out[1] = make_action(0, "Fine", "", R15_ACT_ICON_PLUS, "pencil", false, active_tool == R15_DOODLE_TOOL_FINE, false);
	out[2] = make_action(0, "Eraser", "", R15_ACT_ICON_CROSS, "eraser", false, active_tool == R15_DOODLE_TOOL_ERASER, false);
	out[3] = make_action(R15_KEY_Y, "Undo", "Y", R15_ACT_ICON_RESET, "undo", false, false, !can_undo);
	out[4] = make_action(R15_KEY_X, "Clear", "X", R15_ACT_ICON_TRASH, "trash", false, false, !has_ink);
	out[5] = make_action(R15_KEY_B, "Back", "B", R15_ACT_ICON_BACK, "back", true, false, false);
}

void r15_canvas_layout(const r15_frame_geo *frame, r15_rect *canvas_out)
{
	if (!frame || !canvas_out) return;
	*canvas_out = (r15_rect){
		frame->content.x + 2.0f,
		frame->content.y + 2.0f,
		frame->content.w - 4.0f,
		frame->content.h - 4.0f
	};
}

uint32_t r15_home_touch_dispatch(int active_tab, bool has_continue,
                                 uint32_t secondary_key, float x, float y,
                                 int *tab_hit_out, bool *continue_hit_out)
{
	(void)secondary_key;
	if (tab_hit_out) *tab_hit_out = -1;
	if (continue_hit_out) *continue_hit_out = false;
	r15_frame_geo frame;
	r15_home_geo home;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_home_layout_active(active_tab, has_continue, &frame, &home, acts);
	int nacts = r15_home_rail_count(active_tab, has_continue);
	r15_rail_layout(&frame, acts, nacts, &rail);
	int hit = r15_rail_hit(&rail, x, y);
	if (hit >= 0 && hit < nacts && !acts[hit].disabled)
		return acts[hit].key;
	if (r15_home_continue_hit(&home, x, y)) {
		if (tab_hit_out) *tab_hit_out = R15_HOME_TAB_CONTINUE;
		if (continue_hit_out) *continue_hit_out = true;
		return (active_tab == R15_HOME_TAB_CONTINUE) ? R15_KEY_A : 0;
	}
	int row = r15_list_hit(&home.list, x, y);
	if (row >= 0 && row < R15_HOME_MENU_ROWS) {
		int tab = R15_HOME_TAB_COLLECTION + row;
		if (tab_hit_out) *tab_hit_out = tab;
		return (tab == active_tab) ? R15_KEY_A : 0;
	}
	return 0;
}

uint32_t r15_continue_touch_dispatch(bool has_selection, float x, float y,
                                     int *slot_pill_out, int *row_hit_out)
{
	if (slot_pill_out) *slot_pill_out = -1;
	if (row_hit_out) *row_hit_out = -1;
	r15_frame_geo frame;
	r15_continue_geo cont;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_continue_layout_active(has_selection, &frame, &cont, acts);
	r15_rail_layout(&frame, acts, R15_CONTINUE_RAIL_COUNT, &rail);
	int hit = r15_rail_hit(&rail, x, y);
	if (hit >= 0 && hit < R15_CONTINUE_RAIL_COUNT && !acts[hit].disabled)
		return acts[hit].key;
	int pill = r15_slot_pills_hit(cont.slot_pills, x, y);
	if (pill > 0) {
		if (slot_pill_out) *slot_pill_out = pill;
		return 0;
	}
	int row = r15_list_hit(&cont.list, x, y);
	if (row >= 0 && row_hit_out) *row_hit_out = row;
	if (r15_rect_contains(&cont.preview, x, y)) return R15_KEY_A;
	return 0;
}

/* The shelf's touch map: the rail first, then the A-Z thumb-index window (a letter, or
 * R15_AZ_HIT_EMPTY on a tab's gap so an empty column never opens a game), then the game list
 * (the tapped row's absolute index; re-tapping the selected row asks for KEY_A), then the hero
 * card and its two caption bands. Pure: no view state is changed here. */
uint32_t r15_shelf_touch_dispatch(bool has_game, bool is_favorite, bool can_sort,
                                  bool has_az, int active_letter, uint32_t populated_mask,
                                  int total_rows, int selected_row, float x, float y,
                                  int *az_letter_out, bool *card_hit_out, int *row_hit_out)
{
	if (az_letter_out) *az_letter_out = -1;
	if (card_hit_out) *card_hit_out = false;
	if (row_hit_out) *row_hit_out = -1;
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_shelf_geo shelf;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	r15_shelf_layout(pack, &frame, has_az, &shelf);
	r15_shelf_rail_actions(acts, has_game, is_favorite, can_sort);
	r15_rail_layout(&frame, acts, R15_RAIL_SLOTS_STANDARD, &rail);
	int hit = r15_rail_hit(&rail, x, y);
	if (hit >= 0 && hit < R15_RAIL_SLOTS_STANDARD && !acts[hit].disabled)
		return acts[hit].key;
	if (shelf.has_az) {
		r15_az_window_geo win;
		r15_az_window_layout(&shelf.az, active_letter, populated_mask, &win);
		int az = r15_az_window_hit(&win, &shelf.az, x, y);
		if (az >= 0) {
			if (az_letter_out) *az_letter_out = az;
			return 0;
		}
		if (az == R15_AZ_HIT_EMPTY) return 0;
	}
	if (total_rows > 0 && shelf.list.visible_rows > 0) {
		int rhit = r15_list_hit(&shelf.list, x, y);
		if (rhit >= 0) {
			int scroll = r15_bar_card_scroll(total_rows, shelf.list.visible_rows, selected_row, 0);
			int target = scroll + rhit;
			if (target >= 0 && target < total_rows) {
				if (row_hit_out) *row_hit_out = target;
				return target == selected_row ? R15_KEY_A : 0;
			}
		}
	}
	if (r15_rect_contains(&shelf.photo_card, x, y) || r15_rect_contains(&shelf.title_band, x, y) ||
	    r15_rect_contains(&shelf.meta_band, x, y)) {
		if (card_hit_out) *card_hit_out = true;
		return has_game ? R15_KEY_A : 0;
	}
	return 0;
}

uint32_t r15_game_card_touch_dispatch(bool is_favorite, float x, float y,
                                      int *slot_pill_out, int *row_hit_out)
{
	if (slot_pill_out) *slot_pill_out = -1;
	if (row_hit_out) *row_hit_out = -1;
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_game_card_geo gc;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	r15_game_card_layout(pack, &frame, &gc);
	r15_game_card_rail_actions(acts, is_favorite);
	r15_rail_layout(&frame, acts, R15_RAIL_SLOTS_STANDARD, &rail);
	int hit = r15_rail_hit(&rail, x, y);
	if (hit >= 0 && hit < R15_RAIL_SLOTS_STANDARD && !acts[hit].disabled)
		return acts[hit].key;
	int pill = r15_slot_pills_hit(gc.slot_pills, x, y);
	if (pill > 0) {
		if (slot_pill_out) *slot_pill_out = pill;
		return 0;
	}
	int row = r15_list_hit(&gc.list, x, y);
	if (row >= 0 && row_hit_out) *row_hit_out = row;
	if (r15_rect_contains(&gc.polaroid, x, y)) return R15_KEY_A;
	return 0;
}

uint32_t r15_pause_touch_dispatch(bool can_load, bool rewind_available,
                                  bool fast_forward_active, bool has_cheats,
                                  float x, float y, int *rail_idx_out, int *row_hit_out)
{
	if (rail_idx_out) *rail_idx_out = -1;
	if (row_hit_out) *row_hit_out = -1;
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_list_geo list;
	r15_rail_action acts[R15_RAIL_SLOTS_COMPACT];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	r15_pause_layout(pack, &frame, &list);
	r15_pause_rail_actions(acts, can_load, rewind_available, fast_forward_active, has_cheats);
	r15_rail_layout(&frame, acts, R15_RAIL_SLOTS_COMPACT, &rail);
	int hit = r15_rail_hit(&rail, x, y);
	if (hit >= 0 && hit < R15_RAIL_SLOTS_COMPACT && !acts[hit].disabled) {
		if (rail_idx_out) *rail_idx_out = hit;
		return acts[hit].key;
	}
	int row = r15_list_hit(&list, x, y);
	if (row >= 0 && row_hit_out) *row_hit_out = row;
	return 0;
}

uint32_t r15_settings_touch_dispatch(const char *primary_label, bool can_clear,
                                     const char *clear_label, bool can_reset,
                                     float x, float y, int *row_hit_out)
{
	if (row_hit_out) *row_hit_out = -1;
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_list_geo list;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	r15_settings_layout(pack, &frame, &list);
	int nacts = r15_settings_rail_actions(acts, primary_label, can_clear, clear_label, can_reset);
	r15_rail_layout(&frame, acts, nacts, &rail);
	int hit = r15_rail_hit(&rail, x, y);
	if (hit >= 0 && hit < nacts && !acts[hit].disabled)
		return acts[hit].key;
	int row = r15_list_hit(&list, x, y);
	if (row >= 0 && row_hit_out) *row_hit_out = row;
	return 0;
}

int r15_doodle_touch_dispatch(int active_tool, bool can_undo, bool has_ink,
                              bool notes_mode, float x, float y)
{
	r15_frame_geo frame;
	r15_rail_action acts[R15_RAIL_SLOTS_COMPACT];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	if (notes_mode) r15_notes_rail_actions(acts, active_tool, can_undo, has_ink);
	else r15_doodle_rail_actions(acts, active_tool, can_undo, has_ink);
	r15_rail_layout(&frame, acts, R15_RAIL_SLOTS_COMPACT, &rail);
	int hit = r15_rail_hit(&rail, x, y);
	if (hit >= 0 && hit < R15_RAIL_SLOTS_COMPACT && !acts[hit].disabled)
		return hit;
	return -1;
}

static bool r15_ascii_ieq(const char *a, const char *b)
{
	while (*a && *b) {
		unsigned char ca = (unsigned char)*a++;
		unsigned char cb = (unsigned char)*b++;
		if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
		if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
		if (ca != cb) return false;
	}
	return *a == '\0' && *b == '\0';
}

const char *r15_header_eyebrow(const char *title, const char *eyebrow)
{
	if (!eyebrow || !eyebrow[0]) return NULL;
	if (title && title[0] && r15_ascii_ieq(title, eyebrow)) return NULL;
	return eyebrow;
}

static const char *bar_key_badge(uint32_t key)
{
	if (key & R15_KEY_A) return "A";
	if (key & R15_KEY_B) return "B";
	if (key & R15_KEY_X) return "X";
	if (key & R15_KEY_Y) return "Y";
	if (key & R15_KEY_L) return "L";
	if (key & R15_KEY_R) return "R";
	if (key & R15_KEY_LEFT) return "<";
	if (key & R15_KEY_RIGHT) return ">";
	return "";
}

static const char *bar_theme_icon_name(uint32_t key, int icon_id)
{
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_PLAY)) return "play";
	if (key & R15_KEY_B) return "back";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_OPEN)) return "open";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_CHANGE)) return "change";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_RESET)) return "reset";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_TRASH)) return "trash";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_EXIT)) return "quit";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_SAVE)) return "save";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_LOAD)) return "load";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_STAR)) return "fav";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_SORT)) return "sort";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_SHARE)) return "share";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_RESCAN)) return "scan";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_CHECK)) return "check";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_CROSS)) return "cross";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_FOLDER)) return "import";
	if (icon_id == r15_icon_to_ui(R15_ACT_ICON_SLIDERS)) return "settings";
	return NULL;
}

static r15_rail_action make_bar_action(const r15_bar_button *b, bool is_back)
{
	r15_rail_action a;
	memset(&a, 0, sizeof(a));
	a.key = b->key;
	a.label = (b->label && b->label[0]) ? b->label : (is_back ? "Back" : "");
	a.badge = bar_key_badge(b->key);
	if (b->icon)
		a.icon_id = (int)b->icon;
	else if (b->key & R15_KEY_B)
		a.icon_id = r15_icon_to_ui(R15_ACT_ICON_BACK);
	else if (b->key & R15_KEY_A)
		a.icon_id = r15_icon_to_ui(R15_ACT_ICON_CHECK);
	a.theme_icon = theme_icon_slot(bar_theme_icon_name(b->key, a.icon_id));
	a.is_back = is_back;
	a.active = (b->flags & R15_BAR_ON) != 0;
	a.disabled = (b->flags & R15_BAR_DISABLED) != 0;
	return a;
}

int r15_bar_card_rail_actions(const r15_bar_button *bar, int nbar,
                              r15_rail_action *out)
{
	if (!out || !bar || nbar <= 0) return 0;
	if (nbar > R15_BAR_MAX_BUTTONS) nbar = R15_BAR_MAX_BUTTONS;
	int back_idx = -1;
	for (int i = 0; i < nbar; i++) {
		if (bar[i].key & R15_KEY_B) {
			back_idx = i;
			break;
		}
	}
	int max_other = R15_RAIL_MAX_ACTIONS - (back_idx >= 0);
	int n = 0;
	for (int i = 0; i < nbar && n < max_other; i++) {
		if (i == back_idx) continue;
		out[n++] = make_bar_action(&bar[i], false);
	}
	if (back_idx >= 0) {
		out[n++] = make_bar_action(&bar[back_idx], true);
	}
	return n;
}

void r15_bar_card_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                         bool has_notice, r15_list_geo *list_out)
{
	if (!list_out || !frame) return;
	r15_settings_layout(pack, frame, list_out);
	if (has_notice && list_out->visible_rows > 1)
		list_out->visible_rows--;
}

int r15_bar_card_scroll(int nrows, int visible_rows, int sel, int scroll_override)
{
	if (nrows <= 0 || visible_rows <= 0 || nrows <= visible_rows)
		return 0;
	int max_scroll = nrows - visible_rows;
	int scroll = sel >= 0
		? (sel >= visible_rows ? sel - visible_rows + 1 : 0)
		: scroll_override;
	if (scroll < 0) scroll = 0;
	if (scroll > max_scroll) scroll = max_scroll;
	return scroll;
}

uint32_t r15_bar_card_touch_dispatch(const r15_bar_button *bar, int nbar,
                                     bool has_notice, int nrows, int *sel,
                                     int max_visible, float x, float y)
{
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_list_geo list;
	r15_rail_action acts[R15_RAIL_MAX_ACTIONS];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	int nacts = r15_bar_card_rail_actions(bar, nbar, acts);
	r15_rail_layout(&frame, acts, nacts, &rail);
	int hit = r15_rail_hit(&rail, x, y);
	if (hit >= 0 && hit < nacts && !acts[hit].disabled)
		return acts[hit].key;
	if (nrows > 0 && sel) {
		r15_bar_card_layout(pack, &frame, has_notice, &list);
		if (max_visible > 0 && list.visible_rows > max_visible)
			list.visible_rows = max_visible;
		int rhit = r15_list_hit(&list, x, y);
		if (rhit >= 0) {
			int scroll = r15_bar_card_scroll(nrows, list.visible_rows, *sel, 0);
			int target = scroll + rhit;
			if (target >= 0 && target < nrows) {
				if (target == *sel) return R15_KEY_A;
				*sel = target;
			}
		}
	}
	return 0;
}

void r15_confirm_popup_layout(r15_confirm_popup_geo *out)
{
	if (!out) return;
	float cw = 236.0f;
	float ch = 122.0f;
	float cx = ((float)R15_SCREEN_W - cw) * 0.5f;
	float cy = ((float)R15_SCREEN_H - ch) * 0.5f;
	float pad = 14.0f;
	float gap = 12.0f;
	float bw = (cw - pad * 2.0f - gap) * 0.5f;
	float bh = 30.0f;
	float by = cy + ch - 12.0f - bh;
	out->card = (r15_rect){ cx, cy, cw, ch };
	out->btn[0] = (r15_rect){ cx + pad, by, bw, bh };
	out->btn[1] = (r15_rect){ cx + pad + bw + gap, by, bw, bh };
}

int r15_confirm_popup_hit(float x, float y)
{
	r15_confirm_popup_geo geo;
	r15_confirm_popup_layout(&geo);
	if (r15_rect_contains(&geo.btn[0], x, y)) return 0;
	if (r15_rect_contains(&geo.btn[1], x, y)) return 1;
	return -1;
}

void r15_play_panel_geometry(const r15_play_panel *panel, r15_play_panel_geo *out)
{
	r15_play_panel_layout(panel, out);
}

#if defined(__3DS__) || defined(BB_RESIDENT_MODULE_BUILD)
void r15_play_panel_draw(const r15_play_panel *panel)
{
	r15_chrome_draw_play_panel(theme_pack_active(), panel);
}

#include "components/r15_screens.inc"

/* Only the foreground caller drives this clock. Reports never paint over a
 * question, and a nested operation cannot rewind an earlier byte count. */
typedef struct {
	char title[96];
	unsigned value, base, limit, duration, elapsed, motion, last, depth;
	unsigned started, pause_start, first_card;
	bool drawn, cancel, repaint;
} loading_state;

unsigned mod_r15_loading(unsigned event, const char *title, unsigned now,
                         unsigned at, unsigned ceiling, unsigned ms)
{
	static loading_state s;
	if (event == R15_LOAD_BEGIN && !s.value) {
		s = (loading_state){ .value = 30, .base = 30, .limit = 70, .duration = 360, .last = now, .started = now };
		unsigned n = 0;
		while (n + 1 < sizeof(s.title) && title[n]) n++;
		while (n && ((unsigned char)title[n] & 0xc0) == 0x80) n--;
		memcpy(s.title, title, n);
	}
	if (event == R15_LOAD_END) s.value = 0;
	if (!s.value) return 0;
	if (event == R15_LOAD_PAUSE && !s.depth++) s.pause_start = now;
	if (event == R15_LOAD_RESUME && s.depth && !--s.depth) {
		s.started += now - s.pause_start;
		if (s.drawn) s.first_card += now - s.pause_start;
		s.last = now;
		s.repaint = true;
	}
	if (s.depth) return 0;
	/* Core frames already have a clock. Never pace them with a second
	 * vblank. Repaint immediately on returning from a question or when
	 * the Cancel target changes, otherwise at most ten times a second. */
	if (event == R15_LOAD_DUE)
		return s.drawn ? s.repaint || s.cancel != (at != 0) || now - s.last >= 100
		               : now - s.started >= 1000;
	if (event == R15_LOAD_HOLD) {
		unsigned age = now - s.first_card;
		return !s.drawn ? 0 : age < 180 ? 180 - age : 0;
	}
	if (event == R15_LOAD_REPORT && at >= s.base) {
		if (at > 960) at = 960;
		if (ceiling > 960) ceiling = 960;
		if (at != s.base || ceiling != s.limit || ms != s.duration) {
			s.base = at;
			s.limit = ceiling;
			s.duration = ms;
			s.elapsed = 0;
		}
		if (at > s.value) s.value = at;
	}
	if (event == R15_LOAD_DRAW) {
		if (!s.drawn) {
			if (now - s.started < 1000) return s.value;
			s.first_card = now;
			s.drawn = true;
		}
		s.cancel = at != 0;
		s.repaint = false;
		unsigned dt = now - s.last;
		s.last = now;
		s.motion = (s.motion + dt) % 800;
		if (dt < 3600000 && s.elapsed < 3600000) s.elapsed += dt;
		if (s.duration && s.limit > s.base) {
			float part = (float)s.elapsed / ((float)s.elapsed + (float)s.duration);
			unsigned estimate = s.base + (unsigned)((s.limit - s.base) * 0.9f * part);
			if (estimate > s.value) s.value = estimate;
		}
		draw_progress(s.title, NULL, s.value, at != 0, s.motion / 800.0f);
	}
	return s.value;
}
#endif
