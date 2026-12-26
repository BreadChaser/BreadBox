#define _GNU_SOURCE
#define APP_BREADBOX
#include "ui_style.h"
#include "bb_text.h"
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "bb_settings.h"
#include "app_config.h"
#include "app_input.h"
#include "app_main.h"
#include "bb_settings.h"
#include "gba_settings.h"
#include "gba_touch.h"
#include "game_palette.h"
game_palette_t g_game_palette;
#include "gba_saveid.h"
#include "bb_feature_ui.h"
#include <assert.h>
#include <errno.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include "safefile.h"
static int probes,hotkeys[2]={39,35};
bool gba_touch_overridden(unsigned);   /* gba_settings.c (gba_touch.c declares it where it uses it) */
bool g_new3ds;
int control_side(void){return 0;}
int input_hotkey_get(int i){return hotkeys[i];}
int bb_settings_hotkey_get(int i){return hotkeys[i];}
void bb_settings_hotkey_cycle(int i,int d){hotkeys[i]+=d;}
void bb_settings_hotkey_default(int i){hotkeys[i]=i?35:39;}
const char *input_hotkey_combo_name(int n){return n==35?"L + Select":"R + Select";}
void input_hotkey_cycle(int i,int d){bb_settings_hotkey_cycle(i,d);}
void config_save(void){}
bool gba_saveid_path(const char *path,char id[GBA_ID_LEN]){strcpy(id,path && strstr(path,"boktai")?"gbs-U3IE-01":"gbs-AXVE-01");return true;}
bool gba_saveid_settings_path(const char *path,char id[GBA_ID_LEN]){return gba_saveid_path(path,id);}
bool gba_saveid_open(const char *path,char id[GBA_ID_LEN]){return gba_saveid_path(path,id);}
#include "gba_cart.h"
static bool deferred, owner_other, on_worker, index_stopping;
static struct { void (*fn)(void *); void *arg; } jobs[4];
static unsigned queued;
bool bb_index_background_start(void){return true;}
bool bb_index_cancelled(void){return index_stopping;}
static void worker_run(void (*fn)(void *),void *arg){on_worker=true;fn(arg);on_worker=false;}
bool bb_index_defer_visible(void (*fn)(void *),void *arg)
{
 if(!deferred)worker_run(fn,arg);
 else {assert(queued<4);jobs[queued].fn=fn;jobs[queued++].arg=arg;}
 return true;
}
static void run_jobs(void)
{
 for(unsigned i=0;i<queued;i++)worker_run(jobs[i].fn,jobs[i].arg);
 queued=0;
}
bool gba_cart_cached_for_launch(const char *p,gba_cart_id *id){assert(on_worker);(void)p;(void)id;return false;}
bool gba_cart_identify(const char *p,gba_cart_id *id)
{
 assert(on_worker);
 probes++;
 memset(id,0,sizeof(*id));
 memcpy(id->header+0xac,strstr(p,"boktai")?"U3IE":"AXVE",4);
 return !strstr(p,"unreadable");
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
/* The folder build identifies through the cancellable reader (gba_cart.c): the same fake. */
bool gba_cart_identify_cancel(const char *p,gba_cart_id *id,bool (*cancel)(void *),void *arg)
{(void)cancel;(void)arg;return gba_cart_identify(p,id);}
/* No game folders on this fake card: every game's settings route is the 0.9.5 layout's. */
bbp_route_result gba_saveid_progress_route(const char *p,const gba_cart_id *c,char *folder,size_t cap,bool create)
{(void)p;(void)c;(void)create;if(cap)folder[0]=0;return BBP_ROUTE_LEGACY;}
const char *gba_saveid_progress_folder(const char *key){(void)key;return NULL;}
/* the folder build opens controls and cheats by the game: the same fakes, by its key */
#include "bb_feature_ui.h"
void bb_gba_cheats_open_crc(bb_cheats *c,const char *k,uint32_t crc,void (*r)(void),void (*s)(unsigned,bool,const char *));
void bb_controls_device_open_game(bb_controls *c,const bbp_game *g,bool shoulders){bb_controls_device_open(c,g->system,g->key,shoulders);}
void bb_gba_cheats_open_game_crc(bb_cheats *c,const bbp_game *g,uint32_t crc,void (*r)(void),void (*s)(unsigned,bool,const char *))
{bb_gba_cheats_open_crc(c,g->key,crc,r,s);}
#endif
bool gba_saveid_settings_key(const gba_cart_id *cart,char id[GBA_ID_LEN])
{
 assert(on_worker);
 return !owner_other && gba_saveid_path(!memcmp(cart->header+0xac,"U3IE",4)?"boktai.gba":"emerald.gba",id);
}
bool ps1_touch_descriptor(unsigned i,bool n,control_descriptor_t *d){(void)i;(void)n;(void)d;return false;}
bb_controls bb_active_controls;
void bb_controls_device_open(bb_controls *c,const char *sys,const char *key,bool shoulders){uint32_t keys[BB_CONTROL_BUTTONS]={0};bb_controls_open(c,sys,key,g_new3ds?BB_NEW:BB_OLD,keys,shoulders);}
static int mapping_choice;
bool bb_controls_ui(bb_controls *c,bool game)
{
 if(!mapping_choice)return false;
 assert(game==(c==&bb_active_controls));
 assert(!!c->profile.game_path[0]==(mapping_choice!=2));
 return bb_profile_set(&c->profile,0,mapping_choice);
}
bool bb_cheats_ui(const bb_cheat_ops *c,bool game){(void)c;(void)game;return false;}
void bb_menu_cheats_ui(bb_cheats *file){if(file)bb_cheats_ui(NULL,false);}
const char *bb_cheats_keyboard(bb_cheats *c){(void)c;return NULL;}
const bb_cheat_ops bb_file_cheats={0};
void bb_gba_cheats_open_crc(bb_cheats *c,const char *k,uint32_t crc,void (*r)(void),void (*s)(unsigned,bool,const char *)){assert(on_worker);(void)c;(void)k;(void)crc;(void)r;(void)s;}
#include "../../systems/gba/gba_settings_model.c"
static int find(int id){for(unsigned i=0;i<bb_gba_settings.count();i++)if(fields[i]==id)return i;return -1;}
static void sentinel(const char *path){FILE *f=fopen(path,"wb");assert(f);fputs("untouched",f);fclose(f);}
static void kept(const char *path){char b[20]={0};FILE *f=fopen(path,"rb");assert(f);fread(b,1,19,f);fclose(f);assert(!strcmp(b,"untouched"));}

static const char *fault_path;
static const char *read_prefix="smoothing=1\n";
static enum { OPEN_ERROR=1, READ_ERROR, WRITE_ERROR } fault;
static const char *fail_publish;
int __real_rename(const char *,const char *);
int __wrap_rename(const char *from,const char *to)
{
 if(fail_publish && !strcmp(to,fail_publish)){
  fail_publish=NULL;errno=EIO;return -1;
 }
 return __real_rename(from,to);
}
static ssize_t partial_read(void *cookie,char *out,size_t len)
{
 const char **left=cookie;
 size_t n=strlen(*left);
 if(n>len)n=len;
 if(!n){errno=EIO;return -1;}
 memcpy(out,*left,n);*left+=n;return n;
}
FILE *__real_fopen(const char *,const char *);
FILE *__wrap_fopen(const char *name,const char *mode)
{
 if(fault_path && !strcmp(fault_path,name)){
  if((fault==OPEN_ERROR && *mode=='r') || (fault==WRITE_ERROR && *mode=='w')){
   fault_path=NULL;errno=EIO;return NULL;
  }
  if(fault==READ_ERROR && *mode=='r'){
   static const char *left;
   left=read_prefix;fault_path=NULL;
   return fopencookie(&left,"r",(cookie_io_functions_t){.read=partial_read});
  }
 }
 return __real_fopen(name,mode);
}
static void profile_faults(void)
{
 const char *path="sdmc:/3ds/BreadBox/config/gba-controls.ini";
 FILE *f=fopen(path,"w");assert(f && fputs("a=2\nb=1\n",f)>=0 && !fclose(f));
 bb_controls controls;
 static const uint32_t keys[BB_CONTROL_BUTTONS];
 read_prefix="a=2\n";
 for(int i=OPEN_ERROR;i<=READ_ERROR;i++){
  fault=i;fault_path=path;bb_controls_open(&controls,"gba",NULL,BB_OLD,keys,true);
  assert(!fault_path && controls.profile.value[0]==1 && controls.profile.value[1]==2);
  assert(!bb_profile_change(&controls.profile,0,1) && !bb_profile_clear(&controls.profile,1));
 }
 bb_controls_open(&controls,"gba",NULL,BB_OLD,keys,true);
 assert(controls.profile.value[0]==2 && controls.profile.value[1]==1);
 fault=WRITE_ERROR;fault_path="sdmc:/3ds/BreadBox/config/gba-controls.ini.tmp";
 assert(!bb_profile_change(&controls.profile,0,1) && controls.profile.value[0]==2);
 assert(!fault_path && bb_profile_change(&controls.profile,0,1));
 bb_controls_open(&controls,"gba",NULL,BB_OLD,keys,true);
 assert(controls.profile.value[0]==3 && controls.profile.value[1]==1);
 assert(!remove(path));
}
static void scoped_faults(bool game)
{
 const char *path=game?"sdmc:/3ds/BreadBox/config/gbs-U3IE-01.ini":"sdmc:/3ds/BreadBox/config/gba.ini";
 const char *original="smoothing=1\ncolor_correction=2\n";
 FILE *f=fopen(path,"w");assert(f && fputs(original,f)>=0 && !fclose(f));
 bb_settings_context c={.game=game,.path="boktai.gba"};
 for(int i=OPEN_ERROR;i<=READ_ERROR;i++){
  fault=i;fault_path=path;
  assert(bb_gba_settings.open(&c) && !fault_path);
  assert(!gba_settings.smoothing);
  bb_settings_row row;assert(bb_gba_settings.read(find(GBA_SET_COLOR),&row));
  bb_gba_settings.change(GBA_SET_COLOR,1);
  assert(row.notice && !strcmp(row.notice,"Settings unavailable"));
  bb_gba_settings.close();
  char bytes[96]={0};f=fopen(path,"r");assert(f && fread(bytes,1,sizeof(bytes)-1,f)==strlen(original) && !fclose(f));
  assert(!strcmp(bytes,original));
 }
 assert(bb_gba_settings.open(&c) && gba_settings.smoothing && gba_settings.color_correction==2);
 char tmp[128];snprintf(tmp,sizeof(tmp),"%s.tmp",path);
 fault=WRITE_ERROR;fault_path=tmp;
 bb_gba_settings.change(GBA_SET_COLOR,1);
 bb_settings_row row;assert(bb_gba_settings.read(find(GBA_SET_COLOR),&row) && row.notice && !strcmp(row.notice,"Check the SD card. Retry"));
 assert(!fault_path && gba_settings.color_correction==2);
 bb_gba_settings.change(GBA_SET_COLOR,1);bb_gba_settings.close();
 assert(bb_gba_settings.open(&c) && gba_settings.color_correction==3 && gba_settings.smoothing);
 bb_gba_settings.close();assert(!remove(path));
}
static void interrupted_first_write(const char *path,const char *prefix,int cut)
{
 char tmp[160],bak[160];
 snprintf(tmp,sizeof(tmp),"%s.tmp",path);snprintf(bak,sizeof(bak),"%s.bak",path);
 assert(access(path,F_OK) && access(bak,F_OK));
 FILE *f=safe_begin(path);assert(f);
 if(cut>0)assert(fputs(prefix,f)>=0);
 if(cut==2){
  fail_publish=path;
  assert(!safe_finish(f,path,true) && !fail_publish);
 } else assert(!fclose(f));
 assert(access(path,F_OK) && access(bak,F_OK) && !access(tmp,F_OK));
}
static void first_write_recovery(void)
{
 const char *paths[]={"sdmc:/3ds/BreadBox/config/gba.ini",
  "sdmc:/3ds/BreadBox/config/gbs-U3IE-01.ini","sdmc:/3ds/BreadBox/config/gba-controls.ini"};
 static const uint32_t keys[BB_CONTROL_BUTTONS];
 for(unsigned scope=0;scope<3;scope++)for(int cut=0;cut<3;cut++){
  const char *path=paths[scope];
  interrupted_first_write(path,scope==2?(cut==1?"a=2\nb=":"a=2\nb=1\n"):
    (cut==1?"smoothing=1\ncolor_correction=":"smoothing=1\ncolor_correction=2\n"),cut);
  if(scope<2){
   bb_settings_context c={.game=scope==1,.path="boktai.gba"};
   assert(bb_gba_settings.open(&c) && !gba_settings_problem() && !gba_settings.smoothing);
   bb_gba_settings.change(GBA_SET_COLOR,1);
   bb_gba_settings.close();assert(bb_gba_settings.open(&c) && !gba_settings_problem());
   assert(gba_settings.color_correction==1 && !gba_settings.smoothing);
   bb_gba_settings.close();
  }else{
   bb_controls c;bb_controls_open(&c,"gba",NULL,BB_OLD,keys,true);
   assert(bb_profile_writable(&c.profile) && c.profile.value[0]==1);
   assert(bb_profile_change(&c.profile,1,1));
   bb_controls_open(&c,"gba",NULL,BB_OLD,keys,true);
   assert(c.profile.value[0]==1 && c.profile.value[1]==3);
  }
  assert(!remove(path));
 }
}
/* Button mappings: a game's choice shows as an exception only while it differs from the system's value */
static void profile_marker(void)
{
 static const uint32_t keys[BB_CONTROL_BUTTONS];
 bb_controls c;bb_controls_open(&c,"gba","marker-game",BB_OLD,keys,true);
 const int start=c.profile.value[0];
 assert(bb_profile_change(&c.profile,0,1) && (c.profile.overrides&1u) && c.profile.value[0]!=start);
 for(int guard=0;c.profile.value[0]!=start && guard<32;guard++)assert(bb_profile_change(&c.profile,0,1));
 assert(c.profile.value[0]==start && !(c.profile.overrides&1u));
 bb_controls_open(&c,"gba","marker-game",BB_OLD,keys,true);assert(!(c.profile.overrides&1u));   /* nothing stored */
}
static void mapping_files(void)
{
 const char *key="gbs-AXVE-01";
 bb_settings_context c={.game=true,.path="emerald.gba",.title="Emerald"};
 bb_controls disk;
 assert(bb_gba_settings.open(&c) && find(200)>=0);
 assert(gba_switch_scope(true) && find(200)>=0);
 mapping_choice=2;bb_gba_settings.change(200,1);
 bb_controls_device_open(&disk,"gba",key,true);
 assert(disk.profile.inherited[0]==2 && disk.profile.value[0]==2 && !(disk.profile.overrides&1));
 assert(gba_switch_scope(false));
 mapping_choice=5;bb_gba_settings.change(200,1);
 bb_gba_settings.close();
 bb_controls_device_open(&bb_active_controls,"gba",key,true);
 assert(bb_active_controls.profile.inherited[0]==2 && bb_active_controls.profile.value[0]==5);
 c.running=true;
 assert(bb_gba_settings.open(&c) && find(200)<0);
 assert(gba_switch_scope(true) && find(200)<0);
 assert(gba_switch_scope(false) && find(200)<0);
 bb_gba_settings.close();
 mapping_choice=6;assert(bb_controls_ui(&bb_active_controls,true));
 bb_controls_device_open(&disk,"gba",key,true);
 assert(disk.profile.inherited[0]==2 && disk.profile.value[0]==6 && (disk.profile.overrides&1));
 mapping_choice=0;
 puts("GBA shelf and Pause mapping files PASS");
}
int main(void){
 assert(bb_text_open());
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir("sdmc:/3ds/BreadBox",0700);
 mkdir("sdmc:/3ds/BreadBox/config",0700);mkdir("sdmc:/3ds/BreadBox/saves",0700);
 if(getenv("SCOPE_FILES")){mapping_files();return 0;}
 scoped_faults(false);scoped_faults(true);profile_faults();first_write_recovery();profile_marker();
 puts("Scoped GBA Settings blocks writes and reports open/read errors, and rolls back a failed commit PASS");
 const char *other="sdmc:/3ds/BreadBox/config/other.ini",*save="sdmc:/3ds/BreadBox/saves/kept.sav";sentinel(other);sentinel(save);
 for(int model=0;model<2;model++){
  g_new3ds=model;bb_settings_context c={0};assert(bb_gba_settings.open(&c));assert(find(GBA_SET_SOLAR)<0);assert(find(GBA_SET_STEREO)<0);assert((find(GBA_SET_REWIND)>=0)==(bool)model);
  bb_gba_settings.change(GBA_SET_COLOR,1);bb_gba_settings.change(100,1);hotkeys[0]=9;
  bb_gba_settings.reset(BB_RESET_SCOPE);assert(gba_settings.color_correction==GBA_SETTINGS_DEFAULT.color_correction);assert(hotkeys[0]==9);bb_gba_settings.close();
  /* a game value equal to a changed system value is no exception either (per-game equal to per-system) */
  {bb_settings_context sys={0};assert(bb_gba_settings.open(&sys));bb_gba_settings.change(GBA_SET_COLOR,1);bb_gba_settings.close();
   bb_settings_context game={.game=true,.path="boktai.gba",.title="Boktai"};assert(bb_gba_settings.open(&game));
   int cr=find(GBA_SET_COLOR);bb_settings_row w;assert(bb_gba_settings.read(cr,&w)&&w.source==BB_SOURCE_SYSTEM);
   bb_gba_settings.change(GBA_SET_COLOR,1);assert(bb_gba_settings.read(cr,&w)&&w.source==BB_SOURCE_CHANGED);
   for(int n=0;n<3;n++)bb_gba_settings.change(GBA_SET_COLOR,1);
   assert(bb_gba_settings.read(cr,&w)&&w.source==BB_SOURCE_SYSTEM && !gba_settings_overridden(GBA_SET_COLOR));
   bb_gba_settings.close();assert(bb_gba_settings.open(&sys));bb_gba_settings.reset(BB_RESET_SCOPE);bb_gba_settings.close();}
  c=(bb_settings_context){.game=true,.path="boktai.gba",.title="Boktai"};int before=probes;assert(bb_gba_settings.open(&c));assert(probes==before+1);assert(find(GBA_SET_SOLAR)>=0);
  int r=find(GBA_SET_COLOR);bb_settings_row row;assert(bb_gba_settings.read(r,&row)&&row.source==BB_SOURCE_SYSTEM);
  bb_gba_settings.change(GBA_SET_COLOR,1);assert(bb_gba_settings.read(r,&row)&&row.source==BB_SOURCE_CHANGED);
  /* Cycling a game value back to the system's value drops the exception: no mark, none stored. */
  for(int n=0;n<3;n++)bb_gba_settings.change(GBA_SET_COLOR,1);
  assert(gba_settings.color_correction==GBA_SETTINGS_DEFAULT.color_correction && bb_gba_settings.read(r,&row)&&row.source==BB_SOURCE_SYSTEM);
  assert(!gba_settings_overridden(GBA_SET_COLOR));
  bb_gba_settings.change(GBA_SET_COLOR,1);assert(bb_gba_settings.read(r,&row)&&row.source==BB_SOURCE_CHANGED);
  bb_gba_settings.change(GBA_SET_SOLAR,1);bb_gba_settings.clear(GBA_SET_COLOR);assert(bb_gba_settings.read(r,&row)&&row.source==BB_SOURCE_SYSTEM);

  {
   extern int gba_dim_preference(int);
   int before_size=gba_settings.screen_size;
   assert(gba_dim_preference(BB_DIM_ON));
   assert(gba_switch_scope(true) && find(GBA_SET_SOLAR)<0);
   assert(gba_dim_preference(BB_DIM_READ)==BB_DIM_AUTO);
   assert(gba_dim_preference(BB_DIM_OFF));
   bb_gba_settings.change(0,1);
   assert(gba_switch_scope(false) && find(GBA_SET_SOLAR)>=0);
   assert(gba_settings.screen_size!=before_size && gba_dim_preference(BB_DIM_READ)==BB_DIM_ON);
   assert(gba_dim_preference(BB_DIM_CLEAR) && gba_dim_preference(BB_DIM_READ)==BB_DIM_OFF);
   assert(gba_switch_scope(true));bb_gba_settings.change(0,-1);
   assert(gba_dim_preference(BB_DIM_CLEAR) && gba_switch_scope(false));
  }
  int sunlight=gba_settings.solar;bb_gba_settings.reset(BB_RESET_CONTROLS);assert(gba_settings.solar==sunlight&&hotkeys[0]==9);
  bb_gba_settings.reset(BB_RESET_SCOPE);assert(gba_settings.solar==5);bb_gba_settings.close();
  c.path="emerald.gba";assert(bb_gba_settings.open(&c));assert(find(GBA_SET_SOLAR)<0);bb_gba_settings.close();kept(other);kept(save);
 }
 /* The retired GBA keys do not affect FPS. */
 {
  FILE *f=fopen("sdmc:/3ds/BreadBox/config/gba.ini","wb");assert(f);
  fputs("touch_a=8\ntouch_b=0\ntouch_ff=18\ntouch_rewind=20\nshow_fps=1\n",f);fclose(f);
  gba_settings_load();
  assert(gba_touch_settings.fps==1);
  for(int model=0;model<2;model++){
   uint32_t keys[16]={0},ta=0,tb=0;gba_touch_begin(keys,&ta,&tb,model,true);
   for(int k=0;k<16;k++)assert(!(keys[k]&GBA_TOUCH_BITS));
   assert(!ta && !tb && !gba_touch_keys());
   for(int scope=0;scope<3;scope++){
    g_new3ds=model;bb_settings_context c={.game=scope!=0,.running=scope==2,.path="emerald.gba",.title="Touch"};assert(bb_gba_settings.open(&c));
    for(int id=100;id<104;id++)assert(find(id)<0);
    assert(find(105)>=0);bb_gba_settings.close();
   }
  }
  gba_settings_load();gba_settings_save();
  char buf[256]={0};f=fopen("sdmc:/3ds/BreadBox/config/gba.ini","rb");assert(f);fread(buf,1,sizeof(buf)-1,f);fclose(f);
  assert(!strstr(buf,"touch_a") && !strstr(buf,"touch_b") && !strstr(buf,"touch_ff") && !strstr(buf,"touch_rewind") && strstr(buf,"show_fps=1"));
  assert(!gba_touch_intro());
  remove("sdmc:/3ds/BreadBox/config/gba.ini");gba_settings_load();
  puts("GBA touch buttons off: no Touch A/B, Fast forward or Rewind rows (Old/New, every scope), saved bindings read as Hide and dropped on save, no key on a slot, no intro; FPS counter kept PASS");
 }
 for(int model=0;model<2;model++)for(int scope=0;scope<3;scope++) {
  g_new3ds=model;bb_settings_context c={.game=scope!=0,.path=scope==2?"boktai.gba":"emerald.gba",.title="Ledger"};assert(bb_gba_settings.open(&c));
  for(unsigned i=0;i<bb_gba_settings.count();i++){bb_settings_row r;assert(bb_gba_settings.read(i,&r));assert(r.no_description || (r.desc_key && bb_text(r.desc_key) && strlen(bb_text(r.desc_key))<=UI_SETTINGS_DESC_MAX && strchr(bb_text(r.desc_key),'.')));}
  for(int f=0;f<=GBA_SET_HOTKEY_REWIND;f++) {
   int i=find(f);if(i<0)continue;bb_settings_row r;assert(bb_gba_settings.read(i,&r));assert(r.no_description || (r.desc_key && bb_text(r.desc_key) && strlen(bb_text(r.desc_key))<=UI_SETTINGS_DESC_MAX && strchr(bb_text(r.desc_key),'.')));
   /* Explicit rename: the shortcut rows are "FF keys" / "Rewind keys" (the touch slots keep
      "Fast forward" / "Rewind"); the frozen inventory keeps the old names */
   const char *frozen=r.label;
   if(f==GBA_SET_SMOOTH){assert(!strcmp(r.label,"Smoothing"));frozen="Smoothing";}
   if(f==GBA_SET_COLOR){assert(!strcmp(r.label,"Color"));frozen="Color correction";}
   if(f==GBA_SET_BLEND){assert(!strcmp(r.label,"LCD ghosting"));frozen="Frame blend";}
   if(f==GBA_SET_HOTKEY_FF){assert(!strcmp(r.label,"FF keys"));frozen="Fast forward";}
   if(f==GBA_SET_HOTKEY_REWIND){assert(!strcmp(r.label,"Rewind keys"));frozen="Rewind";}
   printf("GBALEDGER\t%d/%d\tmodel\t%s\n",model,scope,frozen);
  }
  assert(find(200)>=0);printf("GBALEDGER\t%d/%d\tmodel\tControls\n",model,scope);
  bb_settings_row bios;assert(bb_gba_settings.read(bb_gba_settings.count()-1,&bios) && !strcmp(bios.label,"BIOS") && !strcmp(bios.section,"Compatibility"));
  assert(bios.kind==BB_ROW_VALUE && bios.can_clear && bios.describe_long_value && !strcmp(bios.desc_key,"gba.bios"));
  bb_controls *controls=model_controls();
  for(unsigned i=0;i<bb_controls_rows_shown(controls);i++)printf("GBALEDGER\t%d/%d\tbinding\t%s\n",model,scope,controls->profile.schema[bb_controls_row_at(controls,i)].label);
  bb_gba_settings.close();
 }
 /* a running game: the pause card owns Controls and Cheats; the shared shortcuts live in Settings > Customize */
 for(int model=0;model<2;model++){
  g_new3ds=model;bb_settings_context c={.game=true,.running=true,.title="Running"};assert(bb_gba_settings.open(&c));
  assert(find(200)<0 && find(201)<0 && find(GBA_SET_HOTKEY_FF)<0 && find(GBA_SET_HOTKEY_REWIND)<0 && find(104)<0);
  for(unsigned i=0;i<bb_gba_settings.count();i++){bb_settings_row r;assert(bb_gba_settings.read(i,&r) && !r.advanced && r.source!=BB_SOURCE_ALL);}
  const int bios=find(300);bb_settings_row firmware;
  assert(bios>=0 && bb_gba_settings.read(bios,&firmware) && !strcmp(firmware.value,"Automatic"));
  bb_gba_settings.change(300,1);
  assert(bb_gba_settings.read(bios,&firmware) && firmware.source==BB_SOURCE_CHANGED && !strcmp(firmware.value,"Built-in"));
  bb_gba_settings.close();
  const bb_settings_context system={0};assert(bb_gba_settings.open(&system));
  assert(bb_gba_settings.read(find(300),&firmware) && !strcmp(firmware.value,"Automatic"));bb_gba_settings.close();
  c.running=false;c.path="emerald.gba";assert(bb_gba_settings.open(&c));assert(find(200)>=0 && find(201)>=0);
  assert(bb_gba_settings.read(find(300),&firmware) && !strcmp(firmware.value,"Built-in"));bb_gba_settings.clear(300);bb_gba_settings.close();
 }
 /* Delayed completion refreshes the page without an edit. Leaving an
  * earlier page cancels its job and leaves the next game free to bind. */
 {
  bb_settings_context fresh={.game=true,.path="fresh.gba",.title="Fresh"};
  deferred=true;int before=probes;
  assert(open_model(&fresh) && !poll_model() && probes==before);
  bb_settings_row r;
  assert(read_row(find(GBA_SET_COLOR),&r) && r.read_only && !r.can_clear && r.notice);
  int color=gba_settings.color_correction;
  change_row(GBA_SET_COLOR,1);assert(gba_settings.color_correction==color);
  close_model();
  fresh.path="boktai.gba";
  assert(open_model(&fresh));run_jobs();
  assert(probes==before+1 && poll_model() && find(GBA_SET_SOLAR)>=0);
  assert(read_row(find(GBA_SET_COLOR),&r) && !r.read_only && r.can_clear);
  close_model();

  fresh.path="unreadable.gba";
  assert(open_model(&fresh));run_jobs();assert(poll_model());
  assert(read_row(find(GBA_SET_COLOR),&r) && r.read_only && !strcmp(r.notice,UI_SETTINGS_UNAVAILABLE));
  close_model();

  fresh.path="fresh.gba";owner_other=true;
  assert(open_model(&fresh));run_jobs();assert(poll_model());
  assert(read_row(find(GBA_SET_COLOR),&r) && r.read_only && !strcmp(r.notice,UI_SETTINGS_UNAVAILABLE));
  close_model();owner_other=deferred=false;

  gba_settings_load();
  int before_stop=gba_settings.solar;
  assert(before_stop==GBA_SETTINGS_DEFAULT.solar && before_stop!=0);
  deferred=true;
  assert(open_model(&fresh));
  index_stopping=true;run_jobs();index_stopping=false;
  assert(poll_model() && gba_settings.solar==before_stop);
  assert(read_row(find(GBA_SET_COLOR),&r) && r.read_only && !strcmp(r.notice,UI_SETTINGS_UNAVAILABLE));
  close_model();deferred=false;
  puts("GBA shelf settings bind on idle and refuse edits on unreadable or wrong-owner cartridges: PASS");
 }
 puts("GBA production adapter solar visibility, explicit sources, controls/game/system resets and retained files PASS");
}
