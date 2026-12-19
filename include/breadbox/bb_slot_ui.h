/* Save Slots screen model, Option 2a 6-row rail controller, live 3DS modal runner,
 * and C2D renderer. Manages Slots 1..3 (active badge, playtime, custom name or Empty),
 * Import save, and Earlier saves. Pure C99 state machine on host; bridges to
 * bb_slot_store and save_slots_overlay when BB_NEW_GAME_FOLDERS is enabled. */
#ifndef BREADBOX_BB_SLOT_UI_H
#define BREADBOX_BB_SLOT_UI_H

#include "r15_screens.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_slot_store.h"
#include "save_slots_overlay.h"
#endif
#include <stdbool.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
	BB_SLOT_UI_COUNT = 3,
	BB_SLOT_UI_ROW_IMPORT = 3,
	BB_SLOT_UI_ROW_EARLIER = 4,
	BB_SLOT_UI_ROW_COUNT = 5,
	BB_SLOT_UI_NAME_CAP = 48,
	BB_SLOT_UI_LABEL_CAP = 64,
	BB_SLOT_UI_VALUE_CAP = 64
};

#if R15_SAVE_SLOTS
extern const char bb_save_slots_label[];
r15_row_view bb_save_slots_row(char *value, size_t cap, int slot);
#endif

/* A visit only hands back a slot after an explicit, successful Use. */
typedef enum {
	BB_SLOT_UI_READ_FAILED = -1,
	BB_SLOT_UI_UNCHANGED = 0,
	BB_SLOT_UI_CHOSE_1,
	BB_SLOT_UI_CHOSE_2,
	BB_SLOT_UI_CHOSE_3
} bb_slot_ui_result;

#if R15_SAVE_SLOTS
bb_slot_ui_result bb_save_slots_open(const struct bb_system *system, const char *path,
                                    const char *key, const char *title, unsigned chosen_slot,
                                    bool start_on_import, void (*draw_top)(void *));
#endif

typedef enum {
	BB_SLOT_CMD_NONE = 0,
	BB_SLOT_CMD_USE = 1,
	BB_SLOT_CMD_IMPORT = 2,
	BB_SLOT_CMD_COPY = 3,
	BB_SLOT_CMD_RENAME = 4,
	BB_SLOT_CMD_DELETE = 5,
	BB_SLOT_CMD_EARLIER = 6,
	BB_SLOT_CMD_BACK = 7
} bb_slot_ui_cmd;

typedef struct {
	uint32_t generation;    /* 0 = empty slot */
	uint32_t seconds;
	bool has_thumbnail;
	char name[BB_SLOT_UI_NAME_CAP];
} bb_slot_ui_entry;

typedef struct {
	char game_title[BB_SLOT_UI_LABEL_CAP];
	uint32_t revision;
	int active_slot;        /* 1..3 */
	int selected_row;       /* 0..4 (0..2 = slots 1..3, 3 = Import save, 4 = Earlier saves) */
	bool has_earlier_saves;
	bb_slot_ui_entry slots[BB_SLOT_UI_COUNT];
} bb_slot_ui_state;

typedef struct {
	char label[BB_SLOT_UI_LABEL_CAP];
	char value[BB_SLOT_UI_VALUE_CAP];
	bool occupied;
	bool active;
	bool dim;
} bb_slot_ui_row;

typedef struct {
	r15_rail_geo rail;
	r15_list_geo list;
	r15_rail_action actions[R15_RAIL_SLOTS_COMPACT];
} bb_slot_ui_layout_geo;

void bb_slot_ui_init(bb_slot_ui_state *st, const char *game_title,
                     int active_slot, bool has_earlier_saves);
bool bb_slot_ui_slot_occupied(const bb_slot_ui_state *st, int slot_num);
int bb_slot_ui_selected_slot(const bb_slot_ui_state *st); /* 1..3 or 0 if on Import/Earlier */

void bb_slot_ui_rail_actions(const bb_slot_ui_state *st,
                             r15_rail_action out[R15_RAIL_SLOTS_COMPACT]);
void bb_slot_ui_layout(const bb_theme_pack *pack, const r15_frame_geo *frame,
                       const bb_slot_ui_state *st, bb_slot_ui_layout_geo *out);
void bb_slot_ui_build_rows(const bb_slot_ui_state *st,
                           bb_slot_ui_row out[BB_SLOT_UI_ROW_COUNT]);

/* Input handling: D-pad Up/Down, A/B/X/Y/L/R/Select, or touch coordinates. */
bb_slot_ui_cmd bb_slot_ui_handle_key(bb_slot_ui_state *st, uint32_t keys,
                                     int *target_slot_out);
bb_slot_ui_cmd bb_slot_ui_handle_touch(bb_slot_ui_state *st,
                                       const bb_slot_ui_layout_geo *geo,
                                       float x, float y, int *target_slot_out);

/* Slot operations with explicit confirmation guard on destructive delete/overwrite. */
int bb_slot_ui_find_copy_target(const bb_slot_ui_state *st, int source_slot,
                                bool *needs_overwrite_confirm);
bool bb_slot_ui_apply_use(bb_slot_ui_state *st, int slot_num);
bool bb_slot_ui_apply_copy(bb_slot_ui_state *st, int source_slot, int target_slot,
                           bool overwrite_confirmed);
bool bb_slot_ui_apply_rename(bb_slot_ui_state *st, int slot_num, const char *new_name);
bool bb_slot_ui_apply_delete(bb_slot_ui_state *st, int slot_num, bool confirmed);

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* The rows from the card's manifest; a chosen slot that is empty now (deleted) moves to the Active slot. */
void bb_slot_ui_sync_manifest(bb_slot_ui_state *st, const bb_slot_manifest *manifest);
/* Why a slot action did not happen (a bbg_result), one line for the shared OK card. */
const char *bb_slot_ui_failure(int result);
/* Copy goes only into an empty slot (BB_SLOT_COPY onto an occupied one is refused). */
bool bb_slot_ui_prepare_request(const bb_slot_ui_state *st, bb_slot_ui_cmd cmd,
                                int source_slot, int target_slot,
                                const char *rename_text, bool confirmed,
                                bb_slot_request *out);
#endif

typedef struct {
	void (*draw_top)(void *ud);
	const char *import_rom;
	int launch_slot;   /* explicit selection on entry, independent of manifest refresh */
	bool (*on_earlier)(void *ud);
	void *ud;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
	const bbg_game *owner;
	const bbp_game *game;
#endif
	bool show_game;
} bb_slot_ui_hooks;

#if defined(__3DS__) || defined(BB_RESIDENT_MODULE_BUILD)

bool bb_slot_ui_confirm_delete(const bb_slot_ui_state *st, int slot_num, bool show_game);
bool bb_slot_ui_confirm_overwrite(const bb_slot_ui_state *st, int target_slot, bool show_game);
void bb_slot_ui_draw(const bb_theme_pack *pack, const r15_frame_geo *frame,
                     const bb_slot_ui_state *st);

/* Cached disk-backed slot probe. */
void bb_slot_ui_probe_cached(const char *system_id, const char *game_key,
                             bool occupied_out[BB_SLOT_UI_COUNT]);
#endif

/* The game-scoped Save Slots screen. */
bb_slot_ui_result bb_slot_ui_open_game(const char *system_id, const char *game_path,
                         const char *game_key, const char *game_title,
                         int active_slot, bool start_on_import,
                         int (*earlier_saves_fn)(const char *path),
                         void (*draw_top)(void *ud));

#ifdef __cplusplus
}
#endif

#endif /* BREADBOX_BB_SLOT_UI_H */
