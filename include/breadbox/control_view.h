#pragma once
/* The Controls screen's one view of a system's button settings. The screen talks to this table only: which 3DS
 * controls exist on this console, what each one does in this system, the actions it can be given, and the edits
 * (assign, use the default / inherit, reset, hotkeys). Each system backs it with its own existing model and keeps
 * its saved keys and values exactly as they were. */
#include <stdbool.h>
#include <stdint.h>
#include "control_actions.h"

/* Physical controls the picture can show. The D-pad and the Circle Pad share one directions editor on the
 * systems that remap directions; the C-stick exists on the New 3DS family only. */
typedef enum {
 CV_A, CV_B, CV_X, CV_Y, CV_L, CV_R, CV_ZL, CV_ZR, CV_START, CV_SELECT,
 CV_DPAD, CV_CPAD, CV_CSTICK,
 CV_TOUCH0, CV_TOUCH1, CV_TOUCH2, CV_TOUCH3, CV_TOUCH4, CV_TOUCH5, CV_TOUCH_STICK,   /* PlayStation touch slots, drawn on the screen */
 CV_UP, CV_DOWN, CV_LEFT, CV_RIGHT,       /* the four editable arms of the shared D-pad / Circle Pad */
 CV_BUTTON_COUNT
} cv_button_t;
#define CV_SHOWN_COUNT CV_BUTTON_COUNT              /* the controls the picture draws */
#define CV_TOUCH_COUNT 6
#define CV_IS_TOUCH(b) ((b)>=CV_TOUCH0 && (b)<=CV_TOUCH_STICK)

/* Physical inputs can repeat any game key. PlayStation touch slots have
 * just the two legacy repeat actions, Circle and Cross. */
static inline bool cv_can_turbo(cv_button_t b,int id)
{
 return (unsigned)b<=CV_SELECT?(unsigned)id<16:b>=CV_TOUCH0 && b<=CV_TOUCH5 && (id==8 || id==0);
}

/* How an action is drawn: the app's own symbol, or its word in the menu font. */
typedef enum { CV_SYM_WORD, CV_SYM_CIRCLE, CV_SYM_CROSS, CV_SYM_TRIANGLE, CV_SYM_SQUARE, CV_SYM_START, CV_SYM_SELECT,
 CV_SYM_FAST_FORWARD, CV_SYM_REWIND } cv_symbol_t;

typedef struct { int id; const char *label; cv_symbol_t sym; } cv_action_t;

typedef enum { CV_HK_PAUSE, CV_HK_QUICK_SAVE, CV_HK_QUICK_LOAD, CV_HK_FAST_FORWARD, CV_HK_REWIND, CV_HK_COUNT } cv_hotkey_id;
typedef struct {
 cv_hotkey_id id;
 bool present;            /* this system offers it; a screen draws the others dim */
 const char *combo;       /* "Select + R", "Off" */
 const char *warning;     /* a clash, or NULL */
} cv_hotkey_t;

/* What a control does when it is not an editable button. */
typedef enum { CV_FIXED_NONE, CV_FIXED_DIRECTIONS, CV_FIXED_LEFT_STICK, CV_FIXED_RIGHT_STICK } cv_fixed_t;

typedef struct control_view control_view_t;
typedef struct {
 uint32_t (*buttons)(const control_view_t *);                           /* bit per cv_button_t shown on this console */
 bool (*assigned)(const control_view_t *, cv_button_t, cv_action_t *);   /* false: does nothing (shown unassigned) */
 cv_fixed_t (*fixed)(const control_view_t *, cv_button_t);               /* what a non-remappable control does */
 unsigned (*choices)(const control_view_t *, cv_button_t, cv_action_t *, unsigned max, unsigned offset); /* max zero counts all */
 bool (*assign)(const control_view_t *, cv_button_t, int action_id);    /* false: refused (card not writable) */
 bool (*can_inherit)(const control_view_t *);                           /* a game's screen only: there is a source to go back to */
 bool (*reset_all)(const control_view_t *);                              /* every control of this scope back to its default */
 const char *(*scope)(const control_view_t *);                          /* "All games" / "This game" */
 void (*hotkeys)(const control_view_t *, cv_hotkey_t out[CV_HK_COUNT]);
 bool (*hotkey_step)(const control_view_t *, cv_hotkey_id, int dir);
} control_view_ops_t;

/* family: 0 = by new_model (the two clamshells), CV_FAMILY_SLATE = the 2DS */
enum { CV_FAMILY_CLAMSHELL = 0, CV_FAMILY_SLATE = 1 };
struct control_view { const control_view_ops_t *ops; void *ctx; bool new_model; uint8_t family; };

/* The shown controls for a 3DS family: the Old family has no ZL, ZR or C-stick. One rule for every system. */
uint32_t control_view_family_mask(bool new_model);

/* The app's fast-forward / rewind pairs (slot 0 / 1): one value for all systems, the same in every backend. */
const char *control_view_shared_combo(int slot);
void cd_hotkeys(const control_view_t *,cv_hotkey_t [CV_HK_COUNT]);
bool cd_hotkey_step(const control_view_t *,cv_hotkey_id,int);

/* One ordered picker, indexed from zero. Action labels live for the overlay
 * lifetime. Use the action ID, never the row number, for edits and ticks.
 * assigned() returns false for None. The source IDs CV_A through CV_SELECT
 * are also the ten physical slots in both backends. */
typedef struct {
 cv_button_t other; /* CV_BUTTON_COUNT if this edit affects only the source */
 cv_action_t receives;
} cv_swap_t;
unsigned cv_count(const control_view_t *,cv_button_t);
bool cv_at(const control_view_t *,cv_button_t,unsigned index,cv_action_t *);
bool cv_preview(const control_view_t *,cv_button_t,int id,cv_swap_t *);
/* Includes the previewed swap. CV_DEFAULT restores this source alone.
 * False means no change was published. */
bool cv_apply(const control_view_t *,cv_button_t,int id);
