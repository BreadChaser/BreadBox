// Shared notices for the room and list looks. Version information belongs in Share and Credits.
static void room_top_notices(void)
{
	if (!have_games) {
		float y = 0;
		C2D_DrawRectSolid(0, y, 0.6f, UI_TOP_SCREEN_WIDTH, 2, accent(1, UI_ALPHA_OPAQUE));
	}
	home_slow_banner();
}

// The room lights the focused place. Its name and contents appear on the bottom card.
static __attribute__((noinline, section(".bb_menu.text.room_top")))
void room_top(void)
{
	float picker_t = 0;
	const hands_clip *picker = room.mode == ROOM_AT && room.place == ROOM_SETTINGS ? room_picker(&picker_t) : NULL;
	static hands_track picker_track;   // in, idle and out blend into each other
	float now = (float)fmod((double)svcGetSystemTick() / SYSCLOCK_ARM11, 3600);
	hands_track_set(&picker_track, picker, picker_t, now);
	room_hands_use_track(&picker_track, now);
	room_scene_draw(&room, picker, picker_t);
	room_scene_overlay_begin();
	room_top_notices();
 bb_update_draw_notice();
	if (room_loading)
		ui_notice("Opening your collection", 60);
	if (fade > 0.001f)   // fixed: fade from/to black
		C2D_DrawRectSolid(0, 0, 0.95f, UI_TOP_SCREEN_WIDTH, UI_SCREEN_HEIGHT, theme_alpha(theme()->shadow, (u8)(255 * fminf(fade, 1))));
	ui_motion_shade(UI_MOTION_FULL_ALPHA - room_intro, UI_TOP_SCREEN_WIDTH);
	room_scene_overlay_end();
}

static __attribute__((noinline, section(".bb_menu.text.draw_list_top")))
void draw_list_top(void)
{
 bb_home_picture picture=home_list_picture();
 if(no_title)list_look_backdrop(false);
 else list_look_home_top(&picture);
 room_top_notices();
 bb_update_draw_notice();
 ui_motion_shade(UI_MOTION_FULL_ALPHA - room_intro, UI_TOP_SCREEN_WIDTH);
}

#ifndef __3DS__
static __attribute__((noinline, section(".bb_menu.text.draw_room_continue")))
void draw_room_continue(void)
{
	char clean[PATH_LEN];
	ui_clean_title(cont_ok ? cont_title() : "", clean, sizeof(clean));
	pc_continue pc = { cont_tex_ok ? &cont_tex : card_tex_ok ? &card_tex : NULL, BB_PICTURE_W, BB_PICTURE_H, (float)cont_band,
		clean, cont_stamp, cont_saved, NULL, false, !cont_ok };
	pc_continue_card(&pc);
}
#endif

#ifdef BB_UI_FIXTURES
static inline __attribute__((always_inline))
#else
static __attribute__((noinline))
#endif
void room_bottom(void)
{
	int place = room.mode == ROOM_HOME || room.mode == ROOM_BACK ? room.focus : room.place;
	bool here = room.mode == ROOM_AT || room.mode == ROOM_GO;
	bool quit_focused = room_quit_on && room.mode == ROOM_HOME;
	const bb_home_place *focused = quit_focused ? bb_home_find(E_QUIT) : bb_home_place_at(place);
#ifdef __3DS__
	if (place == ROOM_CONTINUE && here) { r15_continue_draw_live(cont_title(), cont_tex_ok ? &cont_tex : card_tex_ok ? &card_tex : NULL, home_slot, continue_system ? continue_system->id : NULL, continue_save, cont_ok); }
	else if (room.mode == ROOM_HOME || room.mode == ROOM_BACK) { home_r15_draw_bottom(place); }
	else { int n; const ui_button_t *act = room_actions(&n); r15_row_view rows[R15_TWO]; int nrows = R15_ZERO, sel_r = -R15_ONE; const char *notice = (place == ROOM_TOGETHER && !HOME_PLAY_TOGETHER) ? "Coming in a future update." : NULL; if (place == ROOM_TOGETHER && HOME_PLAY_TOGETHER) { rows[nrows++] = (r15_row_view){ "Host a game", ">", false, false, false }; rows[nrows++] = (r15_row_view){ "Join a game", ">", false, false, false }; sel_r = (sel_id == E_JOIN) ? R15_ONE : R15_ZERO; } r15_bar_card_draw(NULL, focused ? focused->card_title : "", NULL, notice, rows, nrows, sel_r, act, n); }
#else
	shelf_card c = {.title = focused ? focused->card_title : ""};
	bool postcard = false;
	if (quit_focused) place = ROOM_QUIT_PLACE;
	switch (place) {
	case ROOM_QUIT_PLACE: break;
	case ROOM_CONTINUE: draw_room_continue(); postcard = true; break;
	case ROOM_LIBRARY: case ROOM_SETTINGS: break;
	case ROOM_SHARE:
		c.row[c.nrows++] = (shelf_card_row){ "1  FBI on their 3DS" };
		c.row[c.nrows++] = (shelf_card_row){ "2  Remote Install" };
		c.row[c.nrows++] = (shelf_card_row){ "3  Scan this card" };
		break;
	case ROOM_TOGETHER:
		if (!HOME_PLAY_TOGETHER) { c.hint = "Coming in a future update."; break; }
		c.list = true;
		c.row[c.nrows++] = (shelf_card_row){ "Host a game", NULL, here && sel_id == E_HOST, false };
		c.row[c.nrows++] = (shelf_card_row){ "Join a game", NULL, here && sel_id == E_JOIN, false };
		break;
	default: break;
	}
	if (!postcard) { place_rows(&c, place); shelf_scene_card(&c); }
	int n;
	const ui_button_t *act = room_actions(&n);
	if (act) {
		ui_bar_draw(act,n);
	} else {
		int tabs[ROOM_PLACES], nt = room_tabs(tabs), lit = 0;
		ui_button_t b[ROOM_PLACES + 1];
		for (int i = 0; i < nt; i++) {
			b[i] = (ui_button_t){ 0, bb_home_place_at(tabs[i])->name, bb_home_place_at(tabs[i])->icon, false };
			if (tabs[i] == place) lit = i;
		}
		const bb_home_place *quit=bb_home_find(E_QUIT);
		b[nt] = (ui_button_t){ 0, quit->name, quit->icon, false };
		if (quit_focused) lit = nt;
		bool a_acts = lit == nt || !((tabs[lit] == ROOM_CONTINUE && !cont_ok) || (tabs[lit] == ROOM_TOGETHER && !HOME_PLAY_TOGETHER));
		if (a_acts) b[lit].key = KEY_A;
		ui_tabs_icons(b, nt + 1, lit);
	}
#endif
	if (fade > 0.001f)
		C2D_DrawRectSolid(0, 0, 0.95f, UI_BOTTOM_SCREEN_WIDTH, UI_SCREEN_HEIGHT, theme_alpha(theme()->shadow, (u8)(255 * fminf(fade, 1))));
}

static void draw_bottom(void *ud)
{
	(void)ud;
#ifdef __3DS__
 const bool draw_page=home_doodle_on();
 if(draw_page)doodle_page_next();
#endif
 if (!theme_is_room() && (room.mode == ROOM_HOME || room.mode == ROOM_BACK)) {
#ifdef __3DS__
  home_r15_draw_bottom(room_quit_on ? ROOM_LIBRARY : room.focus);
#else
  bb_home_picture picture = home_list_picture();
  list_look_home_bottom(&picture);
#endif
 }
 else room_bottom();
#ifdef __3DS__
 if(draw_page)doodle_layer(UI_CARD_Z_DOODLE_R15);   /* the Room's page: its drawing and the pencil, over the Round 15 screen (doodle.h) */
#endif
#if defined(BB_UI_FIXTURES) || defined(BB_UI_TRACE_HOST)
 bb_home_picture trace=home_list_picture();int n;const ui_button_t *a=room_actions(&n);ui_trace_home(&trace,a,n);
#endif
	ui_motion_shade(UI_MOTION_FULL_ALPHA - room_intro, UI_BOTTOM_SCREEN_WIDTH);
}

PSX3D_COLD void home_slow_banner(void)
{
	const char *m = slow_mode_notice(false);
	if (!m)
		return;
	ui_notice(slow_mode_notice(true), 60);
}

static void soon_bottom(void *ud)
{
#ifdef __3DS__
	static const ui_button_t back = { KEY_B, "Back", R15_ZERO, false };
	static const r15_row_view rows[R15_TWO] = { { "Coming in a future update.", NULL, false, false, false }, { "Play together with a friend's 3DS.", NULL, false, true, false } };
	r15_bar_card_draw(NULL, "Play together", ud, NULL, rows, R15_TWO, -R15_ONE, &back, R15_ONE);
#else
	(void)ud;
#endif
}

static void soon_top(void *ud)
{
	(void)ud;
	libui_draw_backdrop();
	C2D_DrawRectSolid(0, 0, 0.3f, UI_TOP_SCREEN_WIDTH, UI_SCREEN_HEIGHT, theme_alpha(theme()->surface, 70));
	icons_draw(ICON_SLOT_TOP, ICON_TOGETHER, 200 + ui_depth(-1.0f), 90, 120, true, 1, 0.5f);
	home_title("Play together", "Coming soon", 1);
	home_top_common();
 bb_update_draw_notice();
}
