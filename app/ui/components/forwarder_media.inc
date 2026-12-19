// Shared Home Menu forwarder preview, card and progress presentation (bb_forwarder_media_3ds.c).
static void draw_top_screen(void *ud)
{
	(void)ud;
	if (rt && rt->top_bg)
		rt->top_bg(rt->top_ud);
	else
		libui_draw_backdrop();

	if (!rt || !rt->has_preview || !rt->preview_tex_ok)
		return;

	float pw = (float)rt->preview_w, ph = (float)rt->preview_h;
	float max_w = rt->preview_guide ? UI_FW_PREVIEW_GUIDE_W : UI_FW_PREVIEW_BOX_MAX;
	float max_h = rt->preview_guide ? UI_FW_PREVIEW_GUIDE_H : UI_FW_PREVIEW_BOX_MAX;
	float scale = max_w / pw;
	if (ph * scale > max_h)
		scale = max_h / ph;
	float dw = pw * scale, dh = ph * scale;
	float dx = ((float)UI_TOP_SCREEN_WIDTH - dw) * UI_FW_PREVIEW_HALF;
	float dy = ((float)UI_SCREEN_HEIGHT - dh) * UI_FW_PREVIEW_HALF;

	const theme_t *th = theme();
	C2D_DrawRectSolid(dx - UI_FW_PREVIEW_MAT_PAD, dy - UI_FW_PREVIEW_MAT_PAD, UI_FW_PREVIEW_MAT_Z,
		dw + UI_FW_PREVIEW_MAT_DOUBLE, dh + UI_FW_PREVIEW_MAT_DOUBLE,
		theme_alpha(th->surface, UI_FW_PREVIEW_MAT_ALPHA));
	Tex3DS_SubTexture sub = {
		.width = (u16)rt->preview_w, .height = (u16)rt->preview_h,
		.left = UI_FW_PREVIEW_UV_ZERO, .top = UI_FW_PREVIEW_UV_ONE,
		.right = pw / UI_FW_PREVIEW_TEX_W, .bottom = UI_FW_PREVIEW_UV_ONE - ph / UI_FW_PREVIEW_TEX_H,
	};
	C2D_Image img = { .tex = &rt->preview_tex, .subtex = &sub };
	C2D_DrawImageAt(img, dx, dy, UI_FW_PREVIEW_IMG_Z, NULL, scale, scale);

	if (rt->preview_guide) {
		float side = (dw < dh ? dw : dh) * UI_FW_PREVIEW_GUIDE_RATIO;
		float gx = ((float)UI_TOP_SCREEN_WIDTH - side) * UI_FW_PREVIEW_HALF;
		float gy = ((float)UI_SCREEN_HEIGHT - side) * UI_FW_PREVIEW_HALF;
		u32 col = theme_alpha(th->light, UI_FW_PREVIEW_GUIDE_ALPHA);
		C2D_DrawRectSolid(gx, gy, UI_FW_PREVIEW_GUIDE_Z, side, UI_FW_PREVIEW_GUIDE_LINE, col);
		C2D_DrawRectSolid(gx, gy + side - UI_FW_PREVIEW_GUIDE_LINE, UI_FW_PREVIEW_GUIDE_Z, side, UI_FW_PREVIEW_GUIDE_LINE, col);
		C2D_DrawRectSolid(gx, gy, UI_FW_PREVIEW_GUIDE_Z, UI_FW_PREVIEW_GUIDE_LINE, side, col);
		C2D_DrawRectSolid(gx + side - UI_FW_PREVIEW_GUIDE_LINE, gy, UI_FW_PREVIEW_GUIDE_Z, UI_FW_PREVIEW_GUIDE_LINE, side, col);
	}
}

static void draw_bottom_screen(void *ud)
{
	const fw_card_draw_ctx *c = ud;
	r15_bar_card_draw_cb(&rt->list, c->title, c->eyebrow, c->notice,
	                     c->nrows, c->sel, fw_r15_row_cb, (void *)c, c->bar, c->nbar);
}

static void draw_progress_bottom(void *ud)
{
	const fw_prog_ctx *p = ud;
	r15_draw_progress_screen(p->title, p->message, UI_FW_PROGRESS_INDET, p->can_cancel);
}
