#pragma once
/* The Controls view's backends, inside the overlay: each system's model is reached through the services table. */
#include "control_view.h"
#include "controls_services.h"
void cd_view_retro(control_view_t *, bb_controls *);                              /* GBA, Game Boy / Color, NES */
void cd_view_ps1(control_view_t *, bool new_model, unsigned caps);                /* PlayStation; caps: CD_CAP_* */

/* The physical picker and effective legacy single-button shortcuts. */
unsigned cd_catalogue(const control_view_t *,cv_button_t,cv_action_t *,unsigned,unsigned);
cv_action_t cd_action(int id);
static inline bool cd_store_row(bb_controls *c,unsigned row,int value)
{
 const cd_services *s=bb_cd_svc;
 if(row>=BB_CONTROL_ROWS)return s->speed_change && s->speed_change(c,row,value);
 return bb_controls_store_row(c,row,value,s->profile_set,s->profile_clear);
}
int cd_single(const control_view_t *,cv_button_t);
int cd_compact(int id);
int cd_expand(int stored);
