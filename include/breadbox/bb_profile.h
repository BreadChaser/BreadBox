#ifndef BB_PROFILE_H
#define BB_PROFILE_H
#include "bb_progress_build.h"
#include "bb_system.h"
#include "config_scope.h"
#define BB_PROFILE_MAX 32
/* Shared bounded, atomic settings store: game > system > built-in. */
typedef struct {
 const bb_setting_desc *schema; unsigned count;
 int value[BB_PROFILE_MAX], inherited[BB_PROFILE_MAX];
 uint32_t overrides, system_values; unsigned model;
 char system_path[256], game_path[256];
 bb_scope_read system_read,game_read;
} bb_profile;
static inline bool bb_profile_writable(const bb_profile *p)
{return bb_scope_can_write(p->system_read) && bb_scope_can_write(p->game_read);}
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
const char *bb_profile_source(const bb_profile *,unsigned);
#endif
