// The save state browser with screenshots (savestates.c)
#pragma once
#include <3ds.h>
#include <citro2d.h>
#include <stdbool.h>
#include <stddef.h>
#include "history.h"
#include "ps1_hooks.h"
#include "safefile.h"

// savestates.c - save state browser with screenshots
#define STATE_AUTO -1

bool state_thumb_write(const char *prefix, int slot);
u16 *state_thumb_take(void);
bool state_thumb_save(const char *prefix, int slot, const u16 *px);
bool state_thumb_save_at(const char *prefix, int slot, const u16 *px, u32 saved);   // BreadBox: with the time it was taken
void state_thumb_restore(const char *prefix, int slot);
bool state_thumb_save_file(const char *thm_path, const u16 *px);
// "Continue?" at game start
enum { RESUME_NONE, RESUME_START, RESUME_CONTINUE, RESUME_OLDER, RESUME_BACK };   /* BACK: B, or the app closed */
/* title: the game's name for the tag; over_failed: a Start over could not move the old spot (the question says so) */
int states_resume_prompt(const char *prefix, const char *title, bool over_failed);
// The state browser. Loading has pages: save slots, the save backups' ring
// of automatic saves, memory card copies (L/R). Returns the page of the
// pick (STATES_PAGE_SLOTS: the slot is *slot, else pick->entry) or -1.
// pick->page on entry: the page to start on.
// Exact identity of the PS1 state copy shown on a slot, carried from preview and
// confirmation into Load, Replace and Delete.
enum {
	STATES_TOKEN_NONE = 0,   // unreadable or unverifiable
	STATES_TOKEN_EMPTY = 1,  // verified absent (SAFE_NAME_ABSENT)
	STATES_TOKEN_SEALED = 2, // sealed PSX3Dsv1 trailer (source, present, id, crc, data_len, saved)
	STATES_TOKEN_RAW = 3,    // legacy/unsealed or raw readable file (source, present, size, content crc)
};
typedef struct {
	u8 kind, source, present;
	u32 id, crc, data_len, saved;
} states_token_t;
enum { STATES_PAGE_SLOTS, STATES_PAGE_RING, STATES_PAGE_CARDS };
typedef struct { int page; hist_entry_t entry; states_token_t token; } states_pick_t;
int states_run(bool saving, const char *prefix, const char *title, int *slot, states_pick_t *pick);
// a slot deleted in the browser went into the ring as this entry
typedef struct { bool done; int slot; hist_entry_t entry; } states_deleted_t;
extern states_deleted_t states_deleted;
bool states_slot_used(const char *path);
/* The pause card's used slots and first free slot (its X target), one folder listing per call; the
 * X target is always confirmed by name (states_slot_used). */
void states_slots_scan(const char *prefix, int *used, int *free_card);
int states_backup_slot(const char *path, const char *group, hist_entry_t *entry);
int states_backup_slot_expected(const char *path, const char *group, hist_entry_t *entry, const states_token_t *expected);
bool states_token_matches_buf(const void *data, size_t size, safe_source_t source, const states_token_t *expected);
bool states_load_expected(const char *path, int slot, const states_token_t *expected,
	bool (*take_undo)(void *), void *undo_ctx, bool *kept_out,
	bool (*unserialize)(const void *, size_t), const char **alert_out, const char **osd_out, bool *partly_out);
extern const char states_stale_save_osd[];
int states_swap_slot(const char *path, const char *thumb, const char *group, const hist_entry_t *entry, hist_entry_t *moved);
bool states_undo_delete(const char *path, const char *group, bool redo, hist_entry_t *entry);
states_deleted_t states_find_deleted(const char *group);
bool states_auto_texture(C3D_Tex *tex, const u16 *px);
bool states_auto_peek(const char *prefix, u32 *saved, C3D_Tex *tex, bool *tex_ok);
void states_thumb_draw(C3D_Tex *t, float x, float y, float w, float h, float z);
