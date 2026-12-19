/* The notebook clipped the warning off the end of "32 moved · 1 games unchecked". */
#include <assert.h>
#include "../../modules/resident/setup_view.c"

static bb_setup_save_progress progress = {.state = BB_WORK_FAILED, .total_known = true, .done = 215, .total = 215};
static void read_saves(bb_setup_save_progress *out) { *out = progress; }
static int games(void) { return 66; }
static bb_index_status_t complete(char *path, size_t cap, unsigned *entries, bool *cache)
{
	(void)path; (void)cap; (void)entries;
	*cache = false;
	return BB_INDEX_COMPLETE;
}

static bool plain(void) { return false; }
static uint32_t ink(bool room) { (void)room; return 0; }
static dp_check_state checked(void) { return DP_CHECK_DONE; }

int main(void)
{
	const bb_setup_view_io io = {.snprintf = snprintf, .bb_setup_read_saves = read_saves,
		.theme_is_room = plain, .ink = ink, .datapack_check_status = checked,
		.bb_index_scan_progress = complete, .bb_system_total = games};
	setup_page page = {.io = &io, .held = true};
	progress.unchecked = 1;
	snapshot(&page);
	assert(!strcmp(page.saves, "1 game unchecked"));
	progress.unchecked = 12;
	snapshot(&page);
	assert(!strcmp(page.saves, "12 games unchecked"));
	progress.receipt_failed = true;
	snapshot(&page);
	assert(!strcmp(page.saves, "SD card is full"));
	/* The value column cut "6 of 20 moved · 14 left" to "6 of 20 moved · 14…": the line stays within 18 characters. */
	progress = (bb_setup_save_progress){.state = BB_WORK_ACTIVE, .total_known = true, .done = 6, .total = 20};
	snapshot(&page);
	assert(!strcmp(page.saves, "6 of 20 moved"));
	progress.done = 2000; progress.total = 2769;
	snapshot(&page);
	assert(!strcmp(page.saves, "2000 of 2769") && strlen(page.saves) <= 18);
	progress.done = 998; progress.total = 999;
	snapshot(&page);
	assert(strlen(page.saves) <= 18);
	progress = (bb_setup_save_progress){.state = BB_WORK_WAITING};
	snapshot(&page);
	assert(!strcmp(page.saves, "Checking..."));
	progress = (bb_setup_save_progress){.state = BB_WORK_FAILED, .total_known = true, .done = 215, .total = 215, .unchecked = 12, .receipt_failed = true};
	setup_rows rows = {0};
	page.rows = &rows;
	page.held = false;
	page.setup = page.box_art.planned = true;
	page.box_art.total = page.box_art.ready = 1;
	page.move = (bb_setup_save_progress){.state = BB_WORK_WAITING};
	work_rows(&page);
	assert(rows.n == BB_WORK_COUNT);
	page.move.state = BB_WORK_DONE;
	rows.n = 0;
	work_rows(&page);
	assert(!strcmp(rows.label[BB_WORK_COUNT], "Setup complete"));
	page.move.retained = 1;
	rows.n = 0;
	work_rows(&page);
	assert(!strcmp(rows.label[BB_WORK_COUNT], "1 game uses old saves"));
	assert(!strcmp(rows.label[BB_WORK_COUNT+1], "Setup complete"));
	page.art[0].kind = BB_ART_BOX_TRANSFER;
	rows.n = 0;
	work_rows(&page);
	assert(!strcmp(rows.label[BB_WORK_COUNT+1], "Box art"));
	assert(!strcmp(rows.label[BB_WORK_COUNT+2], "Setup complete"));
	page.art[1].kind = BB_ART_SPINE_TRANSFER;
	page.move.retained = 2;
	rows.n = 0;
	work_rows(&page);
	assert(strstr(rows.value[1], "2 games use old saves"));
	assert(!strcmp(rows.label[BB_WORK_COUNT], "Box art"));
	assert(!strcmp(rows.label[BB_WORK_COUNT+1], "Spine logo"));
	assert(!strcmp(rows.label[BB_WORK_COUNT+2], "Setup complete"));
	return 0;
}
