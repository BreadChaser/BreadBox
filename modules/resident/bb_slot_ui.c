/* Save Slots screen state machine, layout, guarded slot actions, disk probe, and runner.
 * Pure C99 logic on host; C2D renderer included from components/bb_slot_ui.inc. */
#include "bb_slot_ui.h"
#include "question_text.h"
#include "ui_words.h"
#include "cold_code.h"
#include <stdio.h>
#include <string.h>

#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_slot_ui_io.h"
#ifdef __arm__
#include "mod_libc.h"
#endif

extern const bb_theme_pack *mod_theme_pack_active(void);
extern int mod_theme_assets_icon_slot_by_name(const char *name);
extern int mod_r15_icon_to_ui(int icon);
extern void mod_r15_frame_active(r15_frame_geo *out);
extern void mod_r15_rail_layout(const r15_frame_geo *frame, const r15_rail_action *actions,
                                int action_count, r15_rail_geo *out);
extern int mod_r15_rail_hit(const r15_rail_geo *geo, float x, float y);
extern void mod_r15_list_layout(const bb_theme_pack *pack, const r15_rect *content,
                                int header_lines, bool has_az_strip, r15_list_geo *out);
extern int mod_r15_list_hit(const r15_list_geo *geo, float x, float y);
extern void mod_r15_chrome_draw_surface(const bb_theme_pack *pack, const r15_frame_geo *frame);
extern void mod_r15_chrome_draw_rail(const bb_theme_pack *pack, const r15_frame_geo *frame,
                                     const r15_rail_geo *rail, const r15_rail_action *actions,
                                     int action_count);
extern void mod_r15_draw_header(const bb_theme_pack *pack, const r15_frame_geo *frame,
                                const char *title, const char *eyebrow);
extern void mod_r15_draw_list_rows(const bb_theme_pack *pack, const r15_list_geo *list,
                                   const r15_row_view *rows, int row_count,
                                   int scroll_row, int selected_row);
extern void mod_r15_draw_bar_card_screen(const char *title, const char *eyebrow,
                                         const char *notice,
                                         const r15_row_view *rows, r15_row_fn row_cb, void *ud,
                                         int nrows, int scroll_row, int sel,
                                         int max_visible,
                                         const r15_bar_button *bar, int nbar);
extern uint32_t mod_r15_bar_card_touch_dispatch(const r15_bar_button *bar, int nbar,
                                                bool has_notice, int nrows, int *sel,
                                                int max_visible, float x, float y);

#define theme_pack_active        mod_theme_pack_active
#define r15_icon_to_ui           mod_r15_icon_to_ui
#define r15_frame_active         mod_r15_frame_active
#define r15_rail_layout          mod_r15_rail_layout
#define r15_rail_hit             mod_r15_rail_hit
#define r15_list_layout          mod_r15_list_layout
#define r15_list_hit             mod_r15_list_hit
#define r15_chrome_draw_surface  mod_r15_chrome_draw_surface
#define r15_chrome_draw_rail     mod_r15_chrome_draw_rail
#define r15_draw_header          mod_r15_draw_header
#define r15_draw_list_rows       mod_r15_draw_list_rows
#define r15_draw_bar_card_screen mod_r15_draw_bar_card_screen
#define r15_bar_card_touch_dispatch mod_r15_bar_card_touch_dispatch

static const bb_slot_ui_io *slot_io;

void mod_slot_ui_bind(const bb_slot_ui_io *io)
{
	slot_io = (io && io->snprintf) ? io : NULL;
}

#define su_snprintf(...) (slot_io ? slot_io->snprintf(__VA_ARGS__) : -1)

#define bb_slot_ui_init                    mod_slot_ui_init
#define bb_slot_ui_slot_occupied           mod_slot_ui_slot_occupied
#define bb_slot_ui_selected_slot           mod_slot_ui_selected_slot
#define bb_slot_ui_rail_actions            mod_slot_ui_rail_actions
#define bb_slot_ui_layout                  mod_slot_ui_layout
#define bb_slot_ui_build_rows              mod_slot_ui_build_rows
#define bb_slot_ui_handle_key              mod_slot_ui_handle_key
#define bb_slot_ui_handle_touch            mod_slot_ui_handle_touch
#define bb_slot_ui_find_copy_target        mod_slot_ui_find_copy_target
#define bb_slot_ui_apply_use               mod_slot_ui_apply_use
#define bb_slot_ui_apply_copy              mod_slot_ui_apply_copy
#define bb_slot_ui_apply_rename            mod_slot_ui_apply_rename
#define bb_slot_ui_apply_delete            mod_slot_ui_apply_delete
#define bb_slot_ui_sync_manifest           mod_slot_ui_sync_manifest
#define bb_slot_ui_failure                 mod_slot_ui_failure
#define bb_slot_ui_prepare_request         mod_slot_ui_prepare_request
#define bb_slot_ui_confirm_delete          mod_slot_ui_confirm_delete
#define bb_slot_ui_confirm_overwrite       mod_slot_ui_confirm_overwrite
#define bb_slot_ui_draw                    mod_slot_ui_draw
#define bb_slot_ui_probe_cached            mod_slot_ui_probe_cached
#define bb_slot_ui_open_game               mod_slot_ui_open_game

extern void mod_slot_ui_draw(const bb_theme_pack *pack, const r15_frame_geo *frame,
                             const bb_slot_ui_state *st);
#else
#define su_snprintf snprintf
extern int theme_assets_icon_slot_by_name(const char *name) __attribute__((weak));
#endif

static void copy_str(char *dst, size_t cap, const char *src)
{
	if (!dst || !cap) return;
	if (!src) { dst[0] = '\0'; return; }
	su_snprintf(dst, cap, "%s", src);
}

static bool valid_slot(int slot_num)
{
	return slot_num >= 1 && slot_num <= BB_SLOT_UI_COUNT;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Copy goes only into an empty slot: replacing one is Delete (put back from Earlier saves), then Copy (no two-step
 * overwrite that is not one transaction). */
#define SLOT_UI_COPY_OVER 0
#else
#define SLOT_UI_COPY_OVER 1
#endif
int bb_slot_ui_find_copy_target(const bb_slot_ui_state *st, int source_slot, bool *needs_overwrite_confirm);

static void format_playtime(uint32_t seconds, char *out, size_t cap)
{
	if (!out || !cap) return;
	if (seconds < 60u) {
		su_snprintf(out, cap, "< 1 min");
		return;
	}
	uint32_t mins = seconds / 60u;
	uint32_t hrs = mins / 60u;
	mins %= 60u;
	if (hrs > 0u) su_snprintf(out, cap, "%uh %02um", (unsigned)hrs, (unsigned)mins);
	else su_snprintf(out, cap, "%u min", (unsigned)mins);
}

void bb_slot_ui_init(bb_slot_ui_state *st, const char *game_title,
                     int active_slot, bool has_earlier_saves)
{
	if (!st) return;
	memset(st, 0, sizeof(*st));
	copy_str(st->game_title, sizeof(st->game_title), game_title ? game_title : "Save slots");
	st->active_slot = valid_slot(active_slot) ? active_slot : 1;
	st->selected_row = st->active_slot - 1;
	st->has_earlier_saves = has_earlier_saves;
}

bool bb_slot_ui_slot_occupied(const bb_slot_ui_state *st, int slot_num)
{
	if (!st || !valid_slot(slot_num)) return false;
	return st->slots[slot_num - 1].generation != 0u;
}

int bb_slot_ui_selected_slot(const bb_slot_ui_state *st)
{
	if (!st) return 0;
	if (st->selected_row >= 0 && st->selected_row < BB_SLOT_UI_COUNT)
		return st->selected_row + 1;
	return 0;
}

static int slot_icon(const char *name)
{
#ifdef BB_RESIDENT_MODULE_BUILD
	return name ? mod_theme_assets_icon_slot_by_name(name) : -1;
#else
	return (name && theme_assets_icon_slot_by_name) ? theme_assets_icon_slot_by_name(name) : -1;
#endif
}

void bb_slot_ui_rail_actions(const bb_slot_ui_state *st,
                             r15_rail_action out[R15_RAIL_SLOTS_COMPACT])
{
	if (!out) return;
	memset(out, 0, sizeof(r15_rail_action) * R15_RAIL_SLOTS_COMPACT);
	int sel_slot = bb_slot_ui_selected_slot(st);
	bool on_slot = sel_slot > 0;
	bool occupied = on_slot && bb_slot_ui_slot_occupied(st, sel_slot);
	bool can_use = on_slot || (st && st->selected_row == BB_SLOT_UI_ROW_IMPORT) ||
	               (st && st->selected_row == BB_SLOT_UI_ROW_EARLIER && st->has_earlier_saves);

	out[0] = (r15_rail_action){
		.key = R15_KEY_A, .label = "Use", .badge = "A",
		.icon_id = r15_icon_to_ui(R15_ACT_ICON_CHECK), .theme_icon = slot_icon("check"),
		.is_back = false, .active = on_slot && st && sel_slot == st->active_slot,
		.disabled = !can_use
	};
	out[1] = (r15_rail_action){
		.key = R15_KEY_Y, .label = "Import", .badge = "Y",
		.icon_id = r15_icon_to_ui(R15_ACT_ICON_FOLDER), .theme_icon = slot_icon("import"),
		.is_back = false, .active = false, .disabled = false
	};
	out[2] = (r15_rail_action){
		.key = R15_KEY_X, .label = "Copy", .badge = "X",
		.icon_id = r15_icon_to_ui(R15_ACT_ICON_SAVE), .theme_icon = slot_icon("copy"),
		.is_back = false, .active = false,
		.disabled = !occupied || (!SLOT_UI_COPY_OVER && !bb_slot_ui_find_copy_target(st, sel_slot, NULL))
	};
	out[3] = (r15_rail_action){
		.key = R15_KEY_L, .label = "Rename", .badge = "L",
		.icon_id = r15_icon_to_ui(R15_ACT_ICON_CHANGE), .theme_icon = slot_icon("rename"),
		.is_back = false, .active = false, .disabled = !occupied
	};
	out[4] = (r15_rail_action){
		.key = R15_KEY_R, .label = "Delete", .badge = "R",
		.icon_id = r15_icon_to_ui(R15_ACT_ICON_TRASH), .theme_icon = slot_icon("trash"),
		.is_back = false, .active = false, .disabled = !occupied
	};
	out[5] = (r15_rail_action){
		.key = R15_KEY_B, .label = "Back", .badge = "B",
		.icon_id = r15_icon_to_ui(R15_ACT_ICON_BACK), .theme_icon = slot_icon("back"),
		.is_back = true, .active = false, .disabled = false
	};
}

void bb_slot_ui_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                       const bb_slot_ui_state *st, bb_slot_ui_layout_geo *out)
{
	if (!out) return;
	memset(out, 0, sizeof(*out));
	if (!frame) return;
	bb_slot_ui_rail_actions(st, out->actions);
	r15_rail_layout(frame, out->actions, R15_RAIL_SLOTS_COMPACT, &out->rail);
	r15_list_layout(pack, &frame->content, 1, false, &out->list);
	if (out->list.visible_rows > BB_SLOT_UI_ROW_COUNT)
		out->list.visible_rows = BB_SLOT_UI_ROW_COUNT;
}

void bb_slot_ui_build_rows(const bb_slot_ui_state *st,
                           bb_slot_ui_row out[BB_SLOT_UI_ROW_COUNT])
{
	if (!st || !out) return;
	memset(out, 0, sizeof(bb_slot_ui_row) * BB_SLOT_UI_ROW_COUNT);
	for (int i = 0; i < BB_SLOT_UI_COUNT; i++) {
		int num = i + 1;
		const bb_slot_ui_entry *e = &st->slots[i];
		bool used = e->generation != 0u;
		bool act = (num == st->active_slot);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
		act = act && e->generation;   /* every slot deleted: nothing is active */
#endif
		if (e->name[0]) {
			su_snprintf(out[i].label, sizeof(out[i].label), "Slot %d: %s", num, e->name);
		} else {
			su_snprintf(out[i].label, sizeof(out[i].label), "Slot %d", num);
		}
		if (used) {
			char dur[24];
			format_playtime(e->seconds, dur, sizeof(dur));
			if (act) su_snprintf(out[i].value, sizeof(out[i].value), "Active · %s", dur);
			else su_snprintf(out[i].value, sizeof(out[i].value), "%s", dur);
		} else {
			su_snprintf(out[i].value, sizeof(out[i].value), act ? "Active · Empty" : "Empty");
		}
		out[i].occupied = used;
		out[i].active = act;
		out[i].dim = !used && !act;
	}
	copy_str(out[BB_SLOT_UI_ROW_IMPORT].label, sizeof(out[BB_SLOT_UI_ROW_IMPORT].label), "Import save");
	copy_str(out[BB_SLOT_UI_ROW_IMPORT].value, sizeof(out[BB_SLOT_UI_ROW_IMPORT].value), "SD card >");

	copy_str(out[BB_SLOT_UI_ROW_EARLIER].label, sizeof(out[BB_SLOT_UI_ROW_EARLIER].label), "Earlier saves");
	copy_str(out[BB_SLOT_UI_ROW_EARLIER].value, sizeof(out[BB_SLOT_UI_ROW_EARLIER].value),
	         st->has_earlier_saves ? ">" : "None");
	out[BB_SLOT_UI_ROW_EARLIER].dim = !st->has_earlier_saves;
}

static bb_slot_ui_cmd command_for_rail_action(const bb_slot_ui_state *st, int action_idx,
                                              int *target_slot_out)
{
	if (!st) return BB_SLOT_CMD_NONE;
	int sel_slot = bb_slot_ui_selected_slot(st);
	if (target_slot_out) *target_slot_out = sel_slot > 0 ? sel_slot : st->active_slot;
	switch (action_idx) {
	case 0:
		if (sel_slot > 0) return BB_SLOT_CMD_USE;
		if (st->selected_row == BB_SLOT_UI_ROW_IMPORT) return BB_SLOT_CMD_IMPORT;
		if (st->selected_row == BB_SLOT_UI_ROW_EARLIER && st->has_earlier_saves) return BB_SLOT_CMD_EARLIER;
		return BB_SLOT_CMD_NONE;
	case 1:
		return BB_SLOT_CMD_IMPORT;
	case 2:
		return (sel_slot > 0 && bb_slot_ui_slot_occupied(st, sel_slot) &&
		        (SLOT_UI_COPY_OVER || bb_slot_ui_find_copy_target(st, sel_slot, NULL))) ? BB_SLOT_CMD_COPY : BB_SLOT_CMD_NONE;
	case 3:
		return (sel_slot > 0 && bb_slot_ui_slot_occupied(st, sel_slot)) ? BB_SLOT_CMD_RENAME : BB_SLOT_CMD_NONE;
	case 4:
		return (sel_slot > 0 && bb_slot_ui_slot_occupied(st, sel_slot)) ? BB_SLOT_CMD_DELETE : BB_SLOT_CMD_NONE;
	case 5:
		return BB_SLOT_CMD_BACK;
	default:
		return BB_SLOT_CMD_NONE;
	}
}

bb_slot_ui_cmd bb_slot_ui_handle_key(bb_slot_ui_state *st, uint32_t keys,
                                     int *target_slot_out)
{
	if (!st) return BB_SLOT_CMD_NONE;
	if (keys & R15_KEY_UP) {
		st->selected_row = (st->selected_row + BB_SLOT_UI_ROW_COUNT - 1) % BB_SLOT_UI_ROW_COUNT;
		return BB_SLOT_CMD_NONE;
	}
	if (keys & R15_KEY_DOWN) {
		st->selected_row = (st->selected_row + 1) % BB_SLOT_UI_ROW_COUNT;
		return BB_SLOT_CMD_NONE;
	}
	if (keys & R15_KEY_B) return BB_SLOT_CMD_BACK;
	if (keys & R15_KEY_A) return command_for_rail_action(st, 0, target_slot_out);
	if (keys & R15_KEY_Y) return command_for_rail_action(st, 1, target_slot_out);
	if (keys & R15_KEY_X) return command_for_rail_action(st, 2, target_slot_out);
	if (keys & R15_KEY_L) return command_for_rail_action(st, 3, target_slot_out);
	if (keys & R15_KEY_R) return command_for_rail_action(st, 4, target_slot_out);
	if ((keys & R15_KEY_SELECT) && st->has_earlier_saves) return BB_SLOT_CMD_EARLIER;
	return BB_SLOT_CMD_NONE;
}

bb_slot_ui_cmd bb_slot_ui_handle_touch(bb_slot_ui_state *st,
                                       const bb_slot_ui_layout_geo *geo,
                                       float x, float y, int *target_slot_out)
{
	if (!st || !geo) return BB_SLOT_CMD_NONE;
	int act = r15_rail_hit(&geo->rail, x, y);
	if (act >= 0) {
		if (act < R15_RAIL_SLOTS_COMPACT && geo->actions[act].disabled)
			return BB_SLOT_CMD_NONE;
		return command_for_rail_action(st, act, target_slot_out);
	}
	int row = r15_list_hit(&geo->list, x, y);
	if (row >= 0 && row < BB_SLOT_UI_ROW_COUNT) {
		bool same = (st->selected_row == row);
		st->selected_row = row;
		if (same) return command_for_rail_action(st, 0, target_slot_out);
	}
	return BB_SLOT_CMD_NONE;
}

int bb_slot_ui_find_copy_target(const bb_slot_ui_state *st, int source_slot,
                                bool *needs_overwrite_confirm)
{
	if (needs_overwrite_confirm) *needs_overwrite_confirm = false;
	if (!st || !valid_slot(source_slot)) return 0;
	for (int num = 1; num <= BB_SLOT_UI_COUNT; num++) {
		if (num == source_slot) continue;
		if (!bb_slot_ui_slot_occupied(st, num)) return num;
	}
	if (!SLOT_UI_COPY_OVER) return 0;   /* every other slot is in use: nothing is copied over one */
	int fallback = (source_slot % BB_SLOT_UI_COUNT) + 1;
	if (needs_overwrite_confirm) *needs_overwrite_confirm = true;
	return fallback;
}

bool bb_slot_ui_apply_use(bb_slot_ui_state *st, int slot_num)
{
	if (!st || !valid_slot(slot_num)) return false;
	st->active_slot = slot_num;
	st->selected_row = slot_num - 1;
	return true;
}

bool bb_slot_ui_apply_copy(bb_slot_ui_state *st, int source_slot, int target_slot,
                           bool overwrite_confirmed)
{
	if (!st || !valid_slot(source_slot) || !valid_slot(target_slot) || source_slot == target_slot)
		return false;
	if (!bb_slot_ui_slot_occupied(st, source_slot)) return false;
	if (bb_slot_ui_slot_occupied(st, target_slot)) {
		if (!overwrite_confirmed) return false;
		memset(&st->slots[target_slot - 1], 0, sizeof(st->slots[target_slot - 1]));
		st->revision++;
	}
	st->slots[target_slot - 1] = st->slots[source_slot - 1];
	st->revision++;
	return true;
}

bool bb_slot_ui_apply_rename(bb_slot_ui_state *st, int slot_num, const char *new_name)
{
	if (!st || !valid_slot(slot_num) || !bb_slot_ui_slot_occupied(st, slot_num)) return false;
	copy_str(st->slots[slot_num - 1].name, sizeof(st->slots[slot_num - 1].name), new_name ? new_name : "");
	st->revision++;
	return true;
}

bool bb_slot_ui_apply_delete(bb_slot_ui_state *st, int slot_num, bool confirmed)
{
	if (!st || !confirmed || !valid_slot(slot_num)) return false;
	if (!bb_slot_ui_slot_occupied(st, slot_num)) return false;
	memset(&st->slots[slot_num - 1], 0, sizeof(st->slots[slot_num - 1]));
	st->revision++;
	return true;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
void bb_slot_ui_sync_manifest(bb_slot_ui_state *st, const bb_slot_manifest *manifest)
{
	if (!st || !manifest) return;
	st->revision = manifest->revision;
	for (int i = 0; i < BB_SLOT_UI_COUNT && i < BBP_PLAYTHROUGH_COUNT; i++) {
		st->slots[i].generation = manifest->slot[i].generation;
		st->slots[i].seconds = manifest->slot[i].seconds;
		copy_str(st->slots[i].name, sizeof(st->slots[i].name), manifest->slot[i].name);
	}
	st->active_slot = (int)bb_slot_active(manifest);   /* the Active slot is the card's: only the player's choice */
}

const char *bb_slot_ui_failure(int result)
{
	switch (result) {
	case BBG_NO_SPACE: return "There is not enough free space on the SD card.";
	case BBG_BUSY: return "BreadBox is still saving. Try again in a moment.";
	case BBG_CHANGED: return "The slots changed. Try again.";
	default: return "The SD card could not be read or written. Try again.";
	}
}

bool bb_slot_ui_prepare_request(const bb_slot_ui_state *st, bb_slot_ui_cmd cmd,
                                int source_slot, int target_slot,
                                const char *rename_text, bool confirmed,
                                bb_slot_request *out)
{
	if (!st || !out) return false;
	memset(out, 0, sizeof(*out));
	out->revision = st->revision;
	switch (cmd) {
	case BB_SLOT_CMD_USE:
		if (!valid_slot(source_slot)) return false;
		/* an empty slot is made; a used one becomes the Active slot (verified, written in Slots.ini) */
		out->action = bb_slot_ui_slot_occupied(st, source_slot) ? BB_SLOT_SELECT : BB_SLOT_CREATE;
		out->target = (unsigned)source_slot;
		out->generation = st->slots[source_slot - 1].generation;
		return true;
	case BB_SLOT_CMD_COPY:
		if (!valid_slot(source_slot) || !valid_slot(target_slot) || source_slot == target_slot) return false;
		if (!bb_slot_ui_slot_occupied(st, source_slot)) return false;
		if (bb_slot_ui_slot_occupied(st, target_slot)) return false;
		out->action = BB_SLOT_COPY;
		out->source = (unsigned)source_slot;
		out->target = (unsigned)target_slot;
		out->generation = st->slots[source_slot - 1].generation;
		return true;
	case BB_SLOT_CMD_RENAME:
		if (!valid_slot(source_slot) || !bb_slot_ui_slot_occupied(st, source_slot)) return false;
		out->action = BB_SLOT_RENAME;
		out->target = (unsigned)source_slot;
		out->generation = st->slots[source_slot - 1].generation;
		out->name = rename_text ? rename_text : "";
		return true;
	case BB_SLOT_CMD_DELETE:
		if (!confirmed || !valid_slot(source_slot) || !bb_slot_ui_slot_occupied(st, source_slot)) return false;
		out->action = BB_SLOT_REMOVE;
		out->target = (unsigned)source_slot;
		out->generation = st->slots[source_slot - 1].generation;
		out->confirmed = true;
		return true;
	default:
		return false;
	}
}
#endif

#ifdef BB_RESIDENT_MODULE_BUILD
enum { SU_PATH_CAP = 512 };

bool bb_slot_ui_confirm_delete(const bb_slot_ui_state *st, int slot_num, bool show_game)
{
	if (!slot_io || !slot_io->confirm_destructive || !st || !valid_slot(slot_num) ||
	    !bb_slot_ui_slot_occupied(st, slot_num))
		return false;
	char msg[192];
	const char *custom = st->slots[slot_num - 1].name;
	if (custom[0]) {
		su_snprintf(msg, sizeof(msg), "Delete Slot %d (%s)? Its saves and postcards will be removed.",
		            slot_num, custom);
	} else {
		su_snprintf(msg, sizeof(msg), "Delete Slot %d? Its saves and postcards will be removed.",
		            slot_num);
	}
	return slot_io->confirm_destructive("Delete save slot?", msg, "A  Delete", show_game);
}

bool bb_slot_ui_confirm_overwrite(const bb_slot_ui_state *st, int target_slot, bool show_game)
{
	if (!slot_io || !slot_io->confirm_destructive || !st || !valid_slot(target_slot) ||
	    !bb_slot_ui_slot_occupied(st, target_slot))
		return false;
	char msg[192];
	su_snprintf(msg, sizeof(msg), "Overwrite Slot %d? Its existing saves and postcards will be replaced.",
	            target_slot);
	return slot_io->confirm_destructive("Overwrite save slot?", msg, "A  Overwrite", show_game);
}

typedef struct {
	bb_slot_ui_state *st;
	const bb_slot_ui_hooks *hooks;
} slot_run_ctx;

static void slot_run_top(void *ud)
{
	const slot_run_ctx *c = (const slot_run_ctx *)ud;
	if (c->hooks && c->hooks->draw_top) c->hooks->draw_top(c->hooks->ud);
	else if (slot_io && slot_io->ui_menu_top) slot_io->ui_menu_top(NULL);
}

static void slot_run_bottom(void *ud)
{
	const slot_run_ctx *c = (const slot_run_ctx *)ud;
	r15_frame_geo frame;
	r15_frame_active(&frame);
	bb_slot_ui_draw(theme_pack_active(), &frame, c->st);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* The screen shows what the card holds, never a guess: rows that could not be read again close it. */
static bool slot_rows_lost;
static void slot_refresh_removed(bb_slot_ui_state *st, const bb_slot_ui_hooks *hooks);

/* The action's answer (a bbg_result). After any action, done or refused, the rows are read again (only QUERY and
 * PLAY answer the manifest themselves); rows that cannot be read close the screen (slot_rows_lost). */
static int slot_run_overlay_req(bb_slot_ui_state *st, const bb_slot_ui_hooks *hooks, bb_slot_request *req)
{
	if (!hooks || !hooks->owner || !hooks->game || !slot_io || !slot_io->slots_manage) return BBG_FAILED;
	bb_slot_manifest m;
	memset(&m, 0, sizeof(m));
	req->owner = hooks->owner;
	req->game = hooks->game;
	req->manifest_out = &m;
	int rc = slot_io->slots_manage(req);
	int read = rc;
	if (req->action != BB_SLOT_QUERY && req->action != BB_SLOT_PLAY && slot_io->changed)
		slot_io->changed();   /* done or not (a refused one may have published): the card and Home read them again */
	if (req->action != BB_SLOT_QUERY && (req->action != BB_SLOT_PLAY || rc != BBG_OK)) {
		bb_slot_request q;
		memset(&q, 0, sizeof(q));
		q.owner = hooks->owner;
		q.game = hooks->game;
		q.action = BB_SLOT_QUERY;
		q.manifest_out = &m;
		read = slot_io->slots_manage(&q);
	}
	if (read == BBG_OK) {
		bb_slot_ui_sync_manifest(st, &m);
		slot_refresh_removed(st, hooks);
	} else slot_rows_lost = true;
	return rc;
}

/* Earlier saves on the bound screen: every deleted slot the game keeps, read again with the rows. A list that cannot
 * be read closes the screen like rows that cannot (never "None"). */
static bb_slot_removed slot_removed[BB_SLOT_REMOVED_LIMIT];
static unsigned slot_removed_n;
static void slot_refresh_removed(bb_slot_ui_state *st, const bb_slot_ui_hooks *hooks)
{
	bb_slot_request q;
	memset(&q, 0, sizeof(q));
	q.owner = hooks->owner;
	q.game = hooks->game;
	q.action = BB_SLOT_REMOVED;
	q.removed_out = slot_removed;
	q.removed_cap = BB_SLOT_REMOVED_LIMIT;
	bool read = slot_io->slots_manage(&q) == BBG_OK;
	slot_removed_n = read ? q.removed_count : 0;
	slot_rows_lost = slot_rows_lost || !read;
	st->has_earlier_saves = slot_removed_n > 0;
}

/* A slot action that did not happen says why on the shared OK card; no success sound. */
static bool slot_done(int rc, const char *what, const bb_slot_ui_hooks *hooks)
{
	if (rc == BBG_OK) return true;
	if (slot_io && slot_io->alert) slot_io->alert(what, bb_slot_ui_failure(rc), hooks && hooks->show_game);
	return false;
}
#endif

static void slot_play_sfx(int sfx_kind)
{
	if (slot_io && slot_io->sfx_play) slot_io->sfx_play(sfx_kind);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* Earlier saves: a deleted slot chosen from the list goes back into the first empty slot (BB_SLOT_RESTORE). The shared
 * pick card holds six rows: a longer list shows five a page and "Next" (after the last page, the first again). */
enum { SLOT_UI_PICK_ROWS = 6, SLOT_UI_PAGE = SLOT_UI_PICK_ROWS - 1 };
static int slot_pick_removed(void)
{
	char rows[SLOT_UI_PICK_ROWS][BB_SLOT_UI_NAME_CAP + 40];
	const char *answers[SLOT_UI_PICK_ROWS];
	bool paged = slot_removed_n > SLOT_UI_PICK_ROWS;
	for (unsigned first = 0;;) {
		unsigned shown = paged && slot_removed_n - first > SLOT_UI_PAGE ? SLOT_UI_PAGE : slot_removed_n - first;
		for (unsigned i = 0; i < shown; i++) {
			const bb_slot_removed *r = &slot_removed[first + i];   /* its archive number tells two of one slot apart */
			if (r->record.name[0]) su_snprintf(rows[i], sizeof(rows[i]), "%s\t#%lu", r->record.name, (unsigned long)r->generation);
			else su_snprintf(rows[i], sizeof(rows[i]), "Slot %u\t#%lu", r->slot, (unsigned long)r->generation);
			answers[i] = rows[i];
		}
		if (paged) answers[shown] = "Next";
		int (*ask)(const char *, const char *, const char *const *, int, int) = slot_io->pick_x ? slot_io->pick_x : slot_io->pick;
		int pick = ask("Earlier saves", "Put a deleted slot back.", answers, (int)(shown + paged), 0);
		if (pick <= -2 && -2 - pick < (int)shown) return -2 - (int)first - (-2 - pick);   /* X: delete that one */
		if (pick <= -2) continue;   /* X on "Next": nothing to delete there */
		if (pick < 0 || pick > (int)shown || (pick == (int)shown && !paged)) return -1;
		if (pick < (int)shown) return (int)first + pick;
		first = first + shown < slot_removed_n ? first + shown : 0;
	}
}

static void slot_put_back(bb_slot_ui_state *st, const bb_slot_ui_hooks *hooks)
{
	if (!slot_removed_n || !slot_io->pick) return;
	int pick = slot_pick_removed();
	if (pick <= -2) {   /* X: this deleted slot goes for good (BB_SLOT_DISCARD), after the delete question */
		const bb_slot_removed *r = &slot_removed[-2 - pick];
		char msg[192];
		if (r->record.name[0])
			su_snprintf(msg, sizeof(msg), "Delete Slot %u (%s, #%lu)? Its saves and postcards will be removed.", r->slot,
				r->record.name, (unsigned long)r->generation);
		else su_snprintf(msg, sizeof(msg), "Delete Slot %u (#%lu)? Its saves and postcards will be removed.", r->slot,
			(unsigned long)r->generation);
		if (!slot_io->confirm_destructive || !slot_io->confirm_destructive("Delete save slot?", msg, "A  Delete", hooks->show_game))
			return;
		bb_slot_request req;
		memset(&req, 0, sizeof(req));
		req.action = BB_SLOT_DISCARD;
		req.target = r->slot;
		req.revision = st->revision;
		req.generation = r->generation;
		req.confirmed = true;
		if (slot_done(slot_run_overlay_req(st, hooks, &req), "Could not delete the slot", hooks))
			slot_play_sfx(BB_SLOT_IO_SFX_BACK);
		return;
	}
	if (pick < 0) return;
	int target = 0;
	for (int num = BB_SLOT_UI_COUNT; num >= 1; num--)
		if (!bb_slot_ui_slot_occupied(st, num)) target = num;   /* the first empty slot */
	if (!target) {
		if (slot_io->alert) slot_io->alert("Could not put the slot back", "Every slot is in use. Delete one first.",
		                                   hooks->show_game);
		return;
	}
	bb_slot_request req;
	memset(&req, 0, sizeof(req));
	req.action = BB_SLOT_RESTORE;
	req.target = (unsigned)target;
	req.revision = st->revision;
	req.generation = slot_removed[pick].generation;
	if (slot_done(slot_run_overlay_req(st, hooks, &req), "Could not put the slot back", hooks)) {
		st->selected_row = target - 1;
		slot_play_sfx(BB_SLOT_IO_SFX_SELECT);
	}
}

/* Round-15 scrolling list picker for Save Import (Found saves + SD card browser),
 * using the shared r15_draw_bar_card_screen + r15_bar_card_touch_dispatch component. */
typedef struct {
	const char *title, *eyebrow, *empty_msg;
	const bb_slot_pick_item *items;
	int count, selected;
	r15_bar_button bar[2];
	const bb_slot_ui_hooks *hooks;
} slot_pick_view;

static const bb_slot_ui_hooks *slot_import_hooks;

static bool slot_pick_selectable(const bb_slot_pick_item *items, int count, int idx)
{
	return items && idx >= 0 && idx < count && !(items[idx].flags & BB_SLOT_PICK_HEADING);
}

static int slot_pick_move(const bb_slot_pick_item *items, int count, int cur, int step, bool wrap)
{
	if (!items || count <= 0) return -1;
	if (cur < 0) cur = 0;
	int dir = step < 0 ? -1 : 1;
	int dist = step < 0 ? -step : step;
	if (dist > 1) {
		int t = cur + step;
		if (t < 0) t = 0;
		if (t >= count) t = count - 1;
		for (int i = t; i >= 0 && i < count; i += dir)
			if (slot_pick_selectable(items, count, i)) return i;
		for (int i = t - dir; i >= 0 && i < count; i -= dir)
			if (slot_pick_selectable(items, count, i)) return i;
		return cur;
	}
	int idx = cur;
	for (int k = 0; k < count; k++) {
		idx += dir;
		if (idx < 0 || idx >= count) {
			if (!wrap) return cur;
			idx = idx < 0 ? count - 1 : 0;
		}
		if (slot_pick_selectable(items, count, idx)) return idx;
	}
	return cur;
}

static void slot_pick_row_cb(int index, void *ud, r15_row_view *out)
{
	const slot_pick_view *v = (const slot_pick_view *)ud;
	if (!v || !v->items || index < 0 || index >= v->count) return;
	const bb_slot_pick_item *it = &v->items[index];
	uint8_t f = it->flags;
	out->label = it->label;
	out->value = it->value;
	out->heading = (f & BB_SLOT_PICK_HEADING) != 0;
	out->dim = (f & BB_SLOT_PICK_DIM) != 0;
	out->accent_value = (f & BB_SLOT_PICK_FOLDER) ? R15_VALUE_FOLDER
	                  : (f & BB_SLOT_PICK_ACCENT) ? 1 : 0;
}

static void slot_pick_top(void *ud)
{
	const slot_pick_view *v = (const slot_pick_view *)ud;
	if (v->hooks && v->hooks->draw_top) v->hooks->draw_top(v->hooks->ud);
	else if (slot_io && slot_io->ui_menu_top) slot_io->ui_menu_top(NULL);
}

static void slot_pick_bottom(void *ud)
{
	const slot_pick_view *v = (const slot_pick_view *)ud;
	r15_draw_bar_card_screen(v->title, v->eyebrow, v->count ? NULL : v->empty_msg,
	                         NULL, slot_pick_row_cb, (void *)v, v->count, -1, v->selected,
	                         0, v->bar, 2);
}

static int slot_import_choose(const char *title, const char *eyebrow, const char *empty_msg,
                              const bb_slot_pick_item *items, int count, int initial)
{
	if (!slot_io || !slot_io->apt_main_loop || !slot_io->input_poll || !slot_io->input_keys_down)
		return -1;
	slot_pick_view v;
	memset(&v, 0, sizeof(v));
	v.title = title ? title : UI_IMPORT_TITLE;
	v.eyebrow = eyebrow;
	v.empty_msg = empty_msg;
	v.items = items;
	v.count = count > 0 ? count : 0;
	v.selected = slot_pick_selectable(items, v.count, initial) ? initial
	           : slot_pick_move(items, v.count, initial > 0 ? initial - 1 : -1, 1, true);
	if (!slot_pick_selectable(items, v.count, v.selected)) v.selected = -1;
	v.hooks = slot_import_hooks;
	while (slot_io->apt_main_loop()) {
		bool can_open = slot_pick_selectable(v.items, v.count, v.selected);
		bool is_dir = can_open && (v.items[v.selected].flags & BB_SLOT_PICK_FOLDER);
		v.bar[0] = (r15_bar_button){
			R15_KEY_A, is_dir ? "Open" : "Select",
			(uint8_t)r15_icon_to_ui(is_dir ? R15_ACT_ICON_OPEN : R15_ACT_ICON_CHECK),
			(uint8_t)(can_open ? 0 : R15_BAR_DISABLED)
		};
		v.bar[1] = (r15_bar_button){ R15_KEY_B, "Back", (uint8_t)r15_icon_to_ui(R15_ACT_ICON_BACK), 0 };
		slot_io->input_poll();
		uint32_t keys = slot_io->input_keys_down();
		int prev = v.selected;
		if ((keys & R15_KEY_TOUCH) && slot_io->touch_read) {
			float tx = 0.0f, ty = 0.0f;
			if (slot_io->touch_read(&tx, &ty)) {
				int hit_sel = v.selected >= 0 ? v.selected : 0;
				uint32_t tk = r15_bar_card_touch_dispatch(v.bar, 2, !v.count && v.empty_msg,
				                                          v.count, &hit_sel, 0, tx, ty);
				if (slot_pick_selectable(v.items, v.count, hit_sel)) v.selected = hit_sel;
				keys |= tk;
			}
		}
		if (keys & R15_KEY_B) { slot_play_sfx(BB_SLOT_IO_SFX_BACK); return -1; }
		if ((keys & R15_KEY_A) && slot_pick_selectable(v.items, v.count, v.selected)) {
			slot_play_sfx(BB_SLOT_IO_SFX_SELECT);
			return v.selected;
		}
		if (keys & R15_KEY_UP) v.selected = slot_pick_move(v.items, v.count, v.selected, -1, true);
		else if (keys & R15_KEY_DOWN) v.selected = slot_pick_move(v.items, v.count, v.selected, 1, true);
		else if (keys & R15_KEY_L) v.selected = slot_pick_move(v.items, v.count, v.selected, -6, false);
		else if (keys & R15_KEY_R) v.selected = slot_pick_move(v.items, v.count, v.selected, 6, false);
		if (v.selected != prev) slot_play_sfx(BB_SLOT_IO_SFX_MOVE);
		if (slot_io->gsp_has_gpu_right && !slot_io->gsp_has_gpu_right()) return -1;
		if (slot_io->ui_begin) slot_io->ui_begin();
		if (slot_io->ui_page_present)
			slot_io->ui_page_present(v.hooks && v.hooks->show_game, slot_pick_top, slot_pick_bottom, &v);
	}
	return -1;
}

/* Ask only after the new rows are readable. Back keeps the card's choice. */
static int slot_import_play(bb_slot_ui_state *st, const bb_slot_ui_hooks *hooks, int prior)
{
	if (!hooks || !hooks->owner || !hooks->game || !slot_io) return 0;
	if (!bb_slot_ui_slot_occupied(st, prior)) prior = hooks->launch_slot;
	if (!bb_slot_ui_slot_occupied(st, prior)) prior = 0;
	bb_slot_picker picker = {hooks->import_rom, st->game_title, slot_io->pick, slot_io->alert, slot_import_choose};
	bb_slot_request req = {.action = BB_SLOT_IMPORT, .picker = &picker};
	slot_import_hooks = hooks;
	int rc = slot_run_overlay_req(st, hooks, &req);
	slot_import_hooks = NULL;
	if (!slot_done(rc, "Could not import save", hooks) || !req.confirmed || slot_rows_lost) return 0;
	int slot = (int)req.target;
	st->selected_row = slot - 1;
	char message[48], play[24], keep[24];
	if (!prior) prior = st->active_slot;
	bool active = slot == prior;
	su_snprintf(message, sizeof message, "Your save is in Slot %d.%s", slot, active ? "" : "\n\n");
	if (active) {
		slot_io->alert("Save imported", message, false);
		return 0;
	}
	su_snprintf(play, sizeof play, "Play Slot %d", slot);
	su_snprintf(keep, sizeof keep, "Keep Slot %d", prior);
	const char *answers[] = {play, keep};
	int answer = slot_io->pick("Save imported", message, answers, 2, 0);
	return answer == 0 ? slot : answer == 1 ? prior : 0;
}
#endif

static void slot_exec_cmd(bb_slot_ui_state *st, const bb_slot_ui_hooks *hooks,
                          bb_slot_ui_cmd cmd, int slot_num, bb_slot_ui_result *choice)
{
	bool show_game = hooks && hooks->show_game;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	if (cmd == BB_SLOT_CMD_IMPORT) {
		slot_num = slot_import_play(st, hooks, *choice);
		if (!slot_num) return;
		if (slot_num == st->active_slot) {
			*choice = (bb_slot_ui_result)slot_num;
			return;
		}
		cmd = BB_SLOT_CMD_USE;
	}
#endif
	switch (cmd) {
	case BB_SLOT_CMD_USE:
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
		if (hooks && hooks->owner && hooks->game) {   /* an empty slot is made first, then it becomes the Active slot
			                                              * (verified, written); a failure (a full card) chooses nothing */
			bb_slot_request req;
			bool made = bb_slot_ui_slot_occupied(st, slot_num) ||
				(bb_slot_ui_prepare_request(st, BB_SLOT_CMD_USE, slot_num, 0, NULL, false, &req) &&
				 slot_done(slot_run_overlay_req(st, hooks, &req), "Could not make the slot", hooks) &&
				 bb_slot_ui_slot_occupied(st, slot_num));
			if (!made || !bb_slot_ui_prepare_request(st, BB_SLOT_CMD_USE, slot_num, 0, NULL, false, &req) ||
			    !slot_done(slot_run_overlay_req(st, hooks, &req), "Save slots", hooks))
				break;
		}
#endif
		if (!bb_slot_ui_apply_use(st, slot_num)) break;
		slot_play_sfx(BB_SLOT_IO_SFX_SELECT);
		*choice = (bb_slot_ui_result)slot_num;
		break;
	case BB_SLOT_CMD_EARLIER:
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
		if (hooks && hooks->owner && hooks->game) {
			slot_put_back(st, hooks);
			break;
		}
#endif
		if (hooks && hooks->on_earlier) hooks->on_earlier(hooks->ud);
		break;
	case BB_SLOT_CMD_COPY: {
		bool need_ow = false;
		int dst = bb_slot_ui_find_copy_target(st, slot_num, &need_ow);
		if (!dst) break;
		if (need_ow && !bb_slot_ui_confirm_overwrite(st, dst, show_game)) break;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
		if (hooks && hooks->owner && hooks->game) {
			bb_slot_request req;
			if (bb_slot_ui_prepare_request(st, BB_SLOT_CMD_COPY, slot_num, dst, NULL, true, &req) &&
			    slot_done(slot_run_overlay_req(st, hooks, &req), "Could not copy the slot", hooks)) {
				slot_play_sfx(BB_SLOT_IO_SFX_SELECT);
			}
		}
		break;   /* with folders the card is the only truth: no store reached, nothing shown changed */
#endif
		if (bb_slot_ui_apply_copy(st, slot_num, dst, need_ow)) slot_play_sfx(BB_SLOT_IO_SFX_SELECT);
		break;
	}
	case BB_SLOT_CMD_RENAME: {
		char name[BB_SLOT_UI_NAME_CAP];
		if (!slot_io || !slot_io->prompt_rename ||
		    !slot_io->prompt_rename(st->slots[slot_num - 1].name, name, sizeof(name)))
			break;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
		if (hooks && hooks->owner && hooks->game) {
			bb_slot_request req;
			if (bb_slot_ui_prepare_request(st, BB_SLOT_CMD_RENAME, slot_num, 0, name, false, &req) &&
			    slot_done(slot_run_overlay_req(st, hooks, &req), "Could not rename the slot", hooks)) {
				slot_play_sfx(BB_SLOT_IO_SFX_SELECT);
			}
		}
		break;   /* with folders the card is the only truth: no store reached, nothing shown changed */
#endif
		if (bb_slot_ui_apply_rename(st, slot_num, name)) slot_play_sfx(BB_SLOT_IO_SFX_SELECT);
		break;
	}
	case BB_SLOT_CMD_DELETE:
		if (!bb_slot_ui_confirm_delete(st, slot_num, show_game)) break;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
		if (hooks && hooks->owner && hooks->game) {
			bb_slot_request req;
			if (bb_slot_ui_prepare_request(st, BB_SLOT_CMD_DELETE, slot_num, 0, NULL, true, &req) &&
			    slot_done(slot_run_overlay_req(st, hooks, &req), "Could not delete the slot", hooks)) {
				slot_play_sfx(BB_SLOT_IO_SFX_BACK);
			}
		}
		break;   /* with folders the card is the only truth: no store reached, nothing shown changed */
#endif
		if (bb_slot_ui_apply_delete(st, slot_num, true)) slot_play_sfx(BB_SLOT_IO_SFX_BACK);
		break;
	default:
		break;
	}
}

static bb_slot_ui_result bb_slot_ui_run(bb_slot_ui_state *st, const bb_slot_ui_hooks *hooks)
{
	if (!slot_io || !slot_io->apt_main_loop || !slot_io->input_poll || !slot_io->input_keys_down)
		return BB_SLOT_UI_UNCHANGED;
	bb_slot_ui_result choice = BB_SLOT_UI_UNCHANGED;
	slot_run_ctx ctx = { st, hooks };
	while (slot_io->apt_main_loop()) {
		slot_io->input_poll();
		uint32_t keys = slot_io->input_keys_down();
		int prev_row = st->selected_row;
		int tgt = st->active_slot;
		bb_slot_ui_cmd cmd = bb_slot_ui_handle_key(st, keys, &tgt);
		if (cmd == BB_SLOT_CMD_NONE && (keys & R15_KEY_TOUCH) && slot_io->touch_read) {
			float tx = 0.0f, ty = 0.0f;
			if (slot_io->touch_read(&tx, &ty)) {
				r15_frame_geo frame;
				bb_slot_ui_layout_geo geo;
				r15_frame_active(&frame);
				bb_slot_ui_layout(theme_pack_active(), &frame, st, &geo);
				cmd = bb_slot_ui_handle_touch(st, &geo, tx, ty, &tgt);
			}
		}
		if (st->selected_row != prev_row) slot_play_sfx(BB_SLOT_IO_SFX_MOVE);
		if (cmd == BB_SLOT_CMD_BACK) { slot_play_sfx(BB_SLOT_IO_SFX_BACK); break; }
		if (cmd != BB_SLOT_CMD_NONE) slot_exec_cmd(st, hooks, cmd, tgt, &choice);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
		if (slot_rows_lost) return BB_SLOT_UI_READ_FAILED;
#endif
		if (slot_io->gsp_has_gpu_right && !slot_io->gsp_has_gpu_right()) break;
		if (slot_io->ui_begin) slot_io->ui_begin();
		if (slot_io->ui_page_present)
			slot_io->ui_page_present(hooks && hooks->show_game, slot_run_top, slot_run_bottom, &ctx);
	}
	return bb_slot_ui_slot_occupied(st, choice) ? choice : BB_SLOT_UI_UNCHANGED;
}

static bool slot_path_exists(const char *path)
{
	return slot_io && slot_io->path_exists && path && path[0] && slot_io->path_exists(path);
}

static void slot_probe_disk(const char *system_id, const char *game_key,
                            bb_slot_ui_state *st_opt, bool occupied_out[BB_SLOT_UI_COUNT])
{
	for (int i = 0; i < BB_SLOT_UI_COUNT; i++) occupied_out[i] = false;
	if (!slot_io || !slot_io->game_path || !game_key || !game_key[0]) return;
	const char *sys = (system_id && system_id[0] && strcmp(system_id, "ps1") != 0) ? system_id : NULL;
	char p[SU_PATH_CAP];
	if (slot_io->game_path(p, sizeof(p), BB_SLOT_IO_PATH_BATTERY, sys, game_key) > 0 && slot_path_exists(p))
		occupied_out[0] = true;
	if (!occupied_out[0] &&
	    slot_io->game_path(p, sizeof(p), BB_SLOT_IO_PATH_CONTINUE, sys, game_key) > 0 && slot_path_exists(p))
		occupied_out[0] = true;
	for (unsigned s = 1; s <= BB_SLOT_UI_COUNT; s++) {
		char base[SU_PATH_CAP];
		if (slot_io->game_path(base, sizeof(base), BB_SLOT_IO_PATH_FOLDER_SAVES, sys, game_key) > 0) {
			char sdir[SU_PATH_CAP + 64];
			su_snprintf(sdir, sizeof(sdir), "%s/%s/Slot %u", base, game_key, s);
			if (slot_path_exists(sdir)) occupied_out[s - 1] = true;
		}
	}
	if (st_opt) {
		for (int i = 0; i < BB_SLOT_UI_COUNT; i++) {
			if (occupied_out[i] && st_opt->slots[i].generation == 0u)
				st_opt->slots[i].generation = 1u;
		}
	}
}

static bool slot_probe_cache_valid;
static char slot_probe_cached_sys[16];
static uint64_t slot_probe_cached_hash;
static size_t slot_probe_cached_len;
static bool slot_probe_cached_occ[BB_SLOT_UI_COUNT];

static uint64_t slot_key_hash(const char *s, size_t *len_out)
{
	uint64_t h = UINT64_C(14695981039346656037);
	size_t n = 0;
	for (; s[n]; n++) {
		h ^= (unsigned char)s[n];
		h *= UINT64_C(1099511628211);
	}
	*len_out = n;
	return h;
}

void bb_slot_ui_probe_cached(const char *system_id, const char *game_key,
                             bool occupied_out[BB_SLOT_UI_COUNT])
{
	const char *sid = (system_id && system_id[0] && strcmp(system_id, "ps1") != 0) ? system_id : "";
	const char *gkey = game_key ? game_key : "";
	size_t gkey_len = 0;
	uint64_t gkey_hash = slot_key_hash(gkey, &gkey_len);
	if (!slot_probe_cache_valid || strcmp(slot_probe_cached_sys, sid) != 0 ||
	    slot_probe_cached_len != gkey_len || slot_probe_cached_hash != gkey_hash) {
		su_snprintf(slot_probe_cached_sys, sizeof(slot_probe_cached_sys), "%s", sid);
		slot_probe_cached_len = gkey_len;
		slot_probe_cached_hash = gkey_hash;
		slot_probe_disk(sid[0] ? sid : NULL, gkey, NULL, slot_probe_cached_occ);
		slot_probe_cache_valid = true;
	}
	for (int i = 0; i < BB_SLOT_UI_COUNT; i++) occupied_out[i] = slot_probe_cached_occ[i];
}

#if !defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS
typedef struct {
	const char *game_path;
	int (*earlier_fn)(const char *path);
} slot_game_cb_ctx;

static bool slot_cb_earlier(void *ud)
{
	const slot_game_cb_ctx *ctx = (const slot_game_cb_ctx *)ud;
	if (!ctx || !ctx->earlier_fn || !ctx->game_path || !ctx->game_path[0]) return false;
	return ctx->earlier_fn(ctx->game_path) > 0;
}
#endif

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* The screen bound to the game's verified folder, under its reservation for as long as it is open: Copy, Rename,
 * Delete and Use reach the slot store, and the rows show its manifest. */
typedef struct {
	bb_slot_ui_state *st;
	bb_slot_ui_hooks *hk;
	bb_slot_ui_result result;
} slot_bound_ctx;

static int slot_bound_job(const bbg_game *owner, const bbp_game *game, void *ctx)
{
	slot_bound_ctx *c = (slot_bound_ctx *)ctx;
	/* the folder's slot descriptor (bbp_slot_game): the names the running game and the launch's recovery use too */
	c->hk->owner = owner;
	c->hk->game = game;
	c->hk->on_earlier = NULL;          /* Earlier saves here: the game's deleted slots (slot_put_back) */
	c->st->has_earlier_saves = false;
	bb_slot_request q;
	memset(&q, 0, sizeof(q));
	q.action = BB_SLOT_QUERY;
	slot_rows_lost = false;
	bool from_query = !c->st->active_slot;   /* no slot chosen: the first selection is the card's answer */
	if (slot_run_overlay_req(c->st, c->hk, &q) != BBG_OK || slot_rows_lost) return -1;
	if (from_query && !c->st->selected_row) c->st->selected_row = c->st->active_slot - 1;
	c->result = bb_slot_ui_run(c->st, c->hk);
	return c->result == BB_SLOT_UI_READ_FAILED ? -1 : 1;
}
#endif

bb_slot_ui_result bb_slot_ui_open_game(const char *system_id, const char *game_path,
                         const char *game_key, const char *game_title,
                         int active_slot, bool start_on_import,
                         int (*earlier_saves_fn)(const char *path),
                         void (*draw_top)(void *ud))
{
	bb_slot_ui_state st;
	bb_slot_ui_init(&st, game_title, active_slot, earlier_saves_fn != NULL && game_path && game_path[0]);
#if !(defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS)   /* with folders the rows come from the card only */
	bool occ[BB_SLOT_UI_COUNT];
	slot_probe_disk(system_id, game_key, &st, occ);
#else
	(void)game_key;
	(void)system_id;
#endif
	if (start_on_import) st.selected_row = BB_SLOT_UI_ROW_IMPORT;
	bb_slot_ui_hooks hk;
	memset(&hk, 0, sizeof(hk));
	hk.draw_top = draw_top;
	hk.import_rom = game_path;
	hk.launch_slot = active_slot;
#if !defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS
	slot_game_cb_ctx cb = { game_path, earlier_saves_fn };
	hk.on_earlier = earlier_saves_fn ? slot_cb_earlier : NULL;
	hk.ud = &cb;
	bb_slot_ui_result res = bb_slot_ui_run(&st, &hk);
	slot_probe_cache_valid = false;
	return res;
#else
	if (!valid_slot(active_slot)) st.active_slot = 0;   /* none chosen: the Active slot, from the QUERY */
	if (earlier_saves_fn && game_path && game_path[0] && slot_io && (slot_io->visit_owner_mode || slot_io->visit_owner)) {
		slot_bound_ctx c = {&st, &hk, BB_SLOT_UI_UNCHANGED};
		unsigned mode = BBP_VISIT_CREATE;
		for (;;) {
			int visit = slot_io->visit_owner_mode ?
				slot_io->visit_owner_mode(earlier_saves_fn, game_path, slot_bound_job, &c, mode) :
				slot_io->visit_owner(earlier_saves_fn, game_path, slot_bound_job, &c);
			if (visit == BBP_EARLIER_CANCELLED) return BB_SLOT_UI_UNCHANGED;
			if (visit > 0) {
				slot_probe_cache_valid = false;
				return c.result;
			}
			if (visit == BBP_EARLIER_FLAT && slot_io->visit_owner_mode && slot_io->pick && !(mode & BBP_VISIT_MOVE_FLAT)) {
				const char *answers[] = {UI_IMPORT_MOVE_YES, "Back"};
				if (slot_io->pick(UI_IMPORT_MOVE_TITLE, UI_IMPORT_MOVE_BODY, answers, 2, 0) != 0)
					return BB_SLOT_UI_UNCHANGED;
				mode = BBP_VISIT_CREATE | BBP_VISIT_MOVE_FLAT;
				continue;
			}
			if (visit == BBP_EARLIER_BUSY && slot_io->pick) {
				const char *answers[] = {UI_IMPORT_RETRY, "Back"};
				if (slot_io->pick("Save slots", Q_EARLIER_BUSY "\n\n", answers, 2, 0) == 0)
					continue;
				return BB_SLOT_UI_UNCHANGED;
			}
			if (visit == BBP_EARLIER_NO_SPACE) {
				if (slot_io->alert) slot_io->alert("Save slots", bb_slot_ui_failure(BBG_NO_SPACE), false);
				return BB_SLOT_UI_READ_FAILED;
			}
			if (mode & BBP_VISIT_MOVE_FLAT) {
				if (slot_io->alert) slot_io->alert("Save slots", UI_IMPORT_MOVE_FAILED, false);
				return BB_SLOT_UI_READ_FAILED;
			}
			if (visit == BBP_EARLIER_ABSENT || visit == BBP_EARLIER_BUSY || visit == BBP_EARLIER_FLAT) {
				bool absent = visit == BBP_EARLIER_ABSENT;
				if (slot_io->alert) slot_io->alert(absent ? UI_IMPORT_TITLE : "Save slots",
					absent ? UI_IMPORT_START : bb_earlier_problem(visit), false);
				return BB_SLOT_UI_READ_FAILED;
			}
			break;
		}
	}
	/* Not read (busy, no game folder yet, unreadable): no screen of guesses; the card's slot stays. */
	if (slot_io && slot_io->alert)
		slot_io->alert("Save slots", "The slots could not be read. Try again in a moment.", false);
	return BB_SLOT_UI_READ_FAILED;
#endif
}

#include "components/bb_slot_ui.inc"
#endif
