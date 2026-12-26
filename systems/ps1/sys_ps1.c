#include "ui_format.h"
#define ADAPTER __attribute__((section(".sys.ps1.text")))
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include "cold_code.h"
#include "bb_settings.h"
#include "bb_packages.h"
#include "app_paths.h"
#include "app_config.h"
#include "dev_switches.h"
#include "clip.h"
#include "memory_cards.h"
#include "emu.h"
#include "ps1_bios.h"
#include "ps1_hooks.h"
#include "covers.h"
#include "library.h"
#include "libui.h"
#include "home.h"
#include "app_main.h"
#include "bb_settings.h"
#ifdef __3DS__
#include "ingame_image.h"
#define PS1_SETTINGS_MODEL bb_ingame_sys_settings
#else
extern const bb_settings_ops bb_ps1_settings;
#define PS1_SETTINGS_MODEL bb_ps1_settings
#endif
#include "bb_system.h"
#include "bb_postcard_launch.h"
#include "bb_loading.h"
#include "ui_words.h"
extern const bb_cheat_ops bb_legacy_cheats;
#include "devtools.h"
#include "saveid.h"
#include "savestates.h"
#if BB_PS1_FOLDERS
#include "ps1_move.h"
#include "question_text.h"
#include "ps1_progress_paths.h"
#endif
#include "bb_arena.h"
#include "bb_index.h"
extern bool library_poll_adapter(bool refresh);
extern const bb_system_t bb_system_ps1;
#include <strings.h>
#include <stdlib.h>
BB_COLD_SIZE static BB_MENU_CODE bool resolve(const char *title,char *path,size_t cap)
{
 for(int i=0;i<library_count();i++) {
  const game_t *g=library_get(i);
  if(!strcasecmp(title,g->title))return library_launch_path(g,path,cap);
 }
 return false;
}
BB_LATE_BSS bool emu_launch_home_continue;
BB_LATE_BSS int emu_launch_postcard;

BB_COLD_SIZE static BB_MENU_CODE bool run_launch(const char *path, const char *save_name, const char *title)
{
 emu_launch_home_continue=emu_continue_now;
 emu_continue_now=false;
 emu_launch_postcard=-1;
 /* Run local restores through the question after save identity and card startup. */
 if(!dev_remote_game() && clip_requested<0){
  emu_launch_postcard=sw_state;
  sw_state=-1;
 }
 ps1_bios_launch_scope(true);
 bool ok=emu_run_game(path,save_name,title);
 ps1_bios_launch_scope(false);
 return ok && (!gspHasGpuRight() || !emu_launch_failed());
}
BB_COLD_SIZE static ADAPTER bb_run_result run(const bb_launch *l,char *error,size_t cap)
{
 if(!bb_ps1_exec_held() || bb_session_system()!=bb_system_by_id("ps1")) {
  snprintf(error,cap,"Could not start\nMemory isn't ready yet");return BB_RUN_FAILED;
 }
 /* The save owner first (saveid.c): a record that is there but cannot be read refuses the start before the
  * core, a card, a save or Backups is opened, on every route; nothing is written */
 bb_loading_report(170,280,2360,false);
 if(!saveid_preflight(l->path,l->save_name)) {
  snprintf(error,cap,"%s\n%s",saveid_refusal_title,saveid_refusal_text);
  dev_game_refused(saveid_refusal_text);dev_game_ended(false);   /* a remote load answers with why */
  return BB_RUN_FAILED;
 }
 bb_loading_report(280,330,500,false);
 covers_launch_prepared();
 int previous=sw_state;
 if(l->postcard)sw_state=l->postcard->card;
 else if(l->slot>=0)sw_state=l->slot;
 bool ok=run_launch(l->path,l->save_name,l->title);
 sw_state=previous;
 if(!ok)snprintf(error,cap,"%s",l->postcard?UI_PC_START_FAILED:emu_load_error());
 /* Closed from the HOME Menu (emu.c's run_game ended without the GPU right, which only
  * main-thread APT calls change): tearing the core down would wait for the GPU, so it and
  * its CD, dynarec, GPU, SPU and rewind threads still run. Nothing they use is freed from
  * here on, and the exit ends the process at once (bb_exit_abandon). */
 if(ok && !gspHasGpuRight())bb_exit_abandon();
 /* Session restores the menu. The game's cards are saved: drop their shadow
  * copies now, or they stay in the middle of the heap for the next system. */
 else cards_end();
 return ok?BB_RUN_QUIT:BB_RUN_FAILED;
}
static ADAPTER bool state(int slot,bool save) {return emu_debug_state(slot,save);}
#include "system_3d.h"
bool ps1_3d_available(void) {return system_ps1_3d_available(g_3d_screen,g_new3ds);}
static const bb_dev_ops dev={.state=state};
static ADAPTER void resume(bool enabled) {emu_continue_now=enabled;}
static bool catalog(int row,bb_catalog_item *out)
{
 const game_t *g=library_get(row);if(!g)return false;
 ui_copy_text(out->title,sizeof(out->title),g->title);
 snprintf(out->key,sizeof(out->key),"%s",g->cover_key?g->cover_key:g->title);
 snprintf(out->path,sizeof(out->path),"%s",g->ndiscs?g->discs[0]:"");
 out->cover_id=row;
 out->discs=g->ndiscs;   /* the shelf's multi-disc case; a playlist is one too */
 {size_t n=strlen(out->path);if(out->discs<2 && n>4 && !strcasecmp(out->path+n-4,".m3u"))out->discs=2;}
 return true;
}
static bool cover_item(int row,bb_cover_item *out)
{
 const game_t *g=library_get(row);
 if(!g)return false;
 *out=(bb_cover_item){.title=g->title,.key=g->cover_key,.code=NULL,.path=g->ndiscs>0?g->discs[0]:NULL};
 return true;
}
static bool launch(int row,char *path,size_t cap) {const game_t *g=library_get(row);return g && library_launch_path(g,path,cap);}
#include "continue_capture.inc"

extern bool ps1_library_final(void);   /* library.c: bb_shell_ops.library_final */
extern void ps1_library_release_menu(void);   /* library.c: bb_shell_ops.release_menu */
extern void ps1_library_reserve(void);        /* library.c: the published rows reserved at boot */
BB_MENU_CODE static bool shell_init(void) {ps1_library_reserve();return emu_init();}
#if BB_PS1_FOLDERS
/* The last game's states: 1 its moved folder's playthrough (in out: the bound slot, else the published Active slot,
 * else Slot 1), 0 the 0.9.5 states (out untouched), -1 its folder or its slot could not be checked (no Continue).
 * Any thread (ps1_route_for_save). */
BB_COLD_SIZE BB_MENU_CODE static int game_state_base(const char *path, const char *key, char *out, size_t cap, unsigned seen[2])
{
	char folder[512];
	if (!path[0] || !key[0]) return 0;
	bbp_route_result route = ps1_route_for_save(path, key, folder, sizeof folder);
	if (route == BBP_ROUTE_BLOCKED) return -1;
	if (route != BBP_ROUTE_NEW) return 0;
	int n = ps1_progress_slot_dir(out, cap, folder, seen);
	return n >= 0 && n < (int)cap ? 1 : -1;
}
BB_MENU_CODE static int last_state_base(char *out, size_t cap, unsigned seen[2])
{
 return game_state_base(g_cfg.last_game_path, g_cfg.last_game_state, out, cap, seen);
}
BB_MENU_CODE static int card_earlier(const char *path)
{
 char name[PATH_LEN];
 if (!saveid_card_begin(path, name, sizeof name)) return ps1_earlier_saves(path);
 if (saveid_unreadable || saveid_provisional) return BBP_EARLIER_BUSY;
 return ps1_card_owner(name);
}
extern void bb_continue_slot_note(unsigned slot, unsigned used);   /* bb_continue_read.c (bb_save.h) */
/* Home's Continue: the slot it shows and the occupied slots come from the same Slots.ini read as the states' folder. */
BB_COLD_SIZE BB_MENU_CODE static bool ps1_legacy_continue(const char *prefix, uint32_t *saved,
	uint16_t *px, bool *picture, bool (*cancel)(void *), void *arg)
{
	char slot_dir[PATH_LEN];
	unsigned seen[2] = {0, 0};
	int routed = last_state_base(slot_dir, sizeof slot_dir, seen);
	if (routed > 0) bb_continue_slot_note(seen[0], seen[1]);
	return routed >= 0 && states_auto_read(routed ? slot_dir : prefix, saved, px, picture, cancel, arg);
}
BB_MENU_CODE static bool ps1_last_state_base(char *out, size_t cap)
{
	int routed = last_state_base(out, cap, NULL);
	if (routed < 0 && cap) out[0] = 0;
	return routed != 0;
}
#endif
BB_COLD_SIZE static BB_MENU_CODE bool card_lookup(const char *path, char *name, size_t cap, const char *key, unsigned seen[2])
{
 bool grouped = saveid_card_begin(path, name, cap);
 if (grouped && (saveid_unreadable || saveid_provisional)) return false;
#if BB_PS1_FOLDERS
 if (seen) {
  char dir[PATH_LEN];
  if (grouped) key = name;
  return !ps1_name_ambiguous(key) && game_state_base(path, key, dir, sizeof dir, seen) > 0;
 }
#else
 (void)key;
 (void)seen;
#endif
 if (!grouped) saveid_begin(path, NULL, name, cap);
 return !saveid_unreadable && !saveid_provisional;
}
static const bb_legacy_continue_ops legacy_continue = {
 .card_lookup=card_lookup,.postcard_preview=states_postcard_preview,
#if BB_PS1_FOLDERS
 .read=ps1_legacy_continue,.state_base=ps1_last_state_base,.card_earlier=card_earlier,
#else
 .read=states_auto_read,
#endif
};
static const bb_shell_ops shell={.catalog=catalog,.launch=launch,.init=shell_init,.deinit=emu_deinit,.resume=resume,.title=emu_game_title,
#if BB_PS1_FOLDERS
 .has_legacy=ps1_has_legacy,.plan_scope=ps1_plan_scope,
 .plan_path=ps1_plan_path,.move_path=ps1_move_path,.earlier_saves=ps1_earlier_saves,.setup_library_rows=true,
 .slot_shared_ports = ps1_slot_shared_ports,
 .slot_import_ports = ps1_import_ports, .slot_disc_identity = ps1_slot_disc_identity,
#endif
 .legacy_continue=&legacy_continue,.count=library_count,.resolve=resolve,
 .poll_library=library_poll_adapter,.continue_capture=continue_capture,.library_final=ps1_library_final,.release_menu=ps1_library_release_menu,
};
static int setting_value(unsigned row)
{
 const int *fields[]={&g_cfg.smooth,&g_cfg.stretch,&g_cfg.controller};return row<3?*fields[row]:0;
}
static const bb_setting_desc settings[]={
 {.key="smooth",.label="Smoothing",.kind=BB_SET_TOGGLE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL},
 {.key="stretch",.label="Stretch",.kind=BB_SET_TOGGLE,.category=BB_CAT_DISPLAY,.models=BB_MODEL_ALL},
 {.key="controller",.label="Analog controller",.kind=BB_SET_TOGGLE,.category=BB_CAT_CONTROLS,.models=BB_MODEL_ALL}
};
static bool continue_available(const bb_content_id *id,uint32_t *saved)
{
 (void)id;char prefix[PATH_LEN];
 extern bool states_auto_available(const char *,u32 *);
 if(!g_cfg.last_game_state[0])return false;
#if BB_PS1_FOLDERS
 int routed=last_state_base(prefix,sizeof prefix,NULL);
 if(routed)return routed>0 && states_auto_available(prefix,saved);
#endif
 char name[401];snprintf(name,sizeof(name),"%.400s",g_cfg.last_game_state);bbp_path(prefix,sizeof(prefix),BBP_STATE_BASE,BBP_LOOSE(name),0,NULL);
 return states_auto_available(prefix,saved);
}
static const char *const extensions[]={".cue",".chd",".pbp",".iso",".img",".mdf",".m3u",".bin",NULL};
static const char *const hints[]={"playstation","sony playstation","ps1","psx","1994",NULL};
extern bb_probe_result bb_ps1_probe(const bb_probe_input *,bb_entry *);
extern bool bb_ps1_identify(const char *,const bb_entry *,bb_content_id *,char *,size_t);
/* A jewel case on the shelf (bb_packages.h). */
static const bb_package package=BB_PACKAGE_JEWEL_CASE;
/* The game's logo on the inlay's spine (ps1_spine_logos.h): the thumbnail site's PlayStation logos are on its GitHub
 * mirror only. */
#include "ps1_spine_logos.h"
#if PS1_SPINE_LOGOS
static const bb_spine_art spine_art BB_MENU_TEXT_CONST={.raw_first=true,.library_rows=true};
#endif
extern int config_system_dim(int);
const bb_system_t bb_system_ps1={.cheats=&bb_legacy_cheats,.settings_model=&PS1_SETTINGS_MODEL,.abi=BB_SYSTEM_ABI,.id="ps1",.name="PlayStation",.short_name="PS1",.release_year=1994,.release_month=12,
 /* PS1 main RAM if mapping falls back to the heap, and the PICA 1024x1024 RGBA8 atlas. */
 .budget={{.heap_kib=2112,.linear_kib=4096,.exec_kib=8320},{.heap_kib=2112,.linear_kib=4096,.exec_kib=8320}},
 .models=BB_MODEL_ALL,.link=BB_LINK_STATIC,.stereo=BB_STEREO_LAYERS,
 .stereo_available=ps1_3d_available,
 .scan_priority=1,.auto_dim_off=true,.dim_preference=config_system_dim,.probe_bytes=0,.probe=bb_ps1_probe,.identify=bb_ps1_identify,
 .settings=settings,.nsettings=sizeof(settings)/sizeof(*settings),.setting_value=setting_value,
 .continue_available=continue_available,
 .extensions=extensions,.folder_hints=hints,.run=run,.save=NULL,.shell=&shell,.dev=&dev,
 .cover_item=cover_item,.cover_db="Sony - PlayStation",.preset_dir="romfs:/presets",
 /* The PlayStation logo is not in the app: the cover downloader fetches it once (Wikimedia Commons, 120 px). */
 .logo_url="https://upload.wikimedia.org/wikipedia/commons/thumb/4/4e/Playstation_logo_colour.svg/120px-Playstation_logo_colour.svg.png",
 .package=&package,
#if PS1_SPINE_LOGOS
 .spine_art=&spine_art,
#endif
};
