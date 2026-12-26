#include <stdlib.h>
/* Settings B adapter. Existing storage and input policy remain authoritative. */
#include <string.h>
#include "bb_settings.h"
#include "app_input.h"
#include "app_main.h"
#include "gba_settings_snapshot.h"
#include "gba_color.h"
#include "gba_cart.h"
#include "gba_system_id.h"
#include "bb_paths.h"
#include "gba_saveid.h"
#include "gba_bios_choice.h"
#include "bb_bios.h"
#include "bb_feature_ui.h"
#include "bb_index.h"
#include "cold_code.h"
#include "ui_words.h"
extern const char *gba_setting_value(int,void *);

extern void bb_gba_cheats_open_crc(bb_cheats *,const char *,uint32_t,void (*)(void),void (*)(unsigned,bool,const char *));
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
extern void bb_gba_cheats_open_game_crc(bb_cheats *,const bbp_game *,uint32_t,void (*)(void),void (*)(unsigned,bool,const char *));
#endif
static bb_settings_context context;
static int fields[32];static unsigned count;
static bb_controls bindings;
/* The shared shortcuts (FF keys, Rewind keys, bottom-screen buttons) live once, in Settings > Customize.
   In a running game the pause card owns Controls (Button mappings) and Cheats, so they are not repeated here. */
/* The index worker owns a copy of everything it reads. Closing the
 * page cancels it, and whichever side finishes last releases the job. */
enum { SETTINGS_PENDING, SETTINGS_DONE, SETTINGS_ABANDONED };
typedef struct {
 int state;
 bool ok, solar, snapshot_read;
 char identity[GBA_ID_LEN];
 gba_settings_snapshot settings;
 bb_controls controls;
 bb_cheats *cheats;
 char path[];
} settings_job;
static settings_job *pending BB_LATE_BSS;
static bool adopted BB_LATE_BSS;

static void discard_settings_job(settings_job *j)
{
 if(j->cheats){bb_cheats_close(j->cheats);free(j->cheats);}
 free(j);
}
static bool cancel_settings_job(void *arg)
{
 settings_job *j=arg;
 return __atomic_load_n(&j->state,__ATOMIC_ACQUIRE)==SETTINGS_ABANDONED || bb_index_cancelled();
}
static __attribute__((noinline,section(".bb_menu.text.gba_settings_read_job"))) void read_job(settings_job *j)
{
  gba_cart_id cart;
  char folder[512]="";
  bool identified=gba_cart_cached_for_launch(j->path,&cart);
  if(!identified){
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
   identified=gba_cart_identify_cancel(j->path,&cart,cancel_settings_job,j);
#else
   identified=gba_cart_identify(j->path,&cart);
#endif
  }
  j->ok=identified && !cancel_settings_job(j) && gba_saveid_settings_key(&cart,j->identity);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  if(j->ok && !cancel_settings_job(j)){
   bbp_route_result route=gba_saveid_progress_route(j->path,&cart,folder,sizeof folder,false);
   j->ok=route!=BBP_ROUTE_BLOCKED;
  }
#endif
  if(!cancel_settings_job(j)){
   gba_settings_snapshot_read(&j->settings,j->ok?j->identity:NULL,folder[0]?folder:NULL);
   j->snapshot_read=true;
   j->ok=j->ok && bb_scope_can_write(j->settings.system_read) && bb_scope_can_write(j->settings.game_read);
   if(j->ok && !cancel_settings_job(j)){
    const unsigned char *code=cart.header+0xac;
    j->solar=!memcmp(code,"U3I",3)||!memcmp(code,"U32",3)||!memcmp(code,"U33",3);
    j->cheats=calloc(1,sizeof(*j->cheats));
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
    const bbp_game game={.system=GBA_SYSTEM_ID,.key=j->identity,.progress_dir=folder[0]?folder:NULL};
    bb_controls_device_open_game(&j->controls,&game,true);
    if(j->cheats && !cancel_settings_job(j))bb_gba_cheats_open_game_crc(j->cheats,&game,cart.crc,NULL,NULL);
#else
    bb_controls_device_open(&j->controls,"gba",j->identity,true);
    if(j->cheats && !cancel_settings_job(j))bb_gba_cheats_open_crc(j->cheats,j->identity,cart.crc,NULL,NULL);
#endif
   }
  } else j->ok=false;
}
static __attribute__((noinline,section(".bb_menu.text.gba_prepare_settings"))) void prepare_settings(void *arg)
{
 settings_job *j=arg;
 if(!cancel_settings_job(j))read_job(j);
 if(__atomic_exchange_n(&j->state,SETTINGS_DONE,__ATOMIC_ACQ_REL)==SETTINGS_ABANDONED)
  discard_settings_job(j);
}
static __attribute__((noinline,section(".bb_menu.text.gba_settings_queue"))) settings_job *queue_settings(const char *path)
{
 if(!path || !*path)return NULL;
 settings_job *j=calloc(1,sizeof(*j)+strlen(path)+1);
 if(!j)return NULL;
 strcpy(j->path,path);
 if(bb_index_background_start() && bb_index_defer_visible(prepare_settings,j))return j;
 free(j);
 return NULL;
}
static inline __attribute__((always_inline)) bool prelaunch(void){return context.game && !context.running;}
static __attribute__((noinline,optimize("Os"),section(".bb_menu.text.gba_may_change"))) bool may_change(void){return !prelaunch() || (adopted && pending->ok);}
static __attribute__((noinline,optimize("Os"),section(".bb_menu.text.gba_model_controls"))) bb_controls *model_controls(void)
{
 if(context.running)return &bb_active_controls;
 return pending && adopted?&pending->controls:&bindings;
}
static __attribute__((noinline,optimize("Os"),section(".bb_menu.text.gba_rebuild_model"))) void rebuild_model(void)
{
 count=0;
 for(int r=0;r<gba_setting_rows();r++)if(gba_setting_field(r)<=GBA_SET_BLEND)fields[count++]=gba_setting_field(r);
 control_descriptor_t d;if(control_describe("gba",5,g_new3ds,&d) && d.visible)fields[count++]=105;
 if(!context.running)fields[count++]=200;
 if(g_new3ds)fields[count++]=GBA_SET_REWIND;
 if(context.game && gba_settings_solar_game)fields[count++]=GBA_SET_SOLAR;
 if(context.game && !context.running)fields[count++]=201;
 fields[count++]=300;   /* BIOS, last: its own Compatibility heading */
}
static bool gba_switch_scope(bool system);
static __attribute__((noinline,section(".bb_menu.text.gba_settings_adopt"))) void adopt_settings(void)
{
 adopted=true;
 if(pending->snapshot_read && bb_scope_can_write(pending->settings.system_read))
  gba_settings_snapshot_apply(&pending->settings,pending->ok);
 if(pending->ok){
  if(context.scope_switch)*context.scope_switch=gba_switch_scope;
  gba_bios_choice_open(pending->identity);
  gba_settings_solar_game=pending->solar;
 }
 rebuild_model();
}
static __attribute__((noinline,section(".bb_menu.text.gba_poll_model"))) bool poll_model(void)
{
 if(!pending || adopted || __atomic_load_n(&pending->state,__ATOMIC_ACQUIRE)!=SETTINGS_DONE)return false;
 adopt_settings();
 return true;
}

typedef struct {gba_settings_snapshot picture;bb_profile bios,controls;} gba_held;
static gba_held *held BB_LATE_BSS;
static BB_MENU_CODE bool gba_switch_scope(bool system)
{
 extern void gba_bios_scope(bb_profile *,bool);
 extern void gba_scope_swap(gba_settings_snapshot *,bool);
 if(system){
  if(!may_change())return false;
  held=calloc(1,sizeof(*held));
  if(!held)return false;
 }
 gba_scope_swap(&held->picture,system);
 gba_bios_scope(&held->bios,system);
 bb_profile_scope(&model_controls()->profile,&held->controls,system);
 context.game=!system;
 if(!system){free(held);held=NULL;}
 rebuild_model();
 return true;
}
static bool open_model(const bb_settings_context *c)
{
 context=*c;
 if(!prelaunch() && c->scope_switch)*c->scope_switch=gba_switch_scope;
 if(prelaunch()){
  gba_bios_choice_open(NULL);
  gba_settings_solar_game=false;
  pending=queue_settings(c->path);
  if(poll_model())return true;
 } else if(!c->running){
  gba_bios_choice_open(NULL);
  gba_settings_load();
  gba_settings_solar_game=false;
  bb_controls_device_open(&bindings,"gba",NULL,true);
 } else {
  char identity[GBA_ID_LEN];
  gba_bios_choice_open(c->game && gba_saveid_settings_path(c->path,identity)?identity:NULL);
 }
 rebuild_model();
 return true;
}
static unsigned rows(void){return count;}
static inline __attribute__((always_inline)) int legacy_row(int f) {for(int i=0;i<gba_setting_rows();i++)if(gba_setting_field(i)==f)return i;return 0;}
static const char *const descriptions[]={"gba.screen_size","gba.smoothing","gba.color","gba.ghosting","gba.stereo","gba.solar","gba.rewind"};
static __attribute__((noinline,section(".bb_menu.text.gba_settings_row_base")))
void row_base(int field,bb_settings_row *out)
{
 bool writable=may_change();
 *out=(bb_settings_row){.id=field,.kind=writable?BB_ROW_VALUE:BB_ROW_ACTION,.can_clear=writable,
  .read_only=!writable,.source=BB_SOURCE_SYSTEM,
  .notice=writable?gba_settings_problem():pending && !adopted?"Still checking...":UI_SETTINGS_UNAVAILABLE};
}
BB_MENU_CODE static __attribute__((optimize("Os"))) bool read_row(unsigned index,bb_settings_row *out)
{
 if(index>=count)return false;int f=fields[index];
 row_base(f,out);
 if(f>=200) {
  out->section=f==200?"Controls":"Cheats";out->label=f==200?"Button mappings":"Cheats";out->value=">";
  out->desc_key=f==200?"gba.bindings":"gba.cheats";
  out->kind=BB_ROW_ACTION;out->source=BB_SOURCE_NONE;out->can_clear=false;return true;
 }
 if(f>=100) {
  control_descriptor_t d;if(!control_describe("gba",f-100,g_new3ds,&d))return false;
  out->section=f==105?"Picture":"Controls";out->label=d.label;out->value="";
  for(unsigned i=0;i<d.binding_count;i++)if(d.bindings[i].value==d.value)out->value=d.bindings[i].label;
  if(f==105)out->desc_key="gba.fps";else out->no_description=true;
  out->source=context.game && d.overridden?BB_SOURCE_CHANGED:BB_SOURCE_SYSTEM;
  out->system_changed=!context.game && d.overridden;return true;
 }
 int row=legacy_row(f);out->section=f<=GBA_SET_BLEND?"Picture":f==GBA_SET_SOLAR?"Cartridge":"Saves";
 out->label=gba_setting_label(row,NULL);out->value=gba_setting_value(row,NULL);out->desc_key=descriptions[f];
 if(f==GBA_SET_COLOR)out->option_count=GBA_COLOR_COUNT;   /* four choices: A opens the shared picker */
 out->source=gba_settings_overridden(f)?BB_SOURCE_CHANGED:BB_SOURCE_SYSTEM;
 if(out->source==BB_SOURCE_SYSTEM) {
  GbaSettings d=GBA_SETTINGS_DEFAULT;
  int current[]={gba_settings.screen_size,gba_settings.smoothing,gba_settings.color_correction,gba_settings.frame_blend,gba_settings.stereo,gba_settings.solar,gba_settings.rewind};
  int factory[]={d.screen_size,d.smoothing,d.color_correction,d.frame_blend,d.stereo,d.solar,d.rewind};
  out->system_changed=current[f]!=factory[f];
 }
 return true;
}
static __attribute__((noinline,section(".bb_menu.text.gba_change_touch_row")))
void change_touch_row(int id,int dir)
{
 control_descriptor_t d;
 if(!control_describe("gba",id-100,g_new3ds,&d))return;
 for(unsigned i=0;i<d.binding_count;i++)if(d.bindings[i].value==d.value){
  unsigned next=(i+d.binding_count+(dir<0?-1:1))%d.binding_count;
  gba_touch_setting_set(id-100,d.bindings[next].value);
  return;
 }
}

static void change_row(int id,int dir)
{
 if(!may_change())return;
 if(id==200) {bb_controls_ui(model_controls(),context.running);return;}
 if(id==201) {
  if(context.running)bb_cheats_ui(&bb_file_cheats,true);
  else if(pending)bb_menu_cheats_ui(pending->cheats);
  return;
 }
 if(id>=100)change_touch_row(id,dir);
 else gba_setting_change(legacy_row(id),dir);
}
static __attribute__((noinline,section(".bb_menu.text.gba_clear_global_row")))
void clear_global_row(int id)
{
 GbaSettings defaults=GBA_SETTINGS_DEFAULT;
 int *v[]={&gba_settings.screen_size,&gba_settings.smoothing,&gba_settings.color_correction,&gba_settings.frame_blend,&gba_settings.stereo,&gba_settings.solar,&gba_settings.rewind};
 int d[]={defaults.screen_size,defaults.smoothing,defaults.color_correction,defaults.frame_blend,defaults.stereo,defaults.solar,defaults.rewind};
 *v[id]=d[id];gba_settings_save();
}
static __attribute__((noinline)) void clear_row(int id)
{
 if(!may_change() || id>=200)return;
 if(id>=100){gba_touch_setting_clear(id-100);return;}
 if(context.game)gba_settings_clear(id);
 else clear_global_row(id);
}
static BB_MENU_CODE void change_row_with_bios(int id,int dir)
{
 if(id==300){if(may_change())gba_bios_choice_change(dir);}
 else change_row(id,dir);
}
static BB_MENU_CODE void clear_row_with_bios(int id)
{
 if(id==300){if(may_change())gba_bios_choice_clear();}
 else clear_row(id);
}
static __attribute__((noinline)) void reset_model(bb_settings_reset scope)
{
 if(!may_change())return;
 if(scope==BB_RESET_SCOPE) {
  if(context.game)for(int i=0;i<GBA_SETTING_FIELDS;i++)gba_settings_clear(i);
  else {gba_settings=GBA_SETTINGS_DEFAULT;gba_settings_save();}
 }
 bb_controls *c=model_controls();
 for(unsigned i=0;i<c->profile.count;i++)bb_profile_clear(&c->profile,i);

 if(scope==BB_RESET_SCOPE)gba_touch_setting_clear(5);
}
static __attribute__((noinline, section(".bb_menu.text.gba_close_shelf_settings")))
void close_shelf_settings(void)
{
 settings_job *j=pending;
 pending=NULL;
 if(adopted && j->ok)gba_settings_snapshot_apply(&j->settings,false);
 adopted=false;
 gba_settings_solar_game=false;
 if(j && __atomic_exchange_n(&j->state,SETTINGS_ABANDONED,__ATOMIC_ACQ_REL)==SETTINGS_DONE)
  discard_settings_job(j);
}
static void close_model(void)
{
 gba_bios_choice_close();
 if(prelaunch())close_shelf_settings();
}
static BB_MENU_CODE bool read_row_with_bios(unsigned index,bb_settings_row *out)
{
 if(index>=count || fields[index]!=300)return read_row(index,out);
 *out=(bb_settings_row){.id=300,.kind=BB_ROW_VALUE,.can_clear=may_change(),.source=BB_SOURCE_SYSTEM};
 gba_bios_choice_row(context.game,out);
 if(!may_change())out->read_only=true;
 return true;
}
static BB_MENU_CODE void reset_model_with_bios(bb_settings_reset scope)
{
 reset_model(scope);
 if(scope==BB_RESET_SCOPE && may_change())gba_bios_choice_clear();
}
static BB_MENU_CODE const char *option_name(int id,unsigned index){return id==GBA_SET_COLOR && index<GBA_COLOR_COUNT?gba_color_names[index]:NULL;}
const bb_settings_ops bb_gba_settings={open_model,rows,read_row_with_bios,change_row_with_bios,clear_row_with_bios,reset_model_with_bios,close_model,.poll=poll_model,.option_name=option_name};
