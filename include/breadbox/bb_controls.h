#ifndef BB_CONTROLS_H
#define BB_CONTROLS_H
#include "bb_progress_build.h"
#include "bb_profile.h"
#include "control_actions.h"
/* Physical slots use libctru key masks supplied by the device adapter. */
#define BB_CONTROL_BUTTONS 14
#define BB_CONTROL_TOUCH 17
#define BB_CONTROL_ROWS 23
_Static_assert(BB_CONTROL_ROWS<=BB_PROFILE_MAX && BB_CONTROL_ROWS<=32,"profile mask");
static inline uint32_t bb_touch_bit(unsigned slot){return 1u<<(16+slot+(slot>=4));}
#define BB_CONTROL_PAUSE 14
#define BB_CONTROL_SAVE 15
#define BB_CONTROL_LOAD 16
static inline unsigned bb_hotkey_row(unsigned id){return id<3?BB_CONTROL_PAUSE+id:BB_CONTROL_ROWS+id-3;}
/* speed_ff_row / speed_rewind_row: the page also lists the app's FF keys / Rewind keys (bb_system_t.fast_forward /
 * .rewind; BB_RETRO_SPEED builds). Packed bitfields keep the struct size unchanged. */
typedef struct { bb_setting_desc schema[BB_CONTROL_TOUCH]; bb_profile profile; uint32_t keys[BB_CONTROL_BUTTONS]; bool speed_reserved:1, speed_ff_row:1, speed_rewind_row:1, shoulders:1, four_face:1; } bb_controls;
/* Cartridge touch rows have the same target catalogue as A. Keep their
 * immutable metadata outside the instance so the pinned runner retains the offset of Y. */
static inline int bb_touch_default(unsigned row)
{
 return row==BB_CONTROL_TOUCH+4?CV_RETRO_FF:row==BB_CONTROL_TOUCH+5?CV_RETRO_REWIND:0;
}
/* Saved target IDs stay stable across 2-face, shoulder and 4-face systems. */
static inline bool bb_controls_target_available(const bb_controls *c,int id)
{
 if(id>=CV_RETRO_X && id<=CV_RETRO_TURBO_Y)return c->four_face;
 return id>=0 && id<=CV_RETRO_REWIND && (c->shoulders || (id!=3 && id!=4 && id!=13 && id!=14));
}
/* Keep the saved ID intact across unrelated edits. Only the effective action
 * used by the screen and the game falls back to None. */
static inline int bb_controls_target(const bb_controls *c,unsigned row)
{
 int id=c->profile.value[row];
 return bb_controls_target_available(c,id)?id:0;
}
#ifdef BB_RETRO_SPEED
/* Rows past the profile's: the app's shared hotkey pairs (what Settings > Customize edits), the same choices. */
#define BB_CONTROL_FF_ROW BB_CONTROL_ROWS
#define BB_CONTROL_REWIND_ROW (BB_CONTROL_ROWS+1)
const char *bb_controls_label(const bb_controls *,unsigned row);
bool bb_controls_clear(bb_controls *,unsigned row);   /* "Use default": the profile's row, or the shared pair's factory value */
bool bb_controls_row_shared(unsigned row);             /* an FF / Rewind keys row: its value is shared by all systems */
#endif
void bb_controls_open(bb_controls *,const char *,const char *,unsigned,const uint32_t *,bool);
#if BB_PROGRESS_PATHS
void bb_controls_open_game(bb_controls *,const struct bbp_game *,unsigned,const uint32_t *,bool);
#endif
const char *bb_controls_warning(const bb_controls *,unsigned row);
bool bb_controls_change(bb_controls *,unsigned row,int direction);
void bb_controls_map(const bb_controls *,uint32_t out[16],uint32_t *turbo_a,uint32_t *turbo_b);
unsigned bb_controls_chords(const bb_controls *,uint32_t,uint32_t,uint32_t *);
unsigned bb_controls_actions(const bb_controls *,uint32_t held,uint32_t down,uint32_t *gameheld);
uint32_t bb_controls_hotkey(const bb_controls *,unsigned);
bool bb_controls_store(bb_controls *,unsigned,int);
bool bb_controls_speed_change(bb_controls *,unsigned,int);
static inline bool bb_controls_store_row(bb_controls *c,unsigned row,int value,
 bool (*set)(bb_profile *,unsigned,int),bool (*clear)(bb_profile *,unsigned))
{
 if(row>=BB_CONTROL_ROWS)return false;
 bb_profile next=c->profile;
 bool inherit=next.game_path[0] && value==next.inherited[row];
 if(!(inherit?clear(&next,row):set(&next,row,value)))return false;
 c->profile=next;
 return true;
}
/* Profile hotkeys cycle through non-conflicting combinations. Shared speed
 * rows take a direction instead and step in the app's existing editor. */
static inline bool bb_controls_cycle(bb_controls *c,unsigned row,int dir,int (*mapped)(int),int restored,
 const char *(*warning)(const bb_controls *,unsigned),bool (*store)(bb_controls *,unsigned,int))
{
 if(row>=BB_CONTROL_ROWS)return row<BB_CONTROL_ROWS+2 && store(c,row,dir);
 int count=c->schema[row>=BB_CONTROL_TOUCH?0:row].nvalues;
 int old=c->profile.value[row];
 int start=(row<BB_CONTROL_BUTTONS || row>=BB_CONTROL_TOUCH)?bb_controls_target(c,row):old;
 int step=dir<0?-1:1;
 for(int n=1;n<=count;n++) {
  int next=(start+count+n*step)%count;
  if(row<BB_CONTROL_PAUSE || row>=BB_CONTROL_TOUCH) {
   if(!bb_controls_target_available(c,next))continue;
  } else {
   if(next!=restored && (next==1 || next==2) && (mapped?mapped(next+1)>=0:bb_controls_target(c,next+1)))continue;
   c->profile.value[row]=next;
   bool valid=!warning(c,row);
   c->profile.value[row]=old;
   if(!valid)continue;
  }
  return store(c,row,next);
 }
 return false;
}
bool bb_controls_row_shown(const bb_controls *,unsigned row);   /* ZL / ZR rows exist on the New 3DS only */
unsigned bb_controls_rows_shown(const bb_controls *);
unsigned bb_controls_row_at(const bb_controls *,unsigned shown);      /* the shown list position -> the schema row */
#endif
