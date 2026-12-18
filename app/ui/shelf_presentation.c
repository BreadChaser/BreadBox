/* Shared shelf presentation and its exit diagnostic. */
#include "app_log.h"
#include "bb_index.h"
#include "bb_setup_view.h"
#include "cold_code.h"
#include "covers.h"
#include "list_look.h"
#include "shelf.h"
#include "theme.h"
#include "ui.h"

BB_MENU_CODE bool shelf_present_scan_error(void)
{
	static unsigned told;
	unsigned scans = bb_index_scans();
	if (bb_index_status() != BB_INDEX_ERROR || scans == told) return false;
	told = scans;
	ui_confirm_notice("Some games may be missing",
		"BreadBox couldn't read part of your games folder. Check the SD card, then hold Y in your collection to check it again.",
		"A  Back", NULL, false);
	return true;
}

PSX3D_COLD static void list_preload_neighbors(const shelf_view *view)
{
	int reach = covers_list_preload_reach();
	if (reach < 2 || view->level != SHELF_ONE || !view->nrows || view->row >= view->nrows) return;
	const shelf_row *row = &view->rows[view->row];
	if (!row->n) return;
	int at = view->sel[view->row];
	if (at < 0 || at >= row->n) return;
	for (int d = 2; d <= reach; d++)
		for (int side = 0; side < 2; side++) {
			int i = at + (side ? -d : d);
			if (i >= 0 && i < row->n && row->box[i].cover >= 0)
				covers_preload(row->box[i].cover);
		}
}

BB_MENU_CODE void shelf_draw_with_cover_status(const shelf_view *view)
{
	if (theme_is_room()) shelf_scene_top(view);
	else {
		list_look_library_top(view);
		list_preload_neighbors(view);
	}
	if (view->level != SHELF_ONE || !view->nrows) return;
	const shelf_row *row = &view->rows[view->row];
	if (row->n) bb_setup_draw_selected_cover(row->box[view->sel[view->row]].cover);
}

BB_MENU_CODE void shelf_log_leave(const shelf_view *view,int result)
{
	log_printf("shelf: return result=%d row=%d wall=%d linear=%luK\n",
		result, view->row, view->hsel, (unsigned long)(linearSpaceFree() / 1024));
}
