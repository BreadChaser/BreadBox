#define TEST_BUTTON_WRAPPERS
#define APP_BREADBOX
#define SETTINGS_NAV_TEST
#define SETTINGS_B_MODEL_TEST
#define aptMainLoop host_apt_main_loop
#define main harness_main
#include "../app/host/check.c"
#include "controls_screen.h"
#include "cd_backends.h"
#undef main
#undef aptMainLoop
static bool close_after_child, take_gpu_on_poll;
bool aptShouldClose(void){return close_after_child;}
bool aptMainLoop(void)
{
 if(take_gpu_on_poll){host_gpu_lost=true;take_gpu_on_poll=false;}
 return !close_after_child && host_apt_main_loop();
}
/* The writes of games/<game>.ini (the file's safe_begin): a press is one. */
extern FILE *__real_safe_begin(const char *path);
static int game_ini_writes,all_writes;
static bool refuse_map_write;
FILE *__wrap_safe_begin(const char *path){all_writes++;if(path && strstr(path,"/games/") && strstr(path,".ini"))game_ini_writes++;return refuse_map_write?NULL:__real_safe_begin(path);}
bool cheats_widescreen(bool on){(void)on;return ws_available();}
bool ws_load(const char *p,const char *s,uint32_t h,int c){(void)p;(void)s;(void)h;(void)c;return false;}
static bool rewinding;   /* the running game's rewind, as the launch left it */
bool rewind_active(void){return rewinding;}bool rewind_start(void){rewinding=true;return true;}void rewind_stop(void){rewinding=false;}
int cheats_count(void){return 0;}const char *cheats_desc(int i){(void)i;return "";}
bool cheats_on(int i){(void)i;return false;}bool cheats_forced(int i){(void)i;return false;}
void cheats_toggle(int i){(void)i;}const char *cheats_add_dialog(void){return NULL;}
void music_play(bool b){(void)b;}void music_update(void){}
static int captures,tones;
bool audio_capture_start(void){captures++;return true;}bool audio_test_tone_toggle(void){tones++;return true;}
void breadbox_import_start(bool b){(void)b;}
void sfx_play(int n){(void)n;}
void sfx_now(int n){(void)n;}void sfx_default(int n){(void)n;}void sfx_cancel(void){}void sfx_flush(void){}void sfx_new_frame(void){}void sfx_page_turn(void){}void sfx_card_closes(void){}bool sfx_close_said(void){return false;}
void bb_credits_run(void){}
bool room_show_hands;
bool ps1_3d_available(void){return g_new3ds;}
bool bb_session_active(void){return false;}
void controls_hotkeys(const char *);
void controls_game_ps1(const bb_controls_diagram_request *,bool);
void controls_game_retro(const char *,bool,bool);
static bool edit_controls,reset_controls;
/* Auto keeps the bottom screen lit while the game has a touch button there: the touch that wakes a dark screen never
 * reaches the game. A chosen On or Off still decides, for this game, its system or every system. */
static int touch_dim_choice;
static int touch_dim_read(int command){(void)command;return touch_dim_choice;}
static void auto_dim_with_touch_buttons(void)
{
 bb_system_t cartridge={.id="gb",.controls=true,.dim_preference=touch_dim_read};
 bb_controls saved=bb_active_controls;
 int app=config_auto_dim();
 config_auto_dim_set(-1);
 for(int newer=0;newer<2;newer++)for(int i=0;i<4;i++) {
  for(int k=0;k<4;k++)bb_active_controls.profile.value[BB_CONTROL_TOUCH+k]=0;
  bb_active_controls.profile.model=newer?BB_NEW:BB_OLD;
  touch_dim_choice=BB_DIM_AUTO;assert(config_auto_dim_for(&cartridge));
  bb_active_controls.profile.value[BB_CONTROL_TOUCH+i]=1;
  assert(bb_controls_target(&bb_active_controls,BB_CONTROL_TOUCH+i));
  assert(config_auto_dim_for(&cartridge)==(newer && i<2));   /* a New 3DS has real ZL and ZR: slots 0 and 1 are not drawn */
  touch_dim_choice=BB_DIM_ON;assert(config_auto_dim_for(&cartridge));
  touch_dim_choice=BB_DIM_OFF;assert(!config_auto_dim_for(&cartridge));
  touch_dim_choice=BB_DIM_AUTO;config_auto_dim_set(1);assert(config_auto_dim_for(&cartridge));
  config_auto_dim_set(-1);
 }
 bb_active_controls=saved;config_auto_dim_set(app);
}
#include "../../app/ui/controls_diagram_port.c"
const bb_controls_diagram_platform bb_controls_diagram_platform_3ds={0};
static bool fail_overlay;
static int mapping_target;
bb_overlay_status bb_menu_overlay_call(const char *name,uint32_t tag,const bb_overlay_imports *imports,void *request,unsigned *result)
{
 assert(tag==BB_OVERLAY_TAG_CONTROLS && !strcmp(name,"controls_diagram"));
 if(fail_overlay)return BB_OVERLAY_UNAVAILABLE;
 if(mapping_target){
  const bb_controls_diagram_request *r=request;
  assert(r->backend==CD_BACKEND_PS1 && !!r->game_key==config_in_game());
  cd_prepare_hotkeys(r);
  int actions[INPUT_PHYSICAL_N]={[2]=mapping_target};
  assert(r->services->map_commit(1u<<2,actions,0,cd_commit_maps));
  mapping_target=0;
 }
 if(edit_controls)controls_game_ps1(request,reset_controls);
 *result=BB_CD_CLOSED;
 return BB_OVERLAY_OK;
}
static void controls_unavailable(void)
{
 int before=all_writes;
 fail_overlay=true;confirm_step=0;confirm_accept=false;host_present_count=0;
 host_text_begin();
 assert(!bb_controls_screen_open(&(bb_controls_diagram_request){0},false));
 host_text_on=false;fail_overlay=false;
 /* The card may wrap the message across multiple lines. */
 bool notice=false;
 for(int i=0;i<host_text_n;i++)if(strstr(host_texts[i].s,"Not available"))notice=true;
 assert(host_present_count && notice);
 assert(fake_down==KEY_B && ui_page_turn_pending(PAGE_CONTROLS_BACK) && all_writes==before);
 page_turn_host_release();confirm_step=0;fake_down=fake_held=0;
}
bool bb_settings_child_top(void){return false;}
bool bb_settings_child_tag_visible(void){return true;}
bool settings_ui_active(void){return false;}bool settings_ui_debug_capture(void){return false;}
static unsigned cheat_opens;
void ps1_settings_cheats_begin(const char *key){(void)key;cheat_opens++;}void ps1_settings_cheats_end(void){}
bool ps1_settings_identity(const char *path,const char *base,char *name,size_t cap,char serial[10]){
 (void)path;snprintf(name,cap,"%s",base);strcpy(serial,"SLUS99901");return true;
}
#include "bb_system.h"
const bb_cheat_ops bb_legacy_cheats={0};
static bool close_in_cheats;
bool bb_cheats_ui(const bb_cheat_ops *o,bool b)
{
 (void)o;(void)b;
 if(close_in_cheats)close_after_child=host_gpu_lost=true;
 return false;
}
#include "../../app/ui/theme_picker.c"
#include "../../systems/ps1/ps1_settings_ui.c"
#if BB_PS1_FOLDERS
static bool route_busy;
bbp_route_result ps1_route_for_save(const char *path,const char *name,char *folder,size_t cap)
{
 if(cap)folder[0]=0;
 return route_busy?BBP_ROUTE_BLOCKED:BBP_ROUTE_LEGACY;
}
#endif


static void model_after_child_close(void)
{
 bb_settings_context context={0};
 assert(model_open(&context));
 model_count=0;   /* A rebuild after the child closes would repopulate it. */
 close_in_cheats=true;
 model_change(CATEGORY_ROW+CAT_CHEATS,1);
 assert(close_after_child && !model_count);
 model_close();   /* File cleanup remains safe even after the GPU goes away. */
 close_in_cheats=close_after_child=host_gpu_lost=false;
}
#define HAVE_NO_LANGEXTRA
#define GPU_PICA
#define _3DS
#define USE_ASYNC_CDROM
#include "../../core/frontend/libretro_core_options.h"
static void physical_pad(void)
{
 current_preset=&enabled_fixture;
 input_touch_reset();
 input_map_reset();
 for(unsigned row=BB_CONTROL_PAUSE;row<BB_CONTROL_TOUCH;row++)bb_active_controls.profile.value[row]=0;
 input_hotkey_set(0,39);
 input_hotkey_set(1,35);
 poll(0,0,0);
 input_gameplay(true);
 assert(handler==ps1_controls_poll);
 poll(KEY_A,0,0);input_gameplay(true);
 assert(handler==sample_pad);
 poll(0,0,0);assert(handler==ps1_controls_poll);
 input_map_set(0,CV_PAUSE);
 input_gameplay(true);
 assert(handler==sample_pad);
 for(int i=0;i<INPUT_PHYSICAL_N;i++) {
  u32 key=binding_keys[i];
  for(int id=CV_NONE;id<=CV_PAUSE;id++) {
   if((id>INPUT_TURBO_B && id<CV_TURBO) || id==CV_DISABLED)continue;
   input_map_set(i,id);
   assert(input_map_get(i)==id && input_map_raw(i)==id);
   poll(0,0,0);
   input_gameplay(true);
   unsigned pulses=0;
   for(unsigned frame=0;frame<6;frame++){
    button_ms=frame?499+frame-1:0;
    poll(key,0,0);
    assert(menu_touched()==(id==CV_PAUSE && !frame));
    assert(bb_button_command==(frame==2 && id==CV_SAVE?2u:frame==2 && id==CV_LOAD?4u:0u));
    bb_button_command=0;
    int target=id==INPUT_TURBO_A?8:id==INPUT_TURBO_B?0:cv_base(id);
    unsigned mask=(uint16_t)input_state(0,RETRO_DEVICE_JOYPAD,0,RETRO_DEVICE_ID_JOYPAD_MASK);
    if(id>=0 && id<16)assert(mask==(1u<<id));
    else if(cv_turbo(id) || id==INPUT_TURBO_A || id==INPUT_TURBO_B) {
     assert(!mask || mask==(1u<<target));
     pulses+=!!mask;
    } else assert(!mask);
    assert(input_fast_forward()==(id==CV_FF || id==CV_FF_HOLD));
    assert(input_rewind()==(id==CV_REWIND));
   }
   if(cv_turbo(id) || id==INPUT_TURBO_A || id==INPUT_TURBO_B)assert(pulses==3);
  }
  input_map_set(i,CV_NONE);
 }
 poll(0,0,0);
 input_map_set(CV_X,RETRO_DEVICE_ID_JOYPAD_START);
 input_map_set(CV_START,CV_PAUSE);
 poll(KEY_X,0,0);
 assert(button(3) && !menu_touched());
 input_gameplay(false);input_gameplay(true);
 poll(KEY_X,0,0);assert(!button(3));
 poll(0,0,0);poll(KEY_X,0,0);assert(button(3));
 poll(KEY_START,0,0);assert(menu_touched());
 poll(0,0,0);
 input_map_set(CV_X,CV_LOAD);
 button_ms=0;poll(KEY_X,0,0);
 input_gameplay(false);input_gameplay(true);
 button_ms=500;poll(KEY_X,0,0);assert(!menu_touched() && !bb_button_command);
 poll(0,0,0);
}

/* A new process per phase, sharing only the test SD card. */
static void controls_game(const char *system,const char *phase)
{
 bool ps1=!strcmp(system,"ps1"),check_only=!strncmp(phase,"read",4);
 reset_controls=!strcmp(phase,"reset") || !strcmp(phase,"read-default");
 clean_input(true);
 config_load();
 if(ps1 && !check_only) {
  edit_controls=true;
  run_bindings(false);
  edit_controls=false;
 }
 controls_game_retro(system,reset_controls,check_only);
 config_game_begin("Probe");
 input_gameplay(true);
 poll(0,0,0);
 poll(KEY_A,0,0);
 bool cross=ps1 && !reset_controls;
 assert(button(RETRO_DEVICE_ID_JOYPAD_A)==!cross);
 assert(button(RETRO_DEVICE_ID_JOYPAD_B)==cross);
 poll(0,0,0);
 if(cross) {
  assert(input_map_raw(3)==CV_TURBO+RETRO_DEVICE_ID_JOYPAD_X);
  for(unsigned frame=0;frame<12;frame++) {
   poll(KEY_Y,0,0);
   assert(button(RETRO_DEVICE_ID_JOYPAD_X)==(frame%6<3));
   assert(!menu_touched());
  }
  for(unsigned i=0;i<2;i++) {
   u32 key=i?KEY_R:KEY_L;
   poll(0,0,0);assert(!menu_touched());
   input_hotkey_set(1-i,i?39:35);
   poll(KEY_SELECT|key,0,0);assert(!menu_touched());
   button_ms+=600;poll(KEY_SELECT|key,0,0);assert(!menu_touched() && !bb_button_command);
   poll(0,0,0);assert(!menu_touched());
   poll(key,0,0);assert(!menu_touched());
   button_ms+=499;poll(key,0,0);assert(!menu_touched());
   button_ms++;poll(key,0,0);
   assert(!menu_touched() && bb_button_command==(i?4:2));
   bb_button_command=0;button_ms+=600;poll(key,0,0);assert(!menu_touched());
  }
  // The new PS1 rows use the same L+R choice as the cartridge profile.
  for(unsigned row=BB_CONTROL_PAUSE;row<BB_CONTROL_TOUCH;row++) {
   bb_active_controls.profile.value[row]=5;
   poll(0,0,0);assert(!menu_touched());
   poll(KEY_L|KEY_R,0,0);
   assert(menu_touched()==(row==BB_CONTROL_PAUSE));
   assert(bb_button_command==(row==BB_CONTROL_PAUSE?0u:1u<<(row-BB_CONTROL_PAUSE)));
   bb_button_command=0;
   bb_active_controls.profile.value[row]=0;
  }
  input_map_set(3,CV_TURBO+RETRO_DEVICE_ID_JOYPAD_B);
  config_controls_save();
  config_game_end();
  config_game_begin("Other");
  assert(input_map_raw(3)==CV_TURBO+RETRO_DEVICE_ID_JOYPAD_X);
  config_game_end();config_game_begin("Probe");
  assert(input_map_raw(3)==CV_TURBO+RETRO_DEVICE_ID_JOYPAD_B);
  config_control_clear(3);
  config_controls_save();
 } else assert(!cv_turbo(input_map_raw(3)) && !cv_state(input_map_raw(4)) && !cv_state(input_map_raw(5)));
 poll(0,0,0);
 g_cfg.show_fps=2;
 poll(0,0,0);
 poll(KEY_TOUCH,150,195);
 assert(menu_touched());
 if(cross && check_only)physical_pad();
 config_game_end();
 printf("Controls game input %s %s PASS\n",system,phase);
}
static void controls_storage(void)
{
 const char *path=PSX3D_DIR "/games/Mapper.ini";
 const char *old="settings_format=3\nmap_A=19\nmap_B=20\nmap_L=80\nmap_R=81\nmap_TOUCH_L3=9\ntouch_stick=1\n";
 int actions[INPUT_PHYSICAL_N]={[2]=3,[8]=9};
 unsigned both=(1u<<2)|(1u<<8);
 write_text(PSX3D_CONFIG,old);
 clean_input(true);config_load();
 assert(input_map_raw(0)==19 && input_map_raw(1)==20 && input_map_raw(4)==80 && input_map_raw(5)==81);
 refuse_map_write=true;
 assert(!config_commit_maps(both,actions,0,cd_commit_maps) && contains(PSX3D_CONFIG,old));
 assert(input_map_raw(2)==9 && input_map_raw(8)==3);
 refuse_map_write=false;
 assert(config_commit_maps(both,actions,0,cd_commit_maps));
 clean_input(true);config_load();
 assert(input_map_raw(2)==3 && input_map_raw(8)==9 && input_map_raw(0)==19);
 mkdir(PSX3D_DIR "/games",0700);
 write_text(path,"map_Y=73\nscreen=2\n");
 config_game_begin("Mapper");
 assert(input_map_raw(3)==73 && input_map_raw(2)==3 && input_map_raw(8)==9);
 actions[2]=9;actions[8]=3;
 refuse_map_write=true;
 assert(!config_commit_maps(both,actions,0,cd_commit_maps) && !contains(path,"map_X="));
 assert(input_map_raw(2)==3 && input_map_raw(8)==9 && !gamecfg_get("map_X"));
 refuse_map_write=false;
 int before=game_ini_writes;
 assert(config_commit_maps(both,actions,0,cd_commit_maps) && game_ini_writes==before+1);
 config_game_end();config_game_begin("Mapper");
 assert(input_map_raw(2)==9 && input_map_raw(8)==3 && input_map_raw(3)==73);
 actions[2]=CV_DEFAULT;
 assert(config_commit_maps(1u<<2,actions,0,cd_commit_maps) && input_map_raw(2)==3 && input_map_raw(8)==3);
 assert(!contains(path,"map_X=") && contains(path,"screen=2") && contains(path,"map_Y=73"));
 config_game_end();
 config_open_control_hotkeys(NULL);
 bb_profile *profile=&bb_active_controls.profile;
 assert(bb_profile_set(profile,BB_CONTROL_PAUSE,1) && bb_profile_set(profile,BB_CONTROL_SAVE,5));
 config_open_control_hotkeys(NULL);
 actions[2]=CV_NONE;
 assert(config_commit_maps(1u<<2,actions,1u<<2,cd_commit_maps));
 assert(!profile->value[BB_CONTROL_PAUSE] && profile->value[BB_CONTROL_SAVE]==5);
 clean_input(true);config_load();config_open_control_hotkeys(NULL);
 assert(!profile->value[BB_CONTROL_PAUSE] && input_map_raw(2)==CV_NONE);
 static const cd_services storage={.map_get=input_map_get,.map_commit=config_commit_maps,
  .hidden_singles=config_hidden_singles,.profile_set=bb_profile_set,.profile_clear=bb_profile_clear,.speed_change=bb_controls_speed_change,.controls_warning=bb_controls_warning};
 bb_cd_svc=&storage;
 control_view_t view;
 cd_view_ps1(&view,true,CD_CAP_FAST_FORWARD|CD_CAP_REWIND);
 view.ctx=&bb_active_controls;
 cv_action_t touch;
 assert(view.ops->assigned(&view,CV_TOUCH2,&touch) && touch.id==9 && g_cfg.touch_stick==1);
 assert(cv_apply(&view,CV_TOUCH2,12));
 clean_input(true);config_load();config_open_control_hotkeys(NULL);
 assert(input_map_raw(12)==12);
 for(int i=0;i<3;i++) {
  if(i==0)assert(cv_apply(&view,CV_X,CV_DEFAULT));
  if(i==1)assert(view.ops->reset_all(&view) && input_map_raw(12)==INPUT_BIND_PRESET && g_cfg.touch_stick==-1);
  if(i==2)assert(view.ops->hotkey_step(&view,CV_HK_PAUSE,1));
  for(int boot=0;boot<2;boot++) {
   if(boot){clean_input(true);config_load();}
   config_open_control_hotkeys(NULL);
   assert(input_map_raw(2)==9 && profile->value[BB_CONTROL_PAUSE]==(i==2) && profile->value[BB_CONTROL_SAVE]==5);
   cv_action_t shown;
   assert(view.ops->assigned(&view,CV_X,&shown) && shown.id==(i==2?CV_PAUSE:9));
  }
  if(i==0) {
   assert(view.ops->hotkey_step(&view,CV_HK_PAUSE,1) && profile->value[BB_CONTROL_PAUSE]==1);
   assert(cv_apply(&view,CV_X,3) && !profile->value[BB_CONTROL_PAUSE]);
  }
 }
 /* Y must return directly to its own shortcut, even when X is mapped. */
 assert(bb_profile_set(profile,BB_CONTROL_LOAD,2));
 config_open_control_hotkeys(NULL);
 assert(cv_apply(&view,CV_Y,3) && !profile->value[BB_CONTROL_LOAD]);
 assert(view.ops->hotkey_step(&view,CV_HK_QUICK_LOAD,1));
 clean_input(true);config_load();config_open_control_hotkeys(NULL);
 assert(profile->value[BB_CONTROL_LOAD]==2 && profile->value[BB_CONTROL_PAUSE]==1);
 cd_view_ps1(&view,true,0);
 view.ctx=&bb_active_controls;
 bb_active_controls.speed_ff_row=bb_active_controls.speed_rewind_row=false;
 assert(cv_apply(&view,CV_Y,CV_NONE));
 assert(!bb_active_controls.speed_ff_row && !bb_active_controls.speed_rewind_row);
 assert(!cv_apply(&view,CV_Y,CV_FF) && !cv_apply(&view,CV_Y,CV_REWIND));
 cd_view_ps1(&view,true,CD_CAP_FAST_FORWARD|CD_CAP_REWIND);
 view.ctx=&bb_active_controls;
 const int commands[]={CV_PAUSE,CV_FF,CV_REWIND};
 for(unsigned i=0;i<3;i++){
  assert(cv_apply(&view,CV_Y,commands[i]));
  clean_input(true);config_load();config_open_control_hotkeys(NULL);
  current_preset=&enabled_fixture;
  input_touch_reset();poll(0,0,0);input_gameplay(true);
  poll(KEY_Y,0,0);
  assert(menu_touched()==(commands[i]==CV_PAUSE));
  assert(input_fast_forward()==(commands[i]==CV_FF));
  assert(input_rewind()==(commands[i]==CV_REWIND));
  poll(0,0,0);input_gameplay(false);
 }
 const char *bad[]={"settings_format=4\nmap_X=9\n","map_X=9","map_X=\n","map_X=82\n","map_X=-2\n","map_singles=1\n"};
 for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
  write_text(path,bad[i]);config_game_begin("Mapper");
  assert(!config_commit_maps(both,actions,0,cd_commit_maps) && contains(path,bad[i]));
  config_game_end();
 }
 for(unsigned i=0;i<sizeof bad/sizeof *bad;i++){
  write_text(PSX3D_CONFIG,bad[i]);config_load();
  assert(!config_commit_maps(both,actions,0,cd_commit_maps) && contains(PSX3D_CONFIG,bad[i]));
 }
 puts("PS1 Controls legacy, swap, inheritance, failed and unsafe writes PASS");
}
static void change_mapping(int target)
{
 bool found=false;
 for(unsigned i=0;i<bb_ps1_settings.count();i++){
  bb_settings_row row;
  assert(bb_ps1_settings.read(i,&row));
  if(row.id==CATEGORY_ROW+CAT_BINDINGS)found=true;
 }
 assert(found);
 mapping_target=target;
 bb_ps1_settings.change(CATEGORY_ROW+CAT_BINDINGS,1);
 assert(!mapping_target);
}
static void mapping_files(void)
{
 clean_input(true);config_load();
 mkdir(PSX3D_DIR "/games",0700);
 for(int running=0;running<2;running++){
  const char *name=running?"Live":"Shelf";
  const char *path=running?PSX3D_DIR "/games/Live.ini":PSX3D_DIR "/games/Shelf.ini";
  bb_settings_context ctx={.game=true,.running=running,.title=name,.key=name,.path="scope.cue"};
  if(running)config_game_begin(name);
  assert(bb_ps1_settings.open(&ctx));
  assert(ps1_switch_scope(true));
  change_mapping(running?5:3);
  assert(contains(PSX3D_CONFIG,running?"map_X=5\n":"map_X=3\n"));
  assert(access(path,F_OK)!=0 || !contains(path,"map_X="));
  assert(ps1_switch_scope(false) && input_map_raw(2)==(running?5:3));
  change_mapping(running?3:9);
  assert(contains(path,running?"map_X=3\n":"map_X=9\n"));
  assert(contains(PSX3D_CONFIG,running?"map_X=5\n":"map_X=3\n"));
  model_close();if(running)config_game_end();
 }
 puts("PS1 shelf and Pause mapping files PASS");
}
int main(void){
 assert(!FT_Init_FreeType(&ft));
 assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));
 assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(PSX3D_DIR,0700);
 game_presets_init(PSX3D_TEST_PRESETS,PSX3D_DIR "/presets");
 defaults_init(PSX3D_DEFAULTS);
 static struct retro_core_option_definition defs[MAX_OPTIONS];
 for(int i=0;option_defs_us[i].key&&i<MAX_OPTIONS-1;i++){
  defs[i].key=option_defs_us[i].key;defs[i].desc=option_defs_us[i].desc;defs[i].info=option_defs_us[i].info;defs[i].default_value=option_defs_us[i].default_value;
  memcpy(defs[i].values,option_defs_us[i].values,sizeof(defs[i].values));
 }
 options_register_v1(defs);
 if(getenv("SCOPE_FILES") || getenv("CONTROLS_HOTKEYS")) {
  if(getenv("SCOPE_FILES"))mapping_files();
  else {
   controls_unavailable();
   clean_input(true);
   controls_hotkeys("gba");controls_hotkeys("gb");controls_hotkeys("nes");
   controls_storage();
   puts("Controls unavailable, hotkey pairs and reset PASS");
  }
  FT_Done_Face(body_face);FT_Done_Face(title_face);FT_Done_FreeType(ft);
  options_clear();clear_overrides();
  return 0;
 }
 if(getenv("CONTROLS_SYSTEM")) {
  controls_game(getenv("CONTROLS_SYSTEM"),getenv("CONTROLS_PHASE"));
  FT_Done_Face(body_face);FT_Done_Face(title_face);FT_Done_FreeType(ft);
  options_clear();clear_overrides();
  return 0;
 }
 const char *gpu_case=getenv("BB_PS1_SETTINGS_GPU_CASE");
 if(gpu_case) {
  assert(!strcmp(gpu_case,"model"));model_after_child_close();
  return 0;
 }

 model_after_child_close();
 assert(!mkdir(PSX3D_DIR "/games",0700));
 const char *unreadable=PSX3D_DIR "/games/Blocked.ini";
 assert(!mkdir(unreadable,0700));
 bb_settings_context blocked={.game=true,.path="blocked.cue",.key="ps1:Blocked",.title="Blocked"};
 assert(bb_ps1_settings.open(&blocked) && gamecfg_read_failed());
 int smooth_before=g_cfg.smooth;bb_settings_row unavailable;
 assert(bb_ps1_settings.read(0,&unavailable) && unavailable.notice && !strcmp(unavailable.notice,UI_SETTINGS_UNAVAILABLE));
 bb_ps1_settings.change(F_SMOOTH,1);model_reset(BB_RESET_SCOPE);
 assert(g_cfg.smooth==smooth_before);
 model_close();assert(!rmdir(unreadable));
 const char *unsupported = PSX3D_DIR "/games/Unsupported.ini";
 const char too_long[] = "future_key_with_more_than_31_chars=1\n";
 FILE *file=fopen(unsupported,"w");assert(file && fputs(too_long,file)>=0 && !fclose(file));
 bb_settings_context newer_file={.game=true,.path="unsupported.cue",.key="Unsupported",.title="Unsupported"};
 assert(bb_ps1_settings.open(&newer_file) && gamecfg_read_failed());
 model_reset(BB_RESET_SCOPE);
 assert(!gamecfg_read_failed());
 assert(access(unsupported,F_OK)!=0);
 file=fopen(PSX3D_DIR "/games/Unsupported.ini.bad","r");
 char retained[sizeof(too_long)];assert(file && fgets(retained,sizeof(retained),file) && !fclose(file));
 assert(!strcmp(retained,too_long));
 bb_ps1_settings.change(F_SMOOTH,1);assert(gamecfg_get("smooth"));
 model_close();
 for(int newer=0;newer<2;newer++){
  g_new3ds=newer;config_reset_defaults();
  bb_settings_context ctx={0};assert(bb_ps1_settings.open(&ctx));
  g_cfg.theme=theme_count()-1;g_cfg.hand_skin=3;g_cfg.hand_glove=4;
  strcpy(g_cfg.games_dir,"sdmc:/kept");input_hotkey_set(0,5);input_hotkey_set(1,7);
  config_user_changed("theme");config_user_changed(input_hotkey_key_name(0));
  int maps=input_map_raw(0);input_map_set(0,INPUT_TURBO_A);
  model_reset(BB_RESET_CONTROLS);assert(input_map_raw(0)==maps);
  assert(input_hotkey_get(0)==5&&input_hotkey_get(1)==7);
  g_cfg.smooth=1;config_user_changed("smooth");model_reset(BB_RESET_SCOPE);
  assert(!strcmp(g_cfg.games_dir,"sdmc:/kept")&&g_cfg.hand_skin==3&&g_cfg.hand_glove==4);
  assert(g_cfg.theme==theme_count()-1&&config_setting_changed("theme"));
  assert(input_hotkey_get(0)==5&&input_hotkey_get(1)==7);
  model_close();
  ctx=(bb_settings_context){.game=true,.path="fixture.cue",.key="Fixture",.title="Fixture"};
#if BB_PS1_FOLDERS
  unsigned before_cheats=cheat_opens;
  int before_writes=game_ini_writes;
  route_busy=true;
  assert(!bb_ps1_settings.open(&ctx));
  assert(cheat_opens==before_cheats && game_ini_writes==before_writes);
  route_busy=false;
#endif
  assert(bb_ps1_settings.open(&ctx));
  mkdir(PSX3D_DIR "/cheats",0700);mkdir(PSX3D_DIR "/states",0700);mkdir(PSX3D_DIR "/memcards",0700);
  const char *kept[]={PSX3D_DIR "/memcards/Fixture.1.mcd",PSX3D_DIR "/states/Fixture.st9",PSX3D_DIR "/cheats/Fixture.on",PSX3D_DIR "/cheats/Fixture.cht"};
  for(unsigned i=0;i<sizeof(kept)/sizeof(*kept);i++){FILE *f=fopen(kept[i],"w");assert(f);fputs("preserved",f);fclose(f);}
  bb_ps1_settings.change(F_FPS,1);assert(gamecfg_int("show_fps",-1)==g_cfg.show_fps);
  if(newer){bb_ps1_settings.change(F_STEREO,1);assert(gamecfg_int("stereo_style",-1)==g_cfg.stereo_screen);}
  host_menu_frames=1;host_present_count=0;host_presented_game=true;
  bb_ps1_settings.change(F_RECOMMENDED,1);assert(host_present_count && !host_presented_game);host_menu_frames=-1;
  bb_ps1_settings.change(F_RECORD,1);bb_ps1_settings.change(F_TONE,1);assert(!model_resume_requested()&&!captures&&!tones);
  int smooth=-1,advanced=-1,advanced_id=-1;
  for(unsigned j=0;j<model_count;j++){
   bb_settings_row row;assert(bb_ps1_settings.read(j,&row));
   if(row.id==F_SMOOTH)smooth=j;
   if(row.id>=CORE_ROW&&row.id<CONTROL_ROW&&!strcmp(options_key(row.id-CORE_ROW),"pcsx_rearmed_nostalls")){advanced=j;advanced_id=row.id;assert(row.source==BB_SOURCE_RECOMMENDED);}
  }
  assert(smooth>=0&&advanced>=0);
  gamecfg_set(input_hotkey_key_name(0),input_hotkey_combo_name(input_hotkey_get(0)));
  char exception[64];snprintf(exception,sizeof(exception),"%s",gamecfg_get(input_hotkey_key_name(0)));
  model_reset(BB_RESET_CONTROLS);
  assert(gamecfg_get(input_hotkey_key_name(0)) && !strcmp(gamecfg_get(input_hotkey_key_name(0)),exception));
  bb_settings_hotkey_cycle(0,1);
  assert(!strcmp(gamecfg_get(input_hotkey_key_name(0)),exception));
  /* the shared shortcuts and the button side have one home, Settings > Customize: not in PS1's list or Button mappings */
  for(unsigned i=0;i<model_count;i++){bb_settings_row row;bb_ps1_settings.read(i,&row);assert(strcmp(row.label,"FF keys") && strcmp(row.label,"Rewind keys") && strcmp(row.label,"Bottom-screen buttons"));}
  {settings_ui_t b={.game=true};build_page(&b,CAT_BINDINGS);for(int i=0;i<b.count;i++)assert(shared_hotkey_row(b.items[i])<0);}
  bb_ps1_settings.change(F_SMOOTH,1);bb_settings_row row;bb_ps1_settings.read(smooth,&row);assert(row.source==BB_SOURCE_CHANGED);
  /* The Changed mark follows the effective value: a stored choice reads Changed, and cycling back to the value the game
     would have without it drops the choice (no mark, nothing kept, a later system change reaches the game). */
  assert(g_cfg.smooth!=default_fields[0]);
  model_close();assert(bb_ps1_settings.open(&ctx));bb_ps1_settings.read(smooth,&row);assert(row.source==BB_SOURCE_CHANGED);   /* kept across a reopen */
  bb_ps1_settings.change(F_SMOOTH,1);bb_ps1_settings.read(smooth,&row);assert(row.source==BB_SOURCE_SYSTEM && g_cfg.smooth==default_fields[0] && !gamecfg_get("smooth"));
  bb_ps1_settings.change(F_SMOOTH,1);bb_ps1_settings.read(smooth,&row);assert(row.source==BB_SOURCE_CHANGED);
  bb_ps1_settings.clear(F_SMOOTH);bb_ps1_settings.read(smooth,&row);assert(row.source==BB_SOURCE_SYSTEM);
  bb_ps1_settings.change(advanced_id,1);bb_ps1_settings.read(advanced,&row);assert(row.source==BB_SOURCE_CHANGED);
  for(int step=0;step<16 && row.source==BB_SOURCE_CHANGED;step++){bb_ps1_settings.change(advanced_id,1);bb_ps1_settings.read(advanced,&row);}   /* a core option: cycle round to its tested value */
  assert(row.source==BB_SOURCE_RECOMMENDED && !gamecfg_get(options_game_key(options_key(advanced_id-CORE_ROW))));
  bb_ps1_settings.change(advanced_id,1);bb_ps1_settings.read(advanced,&row);assert(row.source==BB_SOURCE_CHANGED);
  bb_ps1_settings.clear(advanced_id);bb_ps1_settings.read(advanced,&row);assert(row.source==BB_SOURCE_RECOMMENDED);
  bb_ps1_settings.change(F_SMOOTH,1);bb_ps1_settings.change(advanced_id,1);
  model_reset(BB_RESET_SCOPE);   /* the reset action: no row keeps the mark */
  for(unsigned i=0;i<model_count;i++){bb_ps1_settings.read(i,&row);assert(row.source!=BB_SOURCE_CHANGED);}
  for(unsigned i=0;i<sizeof(kept)/sizeof(*kept);i++){char data[32];FILE *f=fopen(kept[i],"r");assert(f&&fgets(data,sizeof(data),f));fclose(f);assert(!strcmp(data,"preserved"));}
  model_close();assert(!config_in_game());
  config_game_begin("Running");ctx=(bb_settings_context){.game=true,.running=true,.title="Running"};assert(bb_ps1_settings.open(&ctx));
  {
   int old_smooth=g_cfg.smooth,old_fps=g_cfg.show_fps;
   bb_ps1_settings.change(F_SMOOTH,1);
   assert(g_cfg.smooth!=old_smooth && config_system_dim(BB_DIM_ON));
   assert(ps1_switch_scope(true) && !config_in_game());
   assert(g_cfg.smooth==old_smooth && config_system_dim(BB_DIM_READ)==BB_DIM_AUTO);
   bb_ps1_settings.change(F_FPS,1);
   assert(config_system_dim(BB_DIM_OFF));
   assert(ps1_switch_scope(false) && config_in_game());
   assert(g_cfg.smooth!=old_smooth && g_cfg.show_fps!=old_fps && config_system_dim(BB_DIM_READ)==BB_DIM_ON);
   bb_ps1_settings.clear(F_SMOOTH);
   assert(config_system_dim(BB_DIM_CLEAR) && config_system_dim(BB_DIM_READ)==BB_DIM_OFF);
   assert(ps1_switch_scope(true));
   bb_ps1_settings.change(F_FPS,-1);assert(config_system_dim(BB_DIM_CLEAR));
   assert(ps1_switch_scope(false) && g_cfg.show_fps==old_fps && g_cfg.smooth==old_smooth);
  }
  auto_dim_with_touch_buttons();
  g_cfg.debug=1;model_rows();bool record=false,tone=false;
  for(unsigned i=0;i<model_count;i++){bb_settings_row row;bb_ps1_settings.read(i,&row);record|=row.id==F_RECORD;tone|=row.id==F_TONE;
   assert(row.id!=CATEGORY_ROW+CAT_CHEATS);   /* a running game's Cheats are on its pause card */
   assert(row.advanced==(row.id==F_RECORD || row.id==F_TONE || row.id==F_RECOMMENDED || row.id==F_BIOS || (row.id>=CORE_ROW && row.id<CONTROL_ROW && !strstr(options_key(row.id-CORE_ROW),"memcard") && !strstr(options_key(row.id-CORE_ROW),"analog"))));}
  assert(record&&tone);int old_captures=captures,old_tones=tones;
  bb_ps1_settings.change(F_RECORD,1);assert(captures==old_captures+1&&bb_ps1_settings.resume_requested());
  resume_requested=false;bb_ps1_settings.change(F_TONE,1);assert(tones==old_tones+1&&bb_ps1_settings.resume_requested());
  /* Rewind defaults off on New 3DS too: turning it on starts it, Clear and Reset stop it again. */
  rewinding=config_rewind_on();assert(!rewinding);
  model_reset(BB_RESET_SCOPE);assert(rewinding==config_rewind_on());
  if(newer){
   bb_ps1_settings.change(F_REWIND,1);assert(config_rewind_on()&&rewinding);
   bb_ps1_settings.clear(F_REWIND);assert(!config_rewind_on()&&!rewinding);
   bb_ps1_settings.change(F_REWIND,1);assert(config_rewind_on()&&rewinding);
   model_reset(BB_RESET_SCOPE);assert(!config_rewind_on()&&!rewinding);
  }
  model_close();config_game_end();g_cfg.debug=0;captures=tones=0;
 }
 { /* one write of the game's file per press, whatever the press changes, and never a file missing the choice made */
  g_new3ds=1;config_reset_defaults();config_game_begin("WriteCount");
  bb_settings_context w={.game=true,.running=true,.title="WriteCount"};assert(bb_ps1_settings.open(&w));
  const int fs=CORE_ROW+options_index("pcsx_rearmed_frameskip_type");assert(fs>=CORE_ROW);
  const int ids[]={fs,F_SMOOTH,F_SCREEN,F_CONTROLLER,F_FPS,F_REWIND};
  for(unsigned i=0;i<sizeof(ids)/sizeof(*ids);i++)for(int press=0;press<4;press++){   /* to a choice, back to what it inherits, and on */
   game_ini_writes=0;bb_ps1_settings.change(ids[i],1);
   if(game_ini_writes>1)fprintf(stderr,"row %d press %d wrote the game's file %d times\n",ids[i],press,game_ini_writes);
   assert(game_ini_writes<=1);
  }
  model_close();config_game_end();
 }
 { /* the all-games Widescreen does not turn on a costly fix: a game's own Widescreen choice stays (it is not the inherited value) */
  g_new3ds=1;config_reset_defaults();config_set_screen_mode(2);config_user_changed("core.pcsx_rearmed_psx3d_widescreen");
  config_game_begin("SlowWS");test_ws_policy=WS_TOO_SLOW;config_ws_sync();
  bb_settings_context w={.game=true,.running=true,.title="SlowWS"};assert(bb_ps1_settings.open(&w));
  assert(config_screen_mode()==0);
  bb_ps1_settings.change(F_SCREEN,1);bb_ps1_settings.change(F_SCREEN,1);   /* Original, Stretch, Widescreen */
  assert(config_screen_mode()==2 && gamecfg_get("screen") && gamecfg_int("screen",0)==2);
  config_ws_sync();assert(config_screen_mode()==2);   /* and it is still there after the game's next launch */
  model_close();config_game_end();test_ws_policy=-1;
 }
 { /* a choice stored equal to what the game would have anyway shows no Changed mark, and opening the page and leaving writes nothing */
  g_new3ds=1;config_reset_defaults();config_game_begin("Drift");
  gamecfg_set_int("smooth",g_cfg.smooth);gamecfg_set_int("controller",config_controller());gamecfg_set_int("rewind",config_rewind_on());
  bb_settings_context w={.game=true,.running=true,.title="Drift"};assert(bb_ps1_settings.open(&w));
  assert(!overridden(&model,F_SMOOTH) && !overridden(&model,F_CONTROLLER) && !overridden(&model,F_REWIND));
  game_ini_writes=0;model_close();
  if(game_ini_writes)fprintf(stderr,"opening and leaving wrote the game's file %d times\n",game_ini_writes);
  assert(game_ini_writes==0);
  config_game_end();
 }
 puts("PS1 production adapter complete row ledger, scoped resets, prelaunch identity and provenance PASS");
 FT_Done_Face(body_face);FT_Done_Face(title_face);FT_Done_FreeType(ft);
 return 0;
}
