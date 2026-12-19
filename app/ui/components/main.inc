// Shared presentation.

static void draw_message(void *ud)
{
	const char *msg = ud, *nl = strchr(msg, '\n');
	char title[96];
	snprintf(title, sizeof(title), "%.*s", nl ? (int)(nl - msg) : (int)strlen(msg), msg);
#if defined(__3DS__) || defined(BB_DIALOG_HOST)
	/* The bar header uses the same face as its rows. Leave a long
	 * first line in the body, where the shared dialog can wrap it. */
	bool cut = r15_dialog_measure(title) > r15_dialog_text_width();
	r15_dialog_t dialog;
	r15_dialog_open(&dialog, cut ? msg : (nl ? nl + R15_ONE : NULL));
	r15_dialog_draw(&dialog, cut ? "Notice" : title, error_bar, R15_ONE);
#else
	bool cut = strcmp(ui_fit_ex(libui_font(), title, UI_HEADER_TITLE_SIZE, UI_TEXT_FLOOR,
		UI_HEADER_RIGHT - UI_HEADER_LEFT, NULL), title);
	const theme_t *th = theme();
	const char *body = cut ? msg : nl ? nl + 1 : NULL;
	if(theme_is_room())ui_room_card_message(cut?"":title,NULL,body);
	else {
	 C2D_DrawRectSolid(0,0,UI_Z_BACKDROP,UI_BOTTOM_SCREEN_WIDTH,UI_SCREEN_HEIGHT,th->surface);
	 ui_menu_header(cut?"":title,NULL);
	 if(body)ui_text_wrap(UI_WRAP_X,44,0.48f,th->help_text,UI_WRAP_W,body);
	}
	ui_bar_draw(error_bar, 1);
#endif
}
