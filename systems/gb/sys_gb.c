/* Experimental Game Boy / Game Boy Color adapter. GPL-2.0-or-later. */
#include <3ds.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>

#include "ui_words.h"
#include "app_main.h"
#include "app_config.h"
#include "bb_packages.h"
#include "app_log.h"
#include "app_policy.h"
#include "bb_profile.h"
#include "bb_feature_ui.h"
#include "bb_pause.h"
#include "bb_save.h"
#include "safefile.h"
#include "bb_index.h"
#include "cold_code.h"
#include "gb_blob.h"
#include "gb_cart.h"
#include "cart_list_key.h"
#include "gb_boxart.h"
#include "gb_mem.h"
#include "core/libgambatte/include/gambatte_cheat_code.h"
#include "gb_retro.h"
#include "retro_ctr.h"
#include "retro_speed.h"
#include "ui.h"
#include "system_3d.h"

#include "../../build/systems/gb/loadable.h"
#include "bb_paths.h"
#include "bb_move.h"
#include "bb_progress_owner.h"
#include "gb_paths.h"

/* The whole adapter goes to the layout's gaps: a Game Boy build keeps the shipping layout (docs/dev/loadable-core.md). */
BB_MENU_OBJECT;

extern const bb_retro_core bb_retro_gb;
extern const bb_system_t bb_system_gb;
#ifdef BB_GB_LAYER3D
extern const bb_retro_stereo_ops bb_gb_stereo_ops;
#endif
extern unsigned char ndrc_bss[];   /* the executable arena; the core's image sits at its first whole page (gb_blob.c) */

/* Layered 3D only with BB_GB_LAYER3D=1 (build/3ds/Makefile): without it no right eye is built, the runner never gets
 * stereo ops and the slider shows the flat picture. */
#ifdef BB_GB_LAYER3D
static bool stereo_available(void)
{
 return system_gba_3d_available(g_3d_screen, g_new3ds, g_cfg.stereo);
}
#define GB_STEREO BB_STEREO_LAYERS
#define GB_STEREO_AVAILABLE stereo_available
#else
#define GB_STEREO BB_STEREO_NONE
#define GB_STEREO_AVAILABLE NULL
#endif

static const char *const extensions[] = {".gb", ".gbc", ".zip", NULL};
static const char *const hints[] = {"game boy", "game boy color", "nintendo game boy", "nintendo game boy color", "gb", "gbc", NULL};
static const char *const sizes[] = {"Original", "Fit", "Stretch"};
static const char *const palettes[] = {
 "Gray", "Green", "Pocket", "Auto", "SGB", "GB Light",
 "Pastel", "Brown", "Blue", "Red", "Yellow", "Inverted"
};
_Static_assert(sizeof(palettes) / sizeof(palettes[0]) == BB_GB_PALETTES, "GB palette labels must match BB_GB_PALETTES");
static const bb_setting_desc settings[] = {
 {.key = "screen_size", .label = "Screen size", .values = sizes, .kind = BB_SET_CHOICE,
  .category = BB_CAT_DISPLAY, .models = BB_MODEL_ALL, .flags = BB_SET_LIVE, .nvalues = 3, .def = {1, 1},
  .desc_key = "gb.screen_size"},
 {.key = "filter", .label = "Smoothing", .kind = BB_SET_TOGGLE,
  .category = BB_CAT_DISPLAY, .models = BB_MODEL_ALL, .flags = BB_SET_LIVE,
  .desc_key = "gb.smoothing"},
 /* Read once at launch (the common runner owns 0-1). */
 {.key = "palette", .label = "Palette", .values = palettes, .kind = BB_SET_CHOICE,
  .category = BB_CAT_DISPLAY, .models = BB_MODEL_ALL, .nvalues = BB_GB_PALETTES,
  .desc_key = "gb.palette"},
 {.key = "show_fps", .label = "FPS counter", .kind = BB_SET_TOGGLE,
  .category = BB_CAT_DISPLAY, .models = BB_MODEL_ALL, .flags = BB_SET_LIVE,
  .desc_key = "gb.fps"},
 /* Read once at game start (the history's memory is made then). */
 {.key = "rewind", .label = "Rewind", .kind = BB_SET_TOGGLE,
  .category = BB_CAT_SAVES, .models = BB_MODEL_ALL, .def = {0, 1},
  .desc_key = "gb.rewind"},
 /* Opens the Button mappings page (buttons, hotkeys, and the FF / Rewind keys), as the GBA page does. */
 {.key = "buttons", .label = "Button mappings", .kind = BB_SET_ACTION,
  .category = BB_CAT_CONTROLS, .models = BB_MODEL_ALL,
  .desc_key = "gb.buttons"},
 {.key="cheats",.label="Cheats",.kind=BB_SET_ACTION,.category=BB_CAT_CHEATS,.models=BB_MODEL_ALL,
  .desc_key = "gb.cheats"},
 BB_PROFILE_DIM_ROW
};
enum { SETTING_PALETTE = 2, SETTING_FPS, SETTING_REWIND, SETTING_BUTTONS, SETTING_CHEATS,SETTING_DIM };

/* Shipping variants (build/3ds/Makefile): a New 3DS only system, and a "(beta)" name. */
#ifdef BB_GB_NEW_ONLY
#define GB_MODELS BB_MODEL_NEW
#else
#define GB_MODELS BB_MODEL_ALL
#endif
#ifdef BB_GB_BETA
#define GB_BETA " (beta)"
#else
#define GB_BETA ""
#endif

#define SETTING_COUNT (sizeof(settings) / sizeof(settings[0]))
static bb_profile profile BB_MENU_BSS;
#if BB_PROGRESS_PATHS
static bb_content_id cheat_cart BB_LATE_BSS;
#endif
static char settings_key[BB_KEY_LEN] BB_MENU_DATA = {0};
static bool color_game;   /* the game whose settings are open is a Game Boy Color cartridge: no palette row */
static bool running;      /* a game runs: the settings it opens are its own, and its file said what it is */

/* The game's file, found in the shared library by its key (the settings pages know only the key). */
static BB_MENU_CODE bool listed_color(const char *key)
{
 char path[512];
 bb_entry entry;
 for(int i = 0, n = key ? bb_index_count(&bb_system_gb) : 0; i < n; ++i)
  if(bb_index_get(&bb_system_gb, i, path, sizeof(path), &entry) && !strcmp(entry.key, key))
   return bb_gb_path_is_color(path);
 return false;
}

static void settings_open(const char *key)
{
 /* The shelf names a game "gb:<key>" (the library's favorites form); the profile files use the bare key. */
 if(key && !strncmp(key, "gb:", 3))
  key += 3;
 snprintf(settings_key, sizeof(settings_key), "%s", key ? key : "");
 bb_profile_open(&profile, "gb", "settings", key, settings, SETTING_COUNT, g_new3ds ? BB_NEW : BB_OLD);
 if(!running)
  color_game = listed_color(key);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
typedef struct { char magic[BBP_OWNER_MARKER_BYTES],key[BB_KEY_LEN]; uint32_t crc; } gb_owner;
_Static_assert(BB_KEY_LEN == BBP_OWNER_ID_BYTES, "Game Boy owner identity size");

BB_MENU_CODE static __attribute__((optimize("Oz"))) void path_stem(const char *path,char *out,size_t cap)
{
 const char *leaf=strrchr(path,'/');
 leaf=leaf?leaf+1:path;
 const char *dot=strrchr(leaf,'.');
 snprintf(out,cap,"%.*s",dot?(int)(dot-leaf):(int)strlen(leaf),leaf);
}

typedef struct {
 gb_owner owner;
 char tag[26];
 bbp_game game;
 bbp_cartridge_owner check;
 bbm_game move;
 bbp_folder_owner spec;
} gb_route_ctx;

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool build_gb_route(gb_route_ctx *c,const char *full,const char *sampled,
 const char *save_dir,const char *title,const bb_gb_caption *caption)
{
 if(strncmp(full,"GB3-",4) || strlen(full)!=30 || strncmp(sampled,"GB-",3))return false;
 c->owner=(gb_owner){.magic="BBGBFOL1"};
 snprintf(c->owner.key,sizeof c->owner.key,"%s",full);
 c->owner.crc=bb_gb_crc32(0,c->owner.key,sizeof c->owner.key);
 snprintf(c->tag,sizeof c->tag,"%s%s%.8s",caption->title,caption->title[0]?"-":"",full+4);
 c->game=(bbp_game){.system=bb_system_gb.id,.key=full,.save_dir=save_dir};
 c->check=(bbp_cartridge_owner){&c->owner,sizeof c->owner.magic};
 static const bbm_left_behind gb_left={0};   /* Game Boy writes no identity records in its old folders */
 c->move=(bbm_game){.old=&c->game,.profile_key=sampled,.left_behind=&gb_left};
 c->spec=(bbp_folder_owner){.system_folder=BBP_SYSTEM_FOLDER_GB,.title=title,.tag=c->tag,
  .owner_record=&c->owner,.owner_bytes=sizeof c->owner,.verify=bbp_verify_cartridge_owner,.context=&c->check,.move=&c->move};
 return true;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bbp_route_result progress_route(char *out,size_t cap,const char *full,const char *sampled,const char *save_dir,
 const char *title,const bb_gb_caption *caption,bool create,bool batch)
{
 gb_route_ctx c;
 if(!build_gb_route(&c,full,sampled,save_dir,title,caption))return BBP_ROUTE_BLOCKED;
 c.spec.batch=batch;   /* a batch move (first-start setup) never ends or keeps a session's reservation */
#if defined(__3DS__) || defined(BB_LAUNCH_PUBLISH_TEST)
 c.spec.launch_publish=bbm_publish_empty_wait;   /* a first Play's folder behind the loading card, as GBA (a batch never uses it) */
#endif
 return bbp_route_key_family(out,cap,&c.spec,&c.game,sampled,create);
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) void open_routed_profile(const char *sampled,const char *folder)
{
 const bbp_game game={.system=bb_system_gb.id,.key=sampled,.progress_dir=folder};
 snprintf(settings_key,sizeof settings_key,"%s",sampled);
 bb_profile_open_game(&profile,&game,"settings",settings,SETTING_COUNT,g_new3ds?BB_NEW:BB_OLD);
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool settings_route(const char *path,const char *key,bool in_game)
{
 if(in_game)return true;
 if(!path && !key){settings_open(NULL);return true;}
 bb_content_id sampled={0},full={0};
 bb_gb_stamp before,after;
 bb_gb_caption caption;
 char folder[512];
 if(!path || !bb_gb_stamp_read(path,&before) || !bb_gb_sample(path,&sampled,&caption) ||
    !bb_gb_storage_key_path(path,full.key,&full.crc,NULL,NULL) ||
    !bb_gb_stamp_read(path,&after) || before.size!=after.size || before.mtime!=after.mtime)
  return false;
 bbp_route_result route=progress_route(folder,sizeof folder,full.key,sampled.key,NULL,"",&caption,false,false);
 if(route==BBP_ROUTE_BLOCKED)return false;
 cheat_cart=full;
 color_game=caption.color;
 open_routed_profile(sampled.key,route==BBP_ROUTE_NEW?folder:NULL);
 return true;
}

typedef struct {
 char path[512];
 bb_content_id sampled,full;
 bb_gb_caption caption;
} gb_batch_id;
typedef struct {
 gb_batch_id *items;
 unsigned count,cap;
 bool has_legacy,legacy_checked;
} gb_batch_cache;
static gb_batch_cache *gb_batch BB_LATE_BSS;
static bool gb_scope_open BB_LATE_BSS;

BB_MENU_CODE static __attribute__((optimize("Oz"))) void gb_batch_cleanup(void)
{
 if(!gb_batch)return;
 free(gb_batch->items);
 free(gb_batch);
 gb_batch=NULL;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) void plan_scope(bool open)
{
 if(!open) {
  if(gb_scope_open){gb_scope_open=false;bbm_batch_cache_end();}
  else if(gb_batch)gb_batch_cleanup();
  return;
 }
 if(!gb_scope_open){bbm_batch_cache_begin();gb_scope_open=true;}
 if(gb_batch)return;
 bbm_batch_register_cleanup(gb_batch_cleanup);
 gb_batch=calloc(1,sizeof *gb_batch);
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool has_legacy(void)
{
 if(gb_batch && gb_batch->legacy_checked)return gb_batch->has_legacy;
 bool any=bbm_system_has_legacy(bb_system_gb.id,false)!=BBP_LEGACY_CLEAR;
 if(gb_batch){gb_batch->has_legacy=any;gb_batch->legacy_checked=true;}
 return any;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool gb_resolve_batch(const char *path,
 bb_content_id *sampled,bb_content_id *full,bb_gb_caption *caption)
{
 if(gb_batch) {
  for(unsigned i=0;i<gb_batch->count;i++) {
   if(!strcasecmp(gb_batch->items[i].path,path)) {
    *sampled=gb_batch->items[i].sampled;*full=gb_batch->items[i].full;*caption=gb_batch->items[i].caption;
    return true;
   }
  }
 }
 if(!bb_gb_sample(path,sampled,caption) || !bb_gb_storage_key_path(path,full->key,&full->crc,NULL,NULL))return false;
 if(gb_batch) {
  if(gb_batch->count==gb_batch->cap) {
   unsigned next=gb_batch->cap?gb_batch->cap*2:16;
   gb_batch_id *p=realloc(gb_batch->items,(size_t)next*sizeof *p);
   if(p){gb_batch->items=p;gb_batch->cap=next;}
  }
  if(gb_batch->count<gb_batch->cap) {
   gb_batch_id *e=&gb_batch->items[gb_batch->count++];
   snprintf(e->path,sizeof e->path,"%s",path);
   e->sampled=*sampled;e->full=*full;e->caption=*caption;
  }
 }
 return true;
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool plan_path(const char *path,bb_move_plan *out)
{
 bb_content_id sampled={0},full={0};
 bb_gb_caption caption;
 gb_route_ctx c;
 if(out)memset(out,0,sizeof *out);
 if(!path || !out)return false;
 if(!has_legacy())return true;
 if(!gb_resolve_batch(path,&sampled,&full,&caption) ||
    !build_gb_route(&c,full.key,sampled.key,NULL,"",&caption))return false;
 return bbm_plan_key_family(&c.spec,&c.game,sampled.key,out);
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) int move_path(const char *path)
{
 bb_content_id sampled={0},full={0};
 bb_gb_caption caption;
 char folder[512],title[128];
 if(!path || !gb_resolve_batch(path,&sampled,&full,&caption))return 3;
 path_stem(path,title,sizeof title);
 switch(progress_route(folder,sizeof folder,full.key,sampled.key,NULL,title,&caption,true,true)){   /* a batch move */
 case BBP_ROUTE_NEW:return 0;
 case BBP_ROUTE_LEGACY:return 2;
 default:return 3;
 }
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bbp_legacy_result check_gb_legacy(void *ctx)
{
 return bbp_legacy_progress(ctx, 2);
}

/* Scoped to the synchronous slot check, after the core verified every byte.
 * Never trust a path, FAT timestamp or sampled key to select player data. */
typedef struct {
 const char *full,*sampled,*path;
 const bb_gb_caption *caption;
} gb_loaded_keys;
static const gb_loaded_keys *loaded_keys BB_MENU_BSS;

/* Earlier saves from the game's options before play (bbp_earlier_saves): 1 restored, 0 none chosen, -1 not. */
BB_MENU_CODE static __attribute__((optimize("Oz"))) int earlier_saves(const char *path)
{
 bb_content_id sampled={0},full={0};
 bb_gb_caption caption;
 gb_route_ctx c;
 char title[128];
 gb_loaded_keys keys={full.key,sampled.key,path,&caption};
 if(!path)return -1;
 if(loaded_keys && !strcmp(path,loaded_keys->path))keys=*loaded_keys;
 else if(!bb_gb_sample(path,&sampled,&caption) ||
         !bb_gb_storage_key_path(path,full.key,&full.crc,safe_read_cancelled,NULL))return -1;
 path_stem(path,title,sizeof title);
 if(!build_gb_route(&c,keys.full,keys.sampled,NULL,title,keys.caption))return -1;
 bbp_game aliases[2]={c.game,c.game};
 aliases[1].key=keys.sampled;
 c.spec.legacy_check=check_gb_legacy;
 c.spec.legacy_context=aliases;
 return bbp_earlier_saves(&c.spec);
}

BB_MENU_CODE static __attribute__((optimize("Oz"))) bool resolve_progress(const bb_launch *launch,const char *sampled,char *folder,size_t cap)
{
 bb_gb_caption caption;
 if(!bb_gb_loaded_caption(&caption))return false;
 if(launch->loaded_slot){
  bb_loaded_slot *slot=launch->loaded_slot;
  const gb_loaded_keys keys={launch->id.key,sampled,launch->path,&caption};
  loaded_keys=&keys;
  slot->refusal=slot->check(&bb_system_gb,launch->path,slot->request);
  loaded_keys=NULL;
  if(slot->refusal)return false;
 }
 bbp_route_result route=progress_route(folder,cap,launch->id.key,sampled,launch->save_dir,
  launch->entry?launch->entry->title:"",&caption,true,false);
 if(route==BBP_ROUTE_BLOCKED)return false;
 color_game=caption.color;
 open_routed_profile(sampled,route==BBP_ROUTE_NEW?folder:NULL);
 bb_gb_retro_apply(color_game,(unsigned)profile.value[SETTING_PALETTE]);
 const bb_retro_speed speed={.fast_forward=true,.fps_row=SETTING_FPS,
  .rewind_bytes=profile.value[SETTING_REWIND]?(g_new3ds?BB_GB_REWIND_BYTES:BB_GB_OLD_REWIND_BYTES):0};
 bb_retro_ctr_speed(&speed);
 return true;
}
#endif

/* A negative value means the row does not apply to this game: the settings lists leave it out. */
static int setting_value(unsigned index)
{
 if(!profile.count)
  settings_open(NULL);
 if(index == SETTING_PALETTE && color_game)
  return -1;
 return index < SETTING_COUNT ? profile.value[index] : 0;
}

BB_MENU_CODE BB_COLD_SIZE static void options_cheats(bbp_game *game,const char *path)
{
#if BB_PROGRESS_PATHS
 (void)path;
 const bb_content_id *id=&cheat_cart;  /* verified together with the profile */
#else
 bb_content_id cart;
 if(!bb_gb_storage_key_path(path,cart.key,&cart.crc,NULL,NULL))return;
 const bb_content_id *id=&cart;
#endif
 game->key=id->key;
 uint8_t key[4]={id->crc>>24,id->crc>>16,id->crc>>8,id->crc};
 bb_cheats file={0};
#if BB_PROGRESS_PATHS
 bb_cheats_open_game(&file,game,NULL,NULL,"romfs:/cheats/gb.bbc",key,0,gambatte_cheat_code_valid);
#else
 bb_cheats_open_with(&file,game->system,game->key,NULL,NULL,"romfs:/cheats/gb.bbc",key,0,gambatte_cheat_code_valid);
#endif
 bb_menu_cheats_ui(&file);
 bb_cheats_close(&file);
}

static void setting_change(unsigned index, int direction)
{
 if(!profile.count)
  settings_open(NULL);
 if(index == SETTING_PALETTE && color_game)
  return;
 if(index == SETTING_BUTTONS || index == SETTING_CHEATS) {
  bb_options_action(&profile,"gb",settings_key,index==SETTING_CHEATS?options_cheats:NULL,false);
  return;
 }
 bb_profile_change(&profile, index, direction);
 if(index == SETTING_PALETTE)
  bb_gb_retro_apply(color_game, (unsigned)profile.value[SETTING_PALETTE]);   /* a running game shows it when the pause menu closes */
}

static void setting_clear(unsigned index)
{
 if(index==SETTING_BUTTONS){bb_options_action(&profile,"gb",settings_key,NULL,true);return;}
 bb_profile_clear(&profile, index);
 if(index == SETTING_PALETTE)
  bb_gb_retro_apply(color_game, (unsigned)profile.value[SETTING_PALETTE]);
}

static const char *setting_source(unsigned index)
{
 return bb_gb_source_label(bb_profile_source(&profile, index));
}

/* One block for the whole session (gb_cart.c: bb_gb_arena_bytes sizes it for THIS cartridge; the core serves every
 * allocation from it, gb_mem.c). It comes from the linear memory first (the Old's heap is about 14 MiB and fragments:
 * 12 MiB free, largest block 4.7 MiB at a crash), the heap second. The allocation itself is the check: no probe, no free
 * total. A NULL here is the "Could not fit" message; nothing allocates for the core after this point. */
typedef struct {
 void *base;
 bool linear;
} session_block;

BB_MENU_CODE static bool block_take(session_block *block, size_t bytes)
{
 block->linear = true;
 block->base = linearAlloc(bytes);
 if(!block->base) {
  block->linear = false;
  block->base = malloc(bytes);
 }
 return block->base != NULL;
}

BB_MENU_CODE static void block_give(session_block *block)
{
 if(block->linear)
  linearFree(block->base);
 else
  free(block->base);
 block->base = NULL;
}

BB_MENU_CODE static void block_report(const session_block *block, const bb_gb_mem_stats *st)
{
 log_printf("gb: arena %s %zu bytes, peak %zu, largest request %zu, %zu requests, %zu bytes in %zu blocks left, %u handles closed by the host\n",
            block->linear ? "linear" : "heap", st->arena, st->peak, st->largest, st->requests, st->used, st->blocks_left, st->handles_closed);
 if(st->failed)
  log_printf("gb: session ended: %s (request %zu bytes with %zu in use)\n", st->reason ? st->reason : "?", st->failed_request, st->failed_used);
}

/* Dev remote, per load (reset for every player launch): `arena_extra=<MiB>` asks for more than the cartridge needs, so a
 * refused launch can be seen on a console that has the room (the refusal path, its message and its remote answer). */
static size_t remote_arena_extra BB_LATE_BSS;
BB_MENU_CODE static bool dev_option(const char *word)
{
 if(!word) {
  remote_arena_extra = 0;
  return true;
 }
 return bb_gb_arena_extra_option(word, &remote_arena_extra);
}

static bb_run_result run(const bb_launch *launch, char *error, size_t cap)
{
 size_t arena_bytes;
 session_block block;
 bool sized = bb_gb_arena_bytes(launch->path, &arena_bytes);
 if(launch->remote && remote_arena_extra) {
  log_printf("gb: remote arena_extra: asking for %zu bytes more\n", remote_arena_extra);
  arena_bytes += remote_arena_extra;
 } else if(!launch->remote)
  dev_option(NULL);
 /* The core first: without it nothing else is taken. */
 if(!bb_gb_blob_load(error, cap))
  return BB_RUN_FAILED;
 if(!sized || !block_take(&block, arena_bytes)) {
  bb_gb_blob_unload();
  snprintf(error, cap, "Could not fit the cartridge in memory.");
  return BB_RUN_FAILED;
 }

 bb_retro_desc desc = {
  .system = &bb_system_gb, .common_settings = true, .defer_skipped = true, .big_content_rules = true, .screen_size = 1,
  .keys = {
   [RETRO_DEVICE_ID_JOYPAD_A] = KEY_A, [RETRO_DEVICE_ID_JOYPAD_B] = KEY_B,
   [RETRO_DEVICE_ID_JOYPAD_START] = KEY_START, [RETRO_DEVICE_ID_JOYPAD_SELECT] = KEY_SELECT,
   [RETRO_DEVICE_ID_JOYPAD_UP] = KEY_UP | KEY_CPAD_UP,
   [RETRO_DEVICE_ID_JOYPAD_DOWN] = KEY_DOWN | KEY_CPAD_DOWN,
   [RETRO_DEVICE_ID_JOYPAD_LEFT] = KEY_LEFT | KEY_CPAD_LEFT,
   [RETRO_DEVICE_ID_JOYPAD_RIGHT] = KEY_RIGHT | KEY_CPAD_RIGHT
  }
 };
 bb_retro_ctr_cheat_db("romfs:/cheats/gb.bbc");   /* keyed by the CRC-32 of the cartridge bytes */
 bb_gb_retro_config(&desc, &bb_retro_gb);
 desc.system_dir = BBP_GB_SYSTEM_DIR;   /* holds palettes/default.pal for the Gray look */
 bb_gb_retro_gray_file(desc.system_dir);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 settings_open(NULL);
#else
 settings_open(launch->id.key);
#endif
 color_game = bb_gb_path_is_color(launch->path);   /* the file being run, whatever the library says */
 bb_gb_retro_palette(&desc, color_game ? 0 : (unsigned)profile.value[SETTING_PALETTE]);
 running = true;
 /* The runner allocates rewind history from the heap after the core's own arena has been acquired. */
 bb_retro_speed speed = {.fast_forward = true, .fps_row = SETTING_FPS,
  .rewind_bytes = setting_value(SETTING_REWIND) ? (g_new3ds ? BB_GB_REWIND_BYTES : BB_GB_OLD_REWIND_BYTES) : 0};
 bb_retro_ctr_speed(&speed);
 /* The runner records the full-content CRC of the bytes it runs in this copy of the launch. */
 /* On this frame, which lasts the whole session (the runner and bb_gb_retro_session drop their pointers before run
  * returns): not in the late zeroed state, which has about 3 KiB for every Game Boy file. */
 bb_launch session;
 bb_entry entry;
 session = *launch;
 /* The entry carries the library's key (play history, which the runner reads from it) and the title the pause
  * card shows and Home records: the name of the file that actually runs, never a title Home remembered for
  * an earlier file at that path; the launch's own key then becomes the save family (gb_retro.c). */
 memset(&entry, 0, sizeof(entry));
 snprintf(entry.key, sizeof(entry.key), "%s", launch->id.key);
 if(bb_gb_zip_path(launch->path))bb_cart_list_key(&entry,launch->path,"GB-LIST-%016llX");
 if(launch->path && launch->path[0])
  bb_gb_title_from_path(launch->path, entry.title, sizeof(entry.title));
 else
  snprintf(entry.title, sizeof(entry.title), "%s", launch->id.key);
 session.entry = &entry;
 bb_gb_retro_session(&session);
 bb_gb_stamp before;
 bool stamped = bb_gb_stamp_read(launch->path, &before);   /* before the runner reads the file */
 /* From here until the runner has closed the core (its statics' destructors included), everything the core allocates
  * comes from this block; after a failure the whole block goes back in one step (gb_mem.h).
  * Ordering for any other per-game block (the rewind history, BB_GB_REWIND_BYTES in gb_cart.h): the arena is taken FIRST
  * (above, linear memory), the other block after it and from the heap, and a failure there turns that feature off, never
  * the game; it is given back before the arena. The arena's bound does not include it. */
 bb_gb_mem_open(block.base, arena_bytes);
#ifdef BB_GB_LAYER3D
 bb_retro_ctr_stereo(&bb_gb_stereo_ops);
#endif
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 const bb_retro_progress progress={.resolve=resolve_progress};
 bb_run_result result=bb_retro_ctr_run_progress(&session,&desc,&progress,error,cap,NULL,0);
#else
 bb_run_result result = bb_retro_ctr_run(&session, &desc, error, cap);
#endif
#ifdef BB_GB_LAYER3D
 bb_retro_ctr_stereo(NULL);
#endif
 bb_gb_mem_stats st;
 bb_gb_mem_close(&st);   /* closes what the core left open while the block still exists */
 block_report(&block, &st);
 block_give(&block);
 running = false;
 bb_gb_retro_session(NULL);
 bb_retro_ctr_speed(NULL);
 bb_gb_blob_unload();   /* the runner has closed the core; the session's release zeroes the image */
 if(stamped && !strncmp(session.id.key, "GB3-", 4))
  bb_gb_home_remember(launch->path, &before, launch->id.key, session.id.key, session.id.crc);   /* hashed already */
 return result;
}

/* Home's Continue lookup. A game's state lives under its save family (gb_cart.c: a digest of the whole file),
 * which the library's sampled key cannot name. The answer is remembered with the file's size, time and listing key
 * (gb_cart.c), so only the first lookup after a start reads the whole cartridge (in chunks, on the worker). It is a
 * hint: whatever Home offers, the launch hashes the bytes it runs and opens only that family's files. */
static bool continue_preview(const char *path, uint32_t *saved, bool (*cancel)(void *), void *arg)
{
 bb_content_id id = {0};
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 char sampled[BB_KEY_LEN],folder[512];
 bb_gb_caption caption;
 if(!bb_gb_home_keys(path,id.key,&id.crc,sampled,&caption,cancel,arg))return false;
 bbp_route_result route=progress_route(folder,sizeof folder,id.key,sampled,NULL,"",&caption,false,false);
 if(route==BBP_ROUTE_BLOCKED)return false;
 if(route==BBP_ROUTE_NEW)return bb_save_continue_read_at(&bb_system_gb,&id,folder,saved,cancel,arg);
#else
 if(!bb_gb_home_key(path, id.key, &id.crc, cancel, arg))
  return false;
#endif
 return bb_save_continue_read(&bb_system_gb, &id, saved, cancel, arg);
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
BB_MENU_CODE static bool import_header(const char *path,unsigned char *header)
{
 bb_gb_member member;
 bb_gb_digest digest;
 if(!bb_gb_zip_read(path,&member,NULL,0,&digest,NULL,NULL))return false;
 memcpy(header,member.head,BB_GB_HEADER_SIZE);
 return true;
}
#endif

static const bb_shell_ops shell = {.continue_path = continue_preview,
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 .settings_route = settings_route,
 .has_legacy = has_legacy,
 .plan_scope = plan_scope,
 .plan_path = plan_path,
 .move_path = move_path,
 .earlier_saves = earlier_saves,
 .slot_after_open = true,
 .slot_shared_ports = bb_no_shared_ports, .slot_cart_header = import_header,
#endif
};

/* The shell asks for the reason when a file with a Game Boy name does not start (Game Boy builds, BB_REFUSAL_REASONS). */
BB_MENU_CODE const char *bb_launch_refusal(const char *path)
{
 return bb_gb_refusal(path);
}

/* The runner asks after the load and after every frame (a weak hook of retro_ctr.c). */
BB_MENU_CODE bool bb_core_memory_failed(void)
{
 return bb_gb_mem_failed();
}

BB_MENU_CODE bool bb_core_cheat_code_valid(const char *code)
{
#ifdef BB_MULTIPLE_LOADABLE_CORES
 if(bb_session_system() != &bb_system_gb)
  return true;
#endif
 return gambatte_cheat_code_valid(code);
}

/* The runner asks after it applies cheats (a weak hook of retro_ctr.c): the ones the core's arena refused stay off. */
BB_MENU_CODE uint32_t bb_core_cheats_refused(void)
{
 return bb_gb_mem_take_refused_cheats();
}

static const bb_dev_ops dev = {.state = bb_retro_ctr_state, .key = bb_retro_ctr_key, .option = dev_option};

/* Fast forward and Rewind in the pause card, as in GBA's: the row shows the game's hotkey; Fast forward starts when the
 * card closes, Rewind goes back about three seconds. */
static const char *ff_value(void) {return bb_pause_hotkey(0);}
static bool ff_change(int direction) {(void)direction; bb_speed_ff_next(); return true;}
static const char *rewind_value(void) {return bb_pause_hotkey(1);}
static bool rewind_change(int direction)
{
 (void)direction;
 int state = bb_retro_ctr_rewind_state();
 if(state == BB_RETRO_REWIND_OFF) {
  bb_pause_notice("Rewind is off for this game. Turn it on in Settings.");
  return false;
 }
 if(state == BB_RETRO_REWIND_MEMORY) {
  bb_pause_notice(UI_REWIND_NO_MEMORY);
  return false;
 }
 int steps = bb_speed_back();
 if(steps > 0)
  return true;
 if(steps == BB_SPEED_BACK_REFUSED)
  return false;   /* the card's own notice is up */
 if(!steps) {
  bb_pause_notice("Nothing to rewind yet. Play a little first.");
  return false;
 }
 if(steps == BB_SPEED_RESTART) {
  bb_pause_notice(bb_retro_ctr_finish_failed_rewind() ? UI_REWIND_RESTARTED
                                                 : UI_REWIND_RESTART_TO_CONTINUE);
  return true;
 }
 bb_pause_notice(UI_REWIND_GOES_ON);
 return true;
}
static const bb_pause_row pause_rows[] = {
 {.label = "Fast forward", .value = ff_value, .activate = ff_change, .icon = UI_ICON_FF, .tone = UI_TONE_BLUE},
 {.label = "Rewind", .value = rewind_value, .activate = rewind_change,
  .icon = UI_ICON_REWIND, .tone = UI_TONE_BLUE}
};

/* The executable budget is the core image's room (core.mk gb_CORE_LOADABLE_KIB, loadable.h). */
_Static_assert(BB_GB_LOADABLE_KIB == 512, "the Game Boy exec budget below must equal gb_CORE_LOADABLE_KIB");

/* The cardboard box on the shelf (bb_packages.h). */
static const bb_package package = BB_PACKAGE_GB_CARTON;

/* Only the original Game Boy has a game-logo tree. */
BB_MENU_CODE static bool spine_art_eligible(const char *path)
{
 const char *ext = strrchr(path, '.');
 return ext && !strcasecmp(ext, ".gb") && !bb_gb_path_is_color(path);
}
static const bb_spine_art spine_art BB_MENU_TEXT_CONST = { .eligible = spine_art_eligible };

static BB_MENU_CODE bool settings_profile(bb_profile *held,bool system)
{
 if(!bb_profile_select(&profile,held,system))return false;
 if(!system)bb_gb_retro_apply(color_game,(unsigned)profile.value[SETTING_PALETTE]);
 return true;
}
static BB_MENU_CODE int dim_preference(int command){return bb_profile_dim(&profile,command);}
const bb_system_t bb_system_gb = {
 .abi = BB_SYSTEM_ABI, .id = "gb",
 /* Working display names for the opt-in build. */
 .name = "Game Boy / Color" GB_BETA, .short_name = "GB / GBC",
 .release_year = 1989, .release_month = 4, .models = GB_MODELS,
 .link = BB_LINK_STATIC, .stereo = GB_STEREO, .stereo_available = GB_STEREO_AVAILABLE,
 .extensions = extensions, .folder_hints = hints, .probe_bytes = BB_GB_HEADER_SIZE,
 .probe = bb_gb_probe, .identify = bb_gb_identify, .run = run,
 .settings_profile=settings_profile,.dim_preference=dim_preference,.settings=settings, .nsettings = SETTING_COUNT-1, .settings_open = settings_open,
 .setting_value = setting_value, .setting_change = setting_change,
 .setting_clear = setting_clear, .setting_source = setting_source,
 .controls = true, .fast_forward = true, .rewind = true, .cheats = &bb_retro_ctr_cheats, .dev = &dev,
 .pause_rows = pause_rows, .npause_rows = sizeof(pause_rows) / sizeof(pause_rows[0]),
 .save = &bb_retro_ctr_save_ops, .shell = &shell,
 /* Multiple cover databases follow the order of the cartridge extensions. */
 .cover_candidates = gb_boxart_candidates,
 .cover_db = "Nintendo - Game Boy|Nintendo - Game Boy Color", .spine_art = &spine_art, .package = &package,
 /* The arena's first BB_GB_LOADABLE_KIB: the core's image and its statics (core.mk, gb_blob.c). */
 .arena_start = ndrc_bss, .arena_end = ndrc_bss + BB_GB_LOADABLE_CLAIM_KIB * 1024u,
 /* Shared runner overhead. The cartridge arena is sized and acquired separately. */
 .budget = {{.heap_kib = 1024, .linear_kib = 512, .exec_kib = BB_GB_LOADABLE_CLAIM_KIB},
            {.heap_kib = 1024, .linear_kib = 512, .exec_kib = BB_GB_LOADABLE_CLAIM_KIB}}
};
