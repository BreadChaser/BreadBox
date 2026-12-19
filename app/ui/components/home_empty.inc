static PSX3D_COLD void empty_top(void *ud)
{
	(void)ud;
	libui_draw_backdrop();
	C2D_DrawRectSolid(0, 0, 0.3f, UI_TOP_SCREEN_WIDTH, UI_SCREEN_HEIGHT, theme_alpha(theme()->surface, 70));
	home_title("No games yet", home_empty_help(false), 1);
	home_top_common();
 bb_update_draw_notice();
	if (fade > 0.001f)   // fixed: fade from/to black
		C2D_DrawRectSolid(0, 0, 0.95f, UI_TOP_SCREEN_WIDTH, UI_SCREEN_HEIGHT, theme_alpha(theme()->shadow, (u8)(255 * fminf(fade, 1))));
}

static PSX3D_COLD void empty_bottom(void *ud)
{
	(void)ud;
	static const char *const steps[UI_LOOK_THREE] = {
		"Copy games to SD card", "Press Rescan to search", "Or press Folders to pick one"
	};
	// what can be played comes from the registered systems (breadbox_formats.c), never a fixed list
	static char systems[96], types[96];
	if (!systems[R15_ZERO]) {
		bb_formats_systems(systems, sizeof(systems));
		bb_formats_extensions(types, sizeof(types));
	}
	r15_row_view rows[UI_EMPTY_ROWS + UI_LOOK_THREE + R15_TWO];
	int nrows = R15_ZERO;
	if (empty_msg_frames > R15_ZERO && empty_what) {   /* the notice first: its instructions are never the rows that fall off the card */
		ui_empty_row notice[UI_EMPTY_ROWS];
		int n = ui_empty_notice(notice, empty_what, empty_dir);
		for (int i = R15_ZERO; i < n; i++)
			rows[nrows++] = (r15_row_view){ notice[i].label, notice[i].value, false, false, notice[i].keep_end && notice[i].value ? R15_VALUE_PATH : true };
	}
	for (int i = R15_ZERO; i < UI_LOOK_THREE; i++)
		rows[nrows++] = (r15_row_view){ steps[i], NULL, false, false, false };
	rows[nrows++] = (r15_row_view){ systems, NULL, false, true, false };
	rows[nrows++] = (r15_row_view){ types, NULL, false, true, false };
	r15_bar_card_draw(NULL, "Collection", "EMPTY", NULL, rows, nrows, -R15_ONE, empty_bar, UI_LOOK_THREE);
	if (fade > 0.001f)   // fixed: fade from/to black
		C2D_DrawRectSolid(0, 0, 0.95f, UI_BOTTOM_SCREEN_WIDTH, UI_SCREEN_HEIGHT, theme_alpha(theme()->shadow, (u8)(255 * fminf(fade, 1))));
}
