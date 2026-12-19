#pragma once
/* What the Controls screen's backends call in the app: the existing functions of each system's control model,
 * handed to the overlay as one table so the backends need no app code of their own. */
#include <stdbool.h>
#include "bb_controls.h"
#include "control_record.h"

enum { CD_BACKEND_RETRO, CD_BACKEND_PS1 };
enum { CD_CAP_FAST_FORWARD = 1, CD_CAP_REWIND = 2 };

typedef struct {
 /* the shared profile model (GBA, Game Boy / Color, NES) */
 bool (*profile_set)(bb_profile *, unsigned row, int value);
 bool (*profile_clear)(bb_profile *, unsigned row);
 bool (*speed_change)(bb_controls *, unsigned row, int value);
 const char *(*controls_warning)(const bb_controls *, unsigned row);
 bool (*controls_row_shown)(const bb_controls *, unsigned row);
 /* the app's shared fast-forward / rewind pairs */
 int (*hotkey_get)(int slot);
 void (*open_hotkeys)(const char *key);
 const char *(*hotkey_name)(int combo);
 /* a system with assignable inputs and touch slots (PlayStation) */
 int (*map_get)(int slot);
 int (*stick_binding)(void);
 bool (*in_game)(void);
 unsigned (*hidden_singles)(unsigned clear);
 bool (*map_commit)(unsigned slots,const int *actions,unsigned singles,control_transaction stage);
} cd_services;
#ifdef __arm__
_Static_assert(sizeof(cd_services) == 13u * 4u, "ARM32 controls services table size");
#endif

/* what the app says when it opens the screen */
typedef struct { int backend; bb_controls *controls; bool new_model; bool slate; unsigned caps; const cd_services *services; const char *game_key; } bb_controls_diagram_request;

/* Defer setup until the overlay has loaded and validated its imports. */
static inline void cd_prepare_hotkeys(const bb_controls_diagram_request *r)
{
 if(r->backend!=CD_BACKEND_PS1 || !r->services->open_hotkeys)return;
 r->services->open_hotkeys(r->game_key);
 r->controls->speed_ff_row=(r->caps & CD_CAP_FAST_FORWARD)!=0;
 r->controls->speed_rewind_row=r->new_model && (r->caps & CD_CAP_REWIND);
}
extern const cd_services *bb_cd_svc;
