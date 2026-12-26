/* Unified bottom-screen C2D renderers driven 100% by bb_theme_pack.
 * Zero raw numeric literals and zero raw RGB constructors (tests/ui_consistency). */

#include "r15_button_style.inc"

#include "r15_popup_frame.inc"

static float r15_scr_font_sz(const void *bf, float sys_sz)
{
	return bf ? sys_sz * r15_body_scale() : sys_sz;
}

/* Every line of text on these screens is fitted here, so a button glyph in it follows the one button look. */
static const char *r15_scr_fit(const void *bf, const char *s, float size, float max_w)
{
	return ui_fit_ex(bf, r15_plain_keys(theme_pack_active(), s), size, size, max_w, NULL);
}

static float r15_scr_measure(const char *s, float size, void *font)
{
	return ui_text_width(font, size, s);
}

static float r15_scr_text_y(float baseline, float font_size)
{
	return baseline - font_size * ui_face_baseline(UI_FACE_BODY);
}

static float r15_scr_centred_y(const void *bf, float cy, float sys_sz)
{
	float sz = r15_scr_font_sz(bf, sys_sz);
	float cap = bf ? R15_BODY_TARGET_CAP : UI_FONT_CAP;
	return cy + sys_sz * cap * R15_HALF_F - sz * ui_face_baseline(UI_FACE_BODY);
}

void r15_draw_header_bounded(const bb_theme_pack *pack, const r15_rect *header,
                             const char *title, const char *eyebrow, float right_reserve)
{
	if (!pack || !header) return;
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	float sub_sz = r15_scr_font_sz(bf, R15_SCR_SUB_FONT);
	float baseline = (float)r15_baseline_y(pack, R15_ZERO) - R15_SCR_HEADER_LIFT;
	float x = header->x;
	float right = header->x + header->w - right_reserve;
	float ew = R15_ZERO;
	eyebrow = r15_header_eyebrow(title, eyebrow);
	if (eyebrow && eyebrow[R15_ZERO] && right > x) {
		const char *fit_e = r15_plain_keys(pack, eyebrow);
		ew = ui_text_width(bf, sub_sz, fit_e);
		if (ew > (right - x) * R15_SCR_VAL_MAX_FRAC) {
			float title_w = title ? ui_text_width(bf, r15_scr_font_sz(bf, R15_SCR_TITLE_FONT), title) : R15_ZERO;
			float min_e = r15_scr_font_sz(bf, R15_SCR_TAG_FONT);
			fit_e = ui_fit_ex(bf, fit_e, sub_sz, min_e, r15_right_room(right - x, title_w), &sub_sz);
			ew = ui_text_width(bf, sub_sz, fit_e);
		}
		u32 ec = col->heading_meta ? col->heading_meta : col->accent;
		ui_text_ex(bf, right - ew, r15_scr_text_y(baseline, sub_sz),
		           sub_sz, ec, C2D_WithColor, fit_e);
	}
	if (title && title[R15_ZERO]) {
		float title_max_w = (right - x) - (ew > R15_ZERO ? (ew + R15_SCR_TEXT_GAP) : R15_ZERO);
		if (title_max_w > R15_ZERO) {
			const void *hf = bf;   /* one face on the card: the body font, or the system font when it is Clean (never a third, separate title face) */
			float want_sz = bf ? r15_scr_font_sz(bf, R15_SCR_TITLE_FONT) : R15_SCR_TITLE_FONT;
			float min_sz = bf ? r15_scr_font_sz(bf, R15_SCR_TITLE_MIN) : R15_SCR_TITLE_MIN;
			float hbase = ui_face_baseline(bf ? UI_FACE_BODY : UI_FACE_SYSTEM);
			float title_sz = want_sz;
			const char *fit = ui_fit_ex(hf, title, want_sz, min_sz, title_max_w, &title_sz);
			ui_text_ex(hf, x, baseline - title_sz * hbase,
			           title_sz, col->heading ? col->heading : col->ink, C2D_WithColor, fit);
		}
	}
}

void r15_draw_header(const bb_theme_pack *pack, const r15_frame_geo *frame,
                     const char *title, const char *eyebrow)
{
	if (!pack || !frame) return;
	r15_rect hdr = {
		frame->content.x + R15_SCR_HEADER_PAD_X,
		frame->content.y,
		frame->content.w - R15_SCR_HEADER_PAD_X * R15_TWO_F,
		(float)r15_rule_y(pack, R15_ZERO) - frame->content.y
	};
	r15_draw_header_bounded(pack, &hdr, title, eyebrow, r15_pencil_reserve());
}

/* One row of a list, on visible line i. A callback's row may point into storage the callback
 * reuses for its next row, so the callback-driven lists below draw each row before asking for the next. */
static void r15_draw_list_row(const bb_theme_pack *pack, const r15_list_geo *list,
                              int i, const r15_row_view *row, bool is_sel)
{
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	float row_sz = r15_scr_font_sz(bf, R15_SCR_ROW_FONT);
	float val_sz = r15_scr_font_sz(bf, R15_SCR_VAL_FONT);
	float row_w = list->text_right - list->text_x;
	bool ruled_paper = r15_paper_has_lines(pack);
	if (row_w <= R15_ZERO) return;
	if (is_sel) {
		r15_chrome_draw_row_highlight(pack, &list->row_band[i]);
	}
	float by = list->baseline_y[i];
	float ty = r15_scr_text_y(by, row_sz);
	float vy = r15_scr_text_y(by, val_sz);
	if (!ruled_paper) {
		/* Solid highlight bars (PSX3D, Simple): centre the text inside the band. */
		float band_cy = list->row_band[i].y + list->row_band[i].h * R15_HALF_F;
		ty = r15_scr_centred_y(bf, band_cy, R15_SCR_ROW_FONT);
		vy = r15_scr_centred_y(bf, band_cy, R15_SCR_VAL_FONT);
	}
	u32 ink = row->heading ? col->accent
	        : row->dim     ? theme_alpha(col->ink_muted, R15_SCR_ALPHA_DIM)
	                       : col->ink;
	bool is_new = row->accent_value == R15_VALUE_NEW;
	bool is_folder = row->accent_value == R15_VALUE_FOLDER;
	float lead = (is_new || is_folder) ? R15_SCR_MARK_SIZE + R15_SCR_TEXT_GAP * R15_HALF_F : R15_ZERO;   /* leading/trailing icon room */
	float val_w = R15_ZERO;
	if (row->value && row->value[R15_ZERO]) {
		char tail[R15_SCR_TAIL_CAP];
		const char *fit_v = r15_plain_keys(pack, row->value);
		bool path = row->accent_value == R15_VALUE_PATH;
		if (!path) val_w = ui_text_width(bf, val_sz, fit_v);
		if (path || val_w > row_w * R15_SCR_VAL_MAX_FRAC) {
			const char *label = r15_plain_keys(pack, row->label);
			float label_w = lead + (label ? ui_text_width(bf, row_sz, label) : R15_ZERO);
			if (path) {
				ui_fit_tail(row->value, val_sz, row_w - label_w - R15_SCR_TEXT_GAP, r15_scr_measure, (void *)bf, tail, sizeof(tail));
				fit_v = tail;
			} else {
				float cap = r15_right_room(row_w, label_w);
				float original_sz = val_sz;
				float min_sz = cap > row_w * R15_SCR_VAL_MAX_FRAC ? r15_scr_font_sz(bf, R15_SCR_TAG_FONT) : val_sz;
				fit_v = ui_fit_ex(bf, fit_v, val_sz, min_sz, cap, &val_sz);
				vy += (original_sz - val_sz) * ui_face_baseline(UI_FACE_BODY);
			}
			val_w = ui_text_width(bf, val_sz, fit_v);
		}
		u32 vc = (row->accent_value && !is_new && !is_folder) ? col->accent_3
		       : is_sel            ? col->ink
		                           : col->ink_muted;
		if (row->dim) vc = theme_alpha(vc, R15_SCR_ALPHA_DIM);
		ui_text_ex(bf, list->text_right - val_w, vy,
		           val_sz, vc, C2D_WithColor, fit_v);
	}
	if (row->label && row->label[R15_ZERO]) {
		float max_w = row_w - lead - (val_w > R15_ZERO ? (val_w + R15_SCR_TEXT_GAP) : R15_ZERO);
		if (max_w > R15_ZERO) {
			const char *fit = r15_scr_fit(bf, row->label, row_sz, max_w);
			float xoff = (is_folder || (is_new && R15_MARK_AT_LABEL)) ? lead : R15_ZERO;
			ui_text_ex(bf, list->text_x + xoff, ty, row_sz, ink, C2D_WithColor, fit);
		}
	}
	if (is_new) {   /* "new": the shared star, in the accent, never the Favorite button's place */
		float cy = list->row_band[i].y + list->row_band[i].h * R15_HALF_F;
		float cx = R15_MARK_AT_LABEL ? list->text_x + R15_SCR_MARK_SIZE * R15_HALF_F
		                             : list->text_right - val_w - R15_SCR_TEXT_GAP - R15_SCR_MARK_SIZE * R15_HALF_F;
		ui_icon_draw(UI_ICON_STAR, cx, cy, R15_SCR_MARK_SIZE, col->accent_3, col->surface);
	} else if (is_folder) {
		float cy = list->row_band[i].y + list->row_band[i].h * R15_HALF_F;
		float cx = list->text_x + R15_SCR_MARK_SIZE * R15_HALF_F;
		ui_icon_draw(r15_icon_to_ui(R15_ACT_ICON_FOLDER), cx, cy, R15_SCR_MARK_SIZE, ink, col->surface);
	}
}

void r15_draw_list_rows(const bb_theme_pack *pack, const r15_list_geo *list,
                        const r15_row_view *rows, int row_count,
                        int scroll_row, int selected_row)
{
	if (!pack || !list || !rows || row_count <= R15_ZERO) return;
	if (list->text_right - list->text_x <= R15_ZERO) return;
	for (int i = R15_ZERO; i < list->visible_rows; i++) {
		int idx = scroll_row + i;
		if (idx < R15_ZERO || idx >= row_count) break;
		r15_draw_list_row(pack, list, i, &rows[idx], idx == selected_row && !rows[idx].heading);
	}
	r15_chrome_draw_scrollbar(pack, list, row_count, scroll_row);
}

/* The same list from a row callback: each row is asked for and drawn before the next is asked for,
 * so a callback that builds every row's text in one buffer still shows each row's own text. */
static void r15_draw_list_rows_cb(const bb_theme_pack *pack, const r15_list_geo *list,
                                  r15_row_fn row_cb, void *ud, int row_count,
                                  int scroll_row, int selected_row)
{
	int vis_n = list->visible_rows;
	if (vis_n > R15_LIST_MAX_VISIBLE) vis_n = R15_LIST_MAX_VISIBLE;
	if (scroll_row + vis_n > row_count) vis_n = row_count - scroll_row;
	for (int i = R15_ZERO; i < vis_n; i++) {
		r15_row_view row;
		memset(&row, R15_ZERO, sizeof(row));
		row_cb(scroll_row + i, ud, &row);
		r15_draw_list_row(pack, list, i, &row, scroll_row + i == selected_row && !row.heading);
	}
	r15_chrome_draw_scrollbar(pack, list, row_count, scroll_row);
}

void r15_draw_slot_pills(const bb_theme_pack *pack,
                         const r15_rect pills[R15_SLOT_PILL_COUNT],
                         int active_slot, const bool occupied[R15_SLOT_PILL_COUNT])
{
	if (!R15_SAVE_SLOTS || !pack || !pills) return;
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	float pill_sz = r15_scr_font_sz(bf, R15_SCR_PILL_FONT);
	static const char *const num_lbl[R15_SLOT_PILL_COUNT] = { "1", "2", "3" };
	for (int i = R15_ZERO; i < R15_SLOT_PILL_COUNT; i++) {
		int num = i + R15_ONE;
		bool active = (num == active_slot);
		bool used = occupied ? occupied[i] : true;
		u32 fill = active ? col->accent : col->btn_fill;
		u32 rim = active ? col->accent : col->btn_border;
		u32 txt = active ? col->surface
		        : used   ? col->ink
		                 : theme_alpha(col->ink_muted, R15_SCR_ALPHA_DIM);
		C2D_DrawRectSolid(pills[i].x, pills[i].y, R15_SCR_Z_PILL,
		                  pills[i].w, pills[i].h, fill);
		r15_scr_outline(&pills[i], R15_SCR_OUTLINE_W, R15_SCR_Z_BADGE, rim);
		float w = ui_text_width(bf, pill_sz, num_lbl[i]);
		float tx = pills[i].x + (pills[i].w - w) * R15_HALF_F;
		float ty = r15_scr_centred_y(bf, pills[i].y + pills[i].h * R15_HALF_F, R15_SCR_PILL_FONT);
		ui_text_ex(bf, tx, ty, pill_sz, txt, C2D_WithColor, num_lbl[i]);
	}
}

void r15_draw_polaroid(const bb_theme_pack *pack, const r15_rect *card,
                       const r15_rect *img_box, const r15_rect *slot_tag,
                       r15_art_source source, const void *c2d_img_or_null,
                       int active_slot, const char *caption)
{
	if (!pack || !card || !img_box) return;
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	r15_rect box = *card;
	r15_rect art_rect = box;
	bool drew_art = false;
	if (c2d_img_or_null && (source == R15_ART_SNAPSHOT || source == R15_ART_COVER)) {
		const C2D_Image *img = (const C2D_Image *)c2d_img_or_null;
		if (img->subtex && img->subtex->width > R15_ZERO && img->subtex->height > R15_ZERO) {
			float iw = (float)img->subtex->width;
			float ih = (float)img->subtex->height;
			float scale = fminf(box.w / iw, box.h / ih);
			float dw = iw * scale;
			float dh = ih * scale;
			float dx = box.x + (box.w - dw) * R15_HALF_F;
			float dy = box.y + (box.h - dh) * R15_HALF_F;
			C2D_DrawImageAt(*img, dx, dy, R15_SCR_Z_PHOTO, NULL, scale, scale);
			art_rect = (r15_rect){ dx, dy, dw, dh };
			drew_art = true;
		}
	} else if (source == R15_ART_SKETCH) {
		C2D_Image sketch;
		if (theme_assets_image(BB_THEME_TEX_SKETCH, &sketch) &&
		    sketch.subtex && sketch.subtex->width > R15_ZERO && sketch.subtex->height > R15_ZERO) {
			float iw = (float)sketch.subtex->width;
			float ih = (float)sketch.subtex->height;
			float scale = fminf(box.w / iw, box.h / ih);
			float dw = iw * scale;
			float dh = ih * scale;
			float dx = box.x + (box.w - dw) * R15_HALF_F;
			float dy = box.y + (box.h - dh) * R15_HALF_F;
			C2D_ImageTint tint;
			C2D_PlainImageTint(&tint, theme_alpha(col->ink, R15_ALPHA_SKETCH), R15_ONE_F);
			C2D_DrawImageAt(sketch, dx, dy, R15_SCR_Z_PHOTO, &tint, scale, scale);
			art_rect = (r15_rect){ dx, dy, dw, dh };
			drew_art = true;
		}
	}
	if (!drew_art) {
		float cx = box.x + box.w * R15_HALF_F;
		float cy = box.y + box.h * R15_HALF_F;
		ui_icon_draw(UI_ICON_DISC, cx, cy, R15_SCR_SKETCH_RING, col->ink_muted, col->surface);
	}

	float tag_sz = r15_scr_font_sz(bf, R15_SCR_TAG_FONT);
	if (R15_SAVE_SLOTS && source == R15_ART_SNAPSHOT && slot_tag && active_slot >= R15_ONE && active_slot <= R15_SLOT_PILL_COUNT) {
		const char *tag = r15_slot_badge(active_slot);
		float bx = drew_art ? (art_rect.x + art_rect.w - slot_tag->w) : slot_tag->x;
		float by = drew_art ? art_rect.y : slot_tag->y;
		C2D_DrawRectSolid(bx, by, R15_SCR_Z_BADGE, slot_tag->w, slot_tag->h, col->badge_bg);
		float tw = ui_text_width(bf, tag_sz, tag);
		float tx = bx + (slot_tag->w - tw) * R15_HALF_F;
		float ty = r15_scr_centred_y(bf, by + slot_tag->h * R15_HALF_F, R15_SCR_TAG_FONT);
		ui_text_ex(bf, tx, ty, tag_sz, col->badge_text, C2D_WithColor, tag);
	}

	if (caption && caption[R15_ZERO] && box.w > R15_ZERO) {
		const char *fit = r15_scr_fit(bf, caption, tag_sz, box.w);
		float cw = ui_text_width(bf, tag_sz, fit);
		float cx = box.x + (box.w - cw) * R15_HALF_F;
		float cy = box.y + box.h + R15_ONE_F;
		ui_text_ex(bf, cx, cy, tag_sz, col->ink_muted, C2D_WithColor, fit);
	}
}

void r15_draw_home_screen(const r15_home_page_view *view)
{
	if (!view) return;
	const bb_theme_pack *pack = theme_pack_active();
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	float row_sz = r15_scr_font_sz(bf, R15_SCR_ROW_FONT);
	float val_sz = r15_scr_font_sz(bf, R15_SCR_VAL_FONT);
	float sub_sz = r15_scr_font_sz(bf, R15_SCR_SUB_FONT);
	r15_frame_geo frame;
	r15_home_geo home;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_home_layout_active(view->active_tab, view->has_continue, &frame, &home, acts);
	int nacts = r15_home_rail_count(view->active_tab, view->has_continue);
	r15_rail_layout(&frame, acts, nacts, &rail);

	r15_chrome_draw_surface(pack, &frame);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, nacts);
	r15_draw_header(pack, &frame, view->heading ? view->heading : "BreadBox", view->right_meta);

	/* Top hero Continue block (lines 1..4): text on left, snapshot on right (no empty console sketch). */
	if (view->has_continue && view->cont_img && home.polaroid.w > R15_ZERO) {
		r15_draw_polaroid(pack, &home.polaroid, &home.polaroid_img, &home.slot_tag,
		                  R15_ART_SNAPSHOT, view->cont_img, view->active_slot, NULL);
	}
	if (home.meta_box.w > R15_ZERO) {
		int rh = home.list.row_height > R15_ZERO ? home.list.row_height : pack->bottom.row_height;
		float r1 = (float)r15_rule_y(pack, R15_SCR_HOME_HERO_LINE);
		if (view->active_tab == R15_HOME_TAB_CONTINUE) {
			r15_rect hero_band = {
				home.meta_box.x - R15_SCR_HOME_HL_PAD,
				r1 - (float)rh,
				home.meta_box.w + R15_SCR_HOME_HL_PAD * R15_TWO_F,
				(float)rh
			};
			r15_chrome_draw_row_highlight(pack, &hero_band);
		}
		float b1 = (float)r15_baseline_y(pack, R15_SCR_HOME_HERO_LINE);
		u32 cont_ink = view->has_continue ? col->ink : theme_alpha(col->ink_muted, R15_SCR_ALPHA_DIM);
		ui_text_ex(bf, home.meta_box.x, r15_scr_text_y(b1, row_sz),
		           row_sz, cont_ink, C2D_WithColor, "Continue");
		if (view->cont_title && view->cont_title[R15_ZERO]) {
			float b2 = (float)r15_baseline_y(pack, R15_SCR_HOME_TITLE_LINE);
			const char *f2 = r15_scr_fit(bf, view->cont_title, val_sz, home.meta_box.w);
			ui_text_ex(bf, home.meta_box.x, r15_scr_text_y(b2, val_sz),
			           val_sz, view->has_continue ? col->ink : col->ink_muted, C2D_WithColor, f2);
		}
		if (view->cont_sub && view->cont_sub[R15_ZERO]) {
			float b3 = (float)r15_baseline_y(pack, R15_SCR_HOME_SUB_LINE);
			const char *f3 = r15_scr_fit(bf, view->cont_sub, sub_sz, home.meta_box.w);
			ui_text_ex(bf, home.meta_box.x, r15_scr_text_y(b3, sub_sz),
			           sub_sz, col->ink_muted, C2D_WithColor, f3);
		}
	}

	/* Bottom 3 selectable menu rows: Collection (tab 1), Share (tab 2), Settings (tab 3). */
	int sel_row = view->active_tab > R15_HOME_TAB_CONTINUE ? (view->active_tab - R15_ONE) : -R15_ONE;
	r15_draw_list_rows(pack, &home.list, view->rows, view->row_count, R15_ZERO, sel_row);
}

void r15_draw_continue_screen(const char *title, const void *cont_img, int active_slot,
                              const bool occupied[R15_SLOT_PILL_COUNT],
                              const r15_row_view *rows, int row_count, int selected_row)
{
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_continue_geo cont;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_continue_layout_active(row_count > R15_ZERO, &frame, &cont, acts);
	r15_rail_layout(&frame, acts, R15_CONTINUE_RAIL_COUNT, &rail);

	r15_chrome_draw_surface(pack, &frame);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, R15_CONTINUE_RAIL_COUNT);
	float pill_span = cont.header.x + cont.header.w - cont.slot_pills[R15_ZERO].x + R15_SCR_TEXT_GAP;
	r15_draw_header_bounded(pack, &cont.header, title ? title : "Continue", NULL, pill_span);
	r15_draw_slot_pills(pack, cont.slot_pills, active_slot, occupied);
	r15_draw_polaroid(pack, &cont.preview, &cont.preview_img, &cont.slot_tag,
	                  cont_img ? R15_ART_SNAPSHOT : R15_ART_SKETCH,
	                  cont_img, active_slot, NULL);
	r15_draw_list_rows(pack, &cont.list, rows, row_count, R15_ZERO, selected_row);
}

/* The System Shelf: header, the selected game's taped cover (never badged S1 here - the shelf is
 * not a save slot), its title and facts on the ruled lines under the cover, the row's games as a
 * list (rows array or per-row callback), and the scrolling A-Z thumb index beside the list. */
void r15_draw_shelf_screen(const char *header_title, const char *eyebrow,
                           r15_art_source art_src, const void *art_img, int active_slot,
                           const char *game_title, const char *meta_line,
                           bool has_game, bool is_favorite, bool can_sort,
                           bool has_az, int active_letter, uint32_t populated_mask,
                           const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                           int row_count, int selected_row)
{
	(void)active_slot;
	const bb_theme_pack *pack = theme_pack_active();
	const void *bf = r15_body_font();
	r15_frame_geo frame;
	r15_shelf_geo shelf;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	r15_shelf_layout(pack, &frame, has_az, &shelf);
	r15_shelf_rail_actions(acts, has_game, is_favorite, can_sort);
	r15_rail_layout(&frame, acts, R15_RAIL_SLOTS_STANDARD, &rail);

	r15_chrome_draw_surface(pack, &frame);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, R15_RAIL_SLOTS_STANDARD);
	r15_draw_header_bounded(pack, &shelf.header, header_title, eyebrow, r15_pencil_reserve());
	r15_draw_polaroid(pack, &shelf.photo_card, &shelf.photo_img, NULL,
	                  art_src, art_img, R15_ZERO, NULL);
	const bb_theme_colors *col = &pack->colors;
	float row_sz = r15_scr_font_sz(bf, R15_SCR_ROW_FONT);
	float sub_sz = r15_scr_font_sz(bf, R15_SCR_SUB_FONT);
	if (game_title && game_title[R15_ZERO] && shelf.title_band.w > R15_ZERO) {
		float tb = shelf.title_band.y + shelf.title_band.h - (float)R15_BASELINE_LIFT;
		const char *ft = r15_scr_fit(bf, game_title, row_sz, shelf.title_band.w);
		ui_text_ex(bf, shelf.title_band.x, r15_scr_text_y(tb, row_sz),
		           row_sz, col->ink, C2D_WithColor, ft);
	}
	if (meta_line && meta_line[R15_ZERO] && shelf.meta_band.w > R15_ZERO) {
		float mb = shelf.meta_band.y + shelf.meta_band.h - (float)R15_BASELINE_LIFT;
		const char *fm = r15_scr_fit(bf, meta_line, sub_sz, shelf.meta_band.w);
		ui_text_ex(bf, shelf.meta_band.x, r15_scr_text_y(mb, sub_sz),
		           sub_sz, col->ink_muted, C2D_WithColor, fm);
	}
	int scroll = r15_bar_card_scroll(row_count, shelf.list.visible_rows, selected_row, R15_ZERO);
	if (row_cb && row_count > R15_ZERO) {
		r15_draw_list_rows_cb(pack, &shelf.list, row_cb, ud, row_count, scroll, selected_row);
	} else if (rows && row_count > R15_ZERO) {
		r15_draw_list_rows(pack, &shelf.list, rows, row_count, scroll, selected_row);
	}
	if (shelf.has_az) {
		r15_chrome_draw_az(pack, &shelf.az, active_letter, populated_mask);
	}
}

void r15_draw_game_card_screen(const char *title, r15_art_source art_src, const void *art_img,
                               int active_slot, const bool occupied[R15_SLOT_PILL_COUNT],
                               bool is_favorite, const r15_row_view *rows, int row_count,
                               int selected_row)
{
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_game_card_geo gc;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	r15_game_card_layout(pack, &frame, &gc);
	r15_game_card_rail_actions(acts, is_favorite);
	r15_rail_layout(&frame, acts, R15_RAIL_SLOTS_STANDARD, &rail);

	r15_chrome_draw_surface(pack, &frame);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, R15_RAIL_SLOTS_STANDARD);
	float pill_span = gc.header.x + gc.header.w - gc.slot_pills[R15_ZERO].x + R15_SCR_TEXT_GAP;
	r15_draw_header_bounded(pack, &gc.header, title, NULL, pill_span);
	r15_draw_slot_pills(pack, gc.slot_pills, active_slot, occupied);
	r15_draw_polaroid(pack, &gc.polaroid, &gc.polaroid_img, &gc.slot_tag,
	                  art_src, art_img, active_slot, NULL);
	r15_draw_list_rows(pack, &gc.list, rows, row_count, R15_ZERO, selected_row);
}

void r15_draw_pause_screen(const char *title, const char *notice_line,
                           bool can_load, bool rewind_available,
                           bool fast_forward_active, bool has_cheats,
                           r15_row_fn row_cb, void *ud, int row_count,
                           int scroll_row, int selected_row)
{
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_list_geo list;
	r15_rail_action acts[R15_RAIL_SLOTS_COMPACT];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	r15_pause_layout(pack, &frame, &list);
	r15_pause_rail_actions(acts, can_load, rewind_available, fast_forward_active, has_cheats);
	r15_rail_layout(&frame, acts, R15_RAIL_SLOTS_COMPACT, &rail);

	r15_chrome_draw_surface(pack, &frame);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, R15_RAIL_SLOTS_COMPACT);
	r15_draw_header(pack, &frame, title, notice_line && notice_line[R15_ZERO] ? notice_line : "PAUSED");
	r15_draw_list_rows_cb(pack, &list, row_cb, ud, row_count, scroll_row, selected_row);
}

void r15_draw_settings_screen(const char *title, const char *eyebrow,
                              const char *primary_label, bool can_clear,
                              const char *clear_label, bool can_reset,
                              const r15_row_view *rows, int row_count,
                              int scroll_row, int selected_row)
{
	const bb_theme_pack *pack = theme_pack_active();
	r15_frame_geo frame;
	r15_list_geo list;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	r15_settings_layout(pack, &frame, &list);
	int nacts = r15_settings_rail_actions(acts, primary_label, can_clear, clear_label, can_reset);
	r15_rail_layout(&frame, acts, nacts, &rail);

	r15_chrome_draw_surface(pack, &frame);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, nacts);
	r15_draw_header(pack, &frame, title, eyebrow);
	r15_draw_list_rows(pack, &list, rows, row_count, scroll_row, selected_row);
}

void r15_draw_doodle_screen(int active_tool, bool can_undo, bool has_ink, bool notes_mode)
{
	const bb_theme_pack *pack = theme_pack_active();
	if (!pack) return;
	const bb_theme_colors *col = &pack->colors;
	r15_frame_geo frame;
	r15_rail_action acts[R15_RAIL_SLOTS_COMPACT];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	if (notes_mode) r15_notes_rail_actions(acts, active_tool, can_undo, has_ink);
	else r15_doodle_rail_actions(acts, active_tool, can_undo, has_ink);
	r15_rail_layout(&frame, acts, R15_RAIL_SLOTS_COMPACT, &rail);
	/* Cover the underlying page's rail strip (drawn before tray_draw) before
	 * drawing the 6-slot compact doodle rail so old icons/text never bleed through. */
	C2D_Image rail_img;
	if (theme_assets_image(BB_THEME_TEX_RAIL_BG, &rail_img) &&
	    rail_img.subtex && rail_img.subtex->width > R15_ZERO && rail_img.subtex->height > R15_ZERO) {
		float sx = frame.rail.w / (float)rail_img.subtex->width;
		float sy = frame.rail.h / (float)rail_img.subtex->height;
		C2D_DrawImageAt(rail_img, frame.rail.x, frame.rail.y, R15_Z_RAIL, NULL, sx, sy);
	} else if (r15_paper_has_lines(pack) ||
	           r15_effective_button_style(pack) == BB_THEME_BTN_SKETCH) {
		C2D_DrawRectSolid(frame.rail.x, frame.rail.y, R15_Z_RAIL,
		                  frame.rail.w, frame.rail.h, col->surface);
		if (pack->bottom.paper_style == BB_THEME_PAPER_RULED) {
			int row_h = pack->bottom.row_height;
			for (int i = R15_ZERO; ; i++) {
				float ry = (float)r15_rule_y(pack, i);
				if (ry >= frame.rail.y + frame.rail.h) break;
				if (ry >= frame.rail.y) {
					C2D_DrawRectSolid(frame.rail.x, ry, R15_Z_RULES,
					                  frame.rail.w, R15_RULE_THICK, col->rule_line);
				}
				if (row_h <= R15_ZERO) break;
			}
		} else if (pack->bottom.paper_style == BB_THEME_PAPER_GRID) {
			r15_chrome_draw_grid(pack, &frame, &frame.rail);
		}
	} else {
		C2D_DrawRectSolid(frame.rail.x, frame.rail.y, R15_Z_RAIL,
		                  frame.rail.w, frame.rail.h, col->rail_bg);
	}
	C2D_DrawRectSolid(frame.divider_x, frame.inner.y, R15_Z_DIVIDER,
	                  R15_DIVIDER_W, frame.inner.h, col->rail_divider);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, R15_RAIL_SLOTS_COMPACT);
}

void r15_draw_bar_card_screen(const char *title, const char *eyebrow,
                              const char *notice,
                              const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                              int nrows, int scroll_row, int sel,
                              int max_visible,
                              const r15_bar_button *bar, int nbar)
{
	const bb_theme_pack *pack = theme_pack_active();
	const void *bf = r15_body_font();
	r15_frame_geo frame;
	r15_list_geo list;
	r15_rail_action acts[R15_RAIL_MAX_ACTIONS];
	r15_rail_geo rail;
	bool has_notice = notice && notice[R15_ZERO];
	r15_frame_active(&frame);
	r15_bar_card_layout(pack, &frame, has_notice, &list);
	if (max_visible > R15_ZERO && list.visible_rows > max_visible)
		list.visible_rows = max_visible;
	int nacts = r15_bar_card_rail_actions(bar, nbar, acts);
	r15_bar_labels(&frame, bar, nacts);
	r15_rail_layout(&frame, acts, nacts, &rail);
	if (nacts && (bar->flags & R15_BAR_TAG)) {
		r15_tag_layout(&rail, frame.show_labels);
		r15_chrome_draw_rail(pack, &frame, &rail, acts, nacts);
		return;
	}

	r15_chrome_draw_surface(pack, &frame);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, nacts);
	r15_draw_header(pack, &frame, title, eyebrow);

	int scroll = r15_bar_card_scroll(nrows, list.visible_rows, sel, scroll_row);
	if (row_cb && nrows > R15_ZERO) {
		r15_draw_list_rows_cb(pack, &list, row_cb, ud, nrows, scroll, sel);
	} else if (rows && nrows > R15_ZERO) {
		r15_draw_list_rows(pack, &list, rows, nrows, scroll, sel);
	}

	if (has_notice && list.text_right > list.text_x) {
		const bb_theme_colors *col = &pack->colors;
		float sub_sz = r15_scr_font_sz(bf, R15_SCR_SUB_FONT);
		float nb = (float)r15_baseline_y(pack, list.first_line + list.visible_rows);
		const char *fn = r15_scr_fit(bf, notice, sub_sz, list.text_right - list.text_x);
		ui_text_ex(bf, list.text_x, r15_scr_text_y(nb, sub_sz),
		           sub_sz, col->accent, C2D_WithColor, fn);
	}
}

static void draw_progress(const char *title, const char *message,
                          int percent, bool can_cancel, float sweep)
{
	const bb_theme_pack *pack = theme_pack_active();
	const void *bf = r15_body_font();
	r15_frame_geo frame;
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo rail;
	r15_frame_active(&frame);
	int nacts = R15_ZERO;
	if (can_cancel) {
		r15_bar_button cancel = { R15_KEY_B, "Cancel", R15_ZERO, false };
		nacts = r15_bar_card_rail_actions(&cancel, R15_ONE, acts);
	}
	r15_rail_layout(&frame, acts, nacts, &rail);

	r15_chrome_draw_surface(pack, &frame);
	r15_chrome_draw_rail(pack, &frame, &rail, acts, nacts);
	r15_draw_header(pack, &frame, title, NULL);

	const bb_theme_colors *col = &pack->colors;
	float x = frame.content.x + R15_SCR_PROG_BAR_PAD;
	float w = frame.content.w - R15_SCR_PROG_BAR_PAD * R15_TWO_F;
	if (w <= R15_ZERO) return;
	if (message && message[R15_ZERO]) {
		float row_sz = r15_scr_font_sz(bf, R15_SCR_ROW_FONT);
		float mb = (float)r15_baseline_y(pack, R15_SCR_PROG_MSG_LINE);
		const char *fm = r15_scr_fit(bf, message, row_sz, w);
		ui_text_ex(bf, x, r15_scr_text_y(mb, row_sz),
		           row_sz, col->ink, C2D_WithColor, fm);
	}
	float bar_y = (float)r15_rule_y(pack, R15_SCR_PROG_BAR_LINE) - R15_SCR_PROG_BAR_H;
	C2D_DrawRectSolid(x, bar_y, R15_SCR_Z_CARD, w, R15_SCR_PROG_BAR_H, col->btn_fill);
	r15_rect track = { x, bar_y, w, R15_SCR_PROG_BAR_H };
	r15_scr_outline(&track, R15_SCR_OUTLINE_W, R15_SCR_Z_TAPE, col->btn_border);
	if (percent < R15_ZERO) {
		float fw = w * R15_SCR_PROG_INDET_FRAC;
		float phase = percent <= R15_SCR_PROG_MOVING_START
			? (float)(R15_SCR_PROG_MOVING_START - percent) / R15_SCR_PROG_MAX : R15_HALF_F;
		float fx = x + (w - fw) * phase;
		C2D_DrawRectSolid(fx, bar_y, R15_SCR_Z_PHOTO, fw, R15_SCR_PROG_BAR_H, col->accent);
	} else {
		float frac = (float)percent / (sweep < R15_ZERO ? R15_SCR_PROG_MAX : R15_SCR_LOAD_MAX);
		if (frac > R15_ONE_F) frac = R15_ONE_F;
		if (frac > R15_ZERO) {
			C2D_DrawRectSolid(x, bar_y, R15_SCR_Z_PHOTO, w * frac, R15_SCR_PROG_BAR_H, col->accent);
			if (sweep >= R15_ZERO && w * frac >= R15_SCR_GLINT_W)
				C2D_DrawRectSolid(x + sweep * (w * frac - R15_SCR_GLINT_W), bar_y,
				                  R15_SCR_Z_TAPE, R15_SCR_GLINT_W, R15_SCR_PROG_BAR_H, col->btn_fill);
		}
	}
}

void r15_draw_progress_screen(const char *title, const char *message,
                              int percent, bool can_cancel)
{
	draw_progress(title, message, percent, can_cancel, -R15_ONE_F);
}

void r15_draw_confirm_popup(const char *title, const char *message,
                            const char *yes_label, const char *no_label,
                            int lit, bool has_bg)
{
	const bb_theme_pack *pack = theme_pack_active();
	if (!pack) return;
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	if (!has_bg) {
		r15_frame_geo frame;
		r15_frame_active(&frame);
		r15_chrome_draw_surface(pack, &frame);
	}
	r15_confirm_popup_geo geo;
	r15_confirm_popup_layout(&geo);
	r15_popup_frame(&geo.card,col);

	float tx = geo.card.x + R15_SCR_POPUP_PAD_X;
	float tw = geo.card.w - R15_SCR_POPUP_PAD_X * R15_TWO_F;
	float title_sz = r15_scr_font_sz(bf, R15_SCR_ROW_FONT);
	if (title && title[R15_ZERO]) {
		const char *ft = r15_scr_fit(bf, title, title_sz, tw);
		float ty = r15_scr_centred_y(bf, geo.card.y + R15_SCR_POPUP_TITLE_Y + R15_SCR_POPUP_TITLE_Y, R15_SCR_ROW_FONT);
		ui_text_ex(bf, tx, ty, title_sz, col->heading ? col->heading : col->ink, C2D_WithColor, ft);
	}
	C2D_DrawRectSolid(tx, geo.card.y + R15_SCR_POPUP_RULE_Y, R15_SCR_POPUP_Z_BTN_BG,
	                  tw, R15_SCR_OUTLINE_W, col->rule_line);

	if (message && message[R15_ZERO]) {
		float sub_sz = r15_scr_font_sz(bf, R15_SCR_SUB_FONT);
		const char *q = message;
		for (int line = R15_ZERO; line < R15_SCR_POPUP_BODY_LINES && *q; line++) {
			char buf[R15_SCR_POPUP_LINE_CAP];
			int n = R15_ZERO;
			const char *split = NULL;
			bool last = (line + R15_ONE == R15_SCR_POPUP_BODY_LINES);
			for (int i = R15_ZERO; q[i] && i < R15_SCR_POPUP_LINE_CAP - R15_ONE; i++) {
				if (q[i] == '\n') { split = q + i; break; }
				buf[i] = q[i];
				buf[i + R15_ONE] = '\0';
				if (!last && ui_text_width(bf, sub_sz, buf) > tw && i > R15_ZERO) break;
				n = i + R15_ONE;
				if (q[i] == ' ') split = q + i;
			}
			if (!last && q[n] && split && split > q && q[n] != '\n')
				n = (int)(split - q);
			for (int i = R15_ZERO; i < n; i++) buf[i] = (q[i] == '\n') ? ' ' : q[i];
			buf[n] = '\0';
			if (buf[R15_ZERO]) {
				const char *fit = r15_scr_fit(bf, buf, sub_sz, tw);
				ui_text_ex(bf, tx, geo.card.y + R15_SCR_POPUP_BODY_Y + (float)line * R15_SCR_POPUP_BODY_STEP,
				           sub_sz, col->ink_muted, C2D_WithColor, fit);
			}
			q += n;
			while (*q == ' ' || *q == '\n') q++;
		}
	}

	const char *labels[R15_TWO] = {
		(yes_label && yes_label[R15_ZERO]) ? yes_label : "OK",
		(no_label && no_label[R15_ZERO]) ? no_label : "Cancel"
	};
	float btn_sz = r15_scr_font_sz(bf, R15_SCR_VAL_FONT);
	for (int i = R15_ZERO; i < R15_TWO; i++) {
		const r15_rect *b = &geo.btn[i];
		bool sel = (i == lit);
		if (sel) {
			C2D_Image mark;
			if (pack->bottom.highlight_style == BB_THEME_HL_MARKER &&
			    theme_assets_image(BB_THEME_TEX_MARKER_SWIPE_1, &mark) &&
			    mark.subtex && mark.subtex->width > R15_ZERO && mark.subtex->height > R15_ZERO) {
				C2D_ImageTint tint;
				C2D_PlainImageTint(&tint, theme_alpha(col->select_fill, R15_ALPHA_MARKER), R15_ONE_F);
				float sx = b->w / (float)mark.subtex->width;
				float sy = b->h / (float)mark.subtex->height;
				C2D_DrawImageAt(mark, b->x, b->y, R15_SCR_POPUP_Z_BTN_BG, &tint, sx, sy);
			} else {
				C2D_DrawRectSolid(b->x, b->y, R15_SCR_POPUP_Z_BTN_BG, b->w, b->h, col->select_fill);
			}
		} else if (r15_effective_button_style(pack) != BB_THEME_BTN_SKETCH) {
			C2D_DrawRectSolid(b->x, b->y, R15_SCR_POPUP_Z_BTN_BG, b->w, b->h, col->btn_fill);
		}
		u32 rim = sel ? (col->select_bar ? col->select_bar : col->ink)
		              : (col->btn_border ? col->btn_border : col->ink_muted);
		r15_chrome_draw_sketch_frame(pack, b, R15_SCR_POPUP_Z_BTN_FRAME, rim);
		const char *badge = sel ? "A" : (i == R15_ONE ? "B" : NULL);
		float lx = b->x + R15_SCR_POPUP_BADGE_PAD;
		float lw = b->w - R15_SCR_POPUP_BADGE_PAD * R15_TWO_F;
		if (badge) {
			float bcx = b->x + R15_SCR_POPUP_BADGE_PAD + R15_SCR_POPUP_BADGE_SZ * R15_HALF_F;
			float bcy = b->y + b->h * R15_HALF_F;
			r15_chrome_draw_key_badge(pack, bcx, bcy, R15_SCR_POPUP_BADGE_SZ, R15_SCR_POPUP_BADGE_SZ,
			                          R15_SCR_ACTION_BADGE_FONT, badge, R15_SCR_POPUP_Z_BADGE);
			lx += R15_SCR_POPUP_BADGE_SZ + R15_SCR_BADGE_PAD;
			lw -= R15_SCR_POPUP_BADGE_SZ + R15_SCR_BADGE_PAD;
		}
		const char *fl = r15_scr_fit(bf, labels[i], btn_sz, lw);
		float fw = ui_text_width(bf, btn_sz, fl);
		float fx = lx + (lw - fw) * R15_HALF_F;
		float fy = r15_scr_centred_y(bf, b->y + b->h * R15_HALF_F, R15_SCR_VAL_FONT);
		ui_text_ex(bf, fx, fy, btn_sz, sel ? col->ink : col->ink_muted, C2D_WithColor, fl);
	}
}
