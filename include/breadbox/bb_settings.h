#pragma once
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
/* Menu-only model. Strings are borrowed until the next read; IDs are stable
 * within an adapter, never row positions persisted on disk. Adapter IDs must be
 * in [0, 9999]; the shell reserves larger IDs. No core is launched. */
typedef enum { BB_SOURCE_NONE, BB_SOURCE_SYSTEM, BB_SOURCE_RECOMMENDED,
 BB_SOURCE_CHANGED, BB_SOURCE_ALL } bb_setting_source;
typedef enum { BB_ROW_VALUE, BB_ROW_ACTION, BB_ROW_HEADING } bb_settings_kind;
typedef enum { BB_RESET_SCOPE, BB_RESET_CONTROLS, BB_RESET_RECOMMENDED } bb_settings_reset;
typedef enum { BB_RESET_NORMAL, BB_RESET_BLOCKED, BB_RESET_RECOVER } bb_settings_reset_mode;
typedef struct {
 const char *path,*key,*title;
 bool game, running;
 bool (**scope_switch)(bool system); /* supplied by the shell while the model is open */
} bb_settings_context;
/* Dynamic choices are collected on A. The menu frees the array after applying one value or cancelling. */
typedef struct { const char *label; int value; } bb_setting_option;
typedef struct {
 int stop; /* zero initially, set atomically by the waiting menu */
 bb_setting_option *items;
 int count,current;
 const char *notice;
 void (*apply)(int value);
} bb_setting_list;
static inline bool bb_settings_read_stop(bb_setting_list *list,bool active,bool cancel)
{
 if(!active || cancel)__atomic_store_n(&list->stop,1,__ATOMIC_RELEASE);
 return !active;
}
typedef struct {
 int id;
 const char *section,*label,*value,*notice;
 bb_settings_kind kind;
 bb_setting_source source;
 bool system_changed,can_clear;
 bool read_only;
 bool no_description;   /* said on purpose: a description would only repeat the label */
 bool describe_long_value;  /* show a cut value above its description when both fit the slip */
 const char *desc_key;    /* key of the setting's description in the text table (bb_text.h); the value's own line is found by the value */
 const char *tag_note;    /* optional line under the tag's rule; for describe_long_value, reserves the line */
 bool advanced; /* the system's Advanced page (speed, compatibility, troubleshooting), not its main list */
 void (*choices)(bb_setting_list *list);
 uint8_t option_count; /* a value row with 4 or more choices: A opens the shared value picker (settings_ui.c); 0: not stated, it changes in place */
} bb_settings_row;
typedef struct bb_settings_ops {
 bool (*open)(const bb_settings_context *);
 unsigned (*count)(void);
 bool (*read)(unsigned,bb_settings_row *);
 void (*change)(int id,int direction);
 void (*clear)(int id);
 void (*reset)(bb_settings_reset);
 void (*close)(void);
 /* Optional: an action requests that the caller resume its paused game. */
 bool (*resume_requested)(void);
 /* Optional: a scope can require recovery or be unsafe to reset. */
 bb_settings_reset_mode (*reset_mode)(void);
 /* Optional: return just the row when an edit cannot affect its siblings. */
 bool (*refresh_row)(int id, bb_settings_row *);
 /* Adopt a completed background result before reading the next input. */
 bool (*poll)(void);
 /* Optional: the name of choice index (0..option_count-1) of a row that states option_count; NULL past the end. */
 const char *(*option_name)(int id,unsigned index);
} bb_settings_ops;
struct bb_system;
/* Caller retains context strings and backdrop userdata for this blocking menu. */
void bb_settings_run(const struct bb_system *,const bb_settings_context *,void (*top)(void *),void *ud);
void bb_settings_game(const struct bb_system *,const char *path,const char *key,const char *title,void (*top)(void *),void *ud);
const char *bb_settings_source_name(bb_setting_source);
/* App hotkey edits leave legacy game exceptions intact until their migration. */
int bb_settings_hotkey_get(int slot);
const char *bb_settings_hotkey_exception(int slot);
void bb_settings_hotkey_cycle(int slot,int direction);
void bb_settings_controls_cycle(int slot,int direction);
#ifdef BB_RETRO_SPEED
void bb_settings_hotkey_cycle_filtered(int slot,int direction,
 bool (*clashes)(void *, unsigned),void *context);
#endif
void bb_settings_hotkey_default(int slot);
#include "ui_destination.h"
void bb_settings_room_run(const ui_destination *scene, void (*look_changed)(void));

/* Borrow the current Settings scene for a child card; false outside Settings. */
bool bb_scope_draw(void);
uint32_t bb_scope_diagram_keys(uint32_t keys,bool top);
bool bb_scope_diagram_active(void);
bool bb_settings_child_top(void);
bool bb_settings_child_tag_visible(void);
