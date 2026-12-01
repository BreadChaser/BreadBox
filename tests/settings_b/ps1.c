#define APP_BREADBOX
#define SETTINGS_NAV_TEST
#define SETTINGS_B_MODEL_TEST
#define main harness_main
#include "../app/host/check.c"
#undef main
/* The writes of games/<game>.ini (the file's safe_begin): a press is one. */
extern FILE *__real_safe_begin(const char *path);
static int game_ini_writes;
FILE *__wrap_safe_begin(const char *path){if(path && strstr(path,"/games/") && strstr(path,".ini"))game_ini_writes++;return __real_safe_begin(path);}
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
bool bb_settings_child_top(void){return false;}
bool bb_settings_child_tag_visible(void){return true;}
bool settings_ui_active(void){return false;}bool settings_ui_debug_capture(void){return false;}
void ps1_settings_cheats_begin(const char *key){(void)key;}void ps1_settings_cheats_end(void){}
bool ps1_settings_identity(const char *path,const char *base,char *name,size_t cap,char serial[10]){
 (void)path;snprintf(name,cap,"%s",base);strcpy(serial,"SLUS99901");return true;
}
#include "bb_system.h"
const bb_cheat_ops bb_legacy_cheats={0};
bool bb_cheats_ui(const bb_cheat_ops *o,bool b){(void)o;(void)b;return false;}
#include "../../app/ui/theme_picker.c"
#include "../../systems/ps1/ps1_settings_ui.c"
#define HAVE_NO_LANGEXTRA
#define GPU_PICA
#define _3DS
#define USE_ASYNC_CDROM
#include "../../core/frontend/libretro_core_options.h"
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
 assert(!mkdir(PSX3D_DIR "/games",0700));
 const char *unreadable=PSX3D_DIR "/games/Blocked.ini";
 assert(!mkdir(unreadable,0700));
 bb_settings_context blocked={.game=true,.path="blocked.cue",.key="Blocked",.title="Blocked"};
 assert(model_open(&blocked) && gamecfg_read_failed());
 int smooth_before=g_cfg.smooth;bb_settings_row unavailable;
 assert(model_read(0,&unavailable) && unavailable.notice && !strcmp(unavailable.notice,UI_SETTINGS_UNAVAILABLE));
 model_change(F_SMOOTH,1);model_reset(BB_RESET_SCOPE);
 assert(g_cfg.smooth==smooth_before);
 model_close();assert(!rmdir(unreadable));
 const char *unsupported = PSX3D_DIR "/games/Unsupported.ini";
 const char too_long[] = "future_key_with_more_than_31_chars=1\n";
 FILE *file=fopen(unsupported,"w");assert(file && fputs(too_long,file)>=0 && !fclose(file));
 bb_settings_context newer_file={.game=true,.path="unsupported.cue",.key="Unsupported",.title="Unsupported"};
 assert(model_open(&newer_file) && gamecfg_read_failed());
 model_reset(BB_RESET_SCOPE);
 assert(!gamecfg_read_failed());
 assert(access(unsupported,F_OK)!=0);
 file=fopen(PSX3D_DIR "/games/Unsupported.ini.bad","r");
 char retained[sizeof(too_long)];assert(file && fgets(retained,sizeof(retained),file) && !fclose(file));
 assert(!strcmp(retained,too_long));
 model_change(F_SMOOTH,1);assert(gamecfg_get("smooth"));
 model_close();
 for(int newer=0;newer<2;newer++){
  g_new3ds=newer;config_reset_defaults();
  bb_settings_context ctx={0};assert(model_open(&ctx));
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
  ctx=(bb_settings_context){.game=true,.path="fixture.cue",.key="Fixture",.title="Fixture"};assert(model_open(&ctx));
  mkdir(PSX3D_DIR "/cheats",0700);mkdir(PSX3D_DIR "/states",0700);mkdir(PSX3D_DIR "/memcards",0700);
  const char *kept[]={PSX3D_DIR "/memcards/Fixture.1.mcd",PSX3D_DIR "/states/Fixture.st9",PSX3D_DIR "/cheats/Fixture.on",PSX3D_DIR "/cheats/Fixture.cht"};
  for(unsigned i=0;i<sizeof(kept)/sizeof(*kept);i++){FILE *f=fopen(kept[i],"w");assert(f);fputs("preserved",f);fclose(f);}
  model_change(F_FPS,1);assert(gamecfg_int("show_fps",-1)==g_cfg.show_fps);
  if(newer){model_change(F_STEREO,1);assert(gamecfg_int("stereo_style",-1)==g_cfg.stereo_screen);}
  host_menu_frames=1;host_present_count=0;host_presented_game=true;
  model_change(F_RECOMMENDED,1);assert(host_present_count && !host_presented_game);host_menu_frames=-1;
  model_change(F_RECORD,1);model_change(F_TONE,1);assert(!model_resume_requested()&&!captures&&!tones);
  int smooth=-1,advanced=-1,advanced_id=-1;
  for(unsigned j=0;j<model_count;j++){
   bb_settings_row row;assert(model_read(j,&row));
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
  for(unsigned i=0;i<model_count;i++){bb_settings_row row;model_read(i,&row);assert(strcmp(row.label,"FF keys") && strcmp(row.label,"Rewind keys") && strcmp(row.label,"Bottom-screen buttons"));}
  {settings_ui_t b={.game=true};build_page(&b,CAT_BINDINGS);for(int i=0;i<b.count;i++)assert(shared_hotkey_row(b.items[i])<0);}
  model_change(F_SMOOTH,1);bb_settings_row row;model_read(smooth,&row);assert(row.source==BB_SOURCE_CHANGED);
  /* The Changed mark follows the effective value: a stored choice reads Changed, and cycling back to the value the game
     would have without it drops the choice (no mark, nothing kept, a later system change reaches the game). */
  assert(g_cfg.smooth!=default_fields[0]);
  model_close();assert(model_open(&ctx));model_read(smooth,&row);assert(row.source==BB_SOURCE_CHANGED);   /* kept across a reopen */
  model_change(F_SMOOTH,1);model_read(smooth,&row);assert(row.source==BB_SOURCE_SYSTEM && g_cfg.smooth==default_fields[0] && !gamecfg_get("smooth"));
  model_change(F_SMOOTH,1);model_read(smooth,&row);assert(row.source==BB_SOURCE_CHANGED);
  model_clear(F_SMOOTH);model_read(smooth,&row);assert(row.source==BB_SOURCE_SYSTEM);
  model_change(advanced_id,1);model_read(advanced,&row);assert(row.source==BB_SOURCE_CHANGED);
  for(int step=0;step<16 && row.source==BB_SOURCE_CHANGED;step++){model_change(advanced_id,1);model_read(advanced,&row);}   /* a core option: cycle round to its tested value */
  assert(row.source==BB_SOURCE_RECOMMENDED && !gamecfg_get(options_game_key(options_key(advanced_id-CORE_ROW))));
  model_change(advanced_id,1);model_read(advanced,&row);assert(row.source==BB_SOURCE_CHANGED);
  model_clear(advanced_id);model_read(advanced,&row);assert(row.source==BB_SOURCE_RECOMMENDED);
  model_change(F_SMOOTH,1);model_change(advanced_id,1);
  model_reset(BB_RESET_SCOPE);   /* the reset action: no row keeps the mark */
  for(unsigned i=0;i<model_count;i++){model_read(i,&row);assert(row.source!=BB_SOURCE_CHANGED);}
  for(unsigned i=0;i<sizeof(kept)/sizeof(*kept);i++){char data[32];FILE *f=fopen(kept[i],"r");assert(f&&fgets(data,sizeof(data),f));fclose(f);assert(!strcmp(data,"preserved"));}
  model_close();assert(!config_in_game());
  config_game_begin("Running");ctx=(bb_settings_context){.game=true,.running=true,.title="Running"};assert(model_open(&ctx));
  g_cfg.debug=1;model_rows();bool record=false,tone=false;
  for(unsigned i=0;i<model_count;i++){bb_settings_row row;model_read(i,&row);record|=row.id==F_RECORD;tone|=row.id==F_TONE;
   assert(row.id!=CATEGORY_ROW+CAT_CHEATS);   /* a running game's Cheats are on its pause card */
   assert(row.advanced==(row.id==F_RECORD || row.id==F_TONE || row.id==F_RECOMMENDED || (row.id>=CORE_ROW && row.id<CONTROL_ROW && !strstr(options_key(row.id-CORE_ROW),"memcard") && !strstr(options_key(row.id-CORE_ROW),"analog"))));}
  assert(record&&tone);int old_captures=captures,old_tones=tones;
  model_change(F_RECORD,1);assert(captures==old_captures+1&&bb_ps1_settings.resume_requested());
  resume_requested=false;model_change(F_TONE,1);assert(tones==old_tones+1&&bb_ps1_settings.resume_requested());
  /* Rewind runs exactly when the setting says, as at launch: Reset must not stop it (issue 13), Inherit must restart it */
  rewinding=config_rewind_on();assert(rewinding==newer);
  model_reset(BB_RESET_SCOPE);assert(rewinding==config_rewind_on());
  if(newer){
   model_change(F_REWIND,1);assert(!config_rewind_on()&&!rewinding);
   model_clear(F_REWIND);assert(config_rewind_on()&&rewinding);
   model_change(F_REWIND,1);model_reset(BB_RESET_SCOPE);assert(config_rewind_on()&&rewinding);
  }
  model_close();config_game_end();g_cfg.debug=0;captures=tones=0;
 }
 { /* one write of the game's file per press, whatever the press changes, and never a file missing the choice made */
  g_new3ds=1;config_reset_defaults();config_game_begin("WriteCount");
  bb_settings_context w={.game=true,.running=true,.title="WriteCount"};assert(model_open(&w));
  const int fs=CORE_ROW+options_index("pcsx_rearmed_frameskip_type");assert(fs>=CORE_ROW);
  const int ids[]={fs,F_SMOOTH,F_SCREEN,F_CONTROLLER,F_FPS,F_REWIND};
  for(unsigned i=0;i<sizeof(ids)/sizeof(*ids);i++)for(int press=0;press<4;press++){   /* to a choice, back to what it inherits, and on */
   game_ini_writes=0;model_change(ids[i],1);
   if(game_ini_writes>1)fprintf(stderr,"row %d press %d wrote the game's file %d times\n",ids[i],press,game_ini_writes);
   assert(game_ini_writes<=1);
  }
  model_close();config_game_end();
 }
 { /* the all-games Widescreen does not turn on a costly fix: a game's own Widescreen choice stays (it is not the inherited value) */
  g_new3ds=1;config_reset_defaults();config_set_screen_mode(2);config_user_changed("core.pcsx_rearmed_psx3d_widescreen");
  config_game_begin("SlowWS");test_ws_policy=WS_TOO_SLOW;config_ws_sync();
  bb_settings_context w={.game=true,.running=true,.title="SlowWS"};assert(model_open(&w));
  assert(config_screen_mode()==0);
  model_change(F_SCREEN,1);model_change(F_SCREEN,1);   /* Original, Stretch, Widescreen */
  assert(config_screen_mode()==2 && gamecfg_get("screen") && gamecfg_int("screen",0)==2);
  config_ws_sync();assert(config_screen_mode()==2);   /* and it is still there after the game's next launch */
  model_close();config_game_end();test_ws_policy=-1;
 }
 { /* a choice stored equal to what the game would have anyway shows no Changed mark, and opening the page and leaving writes nothing */
  g_new3ds=1;config_reset_defaults();config_game_begin("Drift");
  gamecfg_set_int("smooth",g_cfg.smooth);gamecfg_set_int("controller",config_controller());gamecfg_set_int("rewind",config_rewind_on());
  bb_settings_context w={.game=true,.running=true,.title="Drift"};assert(model_open(&w));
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
