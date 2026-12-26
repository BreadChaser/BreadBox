/* Menu-only dispatch into the transient save slots image. */
#if defined(__3DS__) && defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "save_slots_overlay.h"
#include "menu_overlay.h"
#include "bb_gen_internal.h"
#include "bb_progress_owner.h"
#include "cold_code.h"
#include "bb_loading.h"
#include "ui_guard.h"
#include "bb_system.h"
#include "bb_progress_build.h"
#include "app_log.h"
#include <minizip/unzip.h>
#include "ui.h"
#include "ui_words.h"
#include "ui_format.h"
#include "question_text.h"
#include "app_input.h"
#include "platform_video.h"
#include "r15_screens.h"
#include <stdio.h>
#include <time.h>
#include <stdlib.h>
#include <string.h>

BB_MENU_OBJECT_TEXT_CONST;

bool bb_session_active(void);
bool bb_save_writers_busy(void);
void bb_save_slots_forget(void);   /* bb_slot_look.c: the card's slot looks, read again */

void bb_later_continue_changed(void);
void ui_begin_text(void);

typedef struct {
	const char *title;
	int percent;
} import_prog_state;

static BB_MENU_CODE void import_progress(void *arg)
{
	const import_prog_state *st = arg;
	r15_draw_progress_screen(st->title, UI_IMPORT_CANCEL, st->percent, true);
}

BB_MENU_CODE bool bb_slot_check_poll(unsigned done, unsigned total)
{
	static int last BB_LATE_BSS;
	static bool armed BB_MENU_BSS;
	bool launch = bb_loading_active();
	if (!done) armed = false;
	int percent = total ? (int)((uint64_t)(done > total ? total : done) * 100 / total) : -1;
	if (!done || !total || percent != last) {
		if (!gspHasGpuRight()) return false;
		if (launch) bb_loading_report(70 + (percent < 0 ? 0 : percent), 170, 1370, true);
		else {
			import_prog_state st = {total ? UI_IMPORT_CHECK : UI_IMPORT_SCAN, percent};
			ui_begin_text();
			video_present_vsync(false, ui_menu_top, import_progress, &st);
		}
		last = percent;
	}
	input_poll();
	u32 keys = input_keys_down();
	if (launch && bb_loading_visible() && ui_touch_armed(&armed, (input_keys_held() & KEY_TOUCH) != 0))
		keys = r15_progress_touch(keys);
	return !(keys & KEY_B);
}

static BB_MENU_CODE bool import_date(const char *path, char out[24])
{
	uint64_t stamp;
	if (R_FAILED(archive_getmtime(path, &stamp)) || !stamp) return false;
	time_t when = (time_t)stamp;
	ui_format_file_day(out, when, time(NULL));
	return true;
}

static BB_MENU_CODE bbg_result slots_dispatch(bb_slot_request *request, const bb_shell_ops *shell)
{
	static char *last_folder BB_LATE_BSS;
	static const bb_save_slots_imports common = {
		.last_folder = &last_folder, .date = import_date,
		.lease_valid = bbg_lease_valid, .recover_game = bbg_recover, .receipt = bbp_slot_receipt_state,
		.dir_stat = bbg_dir_stat, .hash_mem = bbg_hash_mem,
		.stage = bbg_stage_file, .install = bbg_install_file, .recover_file = bbg_recover_file,
		.open_dir = bbg_open_dir, .slurp = bbg_dir_slurp, .put = bbg_put, .hash = bbg_hash,
		.stat = bbfs_stat, .mkdir = bbfs_mkdir, .rename = bbfs_rename, .unlink = bbfs_unlink,
		.rmdir = bbfs_rmdir, .list = bbfs_list, .space = bbfs_free_bytes, .fence = bbg_fence,
		.free = free, .format = snprintf, .path = bbp_playthrough_path,
		.wrap = r15_dialog_wrap, .reading = bb_slot_check_poll, .zip_read = unzReadCurrentFile,
		.zip_end = unzCloseCurrentFile, .zip_close = unzClose,
		.alloc = malloc, .open_read = bbfs_open_read, .read = bbfs_read, .close = bbfs_close,
	};
	bb_save_slots_imports table;
	memcpy(&table, &common, sizeof table);
	if (shell) {
		table.import_ports = shell->slot_import_ports;
		table.identity = shell->slot_disc_identity;
		table.cart_header = shell->slot_cart_header;
		table.zip_open = shell->slot_open_archive;
	}
	const bb_overlay_imports imp = {BB_SAVE_SLOTS_ABI, sizeof table, &table};
	unsigned value = BBG_UNKNOWN;
	bb_overlay_status status = bb_menu_overlay_call("save_slots", BB_SAVE_SLOTS_TAG, &imp, request, &value);
	if (status != BB_OVERLAY_OK || value != BBG_OK)
		log_printf("slots: action %d slot %u -> overlay %d, answer %u\n", (int)request->action, request->target,
			(int)status, value);
	return status == BB_OVERLAY_OK ? (bbg_result)value : BBG_UNKNOWN;
}

BB_MENU_CODE bool bb_picture_browse(const bb_slot_picker *picker, char path[BBG_PATH])
{
	bb_slot_request request = {.action = BB_SLOT_PICTURE, .picker = picker, .picture = path};
	return slots_dispatch(&request, NULL) == BBG_OK && request.confirmed;
}

/* Recovery and play need no import adapters. */
static BB_MENU_CODE bbg_result slots_call(bb_slot_request *request)
{
	return slots_dispatch(request, NULL);
}

/* The menu's Save Slots: never while a game's session is open or saves are still being written. */
BB_MENU_CODE bbg_result bb_save_slots_manage(bb_slot_request *request)
{
	if (bb_session_active() || bb_save_writers_busy()) return BBG_BUSY;
	const char *id = request->game ? request->game->system : NULL;
	const bb_system_t *system = id ? bb_system_by_id(id) : NULL;
	const bb_shell_ops *shell = system ? system->shell : NULL;
	bbg_result r = bb_slot_card_ports(request, shell ? shell->slot_shared_ports : NULL);
	if (r == BBG_OK) r = slots_dispatch(request, shell);
	if (request->action == BB_SLOT_IMPORT && request->confirmed) bb_later_continue_changed();
	return r;
}

/* The slot engine's recover for the owner route outside launches (bbp_set_slot_ops), with the folder's own slot
 * descriptor (bbp_slot_game): the one the Save Slots screen gives the engine, so a journal left by either is finished
 * under the same names. */
static BB_MENU_CODE bbg_result launch_recover(const bbg_game *owner, const bbp_game *game)
{
	bb_slot_request req = {.action = BB_SLOT_RECOVER, .owner = owner, .game = game};
	return slots_call(&req);
}

static const bbp_slot_ops launch_ops = {.recover = launch_recover};

typedef struct {
	unsigned want;   /* the slot to play (0: the Active slot) */
	int answer;      /* bbp_launch_verified's: 0, or why nothing starts */
} prelaunch_ctx;

/* The launch's one look at the slots: BB_SLOT_PLAY, read only (not bb_save_slots_manage: the launch's session is
 * already marked active, and the owner route holds the game's reservation). */
static BB_MENU_CODE int prelaunch_job(const bbg_game *owner, const bbp_game *game, void *context)
{
	prelaunch_ctx *c = context;
	c->answer = bb_slot_verify_play(owner, game, c->want, slots_call);
	return 1;
}

/* Just before a launch begins, or with slot_after_open once the core has loaded the game (menu thread): the slot this launch plays, verified through the
 * system's own owner route (its Earlier saves operation) and kept in the launch's request (the route binds it). 0, or
 * why nothing starts (BBG_CHANGED: Home showed another slot). Nothing verified (a game without a folder yet, or a
 * system without that operation): the launch route decides as before. */
BB_MENU_CODE int bb_save_slots_prelaunch(const bb_system_t *system, const char *path, unsigned slot)
{
	prelaunch_ctx c = {.want = slot & BBP_LAUNCH_SHOWN ? 0 : slot & 0xFu};
	bb_save_slots_forget();   /* after any launch Home's Continue and the card read the slots again */
	if (system && system->shell && system->shell->earlier_saves && path && path[0]) {
		if (bbp_visit_owner(system->shell->earlier_saves, path, prelaunch_job, &c, false) == BBP_EARLIER_CANCELLED)
			return BBG_CHANGED;   /* back to the shelf without a launch error */
		log_printf("launch: prelaunch %s answer=%d\n", system->id, c.answer);
	}
	return c.answer;
}

void bb_save_slots_launch_bind(void) { bbp_set_slot_ops(&launch_ops); }
#endif
