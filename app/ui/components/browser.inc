// Shared browser presentation; content/state are provided by its controller.
// The first line at its size, or smaller when a long version label would push it past the page: never cut.
static float browser_intro_size(const char *line)
{
	float width = ui_text_width(NULL, UI_FONT_META, line);
	return width > UI_BROWSER_INTRO_WIDTH ? UI_FONT_META * UI_BROWSER_INTRO_WIDTH / width : UI_FONT_META;
}
static void draw_top(void *ud)
{
	(void)ud;
	const theme_t *th = theme();
	scene_draw(false);
	ui_text_ex(libui_font(), UI_BROWSER_LEFT, 14, 0.8f, th->heading, 0, "" APP_NAME "");
	char version[UI_BROWSER_INTRO_CHARS];   // whole for any version label (a test build's too)
	// one folder for every system: what plays comes from the registered systems (breadbox_formats.c)
	static char systems[96];
	if (!systems[0])
		bb_formats_systems(systems, sizeof(systems));
	snprintf(version, sizeof(version), UI_BROWSER_INTRO, bb_app_version());
	ui_text_ex(NULL, UI_BROWSER_LEFT, 46, browser_intro_size(version), th->text_muted, 0, version);
	ui_text_ex(NULL, UI_BROWSER_LEFT, 120, UI_FONT_META, th->text_muted, 0,
		ui_fit(systems, UI_FONT_META, 368));
	ui_text_ex(NULL, UI_BROWSER_LEFT, 70, 0.39f, th->heading_scope, 0, "Games folder");
	ui_text_ex(NULL, UI_BROWSER_LEFT, 84, UI_FONT_META, th->folder, 0,
		g_cfg.games_dir[0] ? ui_fit(g_cfg.games_dir, UI_FONT_META, 368) : "None chosen yet");
	if (slow_mode_notice(false))
		ui_text_ex(NULL, UI_BROWSER_LEFT, 108, UI_FONT_META, th->banner_text, 0,
			ui_fit(slow_mode_notice(true), UI_FONT_META, 368));
	ui_help_panel(150, "This folder", truncated ? "Over 4096 entries; the list is cut off" : NULL, cwd);
	ui_notice(msg, msg_frames);
}

#ifdef __3DS__
static void browser_r15_row(int row,void *ud,r15_row_view *out)
{
 *out=(r15_row_view){.label=row_label(row,ud),.value=row_value(row,ud)};
}
#else
static void browser_sheet_row(int row,void *ud,ui_card_row_t *out)
{
 *out=(ui_card_row_t){.label=row_label(row,ud),.value=row_value(row,ud)};
}
#endif

static void draw_bottom(void *ud)
{
	(void)ud;
	const char *name = strrchr(cwd, '/');
	const char *scope=name && name[1] ? name + 1 : cwd;
	ui_button_t bar[UI_BAR_MAX];
#ifdef __3DS__
	r15_bar_card_draw_cb(&lst,"Folders",scope,nentries?NULL:"No games or folders here",
	                     nentries+UI_LOOK_ONE,sel,browser_r15_row,NULL,bar,browser_bar(bar));
	if (msg_frames > UI_LOOK_ZERO)
		msg_frames--;
	ui_trace_browser(&lst,nentries,sel,row_label,row_value);
#else
	const theme_t *th = theme();
	u32 muted = th->text_muted;
	if(theme_is_room()) {
	 const ui_card_t card={.title="Folders",.eyebrow_right=scope,.notice=nentries?NULL:"No games or folders here"};
	 ui_card_draw(&lst,nentries+UI_LOOK_ONE,sel,browser_sheet_row,NULL,&card);
	} else {
	 scene_draw(true);
	 LIST_HEADER("Folders",scope);
	 ui_list_draw(&lst,nentries+1,sel,row_label,row_value,NULL,th->accent[sel&3],NULL);
	 if(!nentries)ui_text_ex(NULL,12,72,UI_FONT_SMALL,muted,0,"No games or folders here");
	}
	if (msg_frames > 0)
		msg_frames--;
	ui_trace_browser(&lst,nentries,sel,row_label,row_value);
	ui_bar_draw(bar, browser_bar(bar));
#endif
}

static const char *row_label(int i, void *ud)
{
	(void)ud;
	if (!i)
  return "Use for all systems";
	return entries[i - 1].name;
}
