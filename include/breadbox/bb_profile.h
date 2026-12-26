#ifndef BB_PROFILE_H
#define BB_PROFILE_H
#include "bb_progress_build.h"
#include "bb_system.h"
#include "config_scope.h"
#define BB_PROFILE_MAX 32
/* Shared bounded, atomic settings store: game > system > built-in. */
typedef struct bb_profile {
 const bb_setting_desc *schema; unsigned count;
 int value[BB_PROFILE_MAX], inherited[BB_PROFILE_MAX];
 uint32_t overrides, system_values; unsigned model;
 char system_path[256], game_path[256];
 bb_scope_read system_read,game_read;
} bb_profile;
/* Switch a live profile without reopening its game folder. Copy back only
 * inherited values. A game exception survives even when the default passes it. */
static inline void bb_profile_scope(bb_profile *p,bb_profile *game,bool system)
{
 if(system){
  *game=*p;
  p->game_path[0]=0;
  p->overrides=0;
  for(unsigned i=0;i<p->count;i++)p->value[i]=p->inherited[i];
 }else{
  game->system_values=p->system_values;
  for(unsigned i=0;i<p->count;i++){
   game->inherited[i]=p->value[i];
   if(!(game->overrides&(1u<<i)))game->value[i]=p->value[i];
  }
  *p=*game;
 }
}
static inline bool bb_profile_writable(const bb_profile *p)
{return bb_scope_can_write(p->system_read) && bb_scope_can_write(p->game_read);}
static inline bool bb_profile_select(bb_profile *p,bb_profile *held,bool system)
{
 if(!p || (system && (!p->game_path[0] || !bb_profile_writable(p))))return false;
 bb_profile_scope(p,held,system);
 return true;
}
bool bb_profile_identifier(const char *key);
void bb_profile_open(bb_profile *,const char *system,const char *section,const char *key,
                     const bb_setting_desc *,unsigned,unsigned model);
#if BB_PROGRESS_PATHS
struct bbp_game;
void bb_profile_open_game(bb_profile *,const struct bbp_game *,const char *section,
                          const bb_setting_desc *,unsigned,unsigned model);
#endif
bool bb_profile_change(bb_profile *,unsigned,int);
bool bb_profile_set(bb_profile *,unsigned,int);   /* store an identity value from the caller's catalogue */
/* Load a profile of identity settings, keeping explicit game choices that equal the system choice. */
void bb_profile_open_identity(bb_profile *,const char *,const char *,const char *,const bb_setting_desc *,unsigned,unsigned);
bool bb_profile_clear(bb_profile *,unsigned);
/* The last stored row is private to the shared settings screen. */
#define BB_PROFILE_DIM_ROW { .key="auto_dim_bottom",.label="Auto-dim bottom",.kind=BB_SET_CHOICE, \
 .category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.flags=BB_SET_LIVE,.nvalues=3,.desc_key="app.auto_dim" }
static inline int bb_profile_dim(bb_profile *p,int command)
{
 if(!p || !p->count)return 0;
 unsigned i=p->count-1;
 if(command==BB_DIM_SOURCE)return !!(p->overrides&(1u<<i));
 if(command==BB_DIM_READ)return p->value[i];
 if(command==BB_DIM_CLEAR || (p->game_path[0] && command==p->inherited[i]))return bb_profile_clear(p,i);
 return bb_profile_set(p,i,command);
}
const char *bb_profile_source(const bb_profile *,unsigned);
#endif
