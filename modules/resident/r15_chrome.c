/* Shared bottom-screen chrome geometry and touch hit-testing.
 * Pure C99 layout math; the C2D/C3D renderer is included from components/r15_chrome.inc. */
#include "r15_chrome.h"
#include "cold_code.h"
#include <stddef.h>
#include <string.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#include "r15_mod_shim.h"
#define assert(x) ((void)(x))

const bb_r15_ui_io *mod_r15_io;

void mod_r15_bind(const bb_r15_ui_io *io)
{
	mod_r15_io = io;
}
#else
#include <assert.h>
#include <math.h>
#ifdef __3DS__
#include "theme.h"
#include "theme_assets.h"
#include "ui.h"
#include "ui_style.h"
#include <citro2d.h>
#define r15_body_font() ((const void *)theme_assets_body_font())
#define r15_body_scale() (ui_face_body_scale())
BB_MENU_OBJECT_TEXT_CONST;
#endif
extern const bb_theme_pack *theme_pack_active(void) __attribute__((weak));
extern int config_rail_side(void) __attribute__((weak));
extern int config_rail_labels(void) __attribute__((weak));
extern int config_button_style(void) __attribute__((weak));
#include "theme_assets.h"   /* theme_assets_has_tex: a plain reference, a missing definition fails the link */
#endif

#include "../../app/ui/components/r15_button_style.inc"

static int clamp_i(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}

void r15_frame_active(r15_frame_geo *out)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	const bb_theme_pack *pack = theme_pack_active();
	int side = (mod_r15_io && mod_r15_io->rail_side) ? mod_r15_io->rail_side() : -1;
	int labels = (mod_r15_io && mod_r15_io->rail_labels) ? mod_r15_io->rail_labels() : -1;
#else
	const bb_theme_pack *pack = theme_pack_active ? theme_pack_active() : theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	int side = config_rail_side ? config_rail_side() : -1;
	int labels = config_rail_labels ? config_rail_labels() : -1;
#endif
	r15_frame_layout(pack, side, labels, out);
	/* a theme with its own button picture keeps separate menu buttons (r15_bar_linked); play keeps hand_drawn */
#ifdef BB_RESIDENT_MODULE_BUILD
	C2D_Image frame_img;
	out->connected = r15_bar_linked(out->hand_drawn, theme_assets_image(BB_THEME_TEX_BTN_FRAME, &frame_img));
#else
	out->connected = r15_bar_linked(out->hand_drawn, theme_assets_has_tex(BB_THEME_TEX_BTN_FRAME));
#endif
}

int r15_button_style_pref(void)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	return (mod_r15_io && mod_r15_io->button_style) ? mod_r15_io->button_style() : -1;
#else
	return config_button_style ? config_button_style() : -1;
#endif
}

#include "../../app/ui/components/r15_list_geometry.inc"

void r15_frame_layout(const bb_theme_pack *pack, int rail_side_override,
                      int rail_labels_override, r15_frame_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!pack) pack = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);

	int bw = pack->bottom.border_style == BB_THEME_BORDER_NONE
		? 0
		: clamp_i(pack->bottom.border_width, BB_THEME_BORDER_W_MIN, BB_THEME_BORDER_W_MAX);
	out->border_w = bw;
	out->outer = (r15_rect){ 0.0f, 0.0f, (float)R15_SCREEN_W, (float)R15_SCREEN_H };
	out->inner = (r15_rect){
		(float)bw, (float)bw,
		(float)(R15_SCREEN_W - 2 * bw), (float)(R15_SCREEN_H - 2 * bw)
	};

	if (rail_side_override == BB_THEME_RAIL_LEFT || rail_side_override == BB_THEME_RAIL_RIGHT)
		out->rail_side = (bb_theme_rail_side)rail_side_override;
	else
		out->rail_side = pack->bottom.rail_side_default;

	if (rail_labels_override == 0 || rail_labels_override == 1)
		out->show_labels = rail_labels_override != 0;
	else
		out->show_labels = pack->bottom.rail_labels_default;
	out->hand_drawn = r15_effective_button_style(pack) == BB_THEME_BTN_SKETCH;
	out->connected = out->hand_drawn;

	float rw = (float)R15_RAIL_W;
	if (out->rail_side == BB_THEME_RAIL_RIGHT) {
		out->rail = (r15_rect){ out->inner.x + out->inner.w - rw, out->inner.y, rw, out->inner.h };
		out->content = (r15_rect){ out->inner.x, out->inner.y, out->inner.w - rw, out->inner.h };
		out->divider_x = out->rail.x;
	} else {
		out->rail = (r15_rect){ out->inner.x, out->inner.y, rw, out->inner.h };
		out->content = (r15_rect){ out->inner.x + rw, out->inner.y, out->inner.w - rw, out->inner.h };
		out->divider_x = out->rail.x + out->rail.w;
	}
}

void r15_rail_layout(const r15_frame_geo *frame,
                     const r15_rail_action *actions, int action_count,
                     r15_rail_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	out->back_slot = -1;
	if (!frame) return;

	if (action_count < 0) action_count = 0;
	if (action_count > R15_RAIL_MAX_ACTIONS) action_count = R15_RAIL_MAX_ACTIONS;

	bool compact = action_count > R15_RAIL_SLOTS_STANDARD;
	int slot_count = compact ? R15_RAIL_SLOTS_COMPACT : R15_RAIL_SLOTS_STANDARD;
	int bottom_slot = slot_count - 1;
	out->slot_count = slot_count;
	out->compact = compact;
	out->rail = frame->rail;

	/* Place actions: Back/Resume is ALWAYS strictly locked to bottom_slot. */
	int back_idx = -1;
	if (actions) {
		for (int i = 0; i < action_count; i++) {
			if (actions[i].is_back) {
				back_idx = i;
				break;
			}
		}
	}

	int next_slot = 0;
	int max_top_slots = back_idx >= 0 ? bottom_slot : slot_count;
	if (actions) {
		for (int i = 0; i < action_count; i++) {
			if (i == back_idx) continue;
			if (next_slot >= max_top_slots) break;
			out->slots[next_slot].occupied = true;
			out->slots[next_slot].action_index = i;
			next_slot++;
		}
		if (back_idx >= 0) {
			out->slots[bottom_slot].occupied = true;
			out->slots[bottom_slot].action_index = back_idx;
			out->back_slot = bottom_slot;
		}
	}

	/* Invariant: whenever a Back/Resume action exists, it occupies the bottom slot. */
	if (back_idx >= 0) {
		assert(out->back_slot == bottom_slot);
		assert(out->slots[bottom_slot].occupied && out->slots[bottom_slot].action_index == back_idx);
	}

	float pad_y = compact ? 2.0f : 5.0f;
	float gap_y = frame->connected ? 0.0f : compact ? 2.0f : 5.0f;   /* connected: cells share their dividers */
	float avail_h = frame->rail.h - 2.0f * pad_y - (float)(slot_count - 1) * gap_y;
	float btn_h = floorf(avail_h / (float)slot_count);
	float btn_w = compact ? 62.0f : 58.0f;
	if (btn_w > frame->rail.w - 6.0f) btn_w = frame->rail.w - 6.0f;
	float btn_x = frame->rail.x + floorf((frame->rail.w - btn_w) * 0.5f);
	float total_h = (float)slot_count * btn_h + (float)(slot_count - 1) * gap_y;
	float start_y = frame->rail.y + floorf((frame->rail.h - total_h) * 0.5f);

	for (int s = 0; s < slot_count; s++) {
		r15_rail_slot *sl = &out->slots[s];
		float y = start_y + (float)s * (btn_h + gap_y);
		bool has_badge = false;
		if (sl->occupied && actions && sl->action_index >= 0 && sl->action_index < action_count) {
			const r15_rail_action *act = &actions[sl->action_index];
			has_badge = act->badge && act->badge[0];
		}
		sl->rect = (r15_rect){ btn_x, y, btn_w, btn_h };
		sl->badge_rect = (r15_rect){
			btn_x + btn_w - R15_BADGE_W - R15_BADGE_INSET,
			y + R15_BADGE_INSET,
			R15_BADGE_W,
			R15_BADGE_H
		};
		if (compact) {
			sl->badge_rect = (r15_rect){
				btn_x + btn_w - R15_BADGE_COMPACT_W - R15_BADGE_COMPACT_INSET,
				y + R15_BADGE_COMPACT_INSET,
				R15_BADGE_COMPACT_W,
				R15_BADGE_COMPACT_H
			};
			sl->icon_cx = btn_x + (has_badge ? floorf(btn_w * 0.40f) : btn_w * 0.50f);
			sl->icon_cy = frame->show_labels ? (y + R15_BADGE_COMPACT_INSET + R15_ICON_COMPACT * 0.5f + 1.0f)
			                                 : (y + btn_h * 0.50f);
			sl->label_x = btn_x + R15_BADGE_COMPACT_INSET;
			sl->label_max_w = btn_w - 2.0f * R15_BADGE_COMPACT_INSET;
			sl->label_cx = btn_x + btn_w * 0.50f;
			sl->label_y = y + btn_h - 7.5f;
		} else {
			/* Shift icon left/down when top-right corner badge is shown so they never touch. */
			sl->icon_cx = btn_x + (has_badge ? 22.0f : btn_w * 0.5f);
			sl->icon_cy = frame->show_labels ? (y + (has_badge ? 22.0f : 20.0f)) : (y + btn_h * 0.50f);
			sl->label_x = btn_x + R15_BADGE_INSET;
			sl->label_max_w = btn_w - 2.0f * R15_BADGE_INSET;
			sl->label_cx = btn_x + btn_w * 0.5f;
			sl->label_y = y + btn_h - 8.5f;
		}
	}
}

int r15_rail_hit(const r15_rail_geo *geo, float x, float y)
{
	if (!geo || !r15_rect_contains(&geo->rail, x, y)) return -1;
	for (int s = 0; s < geo->slot_count; s++) {
		if (!geo->slots[s].occupied) continue;
		if (r15_rect_contains(&geo->slots[s].rect, x, y))
			return geo->slots[s].action_index;
	}
	return -1;
}

int r15_rule_y(const bb_theme_pack *pack, int line_index)
{
	if (!pack) pack = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	int row_h = clamp_i(pack->bottom.row_height, BB_THEME_ROW_H_MIN, BB_THEME_ROW_H_MAX);
	int offset = clamp_i(pack->bottom.rule_offset_y, BB_THEME_RULE_Y_MIN, BB_THEME_RULE_Y_MAX);
	return offset + line_index * row_h;
}

int r15_baseline_y(const bb_theme_pack *pack, int line_index)
{
	return r15_rule_y(pack, line_index) - R15_BASELINE_LIFT;
}

void r15_list_layout(const bb_theme_pack *pack, const r15_rect *content,
                     int header_lines, bool has_az_strip, r15_list_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!pack) pack = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	if (!content) return;

	int row_h = clamp_i(pack->bottom.row_height, BB_THEME_ROW_H_MIN, BB_THEME_ROW_H_MAX);
	int offset = clamp_i(pack->bottom.rule_offset_y, BB_THEME_RULE_Y_MIN, BB_THEME_RULE_Y_MAX);
	if (header_lines < 0) header_lines = 0;

	out->row_height = row_h;
	out->rule_offset_y = offset;
	out->first_line = header_lines;

	float right_pad = has_az_strip ? (float)R15_AZ_W + R15_AZ_RAISE + 6.0f : 8.0f;
	float left_pad = 8.0f;
	out->area = (r15_rect){
		content->x + left_pad,
		content->y,
		content->w - left_pad - right_pad,
		content->h
	};
	out->text_x = out->area.x + 2.0f;
	out->text_right = out->area.x + out->area.w - 4.0f;

	float bottom_limit = content->y + content->h - 4.0f;
	int visible = 0;
	for (int i = 0; i < R15_LIST_MAX_VISIBLE; i++) {
		int ry = offset + (header_lines + i) * row_h;
		if ((float)ry > bottom_limit) break;
		out->rule_y[visible] = (float)ry;
		out->baseline_y[visible] = (float)(ry - R15_BASELINE_LIFT);
		out->row_band[visible] = (r15_rect){
			out->area.x,
			(float)(ry - row_h),
			out->area.w,
			(float)row_h
		};
		visible++;
	}
	out->visible_rows = visible;
}



void r15_az_layout(const r15_rect *content, r15_az_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!content) return;

	float w = (float)R15_AZ_W;
	float pad_y = 4.0f;
	float h = content->h - 2.0f * pad_y;
	if (h < (float)R15_AZ_COUNT) h = (float)R15_AZ_COUNT;
	out->strip = (r15_rect){
		content->x + content->w - w - 2.0f,
		content->y + pad_y,
		w,
		h
	};
	out->cell_h = h / (float)R15_AZ_COUNT;
	for (int i = 0; i < R15_AZ_COUNT; i++) {
		out->cells[i] = (r15_rect){
			out->strip.x,
			out->strip.y + (float)i * out->cell_h,
			out->strip.w,
			out->cell_h
		};
	}
}

int r15_az_hit(const r15_az_geo *geo, float x, float y)
{
	if (!geo || !r15_rect_contains(&geo->strip, x, y)) return -1;
	int idx = (int)((y - geo->strip.y) / geo->cell_h);
	if (idx < 0) idx = 0;
	if (idx >= R15_AZ_COUNT) idx = R15_AZ_COUNT - 1;
	return idx;
}

char r15_az_char(int index)
{
	if (index == 0) return '#';
	if (index >= 1 && index < R15_AZ_COUNT) return (char)('A' + index - 1);
	return '?';
}

/* The thumb-index window: populated letters only, at most R15_AZ_VISIBLE of them, scrolled so the
 * current letter sits mid-window (pinned at either end). Every tab is the same height; the current
 * letter's tab is raised R15_AZ_RAISE to the left, into the margin the list layout keeps clear. */
void r15_az_window_layout(const r15_az_geo *az, int active_letter,
                          uint32_t populated_mask, r15_az_window_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	out->active_slot = -1;
	if (!az) return;

	int all[R15_AZ_COUNT];
	int n = 0;
	for (int i = 0; i < R15_AZ_COUNT; i++) {
		if ((populated_mask & ((uint32_t)R15_ONE << i)) != 0) all[n++] = i;
	}
	int shown = n < R15_AZ_VISIBLE ? n : R15_AZ_VISIBLE;
	int from = 0;
	if (active_letter >= 0 && active_letter < R15_AZ_COUNT) {
		for (int i = 0; i < n; i++) if (all[i] == active_letter) { from = i; break; }
		from -= shown / 2;
	}
	if (from < 0) from = 0;
	if (from > n - shown) from = n - shown;

	out->count = shown;
	float tab_h = az->strip.h / (float)R15_AZ_VISIBLE;
	for (int i = 0; i < shown; i++) {
		out->letters[i] = all[from + i];
		bool active = (all[from + i] == active_letter);
		if (active) out->active_slot = i;
		out->slots[i] = (r15_rect){
			az->strip.x - (active ? R15_AZ_RAISE : 0.0f),
			az->strip.y + (float)i * tab_h + R15_AZ_GAP,
			az->strip.w + (active ? R15_AZ_RAISE : 0.0f),
			tab_h - R15_AZ_GAP
		};
	}
}

/* A touch in the tab column (including the raised tab's left margin): the tab's letter, or
 * R15_AZ_HIT_EMPTY on a tab's gap or below the last tab. Outside the column: -1. */
int r15_az_window_hit(const r15_az_window_geo *win, const r15_az_geo *az,
                      float x, float y)
{
	if (!win || !az) return -1;
	float left = az->strip.x - R15_AZ_RAISE;
	float right = az->strip.x + az->strip.w;
	if (x < left || x >= right || y < az->strip.y || y >= az->strip.y + az->strip.h)
		return -1;
	for (int i = 0; i < win->count; i++) {
		if (r15_rect_contains(&win->slots[i], x, y)) return win->letters[i];
	}
	return R15_AZ_HIT_EMPTY;
}

/* The dark play panel (r15_chrome.h). Mirroring flips x only: x' = W - x - w. */
static r15_rect pp_rect(bool mirrored, float x0, float y0, float x1, float y1)
{
	r15_rect r = { x0, y0, x1 - x0, y1 - y0 };
	if (mirrored) r.x = (float)R15_SCREEN_W - x1;
	return r;
}

void r15_play_panel_layout(const r15_play_panel *p, r15_play_panel_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!p) return;
	int n = p->ncells < 0 ? 0 : p->ncells > R15_PP_CELLS_MAX ? R15_PP_CELLS_MAX : p->ncells;
	int e = R15_PP_EDGE, bottom = R15_SCREEN_H - e;
	if (n) out->bar = pp_rect(p->mirrored, e, e, e + R15_PP_BAR_W, bottom);
	for (int i = 0; i < n; i++) {
		int top = e + (int)((float)((bottom - e) * i) / n);
		int next = e + (int)((float)((bottom - e) * (i + 1)) / n);
		out->cells[i] = pp_rect(p->mirrored, e, top, e + R15_PP_BAR_W, next);
	}

	if (p->pad == R15_PP_PAD_NONE) return;
	unsigned mask = p->shown & (p->pad == R15_PP_PAD_TALL ? 3u : 15u);
	if (!mask && !p->stick) return;
	out->pad = pp_rect(p->mirrored, R15_PP_PAD_X0, e, R15_PP_PAD_X1, bottom);
	float x = out->pad.x, right = x + out->pad.w;
	out->cx = x + out->pad.w * 0.5f;
	out->cy = e + out->pad.h * 0.5f;
	/* Slots keep their physical order on either side. Pack pairs by column,
	 * then row. With three or four pads only a lone row member grows wide. */
	int count = 0;
	for (int i = 0; i < R15_PP_PARTS; i++) count += (mask >> i) & 1u;
	int rank = 0;
	for (int k = 0; k < R15_PP_PARTS; k++) {
		int i = (k >> 1) | ((k & 1) << 1);
		if (!(mask & (1u << i))) continue;
		bool wide = count == 1 || (count == 3 && !(mask & (1u << (i ^ 1))));
		bool left = count == 2 ? rank == 0 : !(i & 1);
		out->parts[i] = pp_rect(false, wide || left ? x : out->cx, count <= 2 || i < 2 ? e : out->cy,
		                        wide || !left ? right : out->cx, count <= 2 || i >= 2 ? bottom : out->cy);
		rank++;
	}
}

#if defined(__3DS__) || defined(BB_RESIDENT_MODULE_BUILD)
#include "components/r15_chrome.inc"
#endif
