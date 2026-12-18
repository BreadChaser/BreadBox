/* Save Slots screen C2D renderer driven 100% by bb_theme_pack and r15_chrome.
 * Zero raw numeric literals and zero raw RGB constructors (tests/ui_consistency). */

void bb_slot_ui_draw(const bb_theme_pack *pack, const r15_frame_geo *frame,
                     const bb_slot_ui_state *st)
{
	if (!pack || !frame || !st) return;
	bb_slot_ui_layout_geo geo;
	bb_slot_ui_row rows[BB_SLOT_UI_ROW_COUNT];
	r15_row_view view[BB_SLOT_UI_ROW_COUNT];

	bb_slot_ui_layout(pack, frame, st, &geo);
	bb_slot_ui_build_rows(st, rows);
	for (int i = R15_ZERO; i < BB_SLOT_UI_ROW_COUNT; i++) {
		view[i].label = rows[i].label;
		view[i].value = rows[i].value;
		view[i].heading = false;
		view[i].dim = rows[i].dim;
		view[i].accent_value = rows[i].active;
	}

	r15_chrome_draw_surface(pack, frame);
	r15_chrome_draw_rail(pack, frame, &geo.rail, geo.actions, R15_RAIL_SLOTS_COMPACT);
	r15_draw_header(pack, frame, st->game_title, "SAVE SLOTS");
	r15_draw_list_rows(pack, &geo.list, view, BB_SLOT_UI_ROW_COUNT, R15_ZERO, st->selected_row);
}
