/* The overlay paints through its imported primitives with depth disabled. */
#ifndef R15_POPUP_RECT
#define R15_POPUP_RECT C2D_DrawRectSolid
#define R15_POPUP_ALPHA theme_alpha
#endif
static void r15_scr_outline(const r15_rect *r, float thick, float z, uint32_t color)
{
	R15_POPUP_RECT(r->x, r->y, z, r->w, thick, color);
	R15_POPUP_RECT(r->x, r->y + r->h - thick, z, r->w, thick, color);
	R15_POPUP_RECT(r->x, r->y, z, thick, r->h, color);
	R15_POPUP_RECT(r->x + r->w - thick, r->y, z, thick, r->h, color);
}

static inline void r15_popup_frame(const r15_rect *card,const bb_theme_colors *col)
{
	R15_POPUP_RECT((float)R15_ZERO, (float)R15_ZERO, R15_SCR_POPUP_Z_VEIL,
	                  (float)R15_SCREEN_W, (float)R15_SCREEN_H,
	                  R15_POPUP_ALPHA(col->frame_outer, R15_SCR_POPUP_ALPHA_VEIL));

	R15_POPUP_RECT(card->x + R15_SCR_POPUP_SHADOW_OFF,
	                  card->y + R15_SCR_POPUP_SHADOW_OFF,
	                  R15_SCR_POPUP_Z_SHADOW, card->w, card->h,
	                  R15_POPUP_ALPHA(col->frame_outer, R15_SCR_POPUP_ALPHA_SHAD));
	R15_POPUP_RECT(card->x, card->y, R15_SCR_POPUP_Z_CARD,
	                  card->w, card->h, col->surface);
	r15_scr_outline(card, R15_SCR_POPUP_BORDER_W, R15_SCR_POPUP_Z_BTN_FRAME,
	                col->btn_border ? col->btn_border : col->ink);
}
#undef R15_POPUP_RECT
#undef R15_POPUP_ALPHA
