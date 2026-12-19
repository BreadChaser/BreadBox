// Postcards on a corkboard: shared save slot presentation (postcards.h).
// Every metric is a UI_PC_* token (ui_style.h); every colour a theme role.

// The list looks draw the same cards flat: straight, upright writing, no stamps, postmarks, pins or flecks.
static bool pc_flat;
// The board: the page's content area, less its inset (the side bar stands left or right as the player set it).
static void pc_board(float *x, float *y, float *w, float *h)
{
	r15_frame_geo f;
	r15_frame_active(&f);
	*x = f.content.x + UI_PC_BOARD_INSET;
	*y = f.content.y + UI_PC_BOARD_INSET;
	*w = f.content.w - UI_PC_BOARD_INSET * UI_LOOK_TWO;
	*h = f.content.h - UI_PC_BOARD_INSET * UI_LOOK_TWO;
}

// Card i's centre, size and resting tilt on the board: the strip across the top, then 4 x 3 slots. Every system, every look.
static void pc_layout(const pc_view *v, int i, float *x, float *y, float *w, float *h, float *tilt)
{
	(void)v;
	float bx, by, bw, bh;
	pc_board(&bx, &by, &bw, &bh);
	const float ix = bx + UI_PC_BOARD_PAD, iw = bw - UI_PC_BOARD_PAD * UI_LOOK_TWO, top = by + UI_PC_BOARD_PAD;
	if (i == PC_CONTINUE) {
		*x = ix + iw / UI_LOOK_TWO;
		*y = top + UI_PC_STRIP_H / UI_LOOK_TWO;
		*w = iw;
		*h = UI_PC_STRIP_H;
		*tilt = UI_PC_STRAIGHT;
		return;
	}
	const float gy = top + UI_PC_STRIP_H + UI_PC_GAP;
	const int cw = (int)((iw - (UI_PC_COLS - UI_LOOK_ONE) * UI_PC_GAP) / UI_PC_COLS), ch = (int)((by + bh - UI_PC_BOARD_PAD - gy - (UI_PC_ROWS - UI_LOOK_ONE) * UI_PC_GAP) / UI_PC_ROWS);
	*tilt = (float)((i * UI_PC_TILT_MUL) % UI_PC_TILT_MOD - UI_PC_TILT_MID) * UI_PC_TILT_STEP;
	*x = ix + (i % UI_PC_COLS) * (cw + UI_PC_GAP) + (float)cw / UI_LOOK_TWO;
	*y = gy + (i / UI_PC_COLS) * (ch + UI_PC_GAP) + (float)ch / UI_LOOK_TWO;
	*w = cw;
	*h = ch;
}

// The strip across the top exists: a question while one is asked, the frame being saved, the Continue point (only when there is
// one), when available. One answer for drawing it, choosing it and tapping it: no strip, no card.
static bool pc_strip_shown(const pc_view *v) __attribute__((noinline));
static bool pc_strip_shown(const pc_view *v)
{
	return v->confirm_replace || v->confirm_delete || v->saving || (v->has_continue && v->card[PC_CONTINUE].used);
}

// The card under a point of the board (the sheet's own coordinates, its tilt undone), through the transform
// pc_card_draw uses (lift, scale, turn); the chosen card first, as it is drawn over its neighbours. -1: none.
static int pc_hit(const pc_view *v, float x, float y)
{
	for (int k = -UI_LOOK_ONE; k < PC_CARDS; k++) {
		int i = k < UI_LOOK_ZERO ? v->sel : k;
		if ((k >= UI_LOOK_ZERO && i == v->sel) || i < UI_LOOK_ZERO || (i == PC_CONTINUE && !pc_strip_shown(v)))
			continue;
		float cx, cy, w, h, tilt;
		pc_layout(v, i, &cx, &cy, &w, &h, &tilt);
		const float lift = v->card[i].lift, s = UI_LOOK_ONE + UI_PC_LIFT_SCALE * lift;
		const float rot = pc_flat ? UI_PC_STRAIGHT : tilt * (UI_LOOK_ONE - lift);
		const float dx = x - cx, dy = y - (cy - UI_PC_LIFT_Y * lift);
		const float lx = (dx * cosf(rot) + dy * sinf(rot)) / s, ly = (-dx * sinf(rot) + dy * cosf(rot)) / s;
		if (fabsf(lx) <= w / UI_LOOK_TWO && fabsf(ly) <= h / UI_LOOK_TWO)
			return i;
	}
	return -UI_LOOK_ONE;
}

// a picture fitted inside a box, centred; aspect from its own size, less `band` rows above and below it
static void pc_image_band(C3D_Tex *t, float tw, float th, float band, float x, float y, float bw, float bh, float z)
{
	if (!t || tw <= 0 || th <= band * 2)
		return;
	float ph = th - band * 2, s = fminf(bw / tw, bh / ph), w = tw * s, h = ph * s;
	Tex3DS_SubTexture sub = { (u16)tw, (u16)ph, 0.0f, 1.0f - band / t->height, tw / t->width,
		1.0f - (th - band) / t->height };
	C2D_Image img = { t, &sub };
	C2D_DrawImageAt(img, x + (bw - w) / 2, y + (bh - h) / 2, z, NULL, s, s);
}
static void pc_image(C3D_Tex *t, float tw, float th, float x, float y, float bw, float bh, float z)
{
	pc_image_band(t, tw, th, 0, x, y, bw, bh, z);
}

// handwriting: the body font, slanted, in ink. base is the baseline: the slant turns about it, so the writing
// stands where it is put (it used to turn about the cell's top, which moved the baseline left).
static void pc_hand(float x, float base, float size, u32 color, u32 align, const char *text)
{
	C3D_Mtx saved;
	C2D_ViewSave(&saved);
	C2D_ViewTranslate(x, base);
	C2D_ViewShear(pc_flat ? UI_PC_STRAIGHT : -UI_PC_HAND_SLANT, UI_PC_STRAIGHT);
	ui_text_ex(NULL, 0, UI_PAPER_TOP(0, size), size, color, align, text);
	C2D_ViewRestore(&saved);
}

static void pc_outline(float x, float y, float w, float h, float line, u32 c, float z)
{
	C2D_DrawRectSolid(x, y, z, w, line, c);
	C2D_DrawRectSolid(x, y + h - line, z, w, line, c);
	C2D_DrawRectSolid(x, y, z, line, h, c);
	C2D_DrawRectSolid(x + w - line, y, z, line, h, c);
}

// a postage stamp: perforated paper edge around a coloured field; the label at `size`, down to `min`, `side` in
// from the field's sides
static void pc_stamp_ex(const pc_palette *p, float x, float y, float w, float h, u32 field, const char *label, float size, float min, float side)
{
	if (pc_flat)
		return;
	C2D_DrawRectSolid(x, y, UI_PC_Z_STAMP, w, h, p->frame);
	for (float d = UI_PC_PERF_STEP / 2; d < w; d += UI_PC_PERF_STEP) {
		C2D_DrawCircleSolid(x + d, y, UI_PC_Z_PERF, UI_PC_PERF_R, p->paper);
		C2D_DrawCircleSolid(x + d, y + h, UI_PC_Z_PERF, UI_PC_PERF_R, p->paper);
	}
	for (float d = UI_PC_PERF_STEP / 2; d < h; d += UI_PC_PERF_STEP) {
		C2D_DrawCircleSolid(x, y + d, UI_PC_Z_PERF, UI_PC_PERF_R, p->paper);
		C2D_DrawCircleSolid(x + w, y + d, UI_PC_Z_PERF, UI_PC_PERF_R, p->paper);
	}
	C2D_DrawRectSolid(x + UI_PC_STAMP_INSET, y + UI_PC_STAMP_INSET, UI_PC_Z_FIELD, w - UI_PC_STAMP_INSET * 2, h - UI_PC_STAMP_INSET * 2, field);
	if (label) {   // on the field's foot, the same pad below and beside it; a long label ("CONTINUE") gets smaller
		const char *fit = ui_fit_ex(NULL, label, size, min, w - (UI_PC_STAMP_INSET + side) * 2, &size);
		ui_text_ex(NULL, x + w / 2, UI_PAPER_TOP(y + h - UI_PC_STAMP_INSET - UI_PC_STAMP_PAD, size), size, p->frame, C2D_AlignCenter, fit);
	}
}
static void pc_stamp(const pc_palette *p, float x, float y, float w, float h, u32 field, const char *label)
{
	pc_stamp_ex(p, x, y, w, h, field, label, UI_FONT_CONTEXT, UI_PC_STAMP_LABEL_MIN, UI_PC_STAMP_PAD);
}

// the postmark's double ring and the wavy cancel lines to its right
static void pc_postmark_rings(const pc_palette *p, float x, float y, float r)
{
	if (pc_flat)
		return;
	for (int k = 0; k < 2; k++) {
		float rr = r - k * UI_PC_MARK_GAP;
		for (int i = 0; i < UI_PC_MARK_SEGS; i++) {
			float a0 = i * UI_PC_TAU / UI_PC_MARK_SEGS, a1 = (i + 1) * UI_PC_TAU / UI_PC_MARK_SEGS;
			C2D_DrawLine(x + cosf(a0) * rr, y + sinf(a0) * rr, p->mark, x + cosf(a1) * rr, y + sinf(a1) * rr, p->mark, UI_PC_MARK_LINE, UI_PC_Z_MARK);
		}
	}
	for (int k = 0; k < UI_PC_WAVES; k++)
		for (int i = 0; i < UI_PC_WAVE_SEGS; i++) {
			float x0 = x + r + UI_PC_WAVE_GAP + i * UI_PC_WAVE_DX, y0 = y - UI_PC_WAVE_SPAN + k * UI_PC_WAVE_DY;
			C2D_DrawLine(x0, y0 + sinf(i * UI_PC_WAVE_FREQ) * UI_PC_WAVE_AMP, p->mark,
				x0 + UI_PC_WAVE_DX, y0 + sinf((i + 1) * UI_PC_WAVE_FREQ) * UI_PC_WAVE_AMP, p->mark, UI_PC_MARK_LINE, UI_PC_Z_MARK);
		}
}
// the postmark: the rings with the date over the time in them
static void pc_postmark(const pc_palette *p, float x, float y, float r, u32 saved)
{
	if (pc_flat)
		return;
	pc_postmark_rings(p, x, y, r);
	char day[16], hm[16];
	time_t tt = saved;
	struct tm *tm = gmtime(&tt);   // the 3DS clock is local time already
	if (!tm)
		return;
	strftime(day, sizeof(day), "%b %d", tm);
	strftime(hm, sizeof(hm), "%H:%M", tm);
	for (char *c = day; *c; c++)
		if (*c >= 'a' && *c <= 'z')
			*c -= 'a' - 'A';
	// the date over the time, centred in the ring; each fitted to the inner ring's chord at its outer edge
	float cap = UI_PC_MARK_TEXT * UI_FONT_CAP, half = UI_PC_MARK_TEXT_GAP / 2.0f;
	float inner = r - UI_PC_MARK_GAP - UI_PC_MARK_LINE, edge = half + cap;
	float room = 2 * sqrtf(inner * inner - edge * edge) - 2;
	ui_text_ex(NULL, x, UI_PAPER_TOP(y - half, UI_PC_MARK_TEXT), UI_PC_MARK_TEXT, p->mark, C2D_AlignCenter, ui_fit(day, UI_PC_MARK_TEXT, room));
	ui_text_ex(NULL, x, UI_PAPER_TOP(y + edge, UI_PC_MARK_TEXT), UI_PC_MARK_TEXT, p->mark, C2D_AlignCenter, ui_fit(hm, UI_PC_MARK_TEXT, room));
}

static const pc_card *pc_shown(const pc_view *v)
{
	const pc_card *c = &v->card[v->sel];
	return !c->used && v->saving && v->sel != PC_CONTINUE && v->now.tex ? &v->now : c;
}

// ---------------------------------------------------------------- top screen: the chosen card, large
void postcards_top(void *view)
{
	const pc_view *v = view;
	pc_palette p;
	pc_palette_get(&p);
	pc_flat = !theme_is_room();
	C2D_DrawRectangle(0, 0, UI_PC_Z_BACK, UI_TOP_SCREEN_WIDTH, UI_SCREEN_HEIGHT, p.wall, p.wall, p.wall_low, p.wall_low);
	const pc_card *c = &v->card[v->sel], *pic = pc_shown(v);
	bool cont = v->sel == PC_CONTINUE;
	float dx = ui_depth(-UI_PC_TOP_DEPTH);
	C3D_Mtx saved;
	C2D_ViewSave(&saved);
	C2D_ViewTranslate(200 + dx, UI_PC_TOP_CY);
	C2D_ViewRotate(pc_flat ? UI_PC_STRAIGHT : -UI_PC_TOP_TILT);
	C2D_ViewTranslate(-UI_PC_TOP_W / 2, -UI_PC_TOP_H / 2);
	C2D_DrawRectSolid(UI_PC_SHADOW_X, UI_PC_SHADOW_Y, UI_PC_Z_SHADOW, UI_PC_TOP_W, UI_PC_TOP_H, theme_alpha(p.shade, UI_PC_SHADOW_ALPHA));
	C2D_DrawRectangle(0, 0, UI_PC_Z_PAPER, UI_PC_TOP_W, UI_PC_TOP_H, p.paper, p.paper, p.edge, p.paper);
	// the picture in its white border
	C2D_DrawRectSolid(UI_PC_TOP_PIC_X - UI_PC_TOP_BORDER, UI_PC_TOP_PIC_Y - UI_PC_TOP_BORDER, UI_PC_Z_BORDER,
		UI_PC_TOP_PIC_W + UI_PC_TOP_BORDER * 2, UI_PC_TOP_PIC_H + UI_PC_TOP_BORDER * 2, p.frame);
	if (pic->used || pic == &v->now) {
		C2D_DrawRectSolid(UI_PC_TOP_PIC_X, UI_PC_TOP_PIC_Y, UI_PC_Z_INK, UI_PC_TOP_PIC_W, UI_PC_TOP_PIC_H, p.ink);
		bool big = v->big_ok && v->big_of == (pic == &v->now ? PC_CARDS : v->sel);
		if (big)
			pc_image((C3D_Tex *)&v->big, v->big_w, v->big_h, UI_PC_TOP_PIC_X, UI_PC_TOP_PIC_Y, UI_PC_TOP_PIC_W, UI_PC_TOP_PIC_H, UI_PC_Z_PIC);
		else if (pic->tex)
			pc_image(pic->tex, pic->tw, pic->th, UI_PC_TOP_PIC_X, UI_PC_TOP_PIC_Y, UI_PC_TOP_PIC_W, UI_PC_TOP_PIC_H, UI_PC_Z_PIC);
		else
			ui_text_ex(NULL, UI_PC_TOP_PIC_X + UI_PC_TOP_PIC_W / 2, UI_TEXT_CENTRED_TOP(UI_PC_TOP_PIC_Y + UI_PC_TOP_PIC_H / 2, UI_FONT_BODY),
				UI_FONT_BODY, p.light, C2D_AlignCenter, "No picture");
	} else {
		C2D_DrawRectSolid(UI_PC_TOP_PIC_X, UI_PC_TOP_PIC_Y, UI_PC_Z_INK, UI_PC_TOP_PIC_W, UI_PC_TOP_PIC_H, p.edge);
		pc_hand(UI_PC_TOP_PIC_X + UI_PC_TOP_PIC_W / 2, UI_PC_TOP_PIC_Y + (UI_PC_TOP_PIC_H + UI_PC_HAND_BIG * UI_FONT_CAP) / 2,
			UI_PC_HAND_BIG, p.soft, C2D_AlignCenter, cont ? "Nothing to continue yet" : "A blank card");
	}
	// stamp, postmark, the writing
	pc_stamp(&p, UI_PC_TOP_STAMP_X, UI_PC_TOP_STAMP_Y, UI_PC_TOP_STAMP_W, UI_PC_TOP_STAMP_H, cont ? p.cont : p.stamp, cont ? "CONTINUE" : v->stamp);
	if (c->used && c->saved)
		pc_postmark(&p, UI_PC_TOP_MARK_X, UI_PC_TOP_MARK_Y, UI_PC_TOP_MARK_R, c->saved);
	for (int i = 0; !pc_flat && i < UI_PC_TOP_RULES; i++)
		C2D_DrawRectSolid(UI_PC_TOP_TEXT_X, UI_PC_TOP_RULE_Y + i * UI_PC_TOP_RULE_DY, UI_PC_Z_INK, UI_PC_TOP_TEXT_W, 1, theme_alpha(p.soft, UI_PC_RULE_ALPHA));
	char line[96];
	if (v->backups)
  snprintf(line, sizeof(line), "%s", v->stamp);
 else if (cont)
		snprintf(line, sizeof(line), "Continue");
	else
		snprintf(line, sizeof(line), UI_PC_NAME_BIG, v->sel + UI_LOOK_ONE);
	float title_size;
 const char *title = ui_fit_ex(NULL, line, UI_PC_HAND_BIG, UI_FONT_CONTEXT,
  UI_PC_TOP_TEXT_W - UI_PC_SLANT_ROOM, &title_size);
 pc_hand(UI_PC_TOP_TEXT_X, UI_PC_TOP_RULE_Y, title_size, cont ? p.cont : p.ink, UI_LOOK_ZERO, title);   // on the first ruled line, within the rules
	// no play time and no game name (the save's own game): nothing without a purpose
	// printed footer
	char when[40];
	time_t tt = c->saved;
	struct tm *tm = c->saved ? gmtime(&tt) : NULL;
	if (tm)
		strftime(when, sizeof(when), "%b %d %Y, %H:%M", tm);
	if (v->backups)
  snprintf(line, sizeof(line), "%s", v->game);
 else if (cont) {
		if (c->used && tm)
			snprintf(line, sizeof(line), "Where you left off: %s", when);
		else
			line[0] = 0;
	} else {
		const char *format = !c->used ? (v->saving ? UI_PC_NAME_NEW : UI_PC_NAME "  -  empty")
		                     : tm ? UI_PC_NAME "  -  %s" : UI_PC_NAME;
		snprintf(line, sizeof(line), format, v->sel + UI_LOOK_ONE, when);
	}
	const char *notice = v->notice_t > UI_LOOK_ZERO ? v->notice : NULL;
 if (!notice && !v->saving && !v->backups) {
  int i = UI_LOOK_ZERO;
  while (i < PC_SLOTS && !v->card[i].used) i++;
  if (i == PC_SLOTS) notice = UI_PC_EMPTY_BOARD;
 }
 bool has_notice = notice != NULL;
	if (line[0] && !has_notice)
		ui_text_ex(NULL, UI_PC_TOP_PIC_X, UI_PAPER_TOP(UI_PC_TOP_FOOT_BASE, UI_FONT_VALUE), UI_FONT_VALUE, p.soft, 0,
			ui_fit(line, UI_FONT_VALUE, UI_PC_TOP_FOOT_W));
	C2D_ViewRestore(&saved);
	if (has_notice)
		ui_help_panel(UI_PC_TOP_NOTICE_Y, NULL, NULL, notice);
}

// ---------------------------------------------------------------- bottom screen: the board
// The pin a card hangs by (the Room's cork only).
static void pc_pin(const pc_palette *p, float x, float y, u32 color, int alpha)
{
	if (!pc_flat)
		C2D_DrawCircleSolid(x, y, UI_PC_Z_PIN, UI_PC_PIN_R, theme_alpha(color, alpha));
}

// The chosen card: a glow and a bright edge round it (the card's own frame, in its own transform).
static void pc_chosen(const pc_palette *p, float w, float h, int alpha)
{
	C2D_DrawRectSolid(-UI_PC_GLOW, -UI_PC_GLOW, UI_PC_Z_GLOW, w + UI_PC_GLOW * UI_LOOK_TWO, h + UI_PC_GLOW * UI_LOOK_TWO, p->glow);
	pc_outline(-UI_PC_GLOW, -UI_PC_GLOW, w + UI_PC_GLOW * UI_LOOK_TWO, h + UI_PC_GLOW * UI_LOOK_TWO, UI_PC_SEL_LINE, theme_alpha(p->light, alpha), UI_PC_Z_GLOW + UI_Z_STEP);
}

// The strip's content (card PC_CONTINUE): a question while one is asked (Save over / Toss), else the frame being saved
// ("Now"), the Continue point (loading; the system's Continue card). NULL: bare cork.
static const char *pc_strip_text(const pc_view *v, const pc_card **pic)
{
	*pic = v->saving ? &v->now : &v->card[PC_CONTINUE];
	if (!pc_strip_shown(v))
		return NULL;
	if (v->confirm_replace || v->confirm_delete)
		return *pic = NULL, "";
	return v->saving ? "Now" : "Continue";
}

// One card of the board; card PC_CONTINUE is the strip across the top.
static void pc_card_draw(const pc_view *v, const pc_palette *p, int i)
{
	const bool strip = i == PC_CONTINUE, ask = v->confirm_replace || v->confirm_delete;
	const pc_card *c = &v->card[i], *pic = c;
	const char *text = strip ? pc_strip_text(v, &pic) : NULL;
	if (strip && !text)
		return;
	const bool used = strip || c->used, tex = pic && pic->tex && (strip ? v->saving || pic->used : pic->used);
	float x, y, w, h, tilt;
	pc_layout(v, i, &x, &y, &w, &h, &tilt);
	bool sel = i == v->sel && !(strip && ask);
	float lift = c->lift, s = UI_LOOK_ONE + UI_PC_LIFT_SCALE * lift, a = UI_LOOK_ONE;
	float rot = pc_flat ? UI_PC_STRAIGHT : tilt * (UI_LOOK_ONE - lift);
	if (v->anim == PC_ANIM_TOSS && v->anim_card == i) {
		float t = ui_motion_ease(v->anim_t);
		x += t * UI_PC_TOSS_DX;
		y += t * t * UI_PC_TOSS_DY;
		rot += t * UI_PC_TOSS_SPIN;
		a = UI_LOOK_ONE - t;
	}
	int alpha = (int)(a * UI_ALPHA_OPAQUE);
	C3D_Mtx saved;
	C2D_ViewSave(&saved);
	C2D_ViewTranslate(x, y - UI_PC_LIFT_Y * lift);
	C2D_ViewRotate(rot);
	C2D_ViewScale(s, s);
	C2D_ViewTranslate(-w / UI_LOOK_TWO, -h / UI_LOOK_TWO);
	if (sel) {
		pc_chosen(p, w, h, alpha);
		if (pc_flat)   // the list looks' edge bar
			C2D_DrawRectSolid(-UI_PC_GLOW, -UI_PC_GLOW, UI_PC_Z_GLOW + UI_Z_STEP, UI_LOOK_FOCUS_EDGE, h + UI_PC_GLOW * UI_LOOK_TWO, look_style()->row_edge);
	}
	C2D_DrawRectSolid(UI_PC_CARD_SHADOW_X, UI_PC_CARD_SHADOW_Y + UI_PC_LIFT_Y * lift, UI_PC_Z_SHADOW, w, h,
		theme_alpha(p->shade, alpha * UI_PC_SHADOW_ALPHA / UI_ALPHA_OPAQUE));
	if (used) {
		u32 paper = theme_alpha(p->paper, alpha);
		C2D_DrawRectangle(UI_LOOK_ZERO, UI_LOOK_ZERO, UI_PC_Z_PAPER, w, h, paper, paper, theme_alpha(p->edge, alpha), paper);
	} else   // an empty place: a faint outline where a card would go
		pc_outline(UI_LOOK_ZERO, UI_LOOK_ZERO, w, h, UI_LOOK_ONE, theme_alpha(p->edge, alpha * UI_PC_EMPTY_ALPHA / UI_ALPHA_OPAQUE), UI_PC_Z_INK);
	const float pw = strip ? UI_PC_STRIP_PIC_W : w - UI_PC_INSET * UI_LOOK_TWO, ph = strip ? h - UI_PC_INSET * UI_LOOK_TWO : h - UI_PC_INSET - UI_PC_CAPTION;
	if (tex)
		pc_image(pic->tex, pic->tw, pic->th, UI_PC_INSET, UI_PC_INSET, pw, ph, UI_PC_Z_PIC);
	else if (used && !strip)
		C2D_DrawRectSolid(UI_PC_INSET, UI_PC_INSET, UI_PC_Z_INK, pw, ph, theme_alpha(p->edge, alpha));
	const float hand = UI_PC_HAND_TINY, base = strip ? (h + hand * UI_FONT_CAP) / UI_LOOK_TWO : h - UI_PC_CAPTION_PAD;   // the caption on its baseline, within the card
	const float tx = strip ? (tex ? UI_PC_STRIP_TEXT_X : UI_PC_CONT_EDGE + UI_PC_INSET * UI_LOOK_TWO) : UI_PC_CAPTION_X;
	u32 caption = theme_alpha(strip && ask ? p->cont : used ? p->ink : p->light, alpha);   // the shared text colour; only a question is red   // a bare place's number stands out of the cork
	char n[UI_PC_ASK_CHARS * UI_LOOK_TWO];
	if (!strip)
		snprintf(n, sizeof(n), "%d", i + UI_LOOK_ONE);
	else if (ask)
		snprintf(n, sizeof(n), v->confirm_replace ? "Save over postcard %d?\nPress A again" : "Toss postcard %d?\nPress X again", v->sel + UI_LOOK_ONE);
	else
		snprintf(n, sizeof(n), "%s", text);
	char *line = n, *next = strchr(n, '\n');   // a question stands whole on two lines of the strip
	if (next)
		*next++ = 0;
	for (float at = strip && next ? base - UI_PC_STRIP_LINE / UI_PC_HALF : base; line; line = next, next = NULL, at += UI_PC_STRIP_LINE) {
		const char *label = ui_fit(line, hand, w - tx - UI_PC_CAPTION_PAD - UI_PC_SLANT_ROOM);
		if (pc_flat)
			pc_hand(tx, at, hand, caption, UI_LOOK_ZERO, label);
		else {
			if (sel && !strip)
				ui_mark_row(tx, tx + ui_text_width(NULL, hand, label), at, i, ui_mark_progress_from_lift(lift), a, UI_PC_Z_MARK);
			ui_text_ex(NULL, tx, UI_PAPER_TOP(at, hand), hand, caption, UI_LOOK_ZERO, label);
		}
	}
	// the stamp a save leaves: drops in from above
	if (v->anim == PC_ANIM_STAMP && v->anim_card == i) {
		float t = ui_motion_ease(v->anim_t), k = UI_LOOK_ONE + (UI_LOOK_ONE - t) * UI_PC_STAMP_DROP;
		C3D_Mtx inner;
		C2D_ViewSave(&inner);
		C2D_ViewTranslate(w / UI_LOOK_TWO, h / UI_LOOK_TWO);
		C2D_ViewRotate(-UI_PC_STAMP_TILT);
		C2D_ViewScale(k, k);
		u32 ink = theme_alpha(p->cont, (int)(t * UI_ALPHA_OPAQUE));
		pc_outline(-UI_PC_SAVED_W / UI_LOOK_TWO, -UI_PC_SAVED_H / UI_LOOK_TWO, UI_PC_SAVED_W, UI_PC_SAVED_H, UI_PC_SAVED_LINE, ink, UI_PC_Z_SAVED);
		ui_text_ex(NULL, UI_LOOK_ZERO, UI_TEXT_CENTRED_TOP(UI_LOOK_ZERO, UI_FONT_SMALL), UI_FONT_SMALL, ink, C2D_AlignCenter, "SAVED");
		C2D_ViewRestore(&inner);
	}
	C2D_ViewRestore(&saved);
	if (used)
		pc_pin(p, x, y - h * s / UI_LOOK_TWO + UI_PC_PIN_DOWN - UI_PC_LIFT_Y * lift, strip ? p->cont : p->pin[i & UI_PC_PIN_MASK], alpha);
}

// The cork board (Room: its cork and wood; the list looks: their surface and edge) under every card.
static void pc_cork(const pc_palette *p)
{
	float x, y, w, h;
	if (!pc_flat)
		return;   // the Room: the whole screen is cork (pc_side_draw)
	pc_board(&x, &y, &w, &h);
	C2D_DrawRectSolid(x, y, UI_PC_Z_FRAME, w, h, p->board);
	C2D_DrawRectangle(x + UI_PC_FRAME, y + UI_PC_FRAME, UI_PC_Z_CORK, w - UI_PC_FRAME * UI_LOOK_TWO, h - UI_PC_FRAME * UI_LOOK_TWO,
		p->cork, p->cork, p->cork, theme_alpha(p->shade, UI_PC_CORK_SHADE));
}

static void postcards_board_art(void *view)
{
	const pc_view *v = view;
	pc_palette p;
	pc_palette_get(&p);
	pc_cork(&p);
	// the cards; the chosen one last, above its neighbours
	for (int i = -UI_LOOK_ONE; i < PC_SLOTS; i++)
		if ((i < UI_LOOK_ZERO ? PC_CONTINUE : i) != v->sel)
			pc_card_draw(v, &p, i < UI_LOOK_ZERO ? PC_CONTINUE : i);
	pc_card_draw(v, &p, v->sel);
}

// The shared rail draws only its ink on these tags. The cork is the entire page.
static void pc_side_draw(const pc_view *v, const pc_palette *p)
{
	r15_frame_geo f;
	r15_frame_active(&f);
	C2D_DrawRectSolid(UI_LOOK_ZERO, UI_LOOK_ZERO, UI_PC_Z_BACKDROP, UI_BOTTOM_SCREEN_WIDTH, UI_SCREEN_HEIGHT, p->board);   // the frame, round the whole screen
	C2D_DrawRectangle(UI_PC_FRAME, UI_PC_FRAME, UI_PC_Z_BACKDROP + UI_Z_STEP, UI_BOTTOM_SCREEN_WIDTH - UI_PC_FRAME * UI_LOOK_TWO,
		UI_SCREEN_HEIGHT - UI_PC_FRAME * UI_LOOK_TWO, p->cork, p->cork, p->cork, theme_alpha(p->shade, UI_PC_CORK_SHADE));
	const int n = v->nbar - UI_LOOK_ONE;
	const int slots = v->nbar > R15_RAIL_SLOTS_STANDARD ? R15_RAIL_SLOTS_COMPACT : R15_RAIL_SLOTS_STANDARD;
	const u32 lit = theme_pack_active() ? theme_pack_active()->colors.btn_fill_active : p->mark;   // the shared highlighter
	for (int k = UI_LOOK_ZERO; k <= n; k++) {
		const int at = k < n ? k : slots - UI_LOOK_ONE;
		const r15_rect tag = r15_tag_rect(f.rail, slots, at);
		const float w = tag.w, h = tag.h, x = tag.x + w / UI_LOOK_TWO, y = tag.y + h / UI_LOOK_TWO;
		C3D_Mtx saved;
		C2D_ViewSave(&saved);
		C2D_ViewTranslate(x, y);
		C2D_ViewRotate((float)((at * UI_PC_TAG_MUL) % UI_PC_TAG_MOD - UI_PC_TAG_MID) * UI_PC_TAG_TILT);
		C2D_ViewTranslate(-w / UI_LOOK_TWO, -h / UI_LOOK_TWO);
		C2D_DrawRectSolid(UI_LOOK_ONE, UI_LOOK_ONE, UI_PC_Z_SIDE, w, h, theme_alpha(p->shade, UI_PC_SHADOW_ALPHA));
		const float cut = UI_PC_TAG_CUT, z = UI_PC_Z_TAG;   // a luggage tag: its top left corner cut, where the pin goes
		C2D_DrawRectSolid(UI_LOOK_ZERO, cut, z, w, h - cut, p->paper);
		C2D_DrawRectSolid(cut, UI_LOOK_ZERO, z, w - cut, cut, p->paper);
		C2D_DrawTriangle(UI_LOOK_ZERO, cut, p->paper, cut, cut, p->paper, cut, UI_LOOK_ZERO, p->paper, z);
		C2D_DrawRectSolid(UI_LOOK_ZERO, h - UI_LOOK_ONE, z, w, UI_LOOK_ONE, p->edge);   // the card's lower edge
		if (v->bar[k < n ? k + UI_LOOK_ONE : UI_LOOK_ZERO].on & R15_BAR_ON)   // pressed or chosen: the highlighter on the tag itself
			C2D_DrawRectSolid(UI_PC_TAG_HL_PAD, UI_PC_TAG_HL_PAD, UI_PC_Z_TAG_HL, w - UI_PC_TAG_HL_PAD * UI_LOOK_TWO, h - UI_PC_TAG_HL_PAD * UI_LOOK_TWO, lit);
		C2D_ViewRestore(&saved);
		pc_pin(p, x - w / UI_LOOK_TWO + UI_PC_TAG_PIN, y - h / UI_LOOK_TWO + UI_PC_TAG_PIN, p->pin[at & UI_PC_PIN_MASK], UI_ALPHA_OPAQUE);
	}
}

static void pc_frame(const pc_view *v, pc_palette p)
{
	pc_flat = !theme_is_room();
	if (pc_flat)
		r15_bar_card_draw(NULL, "", NULL, NULL, NULL, UI_LOOK_ZERO, -UI_LOOK_ONE, v->bar, v->nbar);
	else {
		pc_side_draw(v, &p);
		r15_tag_bar_draw(v->bar, v->nbar);
	}
}

int backup_paper(pc_view *v, pc_palette *p)
{
 pc_palette_get(p);
 pc_frame(v,*p);
 r15_frame_geo f;
 r15_frame_active(&f);
 int x=f.content.x+(f.content.w-UI_PC_SHEET_W)/UI_LOOK_TWO;
 C2D_DrawRectSolid(x+UI_LOOK_TWO,UI_PC_SHEET_Y+UI_LOOK_TWO,UI_PC_Z_SHADOW,UI_PC_SHEET_W,UI_PC_SHEET_H,p->shade);
 C2D_DrawRectSolid(x,UI_PC_SHEET_Y,UI_PC_Z_PAPER,UI_PC_SHEET_W,UI_PC_SHEET_H,p->paper);
 pc_pin(p,x+UI_PC_SHEET_W/UI_LOOK_TWO,UI_PC_SHEET_Y+UI_PC_TAG_PIN,p->pin[UI_LOOK_ZERO],UI_ALPHA_OPAQUE);
 if(theme_pack_active())p->glow=theme_pack_active()->colors.btn_fill_active;
 return x;
}

void postcards_bottom(void *view)
{
 pc_palette p;
 pc_palette_get(&p);
 ui_trace_postcards(view,pc_layout);
 pc_frame(view,p);
 postcards_board_art(view);
}

// ---------------------------------------------------------------- the Continue postcard (postcards.h pc_continue)
static u32 pc_mix(u32 a, u32 b, int t)   // a to b by t/255, every channel
{
	u32 out = 0;
	for (int sh = 0; sh < 32; sh += 8) {
		int ca = (int)((a >> sh) & 255), cb = (int)((b >> sh) & 255);
		out |= (u32)(ca + (cb - ca) * t / 255) << sh;
	}
	return out;
}

// "Left off Nov 9, 18:30" (no leading zero on the day); empty when the time is unknown
static void pc_left_off(u32 saved, char *out, size_t cap)
{
	time_t tt = saved;
	struct tm *tm = saved ? gmtime(&tt) : NULL;   // the 3DS clock is local time already
	char month[8];
	out[0] = 0;
	if (tm && strftime(month, sizeof(month), "%b", tm))
		snprintf(out, cap, "Left off %s %d, %02d:%02d", month, tm->tm_mday, tm->tm_hour, tm->tm_min);
}

// the ruled line a printed line stands on
static void pc_rule(const pc_palette *p, float x, float base, float w)
{
	if (pc_flat)
		return;   // the list themes: no ruled paper (the name never sits on a line)
	C2D_DrawRectSolid(x, base, UI_PC_Z_INK, w, 1, theme_alpha(p->soft, UI_PC_RULE_ALPHA));
}

static void pc_continue_room_art(void *ud)
{
 const pc_continue *c=ud;
 pc_palette p;
 pc_palette_get(&p);
 const float x=UI_CARD_TEXT_X,right=UI_CARD_X+UI_CARD_W-UI_CARD_RIGHT,w=right-x;
 const float first=UI_ROOM_CARD_RULE_Y+UI_CARD_ROW;
 if(c->empty) {
  ui_text_ex(NULL,x,UI_PAPER_TOP(first,UI_CARD_ROW_SIZE),UI_CARD_ROW_SIZE,p.ink,UI_LOOK_ZERO,"Nothing to continue");
  return;
 }
 ui_fit_line name[UI_PC_CC_NAME_LINES],foot[UI_PC_ROOM_ALERT_LINES];
 float name_size=UI_CARD_ROW_SIZE,foot_size=UI_CARD_ROW_SIZE;
 int names=ui_fit_lines(NULL,c->name,name_size,name_size,w,UI_PC_CC_NAME_LINES,name,&name_size);
 int feet;
 if(c->alert && *c->alert)
  feet=ui_fit_lines(NULL,c->alert,foot_size,foot_size,w,UI_PC_ROOM_ALERT_LINES,foot,&foot_size);
 else {
  pc_left_off(c->saved,*foot,sizeof(*foot));
  feet=**foot!=UI_LOOK_ZERO;
 }
 const int photo_rows=UI_ROOM_CARD_ROWS-names-feet;
 const float y=UI_ROOM_CARD_ROWS_Y,h=photo_rows*UI_CARD_ROW-UI_CARD_FOOT_MARGIN;
 const float aspect=c->tex && c->th>c->band*UI_LOOK_TWO?c->tw/(c->th-UI_LOOK_TWO*c->band):UI_PC_CC_ASPECT;
 const float picture_w=fminf(h*aspect,w-UI_CARD_RIGHT-UI_PC_CC_STAMP_W);
 C2D_DrawRectSolid(x,y,UI_PC_Z_BORDER,picture_w,h,p.frame);
 pc_image_band(c->tex,c->tw,c->th,c->band,x+UI_PC_CC_FRAME,y+UI_PC_CC_FRAME,
               picture_w-UI_PC_ROOM_FRAME_EDGES,h-UI_PC_ROOM_FRAME_EDGES,UI_PC_Z_PIC);
 pc_stamp_ex(&p,right-UI_PC_CC_STAMP_W,y,UI_PC_CC_STAMP_W,fminf(UI_PC_CC_STAMP_H,photo_rows*UI_CARD_ROW),p.pin[2],c->stamp,
             UI_TEXT_FLOOR,UI_TEXT_FLOOR,UI_PC_CC_STAMP_SIDE);
 const float base=first+photo_rows*UI_CARD_ROW;
 for(int i=UI_LOOK_ZERO;i<names;i++)
  ui_text_ex(NULL,x,UI_PAPER_TOP(base+i*UI_CARD_ROW,name_size),name_size,p.ink,UI_LOOK_ZERO,name[i]);
 for(int i=UI_LOOK_ZERO;i<feet;i++)
  ui_text_ex(NULL,x,UI_PAPER_TOP(base+(names+i)*UI_CARD_ROW,foot_size),foot_size,
              c->alert?p.cont:p.soft,UI_LOOK_ZERO,foot[i]);
}

void pc_continue_card(const pc_continue *c)
{
	if(theme_is_room()) {
	 pc_flat=false;
	 ui_room_card_art(c->question?"Continue?":"Continue",pc_continue_room_art,(void *)c);
	 return;
	}
	pc_palette p;
	pc_palette_get(&p);
	pc_flat = true;   // the list looks: a straight card on the desk's colour (the Room draws its card above)
	shelf_scene_desk();
	C3D_Mtx saved;
	C2D_ViewSave(&saved);
	const float w = UI_PC_CC_W, h = UI_PC_CC_H;
	C2D_ViewTranslate(UI_PC_CC_X, UI_PC_CC_Y);
	C2D_DrawRectSolid(UI_PC_SHADOW_X, UI_PC_SHADOW_Y, UI_PC_Z_SHADOW, w, h, theme_alpha(p.shade, UI_PC_SHADOW_ALPHA));
	u32 mid = pc_mix(p.paper, p.edge, UI_PC_CC_PAPER_MID);
	C2D_DrawRectangle(0, 0, UI_PC_Z_PAPER, w, h, p.paper, mid, mid, p.edge);
	const float sx = w - UI_PC_CC_PAD - UI_PC_CC_STAMP_W;
	if (c->empty) {   // a blank postcard: an empty stamp outline, the words on the middle of three lines
		C2D_DrawRectSolid(sx, UI_PC_CC_STAMP_Y, UI_PC_Z_STAMP, UI_PC_CC_STAMP_W, UI_PC_CC_STAMP_H, theme_alpha(p.edge, UI_PC_CC_EMPTY_ALPHA));
		C2D_DrawRectSolid(sx + UI_PC_STAMP_INSET, UI_PC_CC_STAMP_Y + UI_PC_STAMP_INSET, UI_PC_Z_FIELD,
			UI_PC_CC_STAMP_W - UI_PC_STAMP_INSET * 2, UI_PC_CC_STAMP_H - UI_PC_STAMP_INSET * 2, p.paper);
		for (int i = -1; i <= 1; i++)
			pc_rule(&p, UI_PC_CC_PAD, UI_PC_CC_EMPTY_LINE + i * UI_PAPER_LINE, UI_PC_CC_NAME_W);
		ui_text_ex(NULL, w / 2, UI_PAPER_TOP(UI_PC_CC_EMPTY_LINE, UI_TEXT_FLOOR), UI_TEXT_FLOOR, p.soft, C2D_AlignCenter,
			ui_fit("Nothing to continue", UI_TEXT_FLOOR, UI_PC_CC_NAME_W));
		C2D_ViewRestore(&saved);
		return;
	}
	// bottom up: the foot (red Start over notice, or "Left off"), the name's lines over it, the picture in the rest
	ui_fit_line foot[UI_PC_CC_ALERT_LINES], name[UI_PC_CC_NAME_LINES];
	float foot_size = UI_TEXT_FLOOR, name_size = UI_TEXT_FLOOR;
	int nf = 0;
	if (c->alert && c->alert[0]) {
		nf = ui_fit_lines(NULL, c->alert, UI_TEXT_FLOOR, UI_TEXT_FLOOR, UI_PC_CC_NAME_W, UI_PC_CC_ALERT_LINES, foot, &foot_size);
	} else {
		pc_left_off(c->saved, foot[0], sizeof(foot[0]));
		nf = foot[0][0] ? 1 : 0;
	}
	int most = UI_PC_CC_NAME_LINES + 1 - (nf ? nf : 1);   // the name never reaches "Continue"
	int nn = ui_fit_lines(NULL, c->name, UI_TEXT_FLOOR, UI_TEXT_FLOOR, UI_PC_CC_NAME_W, most, name, &name_size);
	float first = UI_PC_CC_FOOT - (nf + nn - 1) * UI_PAPER_LINE;   // the name's first baseline
	for (int i = 0; i < nn; i++) {
		pc_rule(&p, UI_PC_CC_PAD, first + i * UI_PAPER_LINE, UI_PC_CC_NAME_W);
		ui_text_ex(NULL, UI_PC_CC_TEXT_X, UI_PAPER_TOP(first + i * UI_PAPER_LINE, name_size), name_size, p.ink, 0, name[i]);
	}
	for (int i = 0; i < nf; i++)
		ui_text_ex(NULL, UI_PC_CC_TEXT_X, UI_PAPER_TOP(UI_PC_CC_FOOT - (nf - 1 - i) * UI_PAPER_LINE, foot_size), foot_size,
			c->alert ? p.cont : p.soft, 0, ui_fit(foot[i], foot_size, UI_PC_CC_NAME_W));
	// the picture: the game's own shape, as big as the space over the name and left of the stamp's column allows
	bool pic = c->tex && c->tw > 0 && c->th > c->band * 2;
	float aspect = pic ? c->tw / (c->th - c->band * 2) : UI_PC_CC_ASPECT;
	float bw = w - UI_PC_CC_PAD * 2 - UI_PC_CC_COL_W - UI_PC_CC_COL_GAP, bh = first - UI_PAPER_LINE - UI_PC_CC_PAD;
	float ph = fminf(bh, roundf(bw / aspect)), pw = roundf(ph * aspect);
	C2D_DrawRectSolid(UI_PC_CC_PAD - UI_PC_CC_FRAME, UI_PC_CC_PAD - UI_PC_CC_FRAME, UI_PC_Z_BORDER, pw + UI_PC_CC_FRAME * 2,
		ph + UI_PC_CC_FRAME * 2, p.frame);
	if (pic)
		pc_image_band(c->tex, c->tw, c->th, c->band, UI_PC_CC_PAD, UI_PC_CC_PAD, pw, ph, UI_PC_Z_PIC);
	else
		C2D_DrawRectSolid(UI_PC_CC_PAD, UI_PC_CC_PAD, UI_PC_Z_PIC, pw, ph, p.edge);
	// the stamp, the postmark's rings over it (the date is printed at the foot), "Continue" in red under it
	pc_stamp_ex(&p, sx, UI_PC_CC_STAMP_Y, UI_PC_CC_STAMP_W, UI_PC_CC_STAMP_H, p.pin[2], c->stamp, UI_TEXT_FLOOR, UI_TEXT_FLOOR,
		UI_PC_CC_STAMP_SIDE);
	pc_postmark_rings(&p, sx - UI_PC_CC_MARK_DX, UI_PC_CC_MARK_Y, UI_PC_CC_MARK_R);
	float title_size, right = w - UI_PC_CC_TITLE_R;
	const char *title = ui_fit_ex(NULL, c->question ? "Continue?" : "Continue", UI_PC_CC_TITLE_SIZE, UI_TEXT_FLOOR,
		right - UI_PC_SLANT_ROOM - (UI_PC_CC_PAD + pw + UI_PC_CC_TITLE_GAP), &title_size);
	pc_hand(right - UI_PC_SLANT_ROOM, UI_PC_CC_TITLE_Y, title_size, p.cont, C2D_AlignRight, title);
	C2D_ViewRestore(&saved);
}
