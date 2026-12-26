/* Experimental QuickNES adapter. GPL-2.0-or-later. */
#include <stdio.h>
#include <string.h>
#include <3ds.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include "ui_words.h"
#include "app_policy.h"
#include "app_paths.h"
#include "bb_packages.h"
#include "libretro.h"
#include "app_main.h"
#include "bb_system.h"
#include "bb_index.h"
#include "bb_save.h"
#include "safefile.h"
#include "app_log.h"
#include "cold_code.h"
#include "gb_mem.h"
#include "nes_blob.h"
#include "nes_progress.h"
#include "nes_cart.h"
#include "nes_cheat_code.h"
#include "nes_header.h"
#include "nes_state_region.h"
#include "retro_ctr.h"
#include "bb_profile.h"
#include "bb_feature_ui.h"
#include "bb_paths.h"
#include "bb_move.h"
#include "bb_progress_owner.h"
#include "bb_pause.h"
#include "boxart.h"
#include "retro_speed.h"
#include "ui.h"
#include "../../build/systems/nes/loadable.h"

BB_MENU_OBJECT;

extern const bb_retro_core bb_retro_nes;
extern const bb_system_t bb_system_nes;
extern unsigned char ndrc_bss[];
static const char *const extensions[]={".nes",".zip",NULL};
static const char *const hints[]={"nes","nintendo entertainment system",NULL};
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE static __attribute__((optimize("Oz"))) void path_stem(const char *path,char *out,size_t cap)
{
 const char *leaf=strrchr(path,'/');
 leaf=leaf?leaf+1:path;
 const char *dot=strrchr(leaf,'.');
 snprintf(out,cap,"%.*s",dot?(int)(dot-leaf):(int)strlen(leaf),leaf);
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bbp_route_result progress_route(char out[512],const bb_content_id *cart,const bb_content_id *legacy,
 const char *save_dir,const char *title,const bb_nes_owner *owner,bool create)
{
 return bb_nes_progress_route(out,cart,legacy,save_dir,title,owner,create);
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) void owner_key(const bb_nes_owner *owner,char key[65])
{
 bbp_owner_hex(owner->digest,key);
}
#endif

BB_MENU_CODE static bool continue_path(const char *path,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 bb_content_id cart, legacy;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bb_nes_owner owner;
 char folder[512];
 if(!bb_nes_cart_read_owned(path,&cart,&legacy,NULL,NULL,NULL,&owner,cancel,arg))return false;
 switch(progress_route(folder,&cart,&legacy,NULL,"",&owner,false)){
 case BBP_ROUTE_NEW:return bb_save_continue_read_at(&bb_system_nes,&cart,folder,saved,cancel,arg);
 case BBP_ROUTE_BLOCKED:return false;
 case BBP_ROUTE_LEGACY:break;
 }
#else
 if(!bb_nes_cart_read(path,&cart,&legacy,NULL,NULL,NULL,cancel,arg))return false;
#endif
 return bb_save_continue_read(&bb_system_nes,&cart,saved,cancel,arg) ||
  (!bb_nes_progress_imported(&legacy) && bb_save_continue_read(&bb_system_nes,&legacy,saved,cancel,arg));
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static bool settings_route(const char *,const char *,bool);
typedef struct {
 char path[512];
 bb_content_id cart,legacy;
 bb_nes_owner owner;
} nes_batch_id;
typedef struct {
 nes_batch_id *items;
 unsigned count,cap;
 bool has_legacy,legacy_checked;
} nes_batch_cache;
static nes_batch_cache *nes_batch BB_LATE_BSS;
static bool nes_scope_open BB_LATE_BSS;

BB_MENU_CODE static __attribute__((optimize("Oz"))) void nes_batch_cleanup(void)
{
 if(!nes_batch)return;
 free(nes_batch->items);
 free(nes_batch);
 nes_batch=NULL;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) void plan_scope(bool open)
{
 if(!open) {
  if(nes_scope_open){nes_scope_open=false;bbm_batch_cache_end();}
  else if(nes_batch)nes_batch_cleanup();
  return;
 }
 if(!nes_scope_open){bbm_batch_cache_begin();nes_scope_open=true;}
 if(nes_batch)return;
 bbm_batch_register_cleanup(nes_batch_cleanup);
 nes_batch=calloc(1,sizeof *nes_batch);
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool has_legacy(void)
{
 if(nes_batch && nes_batch->legacy_checked)return nes_batch->has_legacy;
 bool any=bbm_system_has_legacy(bb_system_nes.id,false)!=BBP_LEGACY_CLEAR;
 if(nes_batch){nes_batch->has_legacy=any;nes_batch->legacy_checked=true;}
 return any;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool nes_resolve_batch(const char *path,
 bb_content_id *cart,bb_content_id *legacy,bb_nes_owner *owner)
{
 if(nes_batch) {
  for(unsigned i=0;i<nes_batch->count;i++) {
   if(!strcasecmp(nes_batch->items[i].path,path)) {
    *cart=nes_batch->items[i].cart;*legacy=nes_batch->items[i].legacy;*owner=nes_batch->items[i].owner;
    return true;
   }
  }
 }
 if(!bb_nes_cart_read_owned(path,cart,legacy,NULL,NULL,NULL,owner,safe_read_cancelled,NULL))return false;
 if(nes_batch) {
  if(nes_batch->count==nes_batch->cap) {
   unsigned next=nes_batch->cap?nes_batch->cap*2:16;
   nes_batch_id *p=realloc(nes_batch->items,(size_t)next*sizeof *p);
   if(p){nes_batch->items=p;nes_batch->cap=next;}
  }
  if(nes_batch->count<nes_batch->cap) {
   nes_batch_id *e=&nes_batch->items[nes_batch->count++];
   snprintf(e->path,sizeof e->path,"%s",path);
   e->cart=*cart;e->legacy=*legacy;e->owner=*owner;
  }
 }
 return true;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool plan_path(const char *path,bb_move_plan *out)
{
 bb_content_id cart,legacy;
 bb_nes_owner owner;
 if(out)memset(out,0,sizeof *out);
 if(!path || !out)return false;
 if(!has_legacy())return true;
 if(!nes_resolve_batch(path,&cart,&legacy,&owner))return false;
 return bb_nes_plan_route(&cart,&legacy,NULL,&owner,out);
}
BB_MENU_CODE static __attribute__((optimize("Oz"))) int move_path(const char *path)
{
 bb_content_id cart,legacy;
 bb_nes_owner owner;
 char folder[512],title[128];
 if(!path || !nes_resolve_batch(path,&cart,&legacy,&owner))return 3;
 path_stem(path,title,sizeof title);
 switch(bb_nes_progress_route_as(folder,&cart,&legacy,NULL,title,&owner,true,true)){   /* a batch move */
 case BBP_ROUTE_NEW:return 0;
 case BBP_ROUTE_LEGACY:return 2;
 default:return 3;
 }
}
BB_MENU_CODE static __attribute__((optimize("Oz"))) int earlier_saves(const char *path)
{
 bb_content_id cart,legacy;
 bb_nes_owner owner;
 char title[128];
 if(!path || !nes_resolve_batch(path,&cart,&legacy,&owner))return -1;
 path_stem(path,title,sizeof title);
 return bb_nes_earlier_saves(&cart,&legacy,&owner,title);
}
#endif
static const bb_shell_ops shell={.continue_path=continue_path,
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 .settings_route=settings_route,
 .has_legacy=has_legacy,
 .plan_scope=plan_scope,
 .plan_path=plan_path,
 .move_path=move_path,
 .earlier_saves=earlier_saves,
 .slot_shared_ports = bb_no_shared_ports,
 .slot_cart_header = bb_nes_import_header,
#endif
};
static const char *const sizes[]={"Original","Fit","Stretch"};
static const char *const regions[]={"Auto","NTSC","PAL"};
static const bb_setting_desc settings[] BB_MENU_TEXT_CONST={
 {.key="screen_size",.label="Screen size",.values=sizes,.kind=BB_SET_CHOICE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.flags=BB_SET_LIVE,.nvalues=3,.def={1,1},.desc_key="nes.screen_size"},
 {.key="filter",.label="Smoothing",.kind=BB_SET_TOGGLE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.flags=BB_SET_LIVE,.desc_key="nes.smoothing"},
 /* Read once at launch (the history's memory is made then). */
 {.key="rewind",.label="Rewind",.kind=BB_SET_TOGGLE,.category=BB_CAT_SAVES,.models=BB_MODEL_ALL,.def={0,1},.desc_key="nes.rewind"},
 {.key="region",.label="Region",.values=regions,.kind=BB_SET_CHOICE,.category=BB_CAT_ADVANCED,
  .models=BB_MODEL_ALL,.flags=BB_SET_GAME_ONLY,.nvalues=3,.desc_key="nes.region"},
 {.key="show_fps",.label="FPS counter",.kind=BB_SET_TOGGLE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL,.flags=BB_SET_LIVE,.desc_key="nes.fps"},
 {.key="buttons",.label="Button mappings",.kind=BB_SET_ACTION,.category=BB_CAT_CONTROLS,.models=BB_MODEL_ALL,.desc_key="nes.buttons"},
 {.key="cheats",.label="Cheats",.kind=BB_SET_ACTION,.category=BB_CAT_CHEATS,.models=BB_MODEL_ALL,.desc_key="nes.cheats"},
 BB_PROFILE_DIM_ROW
};
enum {SETTING_REWIND=2,SETTING_REGION,SETTING_FPS,SETTING_BUTTONS,SETTING_CHEATS,SETTING_DIM,SETTING_COUNT};
/* The history's block: the two newest states, the compressing scratch and a ring of differences (retro_rewind.c). One
 * save state is about 23 KiB; a ring of differences holds roughly a minute in this size. Measured on hardware later. */
enum {NES_REWIND_BYTES=1024*1024,NES_OLD_REWIND_BYTES=512*1024};
/* The runner needs a 256x256 RGB565 texture, a postcard buffer and a 32 KiB
 * audio queue. Round up their sum to the launch probe's 64 KiB granularity.
 * The larger, cart-sized core arena may use heap if it cannot fit alongside them. */
enum {NES_RUNNER_LINEAR_KIB=320};
static char settings_key[BB_KEY_LEN] BB_LATE_BSS;
static bb_profile profile BB_MENU_DATA = {0};
/* The cartridge key the profile is stored under: a shelf path key is resolved to the cartridge CRC (menu thread). */
BB_MENU_CODE static const char *settings_cart_key(const char *key,bb_content_id *cart)
{
 if(key && !strncmp(key,"nes:",4))key+=4;
 if(key && !strncmp(key,"NES-LIST-",9)) {
  /* The shelf knows the path key. Pause and launch use the cartridge CRC. */
  char path[PATH_LEN];
  bb_entry entry;
  const char *list_key=key;
  key="";   /* A missing or unreadable cart leaves the profile unwritable. */
  for(int i=0,n=bb_index_count(&bb_system_nes);i<n;++i) {
   if(!bb_index_get(&bb_system_nes,i,path,sizeof(path),&entry) || strcmp(entry.key,list_key))continue;
   if(bb_nes_identify(path,&entry,cart,NULL,0))key=cart->key;
   break;
  }
 }
 return key;
}

static void settings_defaults(void)
{
 bb_profile_open(&profile,"nes","settings",NULL,settings,SETTING_COUNT,g_new3ds?BB_NEW:BB_OLD);
}

static void settings_open(const char *key)
{
 bb_content_id cart;
 key=settings_cart_key(key,&cart);
 snprintf(settings_key,sizeof settings_key,"%s",key?key:"");
 bb_profile_open(&profile,"nes","settings",key,settings,SETTING_COUNT,g_new3ds?BB_NEW:BB_OLD);
}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE static __attribute__((optimize("Oz"))) bool settings_route(const char *path,const char *key,bool running)
{
 if(running)return true; /* the launch already owns the profile */
 if(!key && !path){settings_open(NULL);return true;}
 bb_content_id cart,legacy;
 bb_nes_owner owner;
 char folder[512];
 if(!path || !bb_nes_cart_read_owned(path,&cart,&legacy,NULL,NULL,NULL,&owner,NULL,NULL))return false;
 bbp_route_result route=progress_route(folder,&cart,&legacy,NULL,"",&owner,false);
 if(route==BBP_ROUTE_BLOCKED)return false;
 const bbp_game game={.system=bb_system_nes.id,.key=cart.key,
  .progress_dir=route==BBP_ROUTE_NEW?folder:NULL};
 snprintf(settings_key,sizeof settings_key,"%s",cart.key);
 bb_profile_open_game(&profile,&game,"settings",settings,SETTING_COUNT,g_new3ds?BB_NEW:BB_OLD);
 return true;
}
#endif
static int setting_value(unsigned i){if(!profile.count)settings_defaults();return i<SETTING_COUNT?profile.value[i]:0;}
static bool cheat_valid(const char *);
BB_MENU_CODE BB_COLD_SIZE static void options_cheats(bbp_game *game,const char *path)
{
 void *rom=NULL;
 size_t bytes;
 bb_content_id cart;
 bb_nes_header header;
 if(!bb_nes_cart_read(path,&cart,NULL,NULL,&rom,&bytes,NULL,NULL))return;
 bool ok=!strcmp(cart.key,game->key) && bb_nes_header_read(rom,bytes,bytes,&header);
 free(rom);
 if(!ok)return;
 uint8_t key[16];
 bb_nes_cheat_key(key,cart.crc,&header);
 bb_cheats file={0};
 bb_cheats_open_attached(&file,game,NULL,NULL,"romfs:/cheats/nes.bbc",key,BB_NES_CHEAT_SLOTS,cheat_valid);
 bb_menu_cheats_ui(&file);
 bb_cheats_close(&file);
}
static void setting_change(unsigned i,int dir)
{
 if(!profile.count)settings_defaults();
 if(i==SETTING_BUTTONS || i==SETTING_CHEATS)
  bb_options_action(&profile,"nes",settings_key,i==SETTING_CHEATS?options_cheats:NULL,false);
 else bb_profile_change(&profile,i,dir);
}
static void setting_clear(unsigned i)
{
 if(i==SETTING_BUTTONS)bb_options_action(&profile,"nes",settings_key,NULL,true);
 else bb_profile_clear(&profile,i);
}
static const char *setting_source(unsigned i){return bb_profile_source(&profile,i);}

BB_MENU_CODE static void *core_arena(size_t bytes, bool *linear)
{
 void *arena = linearAlloc(bytes);
 if(arena) {
  void *runner = linearAlloc(NES_RUNNER_LINEAR_KIB * 1024u);
  if(runner) {
   linearFree(runner);
   *linear = true;
   return arena;
  }
  linearFree(arena);
 }
 *linear = false;
 return malloc(bytes);
}
BB_MENU_CODE static __attribute__((optimize("Oz"))) bool cheat_valid(const char *code) { return bb_nes_cheat_parse(code,NULL)!=0; }

#ifdef BB_STATE_PREFLIGHT
const char *bb_retro_state_refusal(const bb_retro_host *host,const void *data,size_t size,const char **brief)
{
 if(!host->loaded || host->desc->system != &bb_system_nes ||
    !bb_nes_postcard_timing_conflict(host->av.timing.fps < 55,data,size))
  return NULL;
 *brief="Postcard uses another NES region.";
 return "This postcard uses another NES region. Change Region in the game's settings and reopen the game.";
}
#endif

typedef enum { NES_PREPARED, NES_PREP_FAILED, NES_PREP_DECLINED } nes_prepare_result;
/* Reads and checks the cartridge, imports its progress, loads the core image and takes the arena (launch only). */
BB_MENU_CODE static nes_prepare_result launch_prepare(const bb_launch *l,char *error,size_t cap,void **rom_out,size_t *rom_size,
 bb_entry *entry,bb_nes_header *header,bb_content_id *legacy,void **arena_out,size_t *bytes_out,bool *linear
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 ,char folder[512],char history_key[65],bb_retro_progress *progress
#endif
 )
{
 bb_content_id cart;
 void *rom=NULL;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bb_nes_owner owner;
 bool loaded=bb_nes_cart_read_owned(l->path,&cart,legacy,entry,&rom,rom_size,&owner,NULL,NULL);
#else
 bool loaded=bb_nes_cart_read(l->path,&cart,legacy,entry,&rom,rom_size,NULL,NULL);
#endif
 if(!loaded || cart.crc!=l->id.crc || strcmp(cart.key,l->id.key) ||
    !bb_nes_header_read(rom,*rom_size,*rom_size,header)) {
  free(rom);
  snprintf(error,cap,UI_GAME_NOT_READ);
  return NES_PREP_FAILED;
 }
 bb_save_settle();
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bbp_route_result route=progress_route(folder,&cart,legacy,l->save_dir,entry->title,&owner,true);
 bool ok=route==BBP_ROUTE_NEW ||
  (route==BBP_ROUTE_LEGACY && bb_nes_import_progress(&cart,legacy,l->save_dir));
 if(!ok) {
#else
 if(!bb_nes_import_progress(&cart,legacy,l->save_dir)) {
#endif
  free(rom);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
  if(bbp_route_declined()){bb_continue_went_back();return NES_PREP_DECLINED;}   /* nothing was played */
#endif
  snprintf(error,cap,"Could not read the save files. Keep them and check the SD card.");
  return NES_PREP_FAILED;
 }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(route==BBP_ROUTE_NEW){
  owner_key(&owner,history_key);
  *progress=(bb_retro_progress){.folder=folder,.owner_key=history_key};
 }
#endif
 if(!bb_nes_blob_load(error, cap)) {
  free(rom);
  return NES_PREP_FAILED;
 }
 /* Core objects and the optional Game Genie shadow, PRG, and CHR with its 2x tile cache. */
 size_t bytes = (512+BB_NES_GAME_GENIE_MEMORY_KIB)*1024+header->prg_bytes+3*header->chr_bytes;
 void *arena = core_arena(bytes, linear);
 if(!arena) {
  free(rom);
  bb_nes_blob_unload();
  snprintf(error, cap, "Could not start the game\nNot enough memory for this NES cartridge.");
  return NES_PREP_FAILED;
 }
 *rom_out=rom;*arena_out=arena;*bytes_out=bytes;
 return NES_PREPARED;
}

/* Launch and teardown only. The shared runner owns the frame loop. */
static __attribute__((optimize("Oz"))) bb_run_result run(const bb_launch *l,char *error,size_t cap)
{
 bb_content_id legacy;
 size_t rom_size = 0, bytes;
 bb_entry entry = {0};
 bb_nes_header header;
 void *rom, *arena;
 bool linear;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 char folder[512],history_key[65];
 bb_retro_progress progress={0};
#endif
 const nes_prepare_result prepared=launch_prepare(l,error,cap,&rom,&rom_size,&entry,&header,&legacy,&arena,&bytes,&linear
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
                    ,folder,history_key,&progress
#endif
                    );
 if(prepared!=NES_PREPARED)return prepared==NES_PREP_DECLINED?BB_RUN_QUIT:BB_RUN_FAILED;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 const bbp_game game={.system=bb_system_nes.id,.key=l->id.key,.progress_dir=progress.folder};
 bb_profile_open_game(&profile,&game,"settings",settings,SETTING_COUNT,g_new3ds?BB_NEW:BB_OLD);
#else
 settings_open(l->id.key);
#endif
 bool pal=bb_nes_uses_pal(header.region,setting_value(SETTING_REGION),entry.title);
 const struct retro_variable region[]={{"quicknes_pal_hint",pal?"PAL":"NTSC"},{NULL,NULL}};
 bb_retro_cart_cheats cheats = {.db_path="romfs:/cheats/nes.bbc",
  .max_active=BB_NES_CHEAT_SLOTS,.valid=cheat_valid};
 bb_nes_cheat_key(cheats.db_key,l->id.crc,&header);
 const bb_retro_desc d={.system=&bb_system_nes,.core=&bb_retro_nes,
  .variables=region,.cart_cheats=&cheats,
   .common_settings=true,
  .system_dir=BBP_BIOS_DIR,.max_width=256,.max_height=240,.screen_size=1,
  .keys={[RETRO_DEVICE_ID_JOYPAD_A]=KEY_A,[RETRO_DEVICE_ID_JOYPAD_B]=KEY_B,
  [RETRO_DEVICE_ID_JOYPAD_START]=KEY_START,[RETRO_DEVICE_ID_JOYPAD_SELECT]=KEY_SELECT,
  [RETRO_DEVICE_ID_JOYPAD_UP]=KEY_UP|KEY_CPAD_UP,[RETRO_DEVICE_ID_JOYPAD_DOWN]=KEY_DOWN|KEY_CPAD_DOWN,
  [RETRO_DEVICE_ID_JOYPAD_LEFT]=KEY_LEFT|KEY_CPAD_LEFT,[RETRO_DEVICE_ID_JOYPAD_RIGHT]=KEY_RIGHT|KEY_CPAD_RIGHT}};
 bb_retro_speed speed={.fast_forward=true,.fps_row=SETTING_FPS,.rewind_bytes=setting_value(SETTING_REWIND)?(g_new3ds?NES_REWIND_BYTES:NES_OLD_REWIND_BYTES):0};
 bb_gb_mem_open(arena, bytes);
 bb_retro_ctr_speed(&speed);
 bb_launch launch=*l;
 launch.entry=&entry;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bb_run_result result=bb_retro_ctr_run_progress(&launch,&d,&progress,error,cap,rom,rom_size);
#else
 bb_run_result result=bb_retro_ctr_run_buffered(&launch,&d,error,cap,rom,rom_size);
#endif
 bb_retro_ctr_speed(NULL);
 bb_gb_mem_stats stats;
 bb_gb_mem_close(&stats);
 log_printf("nes: %s arena %zu bytes, peak %zu, largest request %zu, failed %d\n",
            linear ? "linear" : "heap", bytes, stats.peak, stats.largest, stats.failed);
 if(linear)
  linearFree(arena);
 else
  free(arena);
 bb_nes_blob_unload();
 return result;
}

#ifndef BB_NES_GB_MEMORY_HOOKS
BB_MENU_CODE bool bb_core_memory_failed(void)
{
 return bb_gb_mem_failed();
}

BB_MENU_CODE uint32_t bb_core_cheats_refused(void)
{
 return bb_gb_mem_take_refused_cheats();
}
#endif
/* Fast forward and Rewind in the pause card, as the Game Boy's: the row shows the game's hotkey. */
static const char *ff_value(void){return bb_pause_hotkey(0);}
static bool ff_change(int direction){(void)direction;bb_speed_ff_next();return true;}
static const char *rewind_value(void){return bb_pause_hotkey(1);}
static bool rewind_change(int direction)
{
 (void)direction;
 int state=bb_retro_ctr_rewind_state();
 if(state==BB_RETRO_REWIND_OFF){bb_pause_notice("Rewind is off for this game. Turn it on in Settings.");return false;}
 if(state==BB_RETRO_REWIND_MEMORY){bb_pause_notice(UI_REWIND_NO_MEMORY);return false;}
 int steps=bb_speed_back();
 if(steps>0)return true;
 if(steps==BB_SPEED_BACK_REFUSED)return false;   /* the card's own notice is up */
 if(!steps){bb_pause_notice("Nothing to rewind yet. Play a little first.");return false;}
 if(steps==BB_SPEED_RESTART){
  bb_pause_notice(bb_retro_ctr_finish_failed_rewind()?UI_REWIND_RESTARTED:UI_REWIND_RESTART_TO_CONTINUE);
  return true;
 }
 bb_pause_notice(UI_REWIND_GOES_ON);
 return true;
}
static const bb_pause_row pause_rows[]={
 {.label="Fast forward",.value=ff_value,.activate=ff_change,.icon=UI_ICON_FF,.tone=UI_TONE_BLUE},
 {.label="Rewind",.value=rewind_value,.activate=rewind_change,.icon=UI_ICON_REWIND,.tone=UI_TONE_BLUE}
};
#include "../common/cart_zip_art.h"
BB_MENU_CODE static int file_candidates(const char *path,const char *code,char out[][BOXART_NAME],int max)
{
 (void)code;
 if(!path || max<1)return 0;
 const char *base=strrchr(path,'/');base=base?base+1:path;
 const char *ext=strrchr(base,'.');
 if(!ext || ext==base)return 0;
 char stem[BOXART_NAME];
 if((size_t)(ext-base)>=sizeof(stem))return 0;
 memcpy(stem,base,(size_t)(ext-base));stem[ext-base]=0;
 return boxart_candidates("romfs:/covers/nes-names.txt","",stem,NULL,out,max);
}

BB_MENU_CODE static int nes_boxart_candidates(const char *path,const char *code,char out[][BOXART_NAME],int max)
{
 return cart_zip_art(path,code,out,max,false,file_candidates);
}

static const bb_dev_ops dev={.state=bb_retro_ctr_state,.key=bb_retro_ctr_key};
/* The cardboard box on the shelf (bb_packages.h). */
static const bb_package package=BB_PACKAGE_NES_CARTON;
static const bb_spine_art nes_spine_art BB_MENU_TEXT_CONST = {0};
static const char nes_mark[] BB_MENU_TEXT_CONST =
 "https://upload.wikimedia.org/wikipedia/commons/thumb/0/0d/NES_logo.svg/120px-NES_logo.svg.png";
static BB_MENU_CODE bool settings_profile(bb_profile *held,bool system)
{
 return bb_profile_select(&profile,held,system);
}
static BB_MENU_CODE int dim_preference(int command){return bb_profile_dim(&profile,command);}
const bb_system_t bb_system_nes={.controls=true,.cheats=&bb_retro_ctr_cheats,
 .fast_forward=true,.rewind=true,.pause_rows=pause_rows,.npause_rows=sizeof(pause_rows)/sizeof(pause_rows[0]),
 .settings_profile=settings_profile,.dim_preference=dim_preference,.settings=settings,.nsettings=SETTING_COUNT-1,.setting_value=setting_value,.setting_change=setting_change,.setting_clear=setting_clear,.setting_source=setting_source,.settings_open=settings_open,.abi=BB_SYSTEM_ABI,.id="nes",.name="Nintendo Entertainment System",.short_name="NES",.release_year=1983,.release_month=7,
 .models=BB_MODEL_ALL,.link=BB_LINK_STATIC,.stereo=BB_STEREO_NONE,
 .extensions=extensions,.folder_hints=hints,.probe_bytes=BB_NES_HEADER_BYTES,.probe=bb_nes_probe,.identify=bb_nes_identify,.run=run,
 .arena_start=ndrc_bss,.arena_end=ndrc_bss + BB_NES_LOADABLE_CLAIM_KIB * 1024u,
 .cover_candidates=nes_boxart_candidates,.cover_db="Nintendo - Nintendo Entertainment System",.dev=&dev,.save=&bb_retro_ctr_save_ops,.package=&package,.shell=&shell,
 .spine_art=&nes_spine_art,.logo_url=nes_mark,
 /* Fixed launch requirements. The cart-sized arena is checked by the allocator
  * using the validated cartridge sizes. It stays off linear when only the runner fits. */
 .budget={{.heap_kib=1024,.linear_kib=NES_RUNNER_LINEAR_KIB,.exec_kib=BB_NES_LOADABLE_CLAIM_KIB},
          {.heap_kib=1536,.linear_kib=NES_RUNNER_LINEAR_KIB,.exec_kib=BB_NES_LOADABLE_CLAIM_KIB}}};
