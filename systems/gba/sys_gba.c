#define ADAPTER __attribute__((section(".sys.gba.text")))
#include "gba_state_bios.h"
#include "cold_code.h"
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "question_text.h"
#include "ui_words.h"
#include <zlib.h>
#include "app_paths.h"
#include "bb_packages.h"
#include "app_config.h"
#include "ui_pause.h"
#include "ui.h"
#include "playlog.h"
#include "app_main.h"
#include "bb_settings.h"
extern const bb_settings_ops bb_gba_settings;
#include "bb_system.h"
#include "gba.h"
#include "gba_saveid.h"
#include "gba_bios_choice.h"
#include "bb_bios.h"
#include "gba_cart.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
#include "bb_progress_owner.h"
#endif
#include "gba_settings.h"
#include "gba_color.h"
#include "gba_picture.h"
#include "gba_boxart.h"
#include "gba_spine_publisher.h"
#include "cold_code.h"
#include "bb_feature_ui.h"
extern bool gba_cover_item(int,bb_cover_item *);
#include "bb_index.h"
#include "bb_save.h"
#include "bb_pause.h"
#include "devtools.h"
#include "gba_speed.h"
#include <sys/stat.h>
extern const bb_system_t bb_system_gba;
static bool option(const char *);
#ifdef BB_GBA_LUT_PROBE
static int lut_probe;
extern int gba_lut_probe(void);
#endif
bool gba_save_declined;   /* Back at the damaged-save question (gba.c): a quit, not an error */
static BB_MENU_CODE int launch_save_damaged(const bb_save_damage *damage)
{
 extern int gba_save_damaged(const bb_save_damage *);
 gba_saveid_finish_launch();
#if BB_PROGRESS_PATHS
 /* The remote rule is applied here, so the pinned question in gba.c keeps its bytes in every build. */
 if(dev_remote_game()){bb_save_damage remote=bb_save_damage_for_remote(*damage);return gba_save_damaged(&remote);}
#endif
 return gba_save_damaged(damage);
}

static BB_MENU_CODE const char *launch_state_error(unsigned slot,bool back)
{
 if(back)bb_continue_went_back();
 const char *reason=bb_save_refusal();
 if(slot!=BB_SLOT_CONTINUE)return reason?reason:UI_PC_LOAD_FAILED;
 if(!reason)return UI_CONTINUE_LOAD_FAILED;
 return gba_state_bios_memory_refusal(reason)?reason:gba_state_bios_continue_text();
}

static BB_MENU_CODE void remote_launch_refused(unsigned slot)
{
 dev_game_refused(launch_state_error(slot,false));
}

static BB_MENU_CODE void continue_failure(char *error,size_t cap)
{
 unsigned slot=gba_launch_slot<0?BB_SLOT_CONTINUE:(unsigned)gba_launch_slot;
 snprintf(error,cap,"%s",launch_state_error(slot,true));
}

static BB_MENU_CODE void begin_bios_session(const bb_launch *launch)
{
 gba_state_bios_session();
 bb_save_initial_state_policy(true,launch->remote?remote_launch_refused:NULL);
}

static BB_MENU_CODE void finish_bios_session(void)
{
 gba_state_bios_session();
 bb_save_initial_state_policy(false,NULL);
 bb_pause_continue_note_set(NULL);
 gba_picture_end();
}

static ADAPTER bb_run_result run(const bb_launch *l,char *error,size_t cap)
{
 if(!l->remote)option(NULL);
#ifdef BB_GBA_LUT_PROBE
 if(lut_probe)gba_lut_probe();
#endif
 gba_launch_slot=(l->resume || l->postcard)?BB_SLOT_CONTINUE:l->slot>=0?bb_slot_file(l->slot):-1;   /* the remote names the card; the file is another number */gba_launch_stereo=l->stereo;
 gba_save_declined=false;bb_save_on_damage(launch_save_damaged);
 gba_picture_begin();
 begin_bios_session(l);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 char folder[512];
 gba_saveid_route_scope(folder,sizeof folder);
#endif
 int result=gba_run(l->path);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 gba_saveid_route_scope(NULL,0);
#endif
 finish_bios_session();
 gba_saveid_close();
 bb_save_on_damage(NULL);
 if(bb_save_take_stopped()){
  if(l->postcard){bb_continue_went_back();snprintf(error,cap,"%s",UI_PC_START_FAILED);}
  else continue_failure(error,cap);
  return BB_RUN_FAILED;
 }
 if(result<0 && gba_save_declined){bb_continue_went_back();return BB_RUN_QUIT;}   /* Back at the damaged-save question: nothing played */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(result<0 && bbp_route_declined()){bb_continue_went_back();return BB_RUN_QUIT;}   /* Back on a save card (two copies, hold): no error, nothing played */
#endif
 if(result<0)snprintf(error,cap,"%s",gba_picture_error()?gba_picture_error():gba_error());
 return result<0?BB_RUN_FAILED:BB_RUN_QUIT;
}
static ADAPTER bool key(const char *name,unsigned frames) {(void)frames;return gba_debug_key(name);}
#include "system_3d.h"
bool gba_3d_available(void) {return system_gba_3d_available(g_3d_screen,g_new3ds,g_cfg.stereo);}
int gba_remote_prof=0,gba_remote_cpuopt=23,gba_remote_journal=0,gba_remote_indexed=0,gba_remote_latch=1;
int gba_launch_slot=-1,gba_launch_stereo=-1;
static bool option(const char *word)
{
 int v;char tail;
#ifdef BB_GBA_LUT_PROBE
 if(!word)lut_probe=0;
 else if(sscanf(word,"lutprobe=%d%c",&v,&tail)==1 && v>=0 && v<=1){lut_probe=v;return true;}
#endif
 if(!word) {gba_remote_prof=0;gba_remote_cpuopt=23;gba_remote_journal=0;gba_remote_indexed=0;gba_remote_latch=1;return true;}
 if(sscanf(word,"prof=%d%c",&v,&tail)==1 && v>=0 && v<=1) {gba_remote_prof=v;return true;}
 if(sscanf(word,"indexed=%d%c",&v,&tail)==1 && v>=0 && v<=2) {gba_remote_indexed=v;return true;}
 if(sscanf(word,"journal=%d%c",&v,&tail)==1 && v>=0 && v<=2) {gba_remote_journal=v;return true;}
 if(sscanf(word,"cpuopt=%d%c",&v,&tail)==1 && v>=0 && v<=31) {gba_remote_cpuopt=v;return true;}
 /* Development A/B only: latch=0 restores unsynchronized mono swaps. */
 if(sscanf(word,"latch=%d%c",&v,&tail)==1 && v>=0 && v<=1) {gba_remote_latch=v;return true;}
 return false;
}
static int status(char *json,size_t cap) {return snprintf(json,cap,",\"cpuopt\":%d,\"prof\":%d,\"journal\":%d,\"indexed\":%d,\"latch\":%d",gba_remote_cpuopt,gba_remote_prof,gba_remote_journal,gba_remote_indexed,gba_remote_latch);}
static const bb_dev_ops dev={.state=gba_debug_state,.key=key,.option=option,.status=status};
extern void gba_library_release(void);
extern bool gba_library_boot(void);   /* gba_library.c: the list reserved at boot (bb_shell_ops.init) */
extern bool gba_library_poll(void);
extern bool gba_catalog(int,bb_catalog_item *);
extern bool gba_library_final(void);
extern void gba_capture_launch(const char *);
static bool gba_library_poll_adapter(bool refresh){return refresh ? gba_library_poll() : playlog_poll_adoptions();}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE
#endif
static bool continue_preview(const char *path,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 bb_content_id id={0};
 gba_cart_id cart;
 /* Not launched since the update: show 0.9.4's Continue; the launch verifies. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(cancel && cancel(arg))return false;
#endif
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 /* identity unknown: no preview (the launch decides where this game's progress is) */
 if(!gba_cart_cached(path,&cart) && !gba_cart_identify_cancel(path,&cart,cancel,arg))return false;
#else
 if(!gba_cart_cached(path,&cart))return (!cancel || !cancel(arg)) && gba_legacy_continue_peek(path,saved,cancel,arg);
#endif
 if(cancel && cancel(arg))return false;
 id.crc=crc32(0,cart.header,sizeof(cart.header));
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 char folder[512];
 bbp_route_result route=gba_saveid_progress_route(path,&cart,folder,sizeof folder,false);
 if(route==BBP_ROUTE_BLOCKED)return false;
 if(route==BBP_ROUTE_NEW){
  gba_saveid_key(&cart,id.key);
  return bb_save_continue_peek_at(&bb_system_gba,&id,folder,cart.digest,cart.size,saved,cancel,arg);
 }
#endif
 gba_saveid_continue_key(&cart,id.key);
 return bb_save_continue_peek(&bb_system_gba,&id,cart.digest,cart.size,saved,cancel,arg);
}
/* The shelf launch uses a presence check. Keep the pinned runner's call ABI. */
bool gba_continue_available(const char *path,uint32_t *saved)
{
    (void)path;(void)saved;
    return bb_save_continue_present(BB_SLOT_CONTINUE);
}
static const bb_shell_ops shell={.init=gba_library_boot,.poll_library=gba_library_poll_adapter,.library_final=gba_library_final,.catalog=gba_catalog,.release_menu=gba_library_release,.count=bb_index_gba_count,
 .capture_launch=gba_capture_launch,
 .continue_path=continue_preview,
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 .progress_folder=gba_saveid_progress_folder,.has_legacy=gba_saveid_has_legacy,.plan_scope=gba_saveid_plan_scope,
 .plan_path=gba_saveid_plan_path,.move_path=gba_saveid_move_path,.earlier_saves=gba_saveid_earlier_saves,
 .slot_shared_ports = bb_no_shared_ports,
 .slot_open_archive = gba_cart_import_zip,
#endif
 .resolve=gba_remote_resolve,.parse_switch=gba_switch,.autostart=gba_autostart};
/* Descriptor rows -> GbaSettings fields. No 3D row: GBA 3D follows the slider. */
static const int fields[]={GBA_SET_SCREEN,GBA_SET_SMOOTH,GBA_SET_COLOR,GBA_SET_BLEND,GBA_SET_SOLAR,GBA_SET_REWIND};
static int setting_value(unsigned row)
{
 const int *values[]={&gba_settings.screen_size,&gba_settings.smoothing,&gba_settings.color_correction,&gba_settings.frame_blend,&gba_settings.solar,&gba_settings.rewind};
 return row<6?*values[row]:0;
}
static void settings_open(const char *key){(void)key;gba_settings_load();}
static const char *setting_source(unsigned i){return gba_settings_source(i<6?fields[i]:GBA_SET_SCREEN);}
static void setting_change(unsigned row,int dir) {if(row<6)gba_settings_set(fields[row],dir);}
static const char *const filters[] __attribute__((section(".gba_picture.const")))={"Sharp","Smooth"};
static const char *const sizes[]={"Original","Fit","Stretch"};
#define TOGGLE(k,l,c) {.key=k,.label=l,.kind=BB_SET_TOGGLE,.category=c,.models=BB_MODEL_ALL,.flags=BB_SET_LIVE}
static const bb_setting_desc settings[]={
 {.key="screen_size",.label="Screen size",.kind=BB_SET_CHOICE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.values=sizes,.nvalues=3,.def={1,1}},
 {.key="smoothing",.label="Smoothing",.kind=BB_SET_CHOICE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.flags=BB_SET_LIVE,.values=filters,.nvalues=2},
 {.key="color_correction",.label="Color",.kind=BB_SET_CHOICE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.flags=BB_SET_LIVE,.values=gba_color_names,.nvalues=GBA_COLOR_COUNT},
 TOGGLE("frame_blend","LCD ghosting",BB_CAT_DISPLAY),
 /* Boktai's solar sensor: only shown for games that have one */
 {.key="solar",.label="Sunlight",.kind=BB_SET_SLIDER,.category=BB_CAT_CONTROLS,.models=BB_MODEL_ALL,.flags=BB_SET_LIVE|BB_SET_GAME_ONLY,.def={5,5}},
 /* like PS1: New 3DS only (memory and a spare core), on unless turned off */
 {.key="rewind",.label="Rewind",.kind=BB_SET_TOGGLE,.category=BB_CAT_ADVANCED,.models=BB_MODEL_NEW,.flags=BB_SET_LIVE,.def={0,1}}
};
static const char *solar_value(void)
{
 static char out[24];
 snprintf(out,sizeof(out),"%d · %s",gba_settings.solar,gba_settings.solar<4?"Dim":gba_settings.solar<7?"Soft":"Bright");
 return out;
}
static bool solar_change(int dir)
{
 if(!gba_settings_set(GBA_SET_SOLAR,dir))bb_pause_notice(gba_settings_problem());
 return false;
}
static bool solar_visible(void) {return gba_settings_solar_game;}
/* Fast forward and Rewind in the pause card: the hotkeys of the game, and the same thing from the menu. */
static const char *ff_value(void) {return bb_pause_hotkey(0);}
static bool ff_change(int dir) {(void)dir;gba_speed_ff_next();return true;}
static const char *rewind_value(void) {return bb_pause_hotkey(1);}
static bool rewind_visible(void) {return gba_speed_rewind_allowed();}
static bool rewind_enabled(void) {return gba_speed_history_kib()>0;}
static bool rewind_change(int dir)
{
 (void)dir;
 int steps=gba_speed_back(GBA_PAUSE_REWIND_STEPS);
 if(steps>0)return true;
 if(steps==GBA_BACK_REFUSED)return false;   /* the card's own notice is up */
 if(!steps){bb_pause_notice("Nothing to rewind yet. Play a little first.");return false;}
 if(steps==GBA_REWIND_RESTART){bb_pause_reset();bb_pause_notice(UI_REWIND_RESTARTED);return true;}
 bb_pause_notice(UI_REWIND_GOES_ON);
 return true;
}
static void picture_box(float *box)
{
 float sx=gba_settings.screen_size==0?1.0f:gba_settings.screen_size==2?400.0f/240.0f:1.5f,sy=gba_settings.screen_size==0?1.0f:gba_settings.screen_size==2?240.0f/160.0f:1.5f;
 box[0]=(400-240*sx)/2;box[1]=(240-160*sy)/2;box[2]=240*sx;box[3]=160*sy;
}
static const bb_pause_row pause_rows[]={
 {.label="Fast forward",.value=ff_value,.activate=ff_change,.icon=UI_ICON_FF,.tone=UI_TONE_BLUE},
 {.label="Rewind",.value=rewind_value,.activate=rewind_change,.visible=rewind_visible,.enabled=rewind_enabled,.icon=UI_ICON_REWIND,.tone=UI_TONE_BLUE},
 {.label="Sunlight",.value=solar_value,.activate=solar_change,.visible=solar_visible,.icon=UI_ICON_SUN,.tone=UI_TONE_RED,.arrows=true}};
int gba_legacy_choose(const char *game,const char *other,bool damaged)
{
 static const char *const buttons[]={Q_USE_IT, Q_START_EMPTY};
 static const char shared[]=Q_WHOSE_SHARED;
 gba_saveid_finish_launch();
 if(dev_remote_game())return -1;  /* Never choose a player's old save unattended. */
 char message[320];
 if(*other) {
  char first[128];   /* each name at most a row of the card: the body and the answers fit it */
  snprintf(first,sizeof(first),"%s",ui_fit(game,UI_DIALOG_TEXT,120));
  snprintf(message,sizeof(message),shared,first,ui_fit(other,UI_DIALOG_TEXT,120));
 } else {
  snprintf(message,sizeof(message),"%s",Q_WHOSE_ALONE);
 }
 (void)damaged;
 int answer=ui_confirm_pick_n(Q_WHOSE_TITLE,message,buttons,2,1);
 if(answer<0){gba_save_declined=true;return -1;}
 return answer==0;
}
bool gba_legacy_play_without_battery(void)
{
 gba_saveid_finish_launch();
 if(dev_remote_game())return true;
 static const char *const buttons[]={Q_PLAY_WITHOUT,Q_GO_BACK};
 int answer=ui_confirm_pick_n(Q_WITHOUT_TITLE,Q_WITHOUT_BODY,buttons,2,1);
 if(answer==0)return true;
 gba_save_declined=true;
 return false;
}

static void legacy_date(char out[32],time_t value)
{
 struct tm *date=value?localtime(&value):NULL;
 if(!date || !strftime(out,32,"%m/%d",date))snprintf(out,32,"Date unknown");
 else{size_t n=strlen(out);snprintf(out+n,32-n," %d:%02d %s",(date->tm_hour+11)%12+1,date->tm_min,date->tm_hour<12?"AM":"PM");}   /* two copies of one day told apart */
}

int gba_legacy_versions(time_t current,time_t older)
{
 gba_saveid_finish_launch();
 if(dev_remote_game())return -1;
 char a[32],b[32],now[48],then[48];
 legacy_date(a,current);legacy_date(b,older);
 snprintf(now,sizeof(now),Q_WITH_VALUE,Q_CURRENT,a);snprintf(then,sizeof(then),Q_WITH_VALUE,Q_EARLIER,b);
 const char *const buttons[]={now,then};   /* each answer's date and time at its row's right */
 return ui_confirm_pick_n(Q_PROGRESS_TITLE,Q_PROGRESS_BODY,buttons,2,0);
}

extern size_t gba_session_state_size(void);
/* The cartridge and its BIOS are loaded. Finish setup before the first Continue prompt. */
BB_MENU_CODE const unsigned char *gba_bios_finish_launch(const unsigned char *owner)
{
 uint32_t choice=gba_bios_choice_at_launch();
 if(gba_state_bios_launch_failed() || (choice>BB_BIOS_BUILTIN && choice!=gba_state_bios_file_crc())) {
  static const char missing[] BB_MENU_CONST=UI_CONTINUE_BIOS_MISSING;
  static const char notice[] BB_MENU_CONST="Could not use the BIOS file. Using Built-in.";
  extern void gba_bios_notice(const char *);
  if(choice>BB_BIOS_BUILTIN)bb_pause_continue_note_set(missing);
  gba_bios_notice(notice);   /* a fresh game has no Continue card */
 }
 return owner;
}
extern bool gba_session_state_save(void *,size_t,size_t *);
extern bb_state_result gba_session_state_load(const void *,size_t,bool);
extern bool gba_session_battery(void **,size_t *);
extern uint32_t gba_session_generation(void);
extern size_t gba_session_rtc_size(void);
extern bool gba_session_rtc_get(void *,size_t),gba_session_rtc_set(const void *,size_t);
/* A state remembers which BIOS it was made with (gba_state_bios.c): a state made under the other BIOS is loaded on
 * it, translated to the built-in one or refused before anything changes, never resumed in unrelated BIOS code. Every
 * GBA state goes through these two: postcards, Continue points, quick saves, Undo and rewind frames (gba_speed.c). */
bool gba_state_capture(void *buf,size_t cap,size_t *len)
{size_t n=0;if(!gba_session_state_save(buf,cap,&n))return false;gba_state_bios_stamp(buf,n);if(len)*len=n;return true;}
bb_state_result gba_state_restore(const void *p,size_t n,bool keep,const char **why)
{
 gba_state_bios_verdict bios=gba_state_bios_check(p,n,why);
 if(bios==GBA_STATE_BIOS_REFUSE)return BB_STATE_OTHER;   /* nothing touched */
 gba_picture_reset();bb_state_result r=gba_session_state_load(p,n,keep);
 if(r==BB_STATE_OK && bios!=GBA_STATE_BIOS_LOAD && !gba_state_bios_switch(bios)){
  bb_save_invalidate();
  return BB_STATE_PARTLY;
 }
 return r;
}
static BB_MENU_CODE const char *prepare_restore_bios(const void *core,size_t n,const char **brief)
{
 const char *why=NULL;
 if(gba_state_bios_prepare(core,n,&why)!=GBA_STATE_BIOS_REFUSE)return NULL;
 if(why)*brief=gba_state_bios_memory_refusal(why)?why:gba_state_bios_brief();
 return why;
}
/* Asked by the save service before a load flushes or touches anything (bb_save.h). */
const char *bb_state_refusal(const bb_system_t *system,const void *core,size_t n,const char **brief)
{
 return system==&bb_system_gba?prepare_restore_bios(core,n,brief):NULL;
}
BB_MENU_CODE void bb_state_refusal_cancel(const bb_system_t *system)
{
 if(system==&bb_system_gba)gba_state_bios_clear();
}
static bb_state_result picture_restore(const void *p,size_t n,bool keep)
{
 const char *why;bb_state_result r=gba_state_restore(p,n,keep,&why);
 if(r==BB_STATE_OTHER && why)bb_save_refuse(why,gba_state_bios_brief());   /* the shell says why */
 return r;
}
static bool rtc_valid(const void *p,size_t n){uint32_t word=256;if(n==12)memcpy(&word,(const char *)p+8,4);return word<=255;}
/* gpSP keeps every cartridge save in one 128 KiB buffer from offset 0 (EEPROM 512 B / 8 KiB,
 * SRAM 32 KiB, flash 64 KiB); mGBA and others write the chip's own size. Erased chips read 0xFF.
 * The save type gpSP set while loading the cartridge (its game list, then the ROM's library
 * strings) decides which of those sizes may be offered as "Use it" at the damaged-save question
 * (never converted without it); bb_save_begin runs after the load. */
extern uint32_t gpsp_backup_type_reset,gpsp_flash_bank_cnt;
static bool native_size(size_t n){return gba_cart_save_fits(gpsp_backup_type_reset,gpsp_flash_bank_cnt,n);}
static const bb_save_ops save={.state_size=gba_session_state_size,.state_save=gba_state_capture,
 .state_load=picture_restore,.battery=gba_session_battery,.battery_generation=gba_session_generation,
 .state_magic="BBGBAST1",.rtc_magic="BBGBART1",.rtc_size=gba_session_rtc_size,
 .rtc_get=gba_session_rtc_get,.rtc_set=gba_session_rtc_set,.rtc_valid=rtc_valid,
 .battery_native=native_size,.battery_fill=0xff,.protect_continue=true,.state_owner=gba_saveid_owner};
static const char *const extensions[]={".gba",".agb",".zip",NULL};
static const char *const hints[]={"gba","game boy advance","nintendo game boy advance","2001",NULL};
extern unsigned char __bb_gba_bss_start[],__bb_gba_bss_end[];
extern bb_probe_result bb_gba_probe(const bb_probe_input *,bb_entry *);
extern bool bb_gba_identify(const char *,const bb_entry *,bb_content_id *,char *,size_t);
/* The cardboard box on the shelf (bb_packages.h). */
static const bb_package package=BB_PACKAGE_GBA_CARTON;
/* The thumbnail site's game-logo tree has no GBA files. */
static const bb_spine_art spine_art BB_MENU_TEXT_CONST = {
 .prepare_cover_dir=true,
 .raw_first = true,
 .publisher_id = gba_spine_publisher_id, .publisher_name = gba_spine_publisher_name,
};
extern int gba_dim_preference(int);
const bb_system_t bb_system_gba={.dim_preference=gba_dim_preference,.settings_model=&bb_gba_settings,.controls=true,.control_shoulders=true,.fast_forward=true,.rewind=true,.rewind_old_off=true,.settings_open=settings_open,.setting_source=setting_source,.cheats=&bb_file_cheats,.abi=BB_SYSTEM_ABI,.id="gba",.name="Game Boy Advance",.short_name="GBA",.release_year=2001,.release_month=3,
 .arena_start=__bb_gba_bss_start,.arena_end=__bb_gba_bss_end,
 .models=BB_MODEL_ALL,.link=BB_LINK_STATIC,.stereo=BB_STEREO_LAYERS,
 /* gpSP allocates the ROM cache in 1 MiB blocks; its runner checks total cache and save room. */
 .budget={{.heap_kib=1024,.linear_kib=128,.exec_kib=8320},{.heap_kib=1024,.linear_kib=128,.exec_kib=8320}},
 .stereo_available=gba_3d_available,
 .probe_bytes=0,.probe=bb_gba_probe,.identify=bb_gba_identify,
 .settings=settings,.nsettings=sizeof(settings)/sizeof(*settings),.setting_value=setting_value,.setting_change=setting_change,
 .save=&save,.pause_rows=pause_rows,.npause_rows=3,.picture_box=picture_box,
 .extensions=extensions,.folder_hints=hints,.run=run,.shell=&shell,.dev=&dev,
 .cover_item=gba_cover_item,.cover_candidates=gba_boxart_candidates,
 .cover_db="Nintendo - Game Boy Advance",.spine_art=&spine_art,.preset_dir="romfs:/presets/gba",.package=&package};
