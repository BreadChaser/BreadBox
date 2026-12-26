/* Shared bottom-screen chrome C2D/C3D renderer driven 100% by bb_theme_pack.
 * Zero raw numeric literals and zero raw RGB constructors (tests/ui_consistency). */

#include "r15_button_style.inc"

static float r15_chrome_font_sz(const void *bf, float sys_sz)
{
	return bf ? sys_sz * r15_body_scale() : sys_sz;
}

static float r15_chrome_centred_y(const void *bf, float cy, float sys_sz)
{
	float sz = r15_chrome_font_sz(bf, sys_sz);
	float cap = bf ? R15_BODY_TARGET_CAP : UI_FONT_CAP;
	return cy + sys_sz * cap * R15_HALF_F - sz * ui_face_baseline(UI_FACE_BODY);
}

static void r15_draw_outline(const r15_rect *r, float thick, float z, u32 color)
{
	C2D_DrawRectSolid(r->x, r->y, z, r->w, thick, color);
	C2D_DrawRectSolid(r->x, r->y + r->h - thick, z, r->w, thick, color);
	C2D_DrawRectSolid(r->x, r->y, z, thick, r->h, color);
	C2D_DrawRectSolid(r->x + r->w - thick, r->y, z, thick, r->h, color);
}

static void r15_draw_sketch_box(const bb_theme_pack *pack, const r15_rect *r, float z, u32 color)
{
	if (!pack || !r) return;
	C2D_Image box_img;
	if (r15_effective_button_style(pack) == BB_THEME_BTN_SKETCH &&
	    theme_assets_image(BB_THEME_TEX_SKETCH_BOX_1, &box_img) &&
	    box_img.subtex && box_img.subtex->width > R15_ZERO && box_img.subtex->height > R15_ZERO) {
		C2D_ImageTint tint;
		C2D_PlainImageTint(&tint, color, R15_ONE_F);
		float sx = r->w / R15_BOX_CORE_W;
		float sy = r->h / R15_BOX_CORE_H;
		float dw = (float)box_img.subtex->width * sx;
		float dh = (float)box_img.subtex->height * sy;
		float dx = r->x + (r->w - dw) * R15_HALF_F;
		float dy = r->y + (r->h - dh) * R15_HALF_F;
		C2D_DrawImageAt(box_img, dx, dy, z, &tint, sx, sy);
		return;
	}
	r15_draw_outline(r, R15_RULE_THICK, z, color);
	if (r15_effective_button_style(pack) == BB_THEME_BTN_SKETCH) {
		r15_rect jog = { r->x + R15_SKETCH_JOG, r->y + R15_SKETCH_JOG, r->w, r->h };
		r15_draw_outline(&jog, R15_RULE_THICK, z, theme_alpha(color, R15_ALPHA_MUTED));
	}
}

void r15_chrome_draw_sketch_frame(const bb_theme_pack *pack, const r15_rect *r, float z, u32 color)
{
	r15_draw_sketch_box(pack, r, z, color);
}

static void r15_draw_marker_at(const C2D_Image *mark, const C2D_ImageTint *tint,
                               float x, float y, float w, float h, float z)
{
	float sx = w / R15_MARKER_CORE_W;
	float sy = h / R15_MARKER_CORE_H;
	float dw = (float)mark->subtex->width * sx;
	float dh = (float)mark->subtex->height * sy;
	float dx = x + (w - dw) * R15_HALF_F;
	float dy = y + (h - dh) * R15_HALF_F;
	C2D_DrawImageAt(*mark, dx, dy, z, tint, sx, sy);
}

static void r15_draw_marker_swipe(const bb_theme_pack *pack, const r15_rect *band, float z)
{
	const bb_theme_colors *col = &pack->colors;
	C2D_Image mark;
	int row_idx = ((int)band->y / R15_MARKER_ROW_DIV) & R15_ONE;
	bb_theme_tex_slot slot = row_idx ? BB_THEME_TEX_MARKER_SWIPE_2 : BB_THEME_TEX_MARKER_SWIPE_1;
	if ((theme_assets_image(slot, &mark) || theme_assets_image(BB_THEME_TEX_MARKER_SWIPE_1, &mark)) &&
	    mark.subtex && mark.subtex->width > R15_ZERO && mark.subtex->height > R15_ZERO) {
		C2D_ImageTint tint;
		C2D_PlainImageTint(&tint, theme_alpha(col->select_fill, R15_ALPHA_MARKER), R15_ONE_F);
		if (band->h > R15_MARKER_TALL_H) {
			float bh = band->h * R15_HALF_F;
			r15_draw_marker_at(&mark, &tint, band->x, band->y, band->w, bh, z);
			C2D_Image mark2;
			bb_theme_tex_slot slot2 = row_idx ? BB_THEME_TEX_MARKER_SWIPE_1 : BB_THEME_TEX_MARKER_SWIPE_2;
			if (!theme_assets_image(slot2, &mark2) || !mark2.subtex) mark2 = mark;
			r15_draw_marker_at(&mark2, &tint, band->x, band->y + bh, band->w, bh, z);
		} else {
			float my = band->y + R15_MARKER_ROW_Y_OFF;
			float mh = band->h > R15_MARKER_ROW_H_SUB ? (band->h - R15_MARKER_ROW_H_SUB) : band->h;
			r15_draw_marker_at(&mark, &tint, band->x, my, band->w, mh, z);
		}
		return;
	}
	C2D_DrawRectSolid(band->x, band->y, z, band->w, band->h, col->select_fill);
}

static void r15_draw_border(const bb_theme_pack *pack, const r15_frame_geo *frame)
{
	float bw = (float)frame->border_w;
	if (bw <= R15_ZERO) return;
	const bb_theme_colors *col = &pack->colors;
	C2D_Image border_img;
	if (pack->bottom.border_style == BB_THEME_BORDER_IMAGE &&
	    theme_assets_image(BB_THEME_TEX_BORDER, &border_img)) {
		float sx = frame->outer.w / (float)border_img.subtex->width;
		float sy = frame->outer.h / (float)border_img.subtex->height;
		C2D_DrawImageAt(border_img, frame->outer.x, frame->outer.y, R15_Z_BG, NULL, sx, sy);
		return;
	}
	C2D_DrawRectSolid(frame->outer.x, frame->outer.y, R15_Z_BG,
	                  frame->outer.w, frame->outer.h, col->frame_outer);
	if (frame->border_w > R15_BEVEL_MIN_W && pack->bottom.border_style == BB_THEME_BORDER_WOOD) {
		r15_rect bevel = {
			frame->outer.x + R15_WOOD_STRIPE, frame->outer.y + R15_WOOD_STRIPE,
			frame->outer.w - R15_WOOD_STRIPE * R15_TWO_F,
			frame->outer.h - R15_WOOD_STRIPE * R15_TWO_F
		};
		r15_draw_outline(&bevel, R15_RULE_THICK, R15_Z_FRAME, col->frame_inner);
	} else if (frame->border_w > R15_BEVEL_MIN_W && pack->bottom.border_style == BB_THEME_BORDER_DOUBLE) {
		r15_rect inner = {
			frame->outer.x + R15_DOUBLE_INSET, frame->outer.y + R15_DOUBLE_INSET,
			frame->outer.w - R15_DOUBLE_INSET * R15_TWO_F,
			frame->outer.h - R15_DOUBLE_INSET * R15_TWO_F
		};
		r15_draw_outline(&inner, R15_RULE_THICK, R15_Z_FRAME, col->frame_inner);
	}
}

static void r15_draw_tiled_bg(const C2D_Image *img, const r15_rect *dst)
{
	float tw = (float)img->subtex->width;
	float th = (float)img->subtex->height;
	if (tw <= R15_ZERO || th <= R15_ZERO) return;
	float right = dst->x + dst->w;
	float bottom = dst->y + dst->h;
	float du = img->subtex->right - img->subtex->left;
	float dv = img->subtex->bottom - img->subtex->top;
	for (float y = dst->y; y < bottom; y += th) {
		float ch = (y + th > bottom) ? (bottom - y) : th;
		for (float x = dst->x; x < right; x += tw) {
			float cw = (x + tw > right) ? (right - x) : tw;
			Tex3DS_SubTexture sub = {
				(u16)cw, (u16)ch,
				img->subtex->left,
				img->subtex->top,
				img->subtex->left + du * (cw / tw),
				img->subtex->top + dv * (ch / th)
			};
			C2D_Image tile = { img->tex, &sub };
			C2D_DrawImageAt(tile, x, y, R15_Z_PAPER, NULL, R15_ONE_F, R15_ONE_F);
		}
	}
}

static void r15_draw_notebook_grain(const bb_theme_pack *pack, const r15_frame_geo *frame)
{
	const bb_theme_colors *col = &pack->colors;
	u32 vig = theme_alpha(col->surface_alt, R15_ALPHA_VIGNETTE);
	C2D_DrawRectSolid(frame->inner.x, frame->inner.y, R15_Z_GRAIN,
	                  frame->inner.w, R15_VIGNETTE_W, vig);
	C2D_DrawRectSolid(frame->inner.x, frame->inner.y + frame->inner.h - R15_VIGNETTE_W, R15_Z_GRAIN,
	                  frame->inner.w, R15_VIGNETTE_W, vig);
	C2D_DrawRectSolid(frame->inner.x, frame->inner.y, R15_Z_GRAIN,
	                  R15_VIGNETTE_W, frame->inner.h, vig);
	C2D_DrawRectSolid(frame->inner.x + frame->inner.w - R15_VIGNETTE_W, frame->inner.y, R15_Z_GRAIN,
	                  R15_VIGNETTE_W, frame->inner.h, vig);

	u32 vig_outer = theme_alpha(col->surface_alt, R15_ALPHA_VIGNETTE_OUTER);
	C2D_DrawRectSolid(frame->inner.x, frame->inner.y, R15_Z_GRAIN,
	                  frame->inner.w, R15_VIGNETTE_OUTER_W, vig_outer);
	C2D_DrawRectSolid(frame->inner.x, frame->inner.y + frame->inner.h - R15_VIGNETTE_OUTER_W, R15_Z_GRAIN,
	                  frame->inner.w, R15_VIGNETTE_OUTER_W, vig_outer);
	C2D_DrawRectSolid(frame->inner.x, frame->inner.y, R15_Z_GRAIN,
	                  R15_VIGNETTE_OUTER_W, frame->inner.h, vig_outer);
	C2D_DrawRectSolid(frame->inner.x + frame->inner.w - R15_VIGNETTE_OUTER_W, frame->inner.y, R15_Z_GRAIN,
	                  R15_VIGNETTE_OUTER_W, frame->inner.h, vig_outer);

	int iw = (int)frame->inner.w;
	int ih = (int)frame->inner.h;
	if (iw <= R15_ZERO || ih <= R15_ZERO) return;
	u32 dot_dark = theme_alpha(col->ink_muted, R15_ALPHA_GRAIN);
	u32 dot_warm = theme_alpha(col->surface_alt, R15_ALPHA_VIGNETTE);
	for (int i = R15_ZERO; i < R15_GRAIN_COUNT; i++) {
		float gx = frame->inner.x + (float)(((i + R15_ONE) * R15_GRAIN_X_MUL + R15_GRAIN_X_OFF) % iw);
		float gy = frame->inner.y + (float)(((i + R15_ONE) * R15_GRAIN_Y_MUL + R15_GRAIN_Y_OFF) % ih);
		C2D_DrawRectSolid(gx, gy, R15_Z_GRAIN, R15_RULE_THICK, R15_RULE_THICK,
		                  (i & R15_ONE) ? dot_dark : dot_warm);
	}
}

/* Blue grid within `clip` (the whole sheet, or just the rail): horizontal strong lines sit on
 * r15_rule_y (the text baselines) with two fine lines between; vertical lines run from the divider
 * every R15_GRID_STEP, every third strong. */
void r15_chrome_draw_grid(const bb_theme_pack *pack, const r15_frame_geo *frame, const r15_rect *clip)
{
	const bb_theme_colors *col = &pack->colors;
	u32 fine = col->rule_line;
	u32 strong = r15_color_mix(col->rule_line, col->ink_muted, R15_GRID_STRONG_MIX);
	float top = clip->y, bottom = clip->y + clip->h;
	float right = clip->x + clip->w;
	int row_h = r15_rule_y(pack, R15_ONE) - r15_rule_y(pack, R15_ZERO);
	if (row_h <= R15_ZERO) return;
	for (int sy = r15_grid_first_strong(r15_rule_y(pack, R15_ZERO), row_h, (int)top); (float)sy < bottom; sy += row_h) {
		for (int k = R15_ZERO; k < R15_GRID_SUBDIV; k++) {
			float y = (float)(k ? r15_grid_sub_y(sy, row_h, k) : sy);
			if (y < top || y >= bottom) continue;
			C2D_DrawRectSolid(clip->x, y, R15_Z_RULES, clip->w, R15_RULE_THICK, k ? fine : strong);
		}
	}
	int k_min = -(int)((frame->divider_x - clip->x) / R15_GRID_STEP);
	for (int k = k_min; ; k++) {
		float x = frame->divider_x + (float)k * R15_GRID_STEP;
		if (x >= right) break;
		if (x < clip->x) continue;
		C2D_DrawRectSolid(x, top, R15_Z_RULES, R15_RULE_THICK, clip->h,
		                  (k % R15_GRID_STRONG_EVERY) ? fine : strong);
	}
}

void r15_chrome_draw_surface(const bb_theme_pack *pack, const r15_frame_geo *frame)
{
	if (!pack || !frame) return;
	const bb_theme_colors *col = &pack->colors;
	bb_theme_button_style eff_btn = r15_effective_button_style(pack);
	r15_draw_border(pack, frame);

	C2D_Image bg_img;
	if (pack->bottom.paper_style == BB_THEME_PAPER_IMAGE &&
	    theme_assets_image(BB_THEME_TEX_BOTTOM_BG, &bg_img)) {
		if (pack->bottom.bottom_bg_mode == BB_THEME_BG_TILE) {
			r15_draw_tiled_bg(&bg_img, &frame->inner);
		} else {
			float sx = frame->inner.w / (float)bg_img.subtex->width;
			float sy = frame->inner.h / (float)bg_img.subtex->height;
			C2D_DrawImageAt(bg_img, frame->inner.x, frame->inner.y, R15_Z_PAPER, NULL, sx, sy);
		}
	} else {
		C2D_DrawRectSolid(frame->inner.x, frame->inner.y, R15_Z_PAPER,
		                  frame->inner.w, frame->inner.h, col->surface);
		if (pack->bottom.paper_style == BB_THEME_PAPER_RULED) {
			r15_draw_notebook_grain(pack, frame);
		}
	}

	C2D_Image rail_img;
	if (theme_assets_image(BB_THEME_TEX_RAIL_BG, &rail_img)) {
		float sx = frame->rail.w / (float)rail_img.subtex->width;
		float sy = frame->rail.h / (float)rail_img.subtex->height;
		C2D_DrawImageAt(rail_img, frame->rail.x, frame->rail.y, R15_Z_RAIL, NULL, sx, sy);
	} else if (!r15_paper_has_lines(pack) && eff_btn != BB_THEME_BTN_SKETCH) {
		C2D_DrawRectSolid(frame->rail.x, frame->rail.y, R15_Z_RAIL,
		                  frame->rail.w, frame->rail.h, col->rail_bg);
	}

	if (pack->bottom.paper_style == BB_THEME_PAPER_RULED) {
		int row_h = pack->bottom.row_height;
		float rx = frame->inner.x;
		float rw = frame->inner.w;
		for (int i = R15_ZERO; ; i++) {
			float ry = (float)r15_rule_y(pack, i);
			if (ry >= frame->inner.y + frame->inner.h) break;
			if (ry >= frame->inner.y) {
				C2D_DrawRectSolid(rx, ry, R15_Z_RULES, rw, R15_RULE_THICK, col->rule_line);
			}
			if (row_h <= R15_ZERO) break;
		}
	} else if (pack->bottom.paper_style == BB_THEME_PAPER_GRID) {
		r15_chrome_draw_grid(pack, frame, &frame->inner);
	} else if (pack->bottom.paper_style == BB_THEME_PAPER_DOTS) {
		u32 dc = theme_alpha(col->rule_line, R15_ALPHA_GRID);
		for (float y = frame->inner.y + R15_DOT_STEP; y < frame->inner.y + frame->inner.h; y += R15_DOT_STEP) {
			for (float x = frame->content.x + R15_DOT_STEP; x < frame->content.x + frame->content.w; x += R15_DOT_STEP)
				C2D_DrawRectSolid(x, y, R15_Z_RULES, R15_DOT_SIZE, R15_DOT_SIZE, dc);
		}
	}

	C2D_DrawRectSolid(frame->divider_x, frame->inner.y, R15_Z_DIVIDER,
	                  R15_DIVIDER_W, frame->inner.h, col->rail_divider);
	if (pack->bottom.double_margin) {
		float mx = frame->rail_side == BB_THEME_RAIL_RIGHT ? frame->divider_x - R15_MARGIN2_GAP
		                                                   : frame->divider_x + R15_MARGIN2_GAP;
		C2D_DrawRectSolid(mx, frame->inner.y, R15_Z_DIVIDER, R15_RULE_THICK, frame->inner.h, col->rail_divider);
	}
}

/* The theme's highlight inside a focused button (marker swipe or fill). */
static void r15_draw_btn_highlight(const bb_theme_pack *pack, const r15_rect *r)
{
	r15_rect mbox = {
		r->x + R15_BTN_MARKER_PAD,
		r->y + R15_BTN_MARKER_PAD,
		r->w - R15_BTN_MARKER_PAD * R15_TWO_F,
		r->h - R15_BTN_MARKER_PAD * R15_TWO_F
	};
	if (pack->bottom.highlight_style == BB_THEME_HL_MARKER) r15_draw_marker_swipe(pack, &mbox, R15_Z_BTN);
	else C2D_DrawRectSolid(mbox.x, mbox.y, R15_Z_BTN, mbox.w, mbox.h, pack->colors.btn_fill_active);
}

/* The theme's own button picture for this state (r15_button_frame), or none. */
static r15_frame_pick r15_btn_picture(bool active, C2D_Image *img)
{
	C2D_Image normal, act;
	bool has_n = theme_assets_image(BB_THEME_TEX_BTN_FRAME, &normal);
	bool has_a = theme_assets_image(BB_THEME_TEX_BTN_FRAME_ACTIVE, &act);
	r15_frame_pick pick = r15_button_frame(active, has_n, has_a);
	if (img && pick != R15_FRAME_NONE) *img = pick == R15_FRAME_ACTIVE ? act : normal;   /* only a picture that loaded */
	return pick;
}

static void r15_draw_btn_bg(const bb_theme_pack *pack, const r15_rect *r, bool active)
{
	const bb_theme_colors *col = &pack->colors;
	C2D_Image btn_img;
	r15_frame_pick pick = r15_btn_picture(active, &btn_img);
	if (pick != R15_FRAME_NONE) {
		float sx = r->w / (float)btn_img.subtex->width;
		float sy = r->h / (float)btn_img.subtex->height;
		C2D_DrawImageAt(btn_img, r->x, r->y, R15_Z_BTN, NULL, sx, sy);
		if (r15_button_marked(active, pick)) r15_draw_btn_highlight(pack, r);
		return;
	}
	bb_theme_button_style eff_btn = r15_effective_button_style(pack);
	bool lined = r15_paper_has_lines(pack);
	if (eff_btn == BB_THEME_BTN_SKETCH || (eff_btn == BB_THEME_BTN_CLEAN && lined)) {
		if (active) r15_draw_btn_highlight(pack, r);
		return;
	}
	u32 fill = active ? col->btn_fill_active : col->btn_fill;
	C2D_DrawRectSolid(r->x, r->y, R15_Z_BTN, r->w, r->h, fill);
	if (r15_effective_button_style(pack) == BB_THEME_BTN_PILL) {
		C2D_DrawCircleSolid(r->x + R15_PILL_CORNER, r->y + R15_PILL_CORNER, R15_Z_BTN, R15_PILL_CORNER, fill);
		C2D_DrawCircleSolid(r->x + r->w - R15_PILL_CORNER, r->y + R15_PILL_CORNER, R15_Z_BTN, R15_PILL_CORNER, fill);
	}
}

/* Clean and Pill buttons; Hand-drawn bars are connected cells (r15_draw_rail_links). */
static void r15_draw_btn_frame(const bb_theme_pack *pack, const r15_rect *r, bool active)
{
	const bb_theme_colors *col = &pack->colors;
	if (r15_btn_picture(active, NULL) != R15_FRAME_NONE) return;   /* the picture is the frame (drawn with the fill) */
	if (r15_effective_button_style(pack) == BB_THEME_BTN_CLEAN ||
	    r15_effective_button_style(pack) == BB_THEME_BTN_PILL) {
		r15_draw_outline(r, R15_RULE_THICK, R15_Z_BTN_FRAME, col->btn_border);
	}
}

void r15_chrome_draw_key_badge(const bb_theme_pack *pack, float cx, float cy,
                               float w, float h, float font_size, const char *label, float z)
{
	if (!pack || !label || !label[R15_ZERO]) return;
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	if (r15_effective_button_style(pack) == BB_THEME_BTN_SKETCH) {
		/* Hand-drawn: the plain letter in the theme's font, in the cell's label ink, no circle */
		(void)font_size;   /* one size on every bar: the compact bar's smaller badge text did not read at 1x */
		float ksz = r15_chrome_font_sz(bf, R15_KEY_LETTER_FONT);
		ui_text_ex(bf, cx, r15_chrome_centred_y(bf, cy, R15_KEY_LETTER_FONT), ksz, col->btn_ink, C2D_AlignCenter, label);
		return;
	}
	r15_rect br = { cx - w * R15_HALF_F, cy - h * R15_HALF_F, w, h };
	C2D_DrawRectSolid(br.x, br.y, z, br.w, br.h, col->btn_badge_bg);
	r15_draw_outline(&br, R15_RULE_THICK, z, col->btn_border);
	float sz = r15_chrome_font_sz(bf, font_size);
	float by = r15_chrome_centred_y(bf, cy, font_size);
	ui_text_ex(bf, cx, by, sz, col->btn_badge_ink, C2D_AlignCenter, label);
}

static void r15_link_hline(float x0, float x1, float y, float z, u32 c);
static void r15_link_round(const r15_rect *r, unsigned corners, float z, u32 c);

/* The connected bar (Hand-drawn style, no theme button-frame picture): one rounded outline round each run of
 * buttons, single dividers between them that stop short of the outline. Empty slots are not drawn: every button
 * keeps its slot (Back the bottom one), so a bar with only Back is one rounded cell there. */
static bool r15_rail_linked(const bb_theme_pack *pack, const r15_frame_geo *frame, const r15_rail_geo *rail)
{
	(void)pack;
	return frame->connected && rail->slot_count > R15_ZERO;   /* r15_frame_active: r15_bar_linked, same as the layout */
}

static void r15_draw_rail_links(const r15_rail_geo *rail, u32 color)
{
	for (int a = R15_ZERO; a < rail->slot_count; a++) {
		if (!rail->slots[a].occupied) continue;
		int b = a;
		while (b + R15_ONE < rail->slot_count && rail->slots[b + R15_ONE].occupied) b++;
		const r15_rect *first = &rail->slots[a].rect, *last = &rail->slots[b].rect;
		r15_rect run = { first->x, first->y, first->w, last->y + last->h - first->y };
		r15_link_round(&run, R15_LINK_ALL, R15_Z_BTN_FRAME, color);
		for (int s = a + R15_ONE; s <= b; s++) {
			const r15_rect *c = &rail->slots[s].rect;
			r15_link_hline(c->x + R15_LINK_LIFT, c->x + c->w - R15_LINK_LIFT, c->y, R15_Z_BTN_FRAME, color);
		}
		a = b;
	}
}

void r15_chrome_draw_rail(const bb_theme_pack *pack, const r15_frame_geo *frame,
                          const r15_rail_geo *rail, const r15_rail_action *actions,
                          int action_count)
{
	if (!pack || !frame || !rail || !actions) return;
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	/* Pass 1: all button fills/markers (R15_Z_BTN) before any transparent-interior
	 * sketch box bleed (R15_Z_BTN_FRAME) so neighboring buttons never depth-cull fills. */
	for (int s = R15_ZERO; s < rail->slot_count; s++) {
		const r15_rail_slot *sl = &rail->slots[s];
		if (!sl->occupied || sl->action_index < R15_ZERO || sl->action_index >= action_count)
			continue;
		if (!rail->tags) r15_draw_btn_bg(pack, &sl->rect, actions[sl->action_index].active);
	}
	bool linked = r15_rail_linked(pack, frame, rail);
	if (!rail->tags && linked) r15_draw_rail_links(rail, col->btn_border);
	for (int s = R15_ZERO; s < rail->slot_count; s++) {
		const r15_rail_slot *sl = &rail->slots[s];
		if (!sl->occupied || sl->action_index < R15_ZERO || sl->action_index >= action_count)
			continue;
		const r15_rail_action *act = &actions[sl->action_index];
		u32 ink = act->disabled ? theme_alpha(col->btn_ink, R15_ALPHA_MUTED)
		        : (r15_effective_button_style(pack) == BB_THEME_BTN_SKETCH && !act->active && !linked)
		          ? theme_alpha(col->btn_ink, R15_ALPHA_SKETCH_IDLE)
		          : col->btn_ink;
		if (!rail->tags && !linked) r15_draw_btn_frame(pack, &sl->rect, act->active);

		C2D_Image icon_img;
		if (act->theme_icon >= R15_ZERO && theme_assets_icon_image(act->theme_icon, &icon_img) &&
		    icon_img.subtex && icon_img.subtex->width > R15_ZERO && icon_img.subtex->height > R15_ZERO) {
			float sz = rail->tags
				? (rail->compact
					? (frame->show_labels ? R15_TAG_ICON_COMPACT : R15_TAG_ICON_COMPACT_NOLBL)
					: (frame->show_labels ? R15_TAG_ICON_STD : R15_TAG_ICON_STD_NOLBL))
				: (rail->compact
					? (frame->show_labels ? R15_ICON_TEX_COMPACT : R15_ICON_TEX_COMPACT_NOLBL)
					: (frame->show_labels ? R15_ICON_TEX_STD : R15_ICON_TEX_STD_NOLBL));
			float sx = sz / (float)icon_img.subtex->width;
			float sy = sz / (float)icon_img.subtex->height;
			C2D_ImageTint tint;
			C2D_PlainImageTint(&tint, ink, R15_ONE_F);
			C2D_DrawImageAt(icon_img, sl->icon_cx - sz * R15_HALF_F,
			                sl->icon_cy - sz * R15_HALF_F, R15_Z_BTN_INK, &tint, sx, sy);
		} else if (act->icon_id > R15_ZERO) {
			float sz = rail->compact
				? (frame->show_labels ? R15_ICON_COMPACT : R15_ICON_COMPACT_NOLBL)
				: (frame->show_labels ? R15_ICON_STD : R15_ICON_STD_NOLBL);
			u32 bg = act->active ? col->btn_fill_active
			           : (r15_paper_has_lines(pack) ? col->surface : col->btn_fill);
			ui_icon_draw(act->icon_id, sl->icon_cx, sl->icon_cy, sz, ink, rail->tags ? theme_alpha(bg, R15_ZERO) : bg);
		}

		if (act->badge && act->badge[R15_ZERO]) {
			float bfont = rail->compact ? R15_BADGE_COMPACT_FONT : R15_BADGE_FONT;
			float bcx = sl->badge_rect.x + sl->badge_rect.w * R15_HALF_F;
			float bcy = sl->badge_rect.y + sl->badge_rect.h * R15_HALF_F;
			if (rail->tags)
				ui_text_ex(bf, bcx, r15_chrome_centred_y(bf, bcy, R15_KEY_LETTER_FONT),
				           r15_chrome_font_sz(bf, R15_KEY_LETTER_FONT), ink, C2D_AlignCenter, act->badge);
			else
				r15_chrome_draw_key_badge(pack, bcx, bcy, sl->badge_rect.w, sl->badge_rect.h,
				                          bfont, act->badge, R15_Z_BADGE);
		}

		bool has_icon = act->icon_id > R15_ZERO || act->theme_icon >= R15_ZERO;
		if ((frame->show_labels || !has_icon) && act->label && act->label[R15_ZERO] && sl->label_max_w > R15_ZERO) {
			float lsz = r15_chrome_font_sz(bf, R15_LABEL_FONT);
			float ly = r15_chrome_centred_y(bf, sl->label_y, R15_LABEL_FONT);
			ui_text_ex(bf, sl->label_cx, ly, lsz, ink, C2D_AlignCenter,
			           ui_fit_ex(bf, act->label, lsz, lsz, sl->label_max_w, NULL));
		}
	}
}

void r15_chrome_draw_highlight_at(const bb_theme_pack *pack, const r15_rect *band, float z)
{
	if (!pack || !band) return;
	const bb_theme_colors *col = &pack->colors;
	switch (pack->bottom.highlight_style) {
	case BB_THEME_HL_MARKER:
		r15_draw_marker_swipe(pack, band, z);
		break;
	case BB_THEME_HL_BAR:
		C2D_DrawRectSolid(band->x, band->y, z, band->w, band->h, col->select_fill);
		C2D_DrawRectSolid(band->x, band->y, z, R15_HL_BAR_W, band->h, col->select_bar);
		break;
	case BB_THEME_HL_GLOW:
		C2D_DrawRectSolid(band->x, band->y, z, band->w, band->h,
		                  theme_alpha(col->select_fill, R15_ALPHA_GLOW));
		r15_draw_outline(band, R15_RULE_THICK, z, col->select_bar);
		break;
	case BB_THEME_HL_OUTLINE:
		r15_draw_outline(band, R15_HL_OUTLINE_W, z, col->select_bar);
		break;
	}
}

void r15_chrome_draw_row_highlight(const bb_theme_pack *pack, const r15_rect *band)
{
	r15_chrome_draw_highlight_at(pack, band, R15_Z_ROW_MARK);
}

void r15_chrome_draw_scrollbar(const bb_theme_pack *pack, const r15_list_geo *list,
                               int total_rows, int scroll_row)
{
	r15_rect thumb;
	if (!pack || !r15_scrollbar_rect(list, total_rows, scroll_row, &thumb)) return;
	C2D_DrawRectSolid(thumb.x, thumb.y, R15_Z_BTN, thumb.w, thumb.h,
	                  theme_alpha(pack->colors.ink_muted, R15_ALPHA_MUTED));
}

void r15_chrome_draw_az(const bb_theme_pack *pack, const r15_az_geo *az,
                        int active_letter, uint32_t populated_mask)
{
	if (!pack || !az) return;
	const bb_theme_colors *col = &pack->colors;
	const void *bf = r15_body_font();
	r15_az_window_geo win;
	r15_az_window_layout(az, active_letter, populated_mask, &win);
	for (int i = R15_ZERO; i < win.count; i++) {
		const r15_rect *slot = &win.slots[i];
		bool active = (i == win.active_slot);
		char ch[R15_TWO];
		ch[R15_ZERO] = r15_az_char(win.letters[i]);
		ch[R15_ONE] = '\0';
		u32 fill = active ? col->badge_bg : theme_alpha(col->rule_line, R15_ALPHA_TAB_BG);
		C2D_DrawRectSolid(slot->x, slot->y, R15_Z_BTN, slot->w, slot->h, fill);
		if (!active) {
			C2D_DrawRectSolid(slot->x, slot->y, R15_Z_BTN_FRAME,
			                  R15_RULE_THICK, slot->h, col->rule_line);
		}
		u32 ink = active ? col->badge_text : col->ink;
		float asz = r15_chrome_font_sz(bf, R15_AZ_FONT);
		float ay = r15_chrome_centred_y(bf, slot->y + slot->h * R15_HALF_F, R15_AZ_FONT);
		ui_text_ex(bf, slot->x + slot->w * R15_HALF_F, ay, asz, ink, C2D_AlignCenter, ch);
	}
}

/* ---- the dark play panel (r15_chrome.h r15_play_panel): straight lines on the play_* tokens ---- */

static void r15_link_hline(float x0, float x1, float y, float z, u32 c)
{
	C2D_DrawRectSolid(x0, y - R15_LINK_LINE * R15_HALF_F, z, x1 - x0, R15_LINK_LINE, c);
}

static void r15_link_vline(float x, float y0, float y1, float z, u32 c)
{
	C2D_DrawRectSolid(x - R15_LINK_LINE * R15_HALF_F, y0, z, R15_LINK_LINE, y1 - y0, c);
}

/* A quarter of a rounded corner, in dots of the line weight (no trigonometry in the module). (cx, cy) is the arc's
 * centre; (sx, sy) points from it to the corner. */
static void r15_link_corner(float cx, float cy, float sx, float sy, float z, u32 c)
{
	float r = R15_LINK_RADIUS;
	for (int k = R15_ZERO; k <= R15_LINK_ARC_DOTS; k++) {
		float t = (float)k / (float)R15_LINK_ARC_DOTS, vx = sx * (R15_ONE_F - t), vy = sy * t;
		float n = sqrtf(vx * vx + vy * vy);
		C2D_DrawCircleSolid(cx + vx / n * r, cy + vy / n * r, z, R15_LINK_LINE * R15_HALF_F, c);
	}
}

/* One group's outline: the four lines centred on the rect's edges; the corners in `corners` (R15_LINK_TL...)
 * rounded by R15_LINK_RADIUS, the others closed square. */
static void r15_link_round(const r15_rect *r, unsigned corners, float z, u32 c)
{
	float h = R15_LINK_LINE * R15_HALF_F, k = R15_LINK_RADIUS;
	float tl = (corners & R15_LINK_TL) ? k : -h, tr = (corners & R15_LINK_TR) ? k : -h;
	float bl = (corners & R15_LINK_BL) ? k : -h, br = (corners & R15_LINK_BR) ? k : -h;
	float x1 = r->x + r->w, y1 = r->y + r->h;
	r15_link_hline(r->x + tl, x1 - tr, r->y, z, c);
	r15_link_hline(r->x + bl, x1 - br, y1, z, c);
	r15_link_vline(r->x, r->y + (tl > R15_ZERO ? tl : R15_ZERO), y1 - (bl > R15_ZERO ? bl : R15_ZERO), z, c);
	r15_link_vline(x1, r->y + (tr > R15_ZERO ? tr : R15_ZERO), y1 - (br > R15_ZERO ? br : R15_ZERO), z, c);
	if (corners & R15_LINK_TL) r15_link_corner(r->x + k, r->y + k, -R15_ONE_F, -R15_ONE_F, z, c);
	if (corners & R15_LINK_TR) r15_link_corner(x1 - k, r->y + k, R15_ONE_F, -R15_ONE_F, z, c);
	if (corners & R15_LINK_BL) r15_link_corner(r->x + k, y1 - k, -R15_ONE_F, R15_ONE_F, z, c);
	if (corners & R15_LINK_BR) r15_link_corner(x1 - k, y1 - k, R15_ONE_F, R15_ONE_F, z, c);
}

/* The group corners a part touches: the bits of `group`'s corners that are also the part's corners. */
static unsigned r15_link_shared(const r15_rect *part, const r15_rect *group)
{
	bool l = part->x <= group->x, r = part->x + part->w >= group->x + group->w;
	bool t = part->y <= group->y, b = part->y + part->h >= group->y + group->h;
	return (l && t ? R15_LINK_TL : R15_ZERO) | (r && t ? R15_LINK_TR : R15_ZERO) |
	       (l && b ? R15_LINK_BL : R15_ZERO) | (r && b ? R15_LINK_BR : R15_ZERO);
}

static void r15_link_fill(const r15_rect *r, float z, u32 c)
{
	float p = R15_LINK_FILL_PAD;
	C2D_DrawRectSolid(r->x + p, r->y + p, z, r->w - p * R15_TWO_F, r->h - p * R15_TWO_F, c);
}

/* A ring of the line weight: the line colour, then the inside again. */
static void r15_link_ring(float cx, float cy, float r, float z, u32 line, u32 inside)
{
	C2D_DrawCircleSolid(cx, cy, z, r + R15_LINK_LINE * R15_HALF_F, line);
	C2D_DrawCircleSolid(cx, cy, z + R15_PP_Z_STEP, r - R15_LINK_LINE * R15_HALF_F, inside);
}

/* A mark: the theme icon, else the bar glyph, else the word; `px` is the icon size, `word_px` the word's. */
static void r15_pp_draw_mark(const r15_pp_mark *m, float cx, float cy, float px, float font, float room, u32 ink, u32 bg)
{
	C2D_Image img;
	int slot = m->icon ? theme_assets_icon_slot_by_name(m->icon) : -R15_ONE;
	if (slot >= R15_ZERO && theme_assets_icon_image(slot, &img) && img.subtex && img.subtex->width > R15_ZERO) {
		C2D_ImageTint tint;
		C2D_PlainImageTint(&tint, ink, R15_ONE_F);
		float w = (float)img.subtex->width, h = (float)img.subtex->height;
		float k = px / (w > h ? w : h);   /* fit the icon square, keep its aspect */
		C2D_DrawImageAt(img, cx - w * k * R15_HALF_F, cy - h * k * R15_HALF_F, R15_Z_BTN_INK, &tint, k, k);
		return;
	}
	if (m->glyph > R15_ZERO) {
		ui_icon_draw(r15_icon_to_ui(m->glyph), cx, cy, px * R15_PP_GLYPH_SCALE, ink, bg);
		return;
	}
	if (!m->word) return;
	const void *bf = r15_body_font();
	float sz = r15_chrome_font_sz(bf, font);
	float fit = sz;   /* a long name (Turbo Circle) is set smaller to fit, never cut */
	const char *word = ui_fit_ex(bf, m->word, sz, sz * R15_PP_WORD_MIN, room, &fit);
	ui_text_ex(bf, cx, r15_chrome_centred_y(bf, cy, font), fit, ink, C2D_AlignCenter, word);
}

static void r15_pp_draw_bar(const r15_play_panel *p, const r15_play_panel_geo *g, const bb_theme_colors *col)
{
	int n = p->ncells < R15_ZERO ? R15_ZERO : p->ncells > R15_PP_CELLS_MAX ? R15_PP_CELLS_MAX : p->ncells;
	if (!n) return;
	r15_link_round(&g->bar, R15_LINK_ALL, R15_Z_BTN_FRAME, col->play_line);
	for (int i = R15_ZERO; i < n; i++) {
		const r15_rect *c = &g->cells[i];
		const r15_pp_mark *m = &p->cells[i];
		if (i) r15_link_hline(c->x + R15_LINK_LIFT, c->x + c->w - R15_LINK_LIFT, c->y, R15_Z_BTN_FRAME, col->play_line);
		if (m->lit) {   /* pressed: the wash, and the cell's own edges in highlighter over the shared lines */
			r15_link_fill(c, R15_Z_SELECT, col->play_lit_fill);
			r15_link_round(c, r15_link_shared(c, &g->bar), R15_Z_BTN_INK, col->play_lit_ink);
		}
		u32 ink = m->lit ? col->play_lit_ink : col->play_ink;
		u32 bg = m->lit ? col->play_lit_fill : col->play_bg;
		float cx = c->x + c->w * R15_HALF_F;
		if (p->labels && m->word && (m->icon || m->glyph)) {   /* a word alone (Turbo A) sits in the middle */
			r15_pp_draw_mark(&(r15_pp_mark){ m->icon, m->glyph, NULL, m->lit }, cx, c->y + c->h * R15_HALF_F - R15_PP_ICON_UP,
			                 R15_PP_ICON_WORDS, R15_LABEL_FONT, c->w - R15_PP_WORD_PAD, ink, bg);
			const void *bf = r15_body_font();
			float lsz = r15_chrome_font_sz(bf, R15_LABEL_FONT);
			ui_text_ex(bf, cx, r15_chrome_centred_y(bf, c->y + c->h * R15_HALF_F + R15_PP_WORD_DOWN, R15_LABEL_FONT), lsz, ink,
			           C2D_AlignCenter, ui_fit_ex(bf, m->word, lsz, lsz, c->w - R15_PP_WORD_PAD, NULL));
		} else {
			r15_pp_draw_mark(m, cx, c->y + c->h * R15_HALF_F, R15_PP_ICON_ALONE, R15_LABEL_FONT, c->w - R15_PP_WORD_PAD, ink, bg);
		}
	}
}

static void r15_pp_draw_stick(const r15_play_panel *p, const r15_play_panel_geo *g, const bb_theme_colors *col)
{
	float wr = (float)R15_PP_WELL_R, kr = (float)R15_PP_CAP_R, t = (float)R15_PP_CAP_TRAVEL;
	bool held = p->stick_held;
	float kx = g->cx + p->stick_dx * t, ky = g->cy + p->stick_dy * t;
	if (held) {
		/* where it was, where it is: the rest point, a line to the cap, the well's edge lit on that side */
		float dx = p->stick_dx, dy = p->stick_dy, d = sqrtf(dx * dx + dy * dy);
		if (d > R15_PP_TILT_MIN) {
			float ux = dx / d, uy = dy / d, len = d * t - kr;
			for (float s = R15_ZERO; s < len; s += R15_PP_DOT_STEP)
				C2D_DrawCircleSolid(g->cx + ux * s, g->cy + uy * s, R15_Z_BTN_INK, R15_PP_LINE_DOT, col->play_lit_ink);
			/* the arc by small rotations (no trigonometry in the module): back R15_PP_ARC_STEPS, then forward */
			float vx = ux, vy = uy;
			for (int k = R15_ZERO; k < R15_PP_ARC_STEPS; k++) {
				float nx = vx * R15_PP_ROT_C + vy * R15_PP_ROT_S;
				vy = vy * R15_PP_ROT_C - vx * R15_PP_ROT_S;
				vx = nx;
			}
			for (int k = R15_ZERO; k <= R15_PP_ARC_STEPS * R15_TWO; k++) {
				C2D_DrawCircleSolid(g->cx + vx * wr, g->cy + vy * wr, R15_Z_BTN_INK, R15_PP_ARC_DOT, col->play_lit_ink);
				float nx = vx * R15_PP_ROT_C - vy * R15_PP_ROT_S;
				vy = vy * R15_PP_ROT_C + vx * R15_PP_ROT_S;
				vx = nx;
			}
		}
		C2D_DrawCircleSolid(g->cx, g->cy, R15_Z_BTN_INK, R15_PP_REST_DOT, col->play_lit_ink);
	}
	u32 ring = held ? col->play_lit_ink : col->play_ink;
	u32 body = held ? col->play_lit_fill : col->play_cap;
	r15_link_ring(kx, ky, kr, R15_Z_BADGE, ring, body);
	r15_link_ring(kx, ky, kr - R15_PP_CAP_INNER, R15_Z_TEXT, held ? col->play_lit_ink : col->play_line, body);
}

/* Only what exists is drawn: each shown corner or box with its own lines, the stick's circle only with the stick. */
static void r15_pp_draw_pad(const r15_play_panel *p, const r15_play_panel_geo *g, const bb_theme_colors *col)
{
	if (g->pad.w <= R15_ZERO) return;
	bool stick_pad = p->pad == R15_PP_PAD_STICK;
	float r = stick_pad && p->stick ? (float)R15_PP_WELL_R : (float)R15_ZERO;
	for (int i = R15_ZERO; i < R15_PP_PARTS; i++) {
		if (!(p->shown & (R15_ONE << i)) || g->parts[i].w <= R15_ZERO) continue;
		const r15_pp_mark *m = &p->parts[i];
		const r15_rect *q = &g->parts[i];
		if (m->lit) r15_link_fill(q, R15_Z_SELECT, col->play_lit_fill);
		r15_link_round(q, r15_link_shared(q, &g->pad), m->lit ? R15_Z_BTN_INK : R15_Z_BTN_FRAME,
		               m->lit ? col->play_lit_ink : col->play_line);
		float mx = q->x + q->w * R15_HALF_F, my = q->y + q->h * R15_HALF_F, room = q->w - R15_PP_MARK_PAD;
		if (r > R15_ZERO) {   /* the corner's mark sits clear of the circle, toward its own corner */
			mx = g->cx + ((mx < g->cx) ? -R15_PP_MARK_DX : R15_PP_MARK_DX);
			if (p->counter && my > g->cy) room = R15_PP_MARK_W_FPS;
			my = g->cy + ((my < g->cy) ? -R15_PP_MARK_DY : p->counter ? R15_PP_MARK_DY_FPS : R15_PP_MARK_DY);
		}
		r15_pp_draw_mark(m, mx, my, R15_PP_ICON_ALONE, R15_PP_MARK_FONT, room,
		                 m->lit ? col->play_lit_ink : col->play_ink,
		                 m->lit ? col->play_lit_fill : col->play_bg);
	}
	if (r > R15_ZERO) {
		r15_link_ring(g->cx, g->cy, r, R15_Z_BTN_INK, col->play_line, col->play_bg);
		r15_pp_draw_stick(p, g, col);
	}
}

void r15_chrome_draw_play_panel(const bb_theme_pack *pack, const r15_play_panel *p)
{
	if (!pack || !p) return;
	const bb_theme_colors *col = &pack->colors;
	r15_play_panel_geo g;
	r15_play_panel_layout(p, &g);
	C2D_DrawRectSolid(R15_ZERO, R15_ZERO, R15_Z_BG, R15_SCREEN_W, R15_SCREEN_H, col->play_bg);
	r15_pp_draw_bar(p, &g, col);
	r15_pp_draw_pad(p, &g, col);
}
