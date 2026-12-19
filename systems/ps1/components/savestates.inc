// Shared savestates presentation; content/state are provided by its controller.
static void draw_tex(C3D_Tex *t, float x, float y, float w, float h, float z)
{
	static Tex3DS_SubTexture sub = { TW, TH, 0.0f, 1.0f, TW / (float)TEX, 1.0f - TH / (float)TEX };
	C2D_Image img = { t, &sub };
	C2D_DrawImageAt(img, x, y, z, NULL, w / TW, h / TH);
}

static void draw_preview(C3D_Tex *t, int sel, const char *empty, const char *line)
{
	C2D_Font font = libui_font();
	u32 white = theme()->help_title, dim = theme()->text_muted;
	const float pw = 264, ph = 198, px = (UI_TOP_SCREEN_WIDTH - pw) / 2, py = 10;
	float dx = ui_depth(-0.6f);
	C2D_DrawRectSolid(px - 3 + dx, py - 3, 0.62f, pw + 6, ph + 6, accent[sel & 3]);
	C2D_DrawRectSolid(px + dx, py, 0.63f, pw, ph, theme()->card_bottom);
	if (t)
		draw_tex(t, px + dx, py, pw, ph, 0.64f);
	else
		ui_text_ex(font, 200 + dx, py + ph / 2 - 10, 0.6f, dim, C2D_AlignCenter, empty);
	ui_text_ex(NULL, 200 + dx, 215, UI_FONT_BODY, white, C2D_AlignCenter, line);
}

static void draw_top(void *ud)
{
	browser_t *b = ud;
	if (b->page == STATES_PAGE_SLOTS) {
		postcards_top(&slot_view);
		return;
	}
	C2D_DrawRectSolid(0, 0, 0.6f, UI_TOP_SCREEN_WIDTH, UI_SCREEN_HEIGHT, theme()->help_bg);
	char line[128], when[40];
 slot_t *s=&b->slot[PC_CONTINUE];
 char why[64];
 history_ring_why(why,sizeof why,b->points+b->ring_sel);
 history_age_text(when,sizeof when,s->saved);
 snprintf(line,sizeof line,"%s  -  %s",why,when);
 draw_preview(s->tex_ok?&s->tex:NULL,b->ring_sel,"No preview",ui_fit(line,UI_FONT_BODY,390));
}

#ifdef __3DS__
static void backup_r15_row(int row,void *ud,r15_row_view *out)
{
 out->label=state_label(row,ud);
 out->value=state_value(row,ud);
}
#endif
static void draw_bottom(void *ud)
{
 browser_t *b=ud;
 if(!b->older){postcards_bottom(&slot_view);return;}
 ui_button_t bar[STATES_BAR_MAX];
 int n=states_bar(b,bar);
#ifdef __3DS__
 r15_bar_card_draw_cb(&state_list,"Auto-saves","BACKUPS",NULL,b->ring_n,b->ring_sel,backup_r15_row,b,bar,n);
#else
 ui_list_draw(&state_list,b->ring_n,b->ring_sel,state_label,state_value,b,accent[b->ring_sel&3],NULL);
 ui_bar_draw(bar,n);
#endif
}

static void resume_top(void *ud)
{
	resume_t *r = ud;
	bb_continue_present_top(r->title, r->tex_ok ? &r->tex : NULL, TW, TH, r->saved);   // the shared Continue question
}

static void resume_bottom(void *ud)
{
	resume_t *r = ud;
	bb_continue_present_card(r->title, r->tex_ok ? &r->tex : NULL, TW, TH, r->saved, "PS1", r->older, r->note);
}
