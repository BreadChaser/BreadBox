#include "bb_progress_build.h"
#include "cold_code.h"
#include "bb_controls.h"
#include "control_runtime.h"
#if BB_PROGRESS_PATHS
#include "bb_paths.h"
#endif
#include <libretro.h>
#include <string.h>
#ifdef BB_RETRO_SPEED
#include "app_input.h"
#include "bb_settings.h"
#include "cold_code.h"
#include "ui_format.h"
#endif
static const int ids[]={-1,RETRO_DEVICE_ID_JOYPAD_A,RETRO_DEVICE_ID_JOYPAD_B,RETRO_DEVICE_ID_JOYPAD_L,RETRO_DEVICE_ID_JOYPAD_R,RETRO_DEVICE_ID_JOYPAD_START,RETRO_DEVICE_ID_JOYPAD_SELECT,RETRO_DEVICE_ID_JOYPAD_UP,RETRO_DEVICE_ID_JOYPAD_DOWN,RETRO_DEVICE_ID_JOYPAD_LEFT,RETRO_DEVICE_ID_JOYPAD_RIGHT};
static const char *const combos[]={"Off","X","Y","Select + R","Select + L","L + R","Start + Select"};
#define MAP(k,l,d) {.key=k,.label=l,.kind=BB_SET_CHOICE,.category=BB_CAT_CONTROLS,.models=BB_MODEL_ALL,.nvalues=27,.def={d,d}}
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
/* The list is for physical keys and shortcuts. Touch positions are edited
 * on the lower screen of the diagram, never as duplicate list entries. */
unsigned bb_controls_rows_shown(const bb_controls *c)
{
 unsigned n=c->speed_ff_row+c->speed_rewind_row;
 for(unsigned i=0;i<BB_CONTROL_TOUCH;i++)n+=bb_controls_row_shown(c,i);
 return n;
}
unsigned bb_controls_row_at(const bb_controls *c,unsigned shown)
{
 for(unsigned i=0;i<BB_CONTROL_TOUCH;i++)if(bb_controls_row_shown(c,i) && !shown--)return i;
#ifdef BB_RETRO_SPEED
 if(c->speed_ff_row && !shown--)return BB_CONTROL_FF_ROW;
 if(c->speed_rewind_row && !shown--)return BB_CONTROL_REWIND_ROW;
#endif
 return BB_CONTROL_LOAD;
}
#if BB_PROGRESS_PATHS
BB_COLD_SIZE BB_MENU_CODE void bb_controls_open_game(bb_controls *c,const bbp_game *game,unsigned model,const uint32_t *keys,bool shoulders) {
#else
void bb_controls_open(bb_controls *c,const char *sys,const char *key,unsigned model,const uint32_t *keys,bool shoulders) {
#endif
 memcpy(c->schema,schema,sizeof(schema));
 bool four_face=false;
#ifdef BB_RETRO_SPEED
 /* A system whose runner offers fast forward / rewind lists the shared keys and reserves
  * Select+shoulder for them; a system without it keeps the page and the reservation exactly as they were. */
#if BB_PROGRESS_PATHS
 const bb_system_t *system=bb_system_by_id(game->system);
#else
 const bb_system_t *system=bb_system_by_id(sys);
#endif
 if(system && system->control_shoulders)shoulders=true;
 four_face=system && system->control_four_face;
 c->speed_ff_row=system && system->fast_forward;
 c->speed_rewind_row=system && system->rewind && (!system->rewind_old_off || model==BB_NEW);
 c->speed_reserved=shoulders || c->speed_ff_row; /* Select+shoulder is reserved for speed controls. */
 /* Extended controllers and 4-face systems own X/Y. Keep Pause on the fixed
  * touch cell without also claiming X for the shared Pause chord. */
 if(system && (!system->controls || four_face))c->schema[BB_CONTROL_PAUSE].def[0]=c->schema[BB_CONTROL_PAUSE].def[1]=0;
#else
 c->speed_reserved=shoulders;
 c->speed_ff_row=c->speed_rewind_row=false;
#endif
 if(four_face) {
  for(unsigned i=0;i<BB_CONTROL_BUTTONS;i++)c->schema[i].nvalues=CV_RETRO_TURBO_Y+1;
  c->schema[2].def[0]=c->schema[2].def[1]=CV_RETRO_X;
  c->schema[3].def[0]=c->schema[3].def[1]=CV_RETRO_Y;
 }
 if(!shoulders)for(unsigned i=4;i<6;i++)c->schema[i].def[0]=c->schema[i].def[1]=0;
#if BB_PROGRESS_PATHS
 bb_profile_open_game(&c->profile,game,"controls",c->schema,BB_CONTROL_ROWS,model);
#else
 bb_profile_open(&c->profile,sys,"controls",key,c->schema,BB_CONTROL_ROWS,model);
#endif
 c->shoulders=shoulders;
 c->four_face=four_face;
 memcpy(c->keys,keys,sizeof(c->keys));
}
#if BB_PROGRESS_PATHS
void bb_controls_open(bb_controls *c,const char *sys,const char *key,unsigned model,const uint32_t *keys,bool shoulders) {
 bb_controls_open_game(c,BBP_GAME(sys,key),model,keys,shoulders);
}
#endif
/* The Controls editor may inspect another game. Keep the running pad's
 * shortcut masks independent and rebuild them only at launch or resume. */
static uint32_t active_combos[7] BB_LATE_BSS;
BB_COLD_SIZE BB_MENU_CODE static void combo_masks(const bb_controls *c,uint32_t *out)
{
 const uint32_t *k=c->keys;
 out[0]=0;out[1]=k[2];out[2]=k[3];out[3]=k[9]|k[5];
 out[4]=k[9]|k[4];out[5]=k[4]|k[5];out[6]=k[8]|k[9];
}
BB_MENU_CODE void control_prepare(const bb_controls *c)
{
 combo_masks(c,active_combos);
}
uint32_t bb_controls_hotkey(const bb_controls *c,unsigned row)
{
 if(row<BB_CONTROL_PAUSE || row>=BB_CONTROL_TOUCH)return 0;
 uint32_t masks[7];
 combo_masks(c,masks);
 return masks[c->profile.value[row]];
}
bool control_early_needed BB_LATE_BSS;
static struct {
 control_commands commands;
 uint32_t turbo,phase,toggle,forward,rewind;
 unsigned pending;
 bool resolved;
} extra BB_LATE_BSS;
BB_COLD_SIZE BB_MENU_CODE void bb_controls_map(const bb_controls *c,uint32_t out[16],uint32_t *a,uint32_t *b) {
 memset(&extra,0,sizeof(extra));
 control_prepare(c);
 /* The stock X shortcut can run after native speed handling. A custom
  * speed chord containing X or solar Y needs priority before that call. */
 control_early_needed=c->profile.system_values || c->profile.overrides;
#ifdef BB_RETRO_SPEED
 if((input_hotkey_mask(0)|input_hotkey_mask(1))&(c->keys[2]|c->keys[3]))control_early_needed=true;
#endif
#ifdef __3DS__
 extra.commands.blocked=input_keys_held();
#endif
 control_mapped_speed=(control_speed){0};
 memset(out,0,16*sizeof(*out));*a=*b=0;
 /* Stored actions 21..26 are consecutive. Build their masks once on resume. */
 static uint32_t *const commands[] BB_MENU_DATA={&extra.commands.save,&extra.commands.load,&extra.commands.pause,
                            &extra.toggle,&extra.forward,&extra.rewind};
 for(unsigned i=0;i<BB_CONTROL_ROWS;i++) {
  if(i>=BB_CONTROL_BUTTONS && i<BB_CONTROL_TOUCH)continue;
  int v=bb_controls_target(c,i);
  uint32_t key=i<BB_CONTROL_BUTTONS?c->keys[i]:bb_touch_bit(i-BB_CONTROL_TOUCH);
  if(v>=21 && v<=CV_RETRO_REWIND) {
   if(v!=CV_RETRO_REWIND || c->speed_rewind_row)*commands[v-21]|=key;
   continue;
  }
  if(v>=CV_RETRO_X && v<=CV_RETRO_TURBO_Y) {
   if(v>=CV_RETRO_TURBO_X)extra.turbo|=key;
   out[(v-CV_RETRO_X)&1?RETRO_DEVICE_ID_JOYPAD_Y:RETRO_DEVICE_ID_JOYPAD_X]|=key;
   continue;
  }
  if(v>=13 && v<=20){extra.turbo|=key;v-=10;}
  if(v==11)*a|=key;else if(v==12)*b|=key;else if(v>0 && v<11)out[ids[v]]|=key;
 }
}
#ifdef BB_RETRO_SPEED
bool bb_controls_row_shared(unsigned row) {return row==BB_CONTROL_FF_ROW || row==BB_CONTROL_REWIND_ROW;}
const char *bb_controls_label(const bb_controls *c,unsigned row) {
 return row==BB_CONTROL_FF_ROW?"FF keys":row==BB_CONTROL_REWIND_ROW?"Rewind keys":row<BB_CONTROL_TOUCH?c->profile.schema[row].label:"";
}
/* The pair a shared row shows, as the buttons it is made of; the game's own hotkey pairs that already use it are the conflict. */
#endif
static BB_COLD_SIZE __attribute__((noinline)) bool profile_clash(const bb_controls *c,unsigned row,uint32_t mask)
{
 for(unsigned i=BB_CONTROL_PAUSE;i<BB_CONTROL_TOUCH;i++)
  if(i!=row && mask==bb_controls_hotkey(c,i))return true;
 return false;
}

BB_COLD_SIZE const char *bb_controls_warning(const bb_controls *c,unsigned row) {
 uint32_t mask;
#ifdef BB_RETRO_SPEED
 if(bb_controls_row_shared(row))mask=input_hotkey_mask(row-BB_CONTROL_ROWS);
 else
#endif
 {
  mask=bb_controls_hotkey(c,row);
  if(c->speed_reserved && mask && (mask==(c->keys[9]|c->keys[4]) || mask==(c->keys[9]|c->keys[5])))
   return "Reserved for fast-forward / rewind. Choose another hotkey.";
 }
 if(!mask)return NULL;
 bool clash=profile_clash(c,row,mask);
#ifdef BB_RETRO_SPEED
 if(c->speed_ff_row && row!=BB_CONTROL_FF_ROW && mask==input_hotkey_mask(0))clash=true;
 if(c->speed_rewind_row && row!=BB_CONTROL_REWIND_ROW && mask==input_hotkey_mask(1))clash=true;
#endif
 return clash?"Hotkey already assigned. Choose another hotkey.":NULL;
}
#ifdef BB_RETRO_SPEED
static bool shared_clash(void *context,unsigned mask) {return mask && profile_clash(context,BB_CONTROL_ROWS,mask);}
BB_COLD_SIZE bool bb_controls_speed_change(bb_controls *c,unsigned row,int dir) {
 bb_settings_hotkey_cycle_filtered((int)(row-BB_CONTROL_ROWS),dir<0?-1:1,shared_clash,c);
 return true;
}
BB_COLD_SIZE bool bb_controls_clear(bb_controls *c,unsigned row) {
 if(!bb_controls_row_shared(row))return bb_profile_clear(&c->profile,row);
 bb_settings_hotkey_default((int)(row-BB_CONTROL_ROWS));return true;
}
#endif
/* The overlay finds the next allowed pair. Persist the staged candidate
 * without changing the user's active bindings before a successful write. */
BB_COLD_SIZE bool bb_controls_store(bb_controls *c,unsigned row,int value)
{
#ifdef BB_RETRO_SPEED
 if(bb_controls_row_shared(row))return bb_controls_speed_change(c,row,value);
#endif
 return bb_controls_store_row(c,row,value,bb_profile_set,bb_profile_clear);
}
bool bb_controls_change(bb_controls *c,unsigned row,int dir)
{
 return bb_controls_cycle(c,row,dir,NULL,0,bb_controls_warning,bb_controls_store);
}
BB_MENU_CODE unsigned bb_controls_chords(const bb_controls *c,uint32_t held,uint32_t down,uint32_t *gameheld) {
 unsigned actions=0;*gameheld=held;
 for(unsigned row=BB_CONTROL_PAUSE;row<BB_CONTROL_TOUCH;row++) {
  uint32_t combo=active_combos[c->profile.value[row]];
  /* A key is held on the poll it goes down; a dev-remote key arrives as "down" only, and counts as held too. */
 if(combo && ((held|down)&combo)==combo){*gameheld&=~combo;if((down&combo) && !bb_controls_warning(c,row) && !actions)actions|=1u<<(row-BB_CONTROL_PAUSE);}
 }
 return actions;
}
control_speed control_mapped_speed BB_LATE_BSS;

/* The native speed engine gets complete pairs intact. Hide both held and
 * down from every competing command, including legacy instant shortcuts. */
BB_COLD_SIZE BB_MENU_CODE unsigned control_resolve(control_commands *m,const bb_controls *c,
 uint32_t held,uint32_t down,uint32_t *game,uint32_t now)
{
 m->blocked&=held;
 held&=~m->blocked;
 uint32_t pair=0;
#ifdef BB_RETRO_SPEED
 pair=control_speed_keys(held,c->speed_ff_row?input_hotkey_mask(0):0,
                             c->speed_rewind_row?input_hotkey_mask(1):0);
#endif
 m->pair=pair;
 down&=~(pair|m->blocked);
 unsigned action=bb_controls_chords(c,held&~pair,down,game);
 if(!action && (down&m->pause&(*game|~held)))action=1;
 if(m->save || m->load) {
  unsigned fire=control_hold_poll(&m->hold,*game,down,m->save,m->load,now);
  if(!action)action=fire;
 }
 *game=(*game&~(m->pause|m->save|m->load))|pair;
 return action;
}

BB_COLD_SIZE BB_MENU_CODE unsigned bb_controls_actions(const bb_controls *c,uint32_t held,uint32_t down,uint32_t *gameheld)
{
 /* The early speed hook has already resolved this sample. Keep any
  * injected runner keys added between the two calls. */
 if(extra.resolved){extra.resolved=false;*gameheld=held;return extra.pending;}
 uint32_t now=0;
#if defined(BB_BUTTON_CLOCK_TEST)
 extern uint32_t bb_button_time;
 now=bb_button_time;
#elif defined(__3DS__)
 if(extra.commands.save || extra.commands.load)now=(uint32_t)osGetTime();
#endif
 unsigned action=control_resolve(&extra.commands,c,held,down,gameheld,now);
 uint32_t pair=extra.commands.pair;
 uint32_t single=*gameheld&~pair;
 control_mapped_speed=(control_speed){single&extra.toggle&down,
                                     single&extra.forward,single&extra.rewind};
 single&=~(extra.toggle|extra.forward|extra.rewind);
 if(extra.turbo && extra.phase++%6>=3)single&=~extra.turbo;
 *gameheld=single|pair;
 return action;
}

BB_COLD_SIZE BB_MENU_CODE uint32_t control_early_sample(const bb_controls *c,uint32_t held,uint32_t down)
{
 extra.pending=bb_controls_actions(c,held,down,&held);
 extra.resolved=true;
 return held;
}

/* Between the early speed call and the command read, the solar sensor
 * fallback checks whether a shortcut owns Y. Include the active pair
 * only for that sample, without changing the saved shortcut. */
static BB_COLD_SIZE BB_MENU_CODE uint32_t paired_hotkey(const bb_controls *c,unsigned row)
{
 return bb_controls_hotkey(c,row)|extra.commands.pair;
}

BB_COLD_SIZE BB_MENU_CODE uint32_t __wrap_bb_controls_hotkey(const bb_controls *c,unsigned row)
{
 return extra.resolved?paired_hotkey(c,row):bb_controls_hotkey(c,row);
}
