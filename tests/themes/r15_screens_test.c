/* Comprehensive ASan+UBSan host test suite for unified bottom-screen layouts,
 * rail action builders, Save Slots Step 4 UI state machine, Play screen modes,
 * and Customize rail preference overrides. */
#include "bb_slot_ui.h"
#include "r15_screens.h"
#include "theme_pack.h"
#include <assert.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "../../app/ui/components/r15_button_style.inc"

/* Stub rail preference hooks exercised by r15_frame_active(). */
static int test_rail_side = -1;
static int test_rail_labels = -1;
int config_rail_side(void) { return test_rail_side; }
int config_rail_labels(void) { return test_rail_labels; }

static bool rect_in_screen(const r15_rect *r);

static void test_home_and_continue(void)
{
	const bb_theme_pack *day = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	const bb_theme_pack *psx = theme_pack_builtin(BB_THEME_BASE_PSX3D);
	const bb_theme_pack *simple = theme_pack_builtin(BB_THEME_BASE_SIMPLE);
	assert(day && psx && simple);

	/* Verify bottom-screen unification across all 4 top_mode variants. */
	bb_theme_pack backdrop = *simple;
	backdrop.top_mode = BB_THEME_TOP_BACKDROP;
	const bb_theme_pack *packs[4] = { day, psx, &backdrop, simple };
	for (int p = 0; p < 4; p++) {
		r15_frame_geo frame;
		r15_frame_layout(packs[p], -1, -1, &frame);
		r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
		r15_rail_geo rail;
		r15_home_tab_actions(acts, R15_HOME_TAB_CONTINUE, true);
		int nacts = r15_home_rail_count(R15_HOME_TAB_CONTINUE, true);
		r15_rail_layout(&frame, acts, nacts, &rail);
		assert(!rail.compact && rail.slot_count == 4 && nacts == 4);
		assert(rail.back_slot == 3);
		assert(strcmp(acts[rail.slots[0].action_index].label, "Play") == 0);
		assert(strcmp(acts[rail.slots[1].action_index].label, "Rescan") == 0);
		assert(strcmp(acts[rail.slots[2].action_index].label, "Slots") == 0);
		assert(strcmp(acts[rail.slots[3].action_index].label, "Quit") == 0);
		assert(strcmp(acts[0].badge, "A") == 0 && strcmp(acts[1].badge, "Y") == 0);
		assert(strcmp(acts[2].badge, "X") == 0 && strcmp(acts[3].badge, "") == 0);
		assert(acts[3].key == R15_KEY_START);
		/* Centered icon never touches corner badge and stays centered regardless of badge. */
		assert(fabsf(rail.slots[0].icon_cx - (rail.slots[0].rect.x + rail.slots[0].rect.w * 0.5f)) < 0.01f);
		assert(fabsf(rail.slots[3].icon_cx - (rail.slots[3].rect.x + rail.slots[3].rect.w * 0.5f)) < 0.01f);
		assert(rail.slots[0].icon_cx + R15_ICON_STD * 0.5f <= rail.slots[0].badge_rect.x);

		/* Collection row: 3 prompts (A Open, Y Rescan, Quit locked at slot 3; slot 2 empty). */
		r15_home_tab_actions(acts, R15_HOME_TAB_COLLECTION, true);
		nacts = r15_home_rail_count(R15_HOME_TAB_COLLECTION, true);
		r15_rail_layout(&frame, acts, nacts, &rail);
		assert(nacts == 3 && rail.back_slot == 3 && !rail.slots[2].occupied);
		assert(strcmp(acts[rail.slots[0].action_index].label, "Open") == 0);
		assert(strcmp(acts[rail.slots[3].action_index].label, "Quit") == 0);

		/* Home header room: "BreadBox" + "v0.9.6.1" fit to the left of the pencil reserve without crowding. */
		float hdr_w = frame.content.w - R15_SCR_HEADER_PAD_X * 2.0f - R15_SCR_DOODLE_RESERVE;
		assert(hdr_w >= 170.0f);
		float ver_w = (float)strlen("v0.9.6.1") * 7.0f;
		float title_room = hdr_w - ver_w - R15_SCR_TEXT_GAP;
		assert(title_room >= (float)strlen("BreadBox") * 12.0f);

		/* Option B Home: hero Continue at top strictly above 3 menu rows (Collection/Share/Settings),
		 * text aligned left on the content margin and snapshot on the right when a recent game exists. */
		r15_home_geo home;
		r15_home_layout(packs[p], &frame, true, &home);
		assert(home.has_continue);
		assert(home.list.visible_rows == R15_HOME_MENU_ROWS);
		assert(rect_in_screen(&home.polaroid) && rect_in_screen(&home.meta_box));
		assert(home.meta_box.x < home.polaroid.x);
		assert(home.meta_box.x + home.meta_box.w <= home.polaroid.x);
		assert(home.polaroid.y + home.polaroid.h <= home.list.row_band[0].y);
		assert(r15_home_continue_hit(&home, home.meta_box.x + 10.0f, home.meta_box.y + 10.0f));
		assert(r15_home_continue_hit(&home, home.polaroid.x + 10.0f, home.polaroid.y + 10.0f));
		assert(!r15_home_continue_hit(&home, frame.rail.x + 5.0f, frame.rail.y + 5.0f));

		/* Without a recent game, no 3DS console sketch box is reserved and text spans full width. */
		r15_home_geo home_empty;
		r15_home_layout(packs[p], &frame, false, &home_empty);
		assert(!home_empty.has_continue);
		assert(home_empty.polaroid.w == 0.0f && home_empty.polaroid.h == 0.0f);
		assert(home_empty.meta_box.x == home.meta_box.x && home_empty.meta_box.w > home.meta_box.w);
		assert(r15_home_continue_hit(&home_empty, home_empty.meta_box.x + 10.0f, home_empty.meta_box.y + 10.0f));
		assert(strcmp(r15_slot_badge(1), "S1") == 0);
		assert(strcmp(r15_slot_badge(2), "S2") == 0);
		assert(strcmp(r15_slot_badge(3), "S3") == 0);

		/* Compact themed Quit/Confirm popup geometry and hit-testing. */
		r15_confirm_popup_geo pop;
		r15_confirm_popup_layout(&pop);
		assert(rect_in_screen(&pop.card) && rect_in_screen(&pop.btn[0]) && rect_in_screen(&pop.btn[1]));
		assert(pop.btn[0].x + pop.btn[0].w < pop.btn[1].x);
		assert(r15_confirm_popup_hit(pop.btn[0].x + 5.0f, pop.btn[0].y + 5.0f) == 0);
		assert(r15_confirm_popup_hit(pop.btn[1].x + 5.0f, pop.btn[1].y + 5.0f) == 1);
		assert(r15_confirm_popup_hit(5.0f, 5.0f) == -1);

		/* Home -> Continue view: 1 | 2 | 3 slot pills + Back (B) locked at slot 3. */
		r15_continue_geo cont;
		r15_continue_layout(packs[p], &frame, &cont);
		for (int s = 0; s < R15_SLOT_PILL_COUNT; s++) {
			float px = cont.slot_pills[s].x + cont.slot_pills[s].w * 0.5f;
			float py = cont.slot_pills[s].y + cont.slot_pills[s].h * 0.5f;
			assert(r15_slot_pills_hit(cont.slot_pills, px, py) == (R15_SAVE_SLOTS ? s + 1 : -1));
		}
		assert(r15_slot_pills_hit(cont.slot_pills, 0.0f, 0.0f) == -1);

		r15_rail_action cacts[R15_RAIL_SLOTS_STANDARD];
		r15_rail_geo crail;
		r15_continue_rail_actions(cacts, true);
		r15_rail_layout(&frame, cacts, R15_CONTINUE_RAIL_COUNT, &crail);
		assert(crail.back_slot == 3);
		assert(strcmp(cacts[crail.slots[0].action_index].label, "Play") == 0);
		assert(strcmp(cacts[crail.slots[1].action_index].label, "Game") == 0);
#if R15_SAVE_SLOTS
		assert(strcmp(cacts[crail.slots[2].action_index].label, "Slots") == 0);
#else
		assert(!crail.slots[2].occupied);   /* no Save Slots without per-game folders: the slot stays empty */
#endif
		assert(strcmp(cacts[crail.slots[3].action_index].label, "Back") == 0);
	}
	puts("PASS: Home + Quick Continue and Home -> Continue across all 4 top modes");
}

static void test_shelf_and_game_card(void)
{
	/* Strict artwork fallback order: snapshot -> box art -> sketch. */
	assert(r15_shelf_art_source(true, true) == R15_ART_SNAPSHOT);
	assert(r15_shelf_art_source(true, false) == R15_ART_SNAPSHOT);
	assert(r15_shelf_art_source(false, true) == R15_ART_COVER);
	assert(r15_shelf_art_source(false, false) == R15_ART_SKETCH);

	const bb_theme_pack *day = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	r15_frame_geo frame;
	r15_frame_layout(day, BB_THEME_RAIL_LEFT, 1, &frame);

	r15_rail_action sacts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo srail;
	r15_shelf_rail_actions(sacts, true, true, true);
	r15_rail_layout(&frame, sacts, R15_RAIL_SLOTS_STANDARD, &srail);
	assert(srail.back_slot == 3);
	assert(sacts[1].active);
	assert(strcmp(sacts[srail.slots[3].action_index].label, "Back") == 0);

	r15_shelf_geo shelf;
	r15_shelf_layout(day, &frame, true, &shelf);
	assert(shelf.has_az);
	assert(shelf.photo_card.x + shelf.photo_card.w < shelf.az.strip.x);
	assert(r15_az_hit(&shelf.az, shelf.az.cells[0].x + 2.0f, shelf.az.cells[0].y + 1.0f) == 0);
	assert(r15_az_hit(&shelf.az, shelf.az.cells[26].x + 2.0f, shelf.az.cells[26].y + 1.0f) == 26);
	/* The game list keeps at least four rows visible, never more than the cap, below the hero card. */
	assert(shelf.list.visible_rows >= 4 && shelf.list.visible_rows <= R15_SHELF_VISIBLE_ROWS);
	assert(shelf.photo_card.y + shelf.photo_card.h <= shelf.list.row_band[0].y);
	assert(shelf.list.row_band[0].y >= shelf.meta_band.y + shelf.meta_band.h);

	/* Game Card: slot pills 1..3 + Polaroid + 4 ruled rows + Back locked at slot 3. */
	r15_game_card_geo gc;
	r15_game_card_layout(day, &frame, &gc);
	assert(gc.list.visible_rows == R15_GAME_CARD_ROWS);
	for (int s = 0; s < R15_SLOT_PILL_COUNT; s++) {
		float px = gc.slot_pills[s].x + 4.0f;
		float py = gc.slot_pills[s].y + 4.0f;
		assert(r15_slot_pills_hit(gc.slot_pills, px, py) == (R15_SAVE_SLOTS ? s + 1 : -1));
	}
	r15_rail_action gacts[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo grail;
	r15_game_card_rail_actions(gacts, false);
	r15_rail_layout(&frame, gacts, R15_RAIL_SLOTS_STANDARD, &grail);
	assert(grail.back_slot == 3);
	assert(strcmp(gacts[grail.slots[0].action_index].label, "Play") == 0);
	assert(strcmp(gacts[grail.slots[1].action_index].label, "Fav") == 0);
	assert(strcmp(gacts[grail.slots[2].action_index].label, "Options") == 0);
	assert(strcmp(gacts[grail.slots[3].action_index].label, "Back") == 0);
	puts("PASS: Shelf hover (strict snapshot->cover->sketch + A-Z strip) and Game Card");
}

static void test_az_window(void)
{
	const bb_theme_pack *day = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	r15_frame_geo frame;
	r15_frame_layout(day, BB_THEME_RAIL_LEFT, 1, &frame);
	r15_shelf_geo shelf;
	r15_shelf_layout(day, &frame, true, &shelf);

	/* Fewer populated letters than tabs: all shown at the fixed tab height, window pinned to the start. */
	uint32_t small = (1u << 2) | (1u << 5) | (1u << 9);   /* C, F, J */
	r15_az_window_geo win;
	r15_az_window_layout(&shelf.az, 5, small, &win);
	assert(win.count == 3);
	assert(win.letters[0] == 2 && win.letters[1] == 5 && win.letters[2] == 9);
	assert(win.active_slot == 1);
	float tab_h = shelf.az.strip.h / (float)R15_AZ_VISIBLE;
	assert(fabsf(win.slots[0].y - (shelf.az.strip.y + R15_AZ_GAP)) < 0.01f);
	assert(fabsf(win.slots[0].h - (tab_h - R15_AZ_GAP)) < 0.01f);
	assert(fabsf(win.slots[0].x - shelf.az.strip.x) < 0.01f);
	/* Fixed height with three letters: the last tab still ends above the strip's bottom. */
	assert(win.slots[2].y + win.slots[2].h < shelf.az.strip.y + shelf.az.strip.h);

	/* More letters than tabs: the window scrolls so the active letter sits mid-window. */
	uint32_t all = 0;
	for (int i = 0; i < R15_AZ_COUNT; i++) all |= (1u << i);
	r15_az_window_layout(&shelf.az, 13, all, &win);
	assert(win.count == R15_AZ_VISIBLE);
	assert(win.letters[0] == 10 && win.letters[6] == 16);
	assert(win.active_slot == 3);
	/* The active letter's tab is raised to the left, into the margin the list keeps clear. */
	assert(fabsf(win.slots[3].x - (shelf.az.strip.x - R15_AZ_RAISE)) < 0.01f);
	assert(fabsf(win.slots[2].x - shelf.az.strip.x) < 0.01f);

	/* The window pins at both ends of the alphabet; no active letter means no active tab. */
	r15_az_window_layout(&shelf.az, 1, all, &win);
	assert(win.letters[0] == 0 && win.active_slot == 1);
	r15_az_window_layout(&shelf.az, 26, all, &win);
	assert(win.letters[6] == 26 && win.active_slot == 6);
	r15_az_window_layout(&shelf.az, -1, 0, &win);
	assert(win.count == 0 && win.active_slot == -1);

	/* Hits: a tab's letter, the gap between tabs, the raised column's edge, and outside the column. */
	r15_az_window_layout(&shelf.az, 13, all, &win);
	assert(r15_az_window_hit(&win, &shelf.az, win.slots[6].x + 1.0f, win.slots[6].y + 1.0f) == 16);
	assert(r15_az_window_hit(&win, &shelf.az, shelf.az.strip.x + 1.0f,
	                         win.slots[1].y - 0.5f) == R15_AZ_HIT_EMPTY);
	assert(r15_az_window_hit(&win, &shelf.az, shelf.az.strip.x - R15_AZ_RAISE + 0.5f,
	                         win.slots[0].y - 0.5f) == R15_AZ_HIT_EMPTY);
	assert(r15_az_window_hit(&win, &shelf.az, shelf.az.strip.x - R15_AZ_RAISE - 1.0f,
	                         shelf.az.strip.y + 10.0f) == -1);
	assert(r15_az_window_hit(&win, &shelf.az, shelf.az.strip.x + 1.0f,
	                         shelf.az.strip.y - 1.0f) == -1);
	/* A short window's empty column space below its last tab is swallowed as empty. */
	r15_az_window_layout(&shelf.az, 5, small, &win);
	assert(r15_az_window_hit(&win, &shelf.az, shelf.az.strip.x + 1.0f,
	                         shelf.az.strip.y + shelf.az.strip.h - 1.0f) == R15_AZ_HIT_EMPTY);
	/* A letterless window swallows the whole column as empty, never as a letter. */
	r15_az_window_layout(&shelf.az, -1, 0, &win);
	assert(r15_az_window_hit(&win, &shelf.az, shelf.az.strip.x + 1.0f,
	                         shelf.az.strip.y + 10.0f) == R15_AZ_HIT_EMPTY);
	puts("PASS: Scrolling A-Z thumb-index window (fixed tabs, centred scroll, empty-column swallow)");
}

static void test_save_slots_ui(void)
{
	const bb_theme_pack *day = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	r15_frame_geo frame;
	r15_frame_layout(day, BB_THEME_RAIL_LEFT, 1, &frame);

	bb_slot_ui_state st;
	bb_slot_ui_init(&st, "Ridge Racer", 1, true);
	st.slots[0].generation = 1;
	st.slots[0].seconds = 3720; /* 1h 02m */
	snprintf(st.slots[0].name, sizeof(st.slots[0].name), "Main run");

	bb_slot_ui_layout_geo geo;
	bb_slot_ui_layout(day, &frame, &st, &geo);
	assert(geo.rail.compact && geo.rail.slot_count == 6);
	assert(geo.rail.back_slot == 5);
	assert(strcmp(geo.actions[0].label, "Use") == 0);
	assert(strcmp(geo.actions[1].label, "Import") == 0);
	assert(strcmp(geo.actions[2].label, "Copy") == 0);
	assert(strcmp(geo.actions[3].label, "Rename") == 0);
	assert(strcmp(geo.actions[4].label, "Delete") == 0);
	assert(strcmp(geo.actions[5].label, "Back") == 0);
	assert(!geo.actions[2].disabled && !geo.actions[3].disabled && !geo.actions[4].disabled);

	bb_slot_ui_row rows[BB_SLOT_UI_ROW_COUNT];
	bb_slot_ui_build_rows(&st, rows);
	assert(strstr(rows[0].label, "Main run") != NULL);
	assert(strstr(rows[0].value, "Active") != NULL);
	assert(strstr(rows[0].value, "1h 02m") != NULL);
	assert(strcmp(rows[1].value, "Empty") == 0);
	assert(strcmp(rows[3].label, "Import save") == 0);
	assert(strcmp(rows[4].label, "Earlier saves") == 0);

	/* Selecting empty Slot 2 disables Copy, Rename, Delete. */
	st.selected_row = 1;
	bb_slot_ui_layout(day, &frame, &st, &geo);
	assert(geo.actions[2].disabled && geo.actions[3].disabled && geo.actions[4].disabled);

	/* D-pad Up/Down navigation + button reachability (L=Rename, R=Delete, Select=Earlier). */
	int tgt = 0;
	assert(bb_slot_ui_handle_key(&st, R15_KEY_UP, &tgt) == BB_SLOT_CMD_NONE && st.selected_row == 0);
	assert(bb_slot_ui_handle_key(&st, R15_KEY_L, &tgt) == BB_SLOT_CMD_RENAME && tgt == 1);
	assert(bb_slot_ui_handle_key(&st, R15_KEY_R, &tgt) == BB_SLOT_CMD_DELETE && tgt == 1);
	assert(bb_slot_ui_handle_key(&st, R15_KEY_SELECT, &tgt) == BB_SLOT_CMD_EARLIER);
	assert(bb_slot_ui_handle_key(&st, R15_KEY_DOWN, &tgt) == BB_SLOT_CMD_NONE && st.selected_row == 1);

	/* Tapping disabled Delete does nothing; tapping Back returns BB_SLOT_CMD_BACK. */
	r15_rect del_r = geo.rail.slots[4].rect;
	assert(bb_slot_ui_handle_touch(&st, &geo, del_r.x + 4.0f, del_r.y + 4.0f, &tgt) == BB_SLOT_CMD_NONE);
	r15_rect back_r = geo.rail.slots[5].rect;
	assert(bb_slot_ui_handle_touch(&st, &geo, back_r.x + 4.0f, back_r.y + 4.0f, &tgt) == BB_SLOT_CMD_BACK);

	/* Copy Slot 1 -> finds empty Slot 2 without needing overwrite confirm. */
	bool need_ow = true;
	int cp_tgt = bb_slot_ui_find_copy_target(&st, 1, &need_ow);
	assert(cp_tgt == 2 && !need_ow);
	assert(bb_slot_ui_apply_copy(&st, 1, 2, false));
	assert(bb_slot_ui_slot_occupied(&st, 2));

	/* Rename Slot 2. */
	assert(bb_slot_ui_apply_rename(&st, 2, "Challenge"));
	assert(strcmp(st.slots[1].name, "Challenge") == 0);

	/* Destructive Delete MUST fail when confirmed == false, succeed when confirmed == true. */
	assert(!bb_slot_ui_apply_delete(&st, 2, false));
	assert(bb_slot_ui_slot_occupied(&st, 2));
	assert(bb_slot_ui_apply_delete(&st, 2, true));
	assert(!bb_slot_ui_slot_occupied(&st, 2));

	/* Switch active slot to 3 via Use. */
	assert(bb_slot_ui_apply_use(&st, 3));
	assert(st.active_slot == 3 && st.selected_row == 2);

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	bb_slot_manifest m;
	memset(&m, 0, sizeof(m));
	m.revision = 7;
	m.slot[0].generation = 2;
	m.slot[0].seconds = 900;
	snprintf(m.slot[0].name, sizeof(m.slot[0].name), "Saved");
	m.slot[1].generation = 3;
	m.slot[1].seconds = 400;
	bb_slot_ui_sync_manifest(&st, &m);
	assert(st.revision == 7 && st.slots[0].generation == 2 && strcmp(st.slots[0].name, "Saved") == 0);

	bb_slot_request req;
	assert(!bb_slot_ui_prepare_request(&st, BB_SLOT_CMD_DELETE, 1, 0, NULL, false, &req));
	assert(bb_slot_ui_prepare_request(&st, BB_SLOT_CMD_DELETE, 1, 0, NULL, true, &req));
	assert(req.action == BB_SLOT_REMOVE && req.target == 1 && req.confirmed);

	/* Copy onto an occupied slot is never asked for: only an empty one is a target. */
	assert(!bb_slot_ui_prepare_request(&st, BB_SLOT_CMD_COPY, 1, 2, NULL, true, &req));
	bool over = true;
	assert(bb_slot_ui_find_copy_target(&st, 1, &over) == 3 && !over);

	/* Copy onto empty target 3 succeeds cleanly. */
	assert(bb_slot_ui_prepare_request(&st, BB_SLOT_CMD_COPY, 1, 3, NULL, false, &req));
	assert(req.action == BB_SLOT_COPY && req.source == 1 && req.target == 3);
	assert(bb_slot_ui_prepare_request(&st, BB_SLOT_CMD_RENAME, 1, 0, "NewName", false, &req));
	assert(req.action == BB_SLOT_RENAME && strcmp(req.name, "NewName") == 0);
	/* every slot in use: Copy has no target, its button is off and X does nothing (Delete one first) */
	m.slot[2].generation = 4;
	bb_slot_ui_sync_manifest(&st, &m);
	assert(bb_slot_ui_find_copy_target(&st, 1, &over) == 0 && !over);
	st.selected_row = 0;
	bb_slot_ui_layout(day, &frame, &st, &geo);
	assert(geo.actions[2].disabled && !geo.actions[4].disabled);   /* Delete one first (put back from Earlier saves) */
	assert(bb_slot_ui_handle_key(&st, R15_KEY_X, &tgt) == BB_SLOT_CMD_NONE);
	/* Use on a used slot makes it the Active slot (the engine checks and writes it); on an empty one it is made first */
	assert(bb_slot_ui_prepare_request(&st, BB_SLOT_CMD_USE, 3, 0, NULL, false, &req));
	assert(req.action == BB_SLOT_SELECT && req.target == 3 && req.generation == 4 && req.revision == st.revision);
	/* the Active slot is the card's (Slots.ini): the player's choice while it holds a playthrough, else the lowest
	 * used slot, never an empty one; playing never moves it */
	st.active_slot = 1;
	m.revision = 9;
	m.slot[0] = (bb_slot_record){0};
	m.active = 1;
	bb_slot_ui_sync_manifest(&st, &m);
	assert(st.active_slot == 2 && !bb_slot_ui_slot_occupied(&st, 1));
	m.active = 3;
	bb_slot_ui_sync_manifest(&st, &m);
	assert(st.active_slot == 3);
	/* a failure says why (the shared OK card) */
	assert(strstr(bb_slot_ui_failure(BBG_NO_SPACE), "space") && strstr(bb_slot_ui_failure(BBG_BUSY), "saving"));
	assert(bb_slot_ui_failure(BBG_UNKNOWN)[0] && strcmp(bb_slot_ui_failure(BBG_UNKNOWN), bb_slot_ui_failure(BBG_BUSY)));
#endif
	puts("PASS: Save Slots Step 4 UI (6-row rail, D-pad/keys, Copy overwrite-remove, Delete guard, manifest bridge)");
}

static bool rect_in_screen(const r15_rect *r)
{
	return r->w > 0.0f && r->h > 0.0f &&
	       r->x >= 0.0f && r->y >= 0.0f &&
	       r->x + r->w <= (float)R15_SCREEN_W &&
	       r->y + r->h <= (float)R15_SCREEN_H;
}

static void test_metric_sweep_non_overlap(void)
{
	bb_theme_pack pack = *theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	static const int borders[4] = { 0, 6, 10, 14 };
	int combos = 0;

	for (int b = 0; b < 4; b++) {
		pack.bottom.border_width = borders[b];
		pack.bottom.border_style = borders[b] == 0 ? BB_THEME_BORDER_NONE : BB_THEME_BORDER_WOOD;
		for (int rh = BB_THEME_ROW_H_MIN; rh <= BB_THEME_ROW_H_MAX; rh++) {
			for (int ry = BB_THEME_RULE_Y_MIN; ry <= BB_THEME_RULE_Y_MAX; ry++) {
				pack.bottom.row_height = rh;
				pack.bottom.rule_offset_y = ry;
				for (int side = 0; side <= 1; side++) {
					r15_frame_geo f;
					r15_frame_layout(&pack, side, 1, &f);

					/* Option B Home: hero Continue strictly above 3 bottom rows, all baselines in bounds */
					r15_home_geo home;
					r15_home_layout(&pack, &f, true, &home);
					assert(rect_in_screen(&home.polaroid) && rect_in_screen(&home.polaroid_img));
					assert(rect_in_screen(&home.meta_box) && rect_in_screen(&home.slot_tag));
					assert(home.list.visible_rows == R15_HOME_MENU_ROWS);
					assert(home.polaroid.y + home.polaroid.h <= home.list.row_band[0].y);
					for (int i = 0; i < home.list.visible_rows; i++)
						assert(rect_in_screen(&home.list.row_band[i]));
					float hb1 = (float)r15_baseline_y(&pack, R15_SCR_HOME_HERO_LINE);
					float hb2 = (float)r15_baseline_y(&pack, R15_SCR_HOME_TITLE_LINE);
					float hb3 = (float)r15_baseline_y(&pack, R15_SCR_HOME_SUB_LINE);
					assert(hb1 >= home.meta_box.y && hb1 < hb2 && hb2 < hb3);
					assert(hb3 <= home.list.row_band[0].y);

					/* Home -> Continue: preview + 2px shadow strictly above list row 0, pills inside header */
					r15_continue_geo cont;
					r15_continue_layout(&pack, &f, &cont);
					assert(rect_in_screen(&cont.preview) && rect_in_screen(&cont.preview_img));
					assert(cont.list.visible_rows >= 3);
					assert(cont.preview.y + cont.preview.h + R15_SCR_SHADOW_OFF <= cont.list.row_band[0].y);
					for (int s = 0; s < R15_SLOT_PILL_COUNT; s++) {
						assert(rect_in_screen(&cont.slot_pills[s]));
						assert(cont.slot_pills[s].y + cont.slot_pills[s].h <= cont.preview.y);
					}

					/* System Shelf: header on screen, hero card above the list, title above meta,
					 * meta above the list, four rows always visible, never more than the cap */
					r15_shelf_geo sh;
					r15_shelf_layout(&pack, &f, true, &sh);
					assert(rect_in_screen(&sh.header));
					assert(rect_in_screen(&sh.photo_card) && rect_in_screen(&sh.photo_img));
					assert(rect_in_screen(&sh.title_band) && rect_in_screen(&sh.meta_band));
					assert(sh.list.visible_rows >= 4 && sh.list.visible_rows <= R15_SHELF_VISIBLE_ROWS);
					assert(sh.photo_card.y + sh.photo_card.h <= sh.list.row_band[0].y);
					assert(sh.photo_card.x + sh.photo_card.w <= sh.title_band.x);
					assert(sh.title_band.y + sh.title_band.h <= sh.meta_band.y + 0.01f);
					assert(sh.meta_band.y + sh.meta_band.h <= sh.list.row_band[0].y + 0.01f);
					assert(sh.title_band.x + sh.title_band.w <= sh.az.strip.x - R15_AZ_RAISE);
					assert(sh.az.strip.y >= sh.header.y + sh.header.h);
					for (int i = 0; i < sh.list.visible_rows; i++)
						assert(rect_in_screen(&sh.list.row_band[i]));
					assert(rect_in_screen(&sh.az.strip));

					/* Game Card: polaroid + 2px shadow strictly above list row 0, all 4 rows in screen */
					r15_game_card_geo gc;
					r15_game_card_layout(&pack, &f, &gc);
					assert(rect_in_screen(&gc.polaroid) && rect_in_screen(&gc.polaroid_img));
					assert(gc.list.visible_rows == R15_GAME_CARD_ROWS);
					assert(gc.polaroid.y + gc.polaroid.h + R15_SCR_SHADOW_OFF <= gc.list.row_band[0].y);
					for (int i = 0; i < gc.list.visible_rows; i++)
						assert(rect_in_screen(&gc.list.row_band[i]));
					combos++;
				}
			}
		}
	}
	printf("PASS: Metric sweep non-overlap & bounds (%d border x row_height x rule_offset x rail_side combinations)\n", combos);
}

static void test_play_pause_settings_notes_doodle(void)
{
	const bb_theme_pack *day = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	r15_frame_geo frame;
	r15_frame_layout(day, BB_THEME_RAIL_LEFT, 1, &frame);

	/* In-game play panel (round-16 option 3, 1x): the bar 4 px from the edge, 58 px cells; the pad
	 * 68..316 x 4..236 with the stick's circle (radius 54 + 6) at its centre; New 3DS: one 112 px box. */
	{
		r15_play_panel pp = { .ncells = 3, .labels = true,
			.cells = { { "pause", R15_ACT_ICON_PAUSE, "Pause", false }, { "ff", R15_ACT_ICON_FF, "Faster", false },
			           { "rewind", R15_ACT_ICON_REWIND, "Rewind", false } },
			.pad = R15_PP_PAD_STICK, .shown = 15u, .stick = true };
		r15_play_panel_geo g;
		r15_play_panel_layout(&pp, &g);
		assert(g.cells[0].x == 4.0f && g.cells[0].y == 4.0f && g.cells[0].w == 58.0f && g.cells[0].h == 77.0f);
		assert(g.cells[2].y == 158.0f && g.bar.h == 232.0f);   /* three cells, one connected group */
		assert(g.pad.x == 68.0f && g.pad.y == 4.0f && g.pad.w == 248.0f && g.pad.h == 232.0f);
		assert(g.cx == 192.0f && g.cy == 120.0f && R15_PP_WELL_R == 60);
		assert(g.parts[0].x == 68.0f && g.parts[0].w == 124.0f && g.parts[3].x == 192.0f && g.parts[3].y == 120.0f);
		float dx = 0.0f, dy = 0.0f;
		assert(r15_play_panel_hit(&pp, &g, 10.0f, 10.0f, &dx, &dy) == R15_PP_HIT_CELL + 0);
		assert(r15_play_panel_hit(&pp, &g, 30.0f, 158.0f, &dx, &dy) == R15_PP_HIT_CELL + 2);
		assert(r15_play_panel_hit(&pp, &g, 30.0f, 236.0f, &dx, &dy) == R15_PP_HIT_NONE);   /* under the bar: black */
		assert(r15_play_panel_hit(&pp, &g, 80.0f, 10.0f, &dx, &dy) == R15_PP_HIT_PART + 0);  /* L2 */
		assert(r15_play_panel_hit(&pp, &g, 310.0f, 10.0f, &dx, &dy) == R15_PP_HIT_PART + 1); /* R2 */
		assert(r15_play_panel_hit(&pp, &g, 80.0f, 230.0f, &dx, &dy) == R15_PP_HIT_PART + 2); /* L3 */
		assert(r15_play_panel_hit(&pp, &g, 310.0f, 230.0f, &dx, &dy) == R15_PP_HIT_PART + 3); /* R3 */
		/* the stick: the whole circle; a corner's touch area stops at it */
		assert(r15_play_panel_hit(&pp, &g, 192.0f + 59.0f, 120.0f, &dx, &dy) == R15_PP_HIT_STICK);
		assert(fabsf(dx - 1.0f) < 0.01f && fabsf(dy) < 0.01f);
		assert(r15_play_panel_hit(&pp, &g, 192.0f + 17.5f, 120.0f, &dx, &dy) == R15_PP_HIT_STICK);
		assert(fabsf(dx - 0.5f) < 0.01f);
		assert(r15_play_panel_hit(&pp, &g, 192.0f - 40.0f, 120.0f - 40.0f, &dx, &dy) == R15_PP_HIT_STICK);
		assert(r15_play_panel_hit(&pp, &g, 192.0f - 44.0f, 120.0f - 44.0f, &dx, &dy) == R15_PP_HIT_PART + 0);
		r15_play_panel_tilt(&g, 192.0f, 120.0f + 200.0f, &dx, &dy);   /* a held finger far away: full tilt that way */
		assert(fabsf(dx) < 0.01f && fabsf(dy - 1.0f) < 0.01f);
		/* touch targets never smaller than 0.9.5 (corners about 105 x 105, New 3DS R3 100 x 216) */
		assert(g.parts[0].w >= 105.0f && g.parts[0].h >= 105.0f);
		/* one binding owns the entire pad when the stick is hidden */
		pp.shown = 2u; pp.stick = false;
		r15_play_panel_layout(&pp, &g);
		assert(r15_play_panel_hit(&pp, &g, 80.0f, 10.0f, &dx, &dy) == R15_PP_HIT_PART + 1);
		assert(r15_play_panel_hit(&pp, &g, 192.0f, 120.0f, &dx, &dy) == R15_PP_HIT_PART + 1);
		/* mirrored (bar on the right): x flips, corners keep their names */
		pp.mirrored = true; pp.shown = 15u; pp.stick = true;
		r15_play_panel_layout(&pp, &g);
		assert(g.cells[0].x == 258.0f && g.pad.x == 4.0f && g.cx == 128.0f);
		assert(r15_play_panel_hit(&pp, &g, 300.0f, 10.0f, &dx, &dy) == R15_PP_HIT_CELL + 0);
		assert(r15_play_panel_hit(&pp, &g, 10.0f, 10.0f, &dx, &dy) == R15_PP_HIT_PART + 0);   /* L2 stays top left */
		assert(r15_play_panel_hit(&pp, &g, 240.0f, 10.0f, &dx, &dy) == R15_PP_HIT_PART + 1);
		/* New 3DS: only what it lacks: one tall box (R3), 248 x 232 */
		r15_play_panel nn = { .ncells = 3, .pad = R15_PP_PAD_TALL, .shown = 2u };
		r15_play_panel_layout(&nn, &g);
		assert(g.pad.x == 68.0f && g.pad.w == 248.0f && g.pad.h == 232.0f);
		assert(g.parts[1].w == 248.0f && g.parts[1].h == 232.0f);
		assert(r15_play_panel_hit(&nn, &g, 100.0f, 30.0f, &dx, &dy) == R15_PP_HIT_PART + 1);
		assert(r15_play_panel_hit(&nn, &g, 200.0f, 30.0f, &dx, &dy) == R15_PP_HIT_PART + 1);
		nn.shown = 3u;   /* both: two full-height columns */
		r15_play_panel_layout(&nn, &g);
		assert(g.parts[0].h == 232.0f && g.parts[1].x == 192.0f);
		/* Game Boy, GB Color, NES, GBA: the bar alone; the rest stays black and untouchable */
		r15_play_panel gb = { .ncells = 3 };
		r15_play_panel_layout(&gb, &g);
		assert(g.pad.w == 0.0f);
		for (int y = 0; y < 240; y += 6)
			for (int x = 70; x < 320; x += 6)
				assert(r15_play_panel_hit(&gb, &g, (float)x, (float)y, &dx, &dy) == R15_PP_HIT_NONE);
	}

	/* One look for a controller button in text: Hand-drawn shows the plain letter in the theme font, never the 3DS
	 * font's circled glyph ("(X) slot 1" on the Pause list, "Hold (Y) to look again"); other styles keep the glyphs */
	{
		bb_theme_pack sketch = *day, clean = *day;
		sketch.bottom.button_style = BB_THEME_BTN_SKETCH;
		clean.bottom.button_style = BB_THEME_BTN_CLEAN;
		assert(!strcmp(r15_plain_keys(&sketch, "\xee\x80\x82 slot 1"), "X slot 1"));
		assert(!strcmp(r15_plain_keys(&sketch, "Hold \xee\x80\x83 to look again"), "Hold Y to look again"));
		assert(!strcmp(r15_plain_keys(&sketch, "\xee\x80\x80\xee\x80\x81\xee\x80\x84\xee\x80\x85"), "ABLR"));
		const char *plain = "Resume";
		assert(r15_plain_keys(&sketch, plain) == plain);
		const char *glyph = "\xee\x80\x82 slot 1";
		assert(r15_plain_keys(&clean, glyph) == glyph);
	}

	/* A theme's own button pictures (btn_frame.png, optional btn_frame_active.png): one policy for layout and drawing */
	{
		/* an SD theme with only the normal picture: separate pictured buttons, the focused one framed by the normal
		 * picture and still marked by the theme's highlight (it kept no outline before) */
		assert(!r15_bar_linked(true, true));
		assert(r15_button_frame(false, true, false) == R15_FRAME_NORMAL);
		assert(r15_button_frame(true, true, false) == R15_FRAME_NORMAL && r15_button_marked(true, R15_FRAME_NORMAL));
		/* both pictures: the active one, with no extra highlight */
		assert(r15_button_frame(true, true, true) == R15_FRAME_ACTIVE && !r15_button_marked(true, R15_FRAME_ACTIVE));
		/* only the active picture: the connected bar stays, the focused cell shows the picture */
		assert(r15_bar_linked(true, false) && r15_button_frame(true, false, true) == R15_FRAME_ACTIVE);
		assert(r15_button_frame(false, false, true) == R15_FRAME_NONE && !r15_button_marked(false, R15_FRAME_NONE));
		/* no pictures: the connected bar in Hand-drawn, separate boxes in Clean */
		assert(r15_bar_linked(true, false) && !r15_bar_linked(false, false));
	}

	/* The connected bar (Hand-drawn style): cells share their dividers, so each is taller than the gapped box */
	{
		r15_rail_action pacts[R15_RAIL_SLOTS_STANDARD];
		int np = r15_settings_rail_actions(pacts, "Open", true, "Clear", true);
		r15_rail_geo linked, gapped;
		r15_frame_geo f2 = frame;
		assert(frame.connected);   /* Room is Hand-drawn */
		r15_rail_layout(&frame, pacts, np, &linked);
		f2.connected = false;
		r15_rail_layout(&f2, pacts, np, &gapped);
		for (int i = 1; i < linked.slot_count; i++)
			assert(linked.slots[i].rect.y == linked.slots[i - 1].rect.y + linked.slots[i - 1].rect.h);
		assert(linked.slots[0].rect.h > gapped.slots[0].rect.h);
		assert(linked.back_slot == gapped.back_slot);
		for (int i = 0; i < linked.slot_count; i++) {
			const r15_rect *r = &linked.slots[i].rect;
			if (linked.slots[i].occupied) assert(r15_rail_hit(&linked, r->x + 2.0f, r->y + 1.0f) == linked.slots[i].action_index);
		}
	}

	/* Pause: Option 2a 6-row rail + 8 ruled rows + Resume locked at bottom slot 5. */
	r15_rail_action pause_acts[R15_RAIL_SLOTS_COMPACT];
	r15_rail_geo pause_rail;
	r15_list_geo pause_list;
	r15_pause_rail_actions(pause_acts, true, true, false, true);
	r15_rail_layout(&frame, pause_acts, R15_RAIL_SLOTS_COMPACT, &pause_rail);
	r15_pause_layout(day, &frame, &pause_list);
	assert(pause_rail.compact && pause_rail.slot_count == 6 && pause_rail.back_slot == 5);
	assert(strcmp(pause_acts[pause_rail.slots[5].action_index].label, "Resume") == 0);
	assert(pause_list.visible_rows == R15_PAUSE_VISIBLE_ROWS);

	/* Settings: tight 8-row ruled list + Back locked at slot 3 even on 2- and 3-button pages! */
	r15_list_geo set_list;
	r15_settings_layout(day, &frame, &set_list);
	assert(set_list.visible_rows == R15_SETTINGS_VISIBLE_ROWS);

	r15_rail_action s2[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo sr2;
	int n2 = r15_settings_rail_actions(s2, "Open", false, NULL, false);
	assert(n2 == 2);
	r15_rail_layout(&frame, s2, n2, &sr2);
	assert(sr2.back_slot == 3 && sr2.slots[0].occupied && !sr2.slots[1].occupied && !sr2.slots[2].occupied && sr2.slots[3].occupied);
	assert(strcmp(s2[sr2.slots[3].action_index].label, "Back") == 0);

	r15_rail_action s3[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo sr3;
	int n3 = r15_settings_rail_actions(s3, "Change", true, "Default", false);
	assert(n3 == 3);
	r15_rail_layout(&frame, s3, n3, &sr3);
	assert(sr3.back_slot == 3 && sr3.slots[0].occupied && sr3.slots[1].occupied && !sr3.slots[2].occupied && sr3.slots[3].occupied);
	/* A: a page or a picker of 4+ choices opens (chevron); a choice that changes in place keeps its own arrows. */
	assert(s2[0].icon_id != s3[0].icon_id && s2[0].theme_icon != s3[0].theme_icon);
	assert(s2[0].icon_id == r15_icon_to_ui(R15_ACT_ICON_OPEN) && s3[0].icon_id == r15_icon_to_ui(R15_ACT_ICON_CHANGE));

	/* Notes & Doodle: Option 2a 6-row rails with Back locked at bottom slot 5. */
	r15_rail_action nacts[R15_RAIL_SLOTS_COMPACT], dacts[R15_RAIL_SLOTS_COMPACT];
	r15_rail_geo nrail, drail;
	r15_notes_rail_actions(nacts, R15_NOTES_TOOL_PENCIL, true, true);
	r15_rail_layout(&frame, nacts, R15_RAIL_SLOTS_COMPACT, &nrail);
	assert(nrail.compact && nrail.back_slot == 5);
	assert(strcmp(nacts[nrail.slots[0].action_index].label, "Pencil") == 0 && nacts[0].active);
	assert(strcmp(nacts[nrail.slots[5].action_index].label, "Back") == 0);

	r15_doodle_rail_actions(dacts, R15_DOODLE_TOOL_FINE, false, false);
	r15_rail_layout(&frame, dacts, R15_RAIL_SLOTS_COMPACT, &drail);
	assert(drail.compact && drail.back_slot == 5);
	assert(strcmp(dacts[drail.slots[1].action_index].label, "Fine") == 0 && dacts[1].active);
	assert(dacts[3].disabled && dacts[4].disabled);
	assert(strcmp(dacts[drail.slots[5].action_index].label, "Back") == 0);

	/* Player rail preference overrides via r15_frame_active(). */
	test_rail_side = -1;
	test_rail_labels = -1;
	r15_frame_geo active_f;
	r15_frame_active(&active_f);
	assert(active_f.rail_side == BB_THEME_RAIL_LEFT && active_f.show_labels);

	test_rail_side = 1;
	test_rail_labels = 0;
	r15_frame_active(&active_f);
	assert(active_f.rail_side == BB_THEME_RAIL_RIGHT && !active_f.show_labels);

	r15_rect canvas;
	r15_canvas_layout(&active_f, &canvas);
	assert(canvas.x >= active_f.content.x && canvas.x + canvas.w <= active_f.rail.x);

	/* Live pure-C99 touch dispatchers across all 7 screen groups. */
	test_rail_side = 0;
	test_rail_labels = 1;
	r15_frame_geo df;
	r15_frame_active(&df);
	r15_home_geo dh;
	r15_rail_action dha[R15_RAIL_SLOTS_STANDARD];
	r15_rail_geo dhr;
	r15_home_layout_active(R15_HOME_TAB_CONTINUE, true, &df, &dh, dha);
	r15_rail_layout(&df, dha, R15_RAIL_SLOTS_STANDARD, &dhr);
	int rhit = -1; bool chit = false;
	/* Left rail prompts fire their exact keys (A Play, Y Rescan, X Slots, START Quit). */
	assert(r15_home_touch_dispatch(R15_HOME_TAB_CONTINUE, true, 0, dhr.slots[0].rect.x + 5.0f, dhr.slots[0].rect.y + 5.0f, &rhit, &chit) == R15_KEY_A && rhit == -1);
	assert(r15_home_touch_dispatch(R15_HOME_TAB_CONTINUE, true, 0, dhr.slots[1].rect.x + 5.0f, dhr.slots[1].rect.y + 5.0f, &rhit, &chit) == R15_KEY_Y && rhit == -1);
	assert(r15_home_touch_dispatch(R15_HOME_TAB_CONTINUE, true, 0, dhr.slots[2].rect.x + 5.0f, dhr.slots[2].rect.y + 5.0f, &rhit, &chit) == R15_KEY_X && rhit == -1);
	assert(r15_home_touch_dispatch(R15_HOME_TAB_CONTINUE, true, 0, dhr.slots[3].rect.x + 5.0f, dhr.slots[3].rect.y + 5.0f, &rhit, &chit) == R15_KEY_START && rhit == -1);
	/* Option B right page: tapping hero focuses/re-taps Continue; tapping bottom 3 rows focuses/re-taps Collection/Share/Settings. */
	assert(r15_home_touch_dispatch(R15_HOME_TAB_CONTINUE, true, 0, dh.list.row_band[2].x + 10.0f, dh.list.row_band[2].y + 5.0f, &rhit, &chit) == 0 && rhit == R15_HOME_TAB_SETTINGS);
	assert(r15_home_touch_dispatch(R15_HOME_TAB_SETTINGS, true, 0, dh.list.row_band[2].x + 10.0f, dh.list.row_band[2].y + 5.0f, &rhit, &chit) == R15_KEY_A && rhit == R15_HOME_TAB_SETTINGS);
	assert(r15_home_touch_dispatch(R15_HOME_TAB_SETTINGS, true, 0, dh.polaroid.x + 10.0f, dh.polaroid.y + 10.0f, &rhit, &chit) == 0 && rhit == R15_HOME_TAB_CONTINUE && chit);
	assert(r15_home_touch_dispatch(R15_HOME_TAB_CONTINUE, true, 0, dh.polaroid.x + 10.0f, dh.polaroid.y + 10.0f, &rhit, &chit) == R15_KEY_A && rhit == R15_HOME_TAB_CONTINUE && chit);

	r15_continue_geo dc;
	r15_rail_action dca[R15_RAIL_SLOTS_STANDARD];
	r15_continue_layout_active(true, &df, &dc, dca);
	int pill = -1;
	assert(r15_continue_touch_dispatch(true, dc.slot_pills[2].x + 4.0f, dc.slot_pills[2].y + 4.0f, &pill, &rhit) == 0 && pill == (R15_SAVE_SLOTS ? 3 : -1));

	r15_shelf_geo dsh;
	r15_shelf_layout(day, &df, true, &dsh);
	uint32_t dmask = 0;
	for (int i = 0; i < R15_AZ_COUNT; i++) dmask |= (1u << i);
	r15_az_window_geo dwin;
	r15_az_window_layout(&dsh.az, 13, dmask, &dwin);
	assert(dwin.count == R15_AZ_VISIBLE && dwin.letters[0] == 10 && dwin.active_slot == 3);
	int az = -1, drhit = -1; bool sh_card = false;
	/* A thumb-index tab reports its letter; nothing else. */
	assert(r15_shelf_touch_dispatch(true, false, true, true, 13, dmask, 0, -1,
	                               dwin.slots[3].x + 2.0f, dwin.slots[3].y + 2.0f,
	                               &az, &sh_card, &drhit) == 0 && az == 13 && !sh_card && drhit == -1);
	/* The gap between tabs is swallowed: an empty column never opens a game. */
	assert(r15_shelf_touch_dispatch(true, false, true, true, 13, dmask, 0, -1,
	                               dsh.az.strip.x + 2.0f, dwin.slots[1].y - 0.5f,
	                               &az, &sh_card, &drhit) == 0 && az == -1 && drhit == -1);
	/* A list row reports its absolute index through the scroll; re-tapping the chosen row asks for A. */
	int want = 11 - dsh.list.visible_rows + 1;   /* the row under row_band[0] while row 11 is selected */
	assert(r15_shelf_touch_dispatch(true, true, true, true, 13, dmask, 12, 11,
	                               dsh.list.row_band[0].x + 8.0f, dsh.list.row_band[0].y + 4.0f,
	                               &az, &sh_card, &drhit) == 0 && drhit == want && !sh_card);
	assert(r15_shelf_touch_dispatch(true, true, true, true, 13, dmask, 12, 11,
	                               dsh.list.row_band[dsh.list.visible_rows - 1].x + 8.0f,
	                               dsh.list.row_band[dsh.list.visible_rows - 1].y + 4.0f,
	                               &az, &sh_card, &drhit) == R15_KEY_A && drhit == 11);
	/* The hero card and its caption bands still ask for A when there is a game. */
	assert(r15_shelf_touch_dispatch(true, false, true, true, 13, dmask, 0, -1,
	                               dsh.photo_card.x + 8.0f, dsh.photo_card.y + 8.0f,
	                               &az, &sh_card, &drhit) == R15_KEY_A && sh_card && drhit == -1);
	assert(r15_shelf_touch_dispatch(true, false, true, true, 13, dmask, 0, -1,
	                               dsh.title_band.x + 8.0f, dsh.title_band.y + 4.0f,
	                               &az, &sh_card, &drhit) == R15_KEY_A && sh_card);
	/* With no game the hero card asks for nothing. */
	assert(r15_shelf_touch_dispatch(false, false, true, true, 13, dmask, 0, -1,
	                               dsh.photo_card.x + 8.0f, dsh.photo_card.y + 8.0f,
	                               &az, &sh_card, &drhit) == 0 && sh_card);

	r15_game_card_geo dgc;
	r15_game_card_layout(day, &df, &dgc);
	assert(r15_game_card_touch_dispatch(false, dgc.list.row_band[2].x + 8.0f, dgc.list.row_band[2].y + 4.0f, &pill, &rhit) == 0 && rhit == 2);

	int prail_idx = -1;
	assert(r15_pause_touch_dispatch(true, true, false, true, pause_rail.slots[5].rect.x + 5.0f, pause_rail.slots[5].rect.y + 5.0f, &prail_idx, &rhit) == R15_KEY_B && prail_idx == 5);
	assert(r15_settings_touch_dispatch("Change", true, "Default", false, sr3.slots[3].rect.x + 5.0f, sr3.slots[3].rect.y + 5.0f, &rhit) == R15_KEY_B);
	assert(r15_doodle_touch_dispatch(R15_DOODLE_TOOL_SOFT, true, true, false, drail.slots[5].rect.x + 5.0f, drail.slots[5].rect.y + 5.0f) == 5);

	/* Redundant eyebrow suppression: never repeat the title in the right-side eyebrow. */
	assert(r15_header_eyebrow("Settings", "SETTINGS") == NULL);
	assert(r15_header_eyebrow("Settings", "Settings") == NULL);
	assert(r15_header_eyebrow("Settings", "") == NULL);
	assert(r15_header_eyebrow("Settings", NULL) == NULL);
	assert(!strcmp(r15_header_eyebrow("Customize", "SETTINGS"), "SETTINGS"));
	assert(!strcmp(r15_header_eyebrow("Settings", "THIS GAME"), "THIS GAME"));
	assert(!strcmp(r15_header_eyebrow("PlayStation", "COLLECTION"), "COLLECTION"));

	/* Regression: every compact 6-row rail action (Pause, Save Slots, Notes, Doodle) has enough label_max_w
	 * to render its full label cleanly without ellipsis truncation (~7px conservative max char width at 0.38f). */
	{
		bb_slot_ui_state slot_st;
		bb_slot_ui_init(&slot_st, "Test", 1, true);
		slot_st.slots[0].generation = 1;
		r15_rail_action slot_acts[R15_RAIL_SLOTS_COMPACT];
		bb_slot_ui_rail_actions(&slot_st, slot_acts);
		r15_rail_geo slot_rail;
		r15_rail_layout(&frame, slot_acts, R15_RAIL_SLOTS_COMPACT, &slot_rail);

		const r15_rail_action *all_acts[4] = { pause_acts, slot_acts, nacts, dacts };
		const r15_rail_geo *all_rails[4] = { &pause_rail, &slot_rail, &nrail, &drail };
		for (int g = 0; g < 4; g++) {
			assert(all_rails[g]->compact && all_rails[g]->slot_count == R15_RAIL_SLOTS_COMPACT);
			for (int s = 0; s < R15_RAIL_SLOTS_COMPACT; s++) {
				const r15_rail_slot *sl = &all_rails[g]->slots[s];
				assert(sl->occupied);
				const char *lbl = all_acts[g][sl->action_index].label;
				assert(lbl && lbl[0]);
				float needed_w = (float)strlen(lbl) * 7.0f;
				assert(sl->label_max_w >= needed_w);
			}
		}
	}

	puts("PASS: Play screen, Pause, Settings (8-row + Back lock), Notes, Doodle, touch dispatchers, and rail overrides");
}

static void test_bar_card_adapter(void)
{
	const bb_theme_pack *day = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
	assert(day);

	/* 1. Back (KEY_B) is ALWAYS locked to slot 3 (bottom), regardless of bar order or button count. */
	const r15_bar_button b2[2] = {
		{ R15_KEY_B, "Back", 7, false },
		{ R15_KEY_A, "Select", 17, false }
	};
	r15_rail_action acts[R15_RAIL_SLOTS_STANDARD];
	int n2 = r15_bar_card_rail_actions(b2, 2, acts);
	assert(n2 == 2);
	assert(acts[0].key == R15_KEY_A && strcmp(acts[0].badge, "A") == 0 && acts[0].icon_id == 17 && !acts[0].is_back);
	assert(acts[1].key == R15_KEY_B && strcmp(acts[1].badge, "B") == 0 && acts[1].icon_id == 7 && acts[1].is_back);

	r15_frame_geo fleft, fright;
	r15_frame_layout(day, BB_THEME_RAIL_LEFT, 1, &fleft);
	r15_frame_layout(day, BB_THEME_RAIL_RIGHT, 0, &fright);
	assert(fleft.rail_side == BB_THEME_RAIL_LEFT && fleft.show_labels);
	assert(fright.rail_side == BB_THEME_RAIL_RIGHT && !fright.show_labels);

	r15_frame_geo question = fright;
 r15_bar_labels(&question, b2, n2);
 assert(!question.show_labels);
 r15_bar_button answers[] = {b2[0], b2[1]};
 answers[0].flags = R15_BAR_ANSWERS;
 r15_bar_labels(&question, answers, n2);
 assert(question.show_labels);

 r15_rail_geo r2l, r2r;
	r15_rail_layout(&fleft, acts, n2, &r2l);
	r15_rail_layout(&fright, acts, n2, &r2r);
	assert(r2l.back_slot == 3 && r2l.slots[0].occupied && !r2l.slots[1].occupied && !r2l.slots[2].occupied && r2l.slots[3].occupied);
	assert(acts[r2l.slots[0].action_index].key == R15_KEY_A);
	assert(acts[r2l.slots[3].action_index].key == R15_KEY_B);
	assert(r2r.back_slot == 3 && r2r.slots[3].rect.x > fleft.rail.x);

	/* 4-button bar (e.g. Pause settings: B, Left, Right, X) maps Left/Right/X to slots 0..2 and B to slot 3. */
	const r15_bar_button b4[4] = {
		{ R15_KEY_B, "Back", 7, false },
		{ R15_KEY_LEFT, "Prev", 4, false },
		{ R15_KEY_RIGHT, "Next", 5, false },
		{ R15_KEY_X, "Default", 15, true }
	};
	int n4 = r15_bar_card_rail_actions(b4, 4, acts);
	assert(n4 == 4);
	assert(acts[0].key == R15_KEY_LEFT && strcmp(acts[0].badge, "<") == 0);
	assert(acts[1].key == R15_KEY_RIGHT && strcmp(acts[1].badge, ">") == 0);
	assert(acts[2].key == R15_KEY_X && strcmp(acts[2].badge, "X") == 0 && acts[2].active);
	assert(acts[3].key == R15_KEY_B && acts[3].is_back);
	r15_rail_geo r4;
	r15_rail_layout(&fleft, acts, n4, &r4);
	assert(r4.back_slot == 3 && acts[r4.slots[3].action_index].key == R15_KEY_B);

	/* Single-button bar with NO KEY_B (e.g. What's New Done button) sits at slot 0. */
	const r15_bar_button b1[1] = { { R15_KEY_A, "Done", 0, false } };
	int n1 = r15_bar_card_rail_actions(b1, 1, acts);
	assert(n1 == 1 && acts[0].key == R15_KEY_A && !acts[0].is_back && acts[0].icon_id != 0);

	/* 2. Notice reserves the bottom line cleanly; scroll clamps for both selected and read-only cards. */
	r15_list_geo l_plain, l_notice;
	r15_bar_card_layout(day, &fleft, false, &l_plain);
	r15_bar_card_layout(day, &fleft, true, &l_notice);
	assert(l_plain.visible_rows == R15_SETTINGS_VISIBLE_ROWS);
	assert(l_notice.visible_rows == R15_SETTINGS_VISIBLE_ROWS - 1);
	assert(r15_bar_card_scroll(20, l_plain.visible_rows, 0, 0) == 0);
	assert(r15_bar_card_scroll(20, l_plain.visible_rows, 15, 0) == 15 - l_plain.visible_rows + 1);
	assert(r15_bar_card_scroll(20, l_plain.visible_rows, -1, 99) == 20 - l_plain.visible_rows);
	assert(r15_bar_card_scroll(3, l_plain.visible_rows, 2, 0) == 0);

	/* 3. Touch dispatch: rail tap (both Left and Right), row tap, already-selected row tap -> KEY_A. */
	const r15_bar_button b3[3] = {
		{ R15_KEY_B, "Back", 7, false },
		{ R15_KEY_A, "Select", 17, false },
		{ R15_KEY_Y, "Custom", 11, false }
	};
	for (int side = 0; side <= 1; side++) {
		test_rail_side = side;
		test_rail_labels = side == 0 ? 1 : 0;
		r15_frame_geo df;
		r15_frame_active(&df);
		assert(df.rail_side == (side == 0 ? BB_THEME_RAIL_LEFT : BB_THEME_RAIL_RIGHT));
		assert(df.show_labels == (side == 0));

		r15_rail_action dacts[R15_RAIL_SLOTS_STANDARD];
		r15_rail_geo drail;
		int dn = r15_bar_card_rail_actions(b3, 3, dacts);
		r15_rail_layout(&df, dacts, dn, &drail);
		assert(drail.back_slot == 3);

		r15_list_geo dlist;
		r15_bar_card_layout(day, &df, false, &dlist);

		int sel = 0;
		/* Tap Back at slot 3 -> KEY_B, selection untouched. */
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 12, &sel, 0,
			drail.slots[3].rect.x + 5.0f, drail.slots[3].rect.y + 5.0f) == R15_KEY_B);
		assert(sel == 0);

		/* Tap Y at slot 1 -> KEY_Y. */
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 12, &sel, 0,
			drail.slots[1].rect.x + 5.0f, drail.slots[1].rect.y + 5.0f) == R15_KEY_Y);

		/* Tap A at slot 0 -> KEY_A. */
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 12, &sel, 0,
			drail.slots[0].rect.x + 5.0f, drail.slots[0].rect.y + 5.0f) == R15_KEY_A);

		/* Tap row 2 (unselected) -> moves sel to 2, returns 0. */
		float rx = dlist.row_band[2].x + 10.0f, ry = dlist.row_band[2].y + 4.0f;
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 12, &sel, 0, rx, ry) == 0 && sel == 2);

		/* Tap row 2 again (already selected) -> returns KEY_A! */
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 12, &sel, 0, rx, ry) == R15_KEY_A && sel == 2);

		/* Scrolled list: sel = 11 -> scroll = 11 - visible_rows + 1; tapping visual row 0 selects scroll. */
		sel = 11;
		int exp_scroll = r15_bar_card_scroll(12, dlist.visible_rows, sel, 0);
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 12, &sel, 0,
			dlist.row_band[0].x + 10.0f, dlist.row_band[0].y + 4.0f) == 0 && sel == exp_scroll);

		/* Notice line area: tapping below the reserved notice rows does not hit a row. */
		sel = 0;
		assert(r15_bar_card_touch_dispatch(b3, 3, true, 12, &sel, 0,
			dlist.row_band[dlist.visible_rows - 1].x + 10.0f,
			dlist.row_band[dlist.visible_rows - 1].y + 4.0f) == 0 && sel == 0);

		/* Capped visible rows (Theme picker preview reserve): tapping row 4+ (thumbnail area) does not hit. */
		sel = 0;
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 12, &sel, R15_THEME_PICKER_MAX_ROWS,
			dlist.row_band[R15_THEME_PICKER_MAX_ROWS].x + 10.0f,
			dlist.row_band[R15_THEME_PICKER_MAX_ROWS].y + 4.0f) == 0 && sel == 0);
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 12, &sel, R15_THEME_PICKER_MAX_ROWS,
			dlist.row_band[R15_THEME_PICKER_MAX_ROWS - 1].x + 10.0f,
			dlist.row_band[R15_THEME_PICKER_MAX_ROWS - 1].y + 4.0f) == 0 && sel == R15_THEME_PICKER_MAX_ROWS - 1);

		/* Read-only card (sel == NULL, nrows == 0): rail tap still fires KEY_B. */
		assert(r15_bar_card_touch_dispatch(b3, 3, false, 0, NULL, 0,
			drail.slots[3].rect.x + 5.0f, drail.slots[3].rect.y + 5.0f) == R15_KEY_B);
	}
	test_rail_side = -1;
	test_rail_labels = -1;
	puts("PASS: Shared R15 bar-card adapter (Back slot 3 lock, Left/Right flip, labels toggle, rail/row/re-tap dispatch)");
}

/* The shared Pause drawer and its hit test must agree even on the edges
 * of the three icon-only actions, whose key result is always zero. */
static void test_pause_rail_targets(void)
{
 const uint32_t keys[] = {R15_KEY_X, R15_KEY_Y, 0, 0, 0, R15_KEY_B};
 const char *labels[] = {"Save","Load","Rewind","Faster","Cheats","Resume"};
 for (int side=0; side<=1; side++) for (int show=0; show<=1; show++) {
  test_rail_side=side;
  test_rail_labels=show;
  r15_frame_geo frame;
  r15_frame_active(&frame);
  for (int mask=0; mask<4; mask++) {
   r15_rail_action acts[R15_RAIL_SLOTS_COMPACT];
   r15_pause_rail_actions(acts,mask&1,mask&2,false,true);
   r15_rail_geo rail;
   r15_rail_layout(&frame,acts,R15_RAIL_SLOTS_COMPACT,&rail);
   assert(rail.slot_count==6 && rail.back_slot==5);
   for (int i=0; i<6; i++) {
    bool dim=(i==1 && !(mask&1)) || (i==2 && !(mask&2));
    assert(!strcmp(acts[i].label,labels[i]) && acts[i].disabled==dim);
    r15_rect r=rail.slots[i].rect;
    for (int edge=0; edge<2; edge++) {
     int slot, row;
     float x=r.x+(edge?r.w-1:0), y=r.y+(edge?r.h-1:0);
     uint32_t key=r15_pause_touch_dispatch(mask&1,mask&2,false,true,x,y,&slot,&row);
     assert(key==(dim?0:keys[i]) && slot==(dim?-1:i) && row==-1);
    }
   }
  }
 }
 test_rail_side=test_rail_labels=-1;
}

/* A disc row has five actions. Exercise the real compact rail and scroll
 * calculation, including a transient saving notice and an offscreen Quit. */
static void test_pause_card_targets(void)
{
 const bb_theme_pack *day = theme_pack_builtin(BB_THEME_BASE_ROOM_DAY);
 const r15_bar_button bar[] = {
  {R15_KEY_B,"Resume",R15_ACT_ICON_PLAY,false}, {R15_KEY_X,"Save",R15_ACT_ICON_SAVE,false},
  {R15_KEY_LEFT,"Disc",0,false}, {R15_KEY_RIGHT,"Disc",0,false}, {R15_KEY_A,"Insert",R15_ACT_ICON_DISC,false}
 };
 for (int side=0; side<=1; side++) for (int labels=0; labels<=1; labels++) {
  test_rail_side=side;
  test_rail_labels=labels;
  r15_frame_geo frame;
  r15_frame_active(&frame);
  for (int count=3; count<=5; count+=2) {
   r15_bar_button buttons[5];
   memcpy(buttons,bar,sizeof(bar));
   if (count==3) buttons[2]=(r15_bar_button){R15_KEY_A,"Select",R15_ACT_ICON_OPEN,false};
   r15_rail_action acts[R15_RAIL_MAX_ACTIONS];
   int n=r15_bar_card_rail_actions(buttons,count,acts);
   assert(n==count);
   r15_rail_geo rail;
   r15_rail_layout(&frame,acts,n,&rail);
   assert(rail.compact==(count==5) && rail.back_slot==rail.slot_count-1);
   r15_rail_geo tags=rail;
   r15_tag_layout(&tags,labels);
   assert(tags.tags && !rail.tags);
   for (int i=0;i<rail.slot_count;i++) {
    r15_rect t=r15_tag_rect(frame.rail,rail.slot_count,i);
    const r15_rail_slot *slot=&tags.slots[i];
    assert(!memcmp(&slot->rect,&rail.slots[i].rect,sizeof(slot->rect)));
    assert(slot->icon_cy>=t.y+10 && slot->label_y<=t.y+t.h-8);
    assert(slot->label_cx-slot->label_max_w/2>=t.x+3);
    assert(slot->badge_rect.x+slot->badge_rect.w<=t.x+t.w-3);
    if (i) {
     r15_rect prev=r15_tag_rect(frame.rail,rail.slot_count,i-1);
     assert(t.y-prev.y-prev.h>=4);
    }
   }
   for (int i=0;i<rail.slot_count;i++) {
    r15_rect r=rail.slots[i].rect;
    int sel=7;
    uint32_t expect=i==rail.back_slot?R15_KEY_B:i<count-1?buttons[i+1].key:0;
    for (int edge=0;edge<2;edge++) {
     float x=r.x+(edge?r.w-1:0), y=r.y+(edge?r.h-1:0);
     assert(r15_bar_card_touch_dispatch(buttons,n,false,12,&sel,0,x,y)==expect && sel==7);
    }
   }
   for (int saving=0;saving<=1;saving++) {
    r15_list_geo list;
    r15_bar_card_layout(day,&frame,saving,&list);
    for (int row=0;row<12;row++) {
     int sel=row?row-1:1;
     int scroll=r15_bar_card_scroll(12,list.visible_rows,sel,0);
     if (row-scroll>=list.visible_rows) sel=row;
     scroll=r15_bar_card_scroll(12,list.visible_rows,sel,0);
     r15_rect r=list.row_band[row-scroll];
     float x=r.x+r.w/2, y=r.y+r.h/2;
     if (sel!=row) assert(!r15_bar_card_touch_dispatch(buttons,n,saving,12,&sel,0,x,y) && sel==row);
     assert(r15_bar_card_touch_dispatch(buttons,n,saving,12,&sel,0,x,y)==R15_KEY_A && sel==row);
    }
   }
  }
 }
 test_rail_side=test_rail_labels=-1;
}

int main(void)
{
	theme_pack_registry_clear();
	test_home_and_continue();
	test_shelf_and_game_card();
	test_az_window();
	test_save_slots_ui();
	test_metric_sweep_non_overlap();
	test_play_pause_settings_notes_doodle();
	test_bar_card_adapter();
	test_pause_rail_targets();
	test_pause_card_targets();
	puts("ALL R15 SCREEN TESTS PASSED");
	return 0;
}
