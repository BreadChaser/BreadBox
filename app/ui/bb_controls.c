#include "bb_controls.h"
#include <libretro.h>
#include <string.h>
#ifdef BB_RETRO_SPEED
#include "app_input.h"
#include "bb_settings.h"
#include "cold_code.h"
#include "ui_format.h"
#endif
static const char *const targets[]={"None","A","B","L","R","Start","Select","Up","Down","Left","Right","Turbo A","Turbo B"};
static const int ids[]={-1,RETRO_DEVICE_ID_JOYPAD_A,RETRO_DEVICE_ID_JOYPAD_B,RETRO_DEVICE_ID_JOYPAD_L,RETRO_DEVICE_ID_JOYPAD_R,RETRO_DEVICE_ID_JOYPAD_START,RETRO_DEVICE_ID_JOYPAD_SELECT,RETRO_DEVICE_ID_JOYPAD_UP,RETRO_DEVICE_ID_JOYPAD_DOWN,RETRO_DEVICE_ID_JOYPAD_LEFT,RETRO_DEVICE_ID_JOYPAD_RIGHT};
static const char *const combos[]={"Off","X","Y","Select + R","Select + L","L + R","Start + Select"};
#define MAP(k,l,d) {.key=k,.label=l,.values=targets,.kind=BB_SET_CHOICE,.category=BB_CAT_CONTROLS,.models=BB_MODEL_ALL,.nvalues=13,.def={d,d}}
#define HOT(k,l,d) {.key=k,.label=l,.values=combos,.kind=BB_SET_CHOICE,.category=BB_CAT_CONTROLS,.models=BB_MODEL_ALL,.nvalues=7,.def={d,d}}
static const bb_setting_desc schema[]={
 MAP("a","A button",1),MAP("b","B button",2),MAP("x","X button",0),MAP("y","Y button",0),
 MAP("l","L button",3),MAP("r","R button",4),MAP("zl","ZL button",0),MAP("zr","ZR button",0),
 MAP("start","Start button",5),MAP("select","Select button",6),MAP("up","Up / Circle Pad",7),
 MAP("down","Down / Circle Pad",8),MAP("left","Left / Circle Pad",9),MAP("right","Right / Circle Pad",10),
 HOT("pause","Pause hotkey",1),HOT("quick_save","Quick save hotkey",0),HOT("quick_load","Quick load hotkey",0)
};
/* The Old 3DS has no ZL / ZR (rows 6 and 7): the list leaves them out there. */
bool bb_controls_row_shown(const bb_controls *c,unsigned row) {return (row!=6 && row!=7) || c->profile.model==BB_NEW;}
#ifdef BB_RETRO_SPEED
unsigned bb_controls_rows_shown(const bb_controls *c) {unsigned n=c->speed_ff_row+c->speed_rewind_row;for(unsigned i=0;i<BB_CONTROL_ROWS;i++)n+=bb_controls_row_shown(c,i);return n;}
unsigned bb_controls_row_at(const bb_controls *c,unsigned shown) {
 for(unsigned i=0;i<BB_CONTROL_ROWS;i++)if(bb_controls_row_shown(c,i) && !shown--)return i;
 if(c->speed_ff_row && !shown--)return BB_CONTROL_FF_ROW;
 if(c->speed_rewind_row && !shown--)return BB_CONTROL_REWIND_ROW;
 return BB_CONTROL_ROWS-1;
}
#else
unsigned bb_controls_rows_shown(const bb_controls *c) {unsigned n=0;for(unsigned i=0;i<BB_CONTROL_ROWS;i++)n+=bb_controls_row_shown(c,i);return n;}
unsigned bb_controls_row_at(const bb_controls *c,unsigned shown) {
 for(unsigned i=0;i<BB_CONTROL_ROWS;i++)if(bb_controls_row_shown(c,i) && !shown--)return i;
 return BB_CONTROL_ROWS-1;
}
#endif
void bb_controls_open(bb_controls *c,const char *sys,const char *key,unsigned model,const uint32_t *keys,bool shoulders) {
 memcpy(c->schema,schema,sizeof(schema));c->speed_reserved=shoulders; /* Select+shoulder is reserved for speed controls. */
#ifdef BB_RETRO_SPEED
 /* A system whose runner offers fast forward / rewind lists the shared keys and reserves
  * Select+shoulder for them; a system without it keeps the page and the reservation exactly as they were. */
 const bb_system_t *system=bb_system_by_id(sys);
 c->speed_ff_row=system && system->fast_forward;
 c->speed_rewind_row=system && system->rewind;
 if(c->speed_ff_row)c->speed_reserved=true;
#endif
 if(!shoulders)for(unsigned i=4;i<6;i++)c->schema[i].def[0]=c->schema[i].def[1]=0;
 bb_profile_open(&c->profile,sys,"controls",key,c->schema,BB_CONTROL_ROWS,model);memcpy(c->keys,keys,sizeof(c->keys));
}
uint32_t bb_controls_hotkey(const bb_controls *c,unsigned row) {
 if(row<BB_CONTROL_PAUSE || row>=BB_CONTROL_ROWS)return 0;
 const uint32_t *k=c->keys;
 uint32_t combos[]={0,k[2],k[3],k[9]|k[5],k[9]|k[4],k[4]|k[5],k[8]|k[9]};
 return combos[c->profile.value[row]];
}
void bb_controls_map(const bb_controls *c,uint32_t out[16],uint32_t *a,uint32_t *b) {
 memset(out,0,16*sizeof(*out));*a=*b=0;
 for(unsigned i=0;i<BB_CONTROL_BUTTONS;i++) {
  int v=c->profile.value[i];if(v==11)*a|=c->keys[i];else if(v==12)*b|=c->keys[i];else if(v>0 && v<11)out[ids[v]]|=c->keys[i];
 }
}
#ifdef BB_RETRO_SPEED
bool bb_controls_row_shared(unsigned row) {return row==BB_CONTROL_FF_ROW || row==BB_CONTROL_REWIND_ROW;}
const char *bb_controls_label(const bb_controls *c,unsigned row) {
 return row==BB_CONTROL_FF_ROW?"FF keys":row==BB_CONTROL_REWIND_ROW?"Rewind keys":row<BB_CONTROL_ROWS?c->profile.schema[row].label:"";
}
const char *bb_controls_value(const bb_controls *c,unsigned row) {
 if(bb_controls_row_shared(row)){static char text[32] BB_LATE_BSS;return ui_keys_text(input_hotkey_combo_name(bb_settings_hotkey_get((int)(row-BB_CONTROL_ROWS))),text,sizeof(text));}
 return row<BB_CONTROL_ROWS?(row<BB_CONTROL_PAUSE?targets:combos)[c->profile.value[row]]:"";
}
/* The pair a shared row shows, as the buttons it is made of; the game's own hotkey pairs that already use it are the conflict. */
static uint32_t shared_mask(unsigned row) {return input_hotkey_mask((int)(row-BB_CONTROL_ROWS));}
static const char *shared_warning(const bb_controls *c,uint32_t mask) {
 if(!mask)return NULL;
 for(unsigned i=BB_CONTROL_PAUSE;i<BB_CONTROL_ROWS;i++)if(mask==bb_controls_hotkey(c,i))return "Hotkey already assigned. Choose another hotkey.";
 return NULL;
}
#else
const char *bb_controls_value(const bb_controls *c,unsigned row) {return row<BB_CONTROL_ROWS?(row<BB_CONTROL_PAUSE?targets:combos)[c->profile.value[row]]:"";}
#endif

const char *bb_controls_warning(const bb_controls *c,unsigned row) {
#ifdef BB_RETRO_SPEED
 if(bb_controls_row_shared(row)) {
  uint32_t mask=shared_mask(row);
  const char *warning=shared_warning(c,mask);
  if(!warning && c->speed_ff_row && c->speed_rewind_row && mask && mask==input_hotkey_mask(row==BB_CONTROL_FF_ROW?1:0))warning="Hotkey already assigned. Choose another hotkey.";
  return warning;
 }
#endif
 uint32_t mask=bb_controls_hotkey(c,row);if(!mask)return NULL;
 if(c->speed_reserved && (mask==(c->keys[9]|c->keys[4]) || mask==(c->keys[9]|c->keys[5])))
  return "Reserved for fast-forward / rewind. Choose another hotkey.";
 for(unsigned i=BB_CONTROL_PAUSE;i<BB_CONTROL_ROWS;i++)if(i!=row && mask==bb_controls_hotkey(c,i))
  return "Hotkey already assigned. Choose another hotkey.";
#ifdef BB_RETRO_SPEED
 if(c->speed_ff_row && mask==input_hotkey_mask(0))return "Hotkey already assigned. Choose another hotkey.";
 if(c->speed_rewind_row && mask==input_hotkey_mask(1))return "Hotkey already assigned. Choose another hotkey.";
#endif
 return NULL;
}
#ifdef BB_RETRO_SPEED
/* A shared row steps the app's pair exactly as Settings > Customize does (inside a game that is the shared value; game
 * exceptions are kept), skipping pairs a hotkey of this page already uses so the page never offers a clash. */
static bool shared_clash(void *context,unsigned mask) {return shared_warning(context,mask)!=NULL;}
static bool shared_change(bb_controls *c,unsigned row,int dir) {
 bb_settings_hotkey_cycle_filtered((int)(row-BB_CONTROL_ROWS),dir<0?-1:1,shared_clash,c);
 return true;
}
bool bb_controls_clear(bb_controls *c,unsigned row) {
 if(!bb_controls_row_shared(row))return bb_profile_clear(&c->profile,row);
 bb_settings_hotkey_default((int)(row-BB_CONTROL_ROWS));return true;
}
#endif
bool bb_controls_change(bb_controls *c,unsigned row,int dir) {
#ifdef BB_RETRO_SPEED
 if(bb_controls_row_shared(row))return shared_change(c,row,dir);
#endif
 if(row>=BB_CONTROL_ROWS)return false;
 if(row<BB_CONTROL_PAUSE)return bb_profile_change(&c->profile,row,dir);
 int old=c->profile.value[row],step=dir<0?-1:1;
 // Skip unavailable assignments without ever writing a conflicting profile.
 for(unsigned n=1;n<=7;n++) {
  int next=(old+7+n*step)%7;
  c->profile.value[row]=next;bool valid=!bb_controls_warning(c,row);c->profile.value[row]=old;
  if(valid) {
   // bb_profile_change accepts one step; temporarily start beside the candidate.
   c->profile.value[row]=(next+7-step)%7;
   bool ok=bb_profile_change(&c->profile,row,step);
   if(!ok)c->profile.value[row]=old;
   return ok;
  }
 }
 return false;
}
unsigned bb_controls_actions(const bb_controls *c,uint32_t held,uint32_t down,uint32_t *gameheld) {
 unsigned actions=0;*gameheld=held;
 for(unsigned row=BB_CONTROL_PAUSE;row<BB_CONTROL_ROWS;row++) {
  uint32_t combo=bb_controls_hotkey(c,row);
  /* A key is held on the poll it goes down; a dev-remote key arrives as "down" only, and counts as held too. */
 if(combo && ((held|down)&combo)==combo){*gameheld&=~combo;if((down&combo) && !bb_controls_warning(c,row) && !actions)actions|=1u<<(row-BB_CONTROL_PAUSE);}
 }
 return actions;
}
