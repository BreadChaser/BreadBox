/* The shelf runs the same board as Pause, using only published save files. */
#include "bb_loading.h"
#include "bb_card_postcards.h"
#include "ui.h"
#include "app_input.h"
#include "bb_index.h"
#include "bb_paths.h"
#include "bb_registry.h"
#include "cold_code.h"
#include "devtools.h"
#include "page_turn.h"
#include "r15_screens.h"
#include "bb_state_disk.h"
#include "postcard_picker_overlay.h"
#include <unistd.h>
#include "library_model.h"
#include "postcard_fill.h"
#include "postcard_files.h"
#include "postcards.h"
#include "library.h"
#include "safefile.h"
#include "resident_module.h"
#include "ui_pause.h"
#include "ui_words.h"
#include "ui_motion.h"
#ifdef __3DS__
#include "ingame_image.h"
#endif
#include <errno.h>
#include <stdlib.h>
#include <sys/stat.h>

#if BB_PROGRESS_PATHS
#include "bb_progress_owner.h"
#endif
#if R15_SAVE_SLOTS
#include "bb_slot_store.h"
#endif

BB_MENU_OBJECT;

static bb_postcard_inventory *shelf_read;
static pc_view *deferred_close;
static bb_postcard_launch *requested;
static const bb_postcard_launch *initial;

const bb_postcard_launch *bb_card_postcards_request(const char *path)
{
 return requested && !strcmp(requested->path,path) ? requested : NULL;
}

void bb_card_postcards_scope(const bb_postcard_launch *pick) { initial=pick; }

const bb_postcard_launch *bb_card_postcards_initial(bool ps1)
{
 if(!initial || initial->ps1!=ps1)return NULL;
 const bb_postcard_launch *pick=initial;
 initial=NULL;
 return pick;
}

bool bb_card_postcards_match(const bb_postcard_launch *pick,const char *state)
{
#if R15_SAVE_SLOTS
 if(strcmp(pick->state,state)) {
  /* The PS1 launch can move the 0.9.5 files to Slot 1. The caller still
   * checks the exact postcard number and the content token at that path. */
  if(!pick->loose_upgrade || !bbp_new_state_base(state))return false;
  const char *leaf=strrchr(state,'/');
  const char slot[]="/Slot 1";
  if(!leaf || leaf-state<(int)sizeof(slot)-1 || memcmp(leaf-(sizeof(slot)-1),slot,sizeof(slot)-1))return false;
 }
 if(!pick->folder[0])return true;
 unsigned number;
 uint32_t generation;
 /* The startup owner route rejects an unbound managed slot. For an implicit
  * slot the binding accessor supplies Slot 1 and its first generation. */
 bbp_bound_playthrough(pick->folder,&number,&generation);
 return number==pick->number && generation==pick->generation;
#else
 return !strcmp(pick->state,state);
#endif
}

static bool reading_initial;

bool bb_card_postcards_reading(void) { return reading_initial; }

bool bb_card_postcards_start(const char *base,bool *restored)
{
 const bb_postcard_launch *pick=bb_card_postcards_initial(false);
 if(!pick)return false;
 char path[512];
 int target=bb_slot_file(pick->card);
 int n=target>=0 ? bbp_shared_state_path(path,sizeof(path),base,(unsigned)target,"") : -1;
 bool match=n>=0 && n<(int)sizeof(path) && bb_card_postcards_match(pick,path);
 reading_initial=true;
 *restored=match && bb_save_state_expected((unsigned)target,false,&pick->token.shared,NULL,NULL);
 reading_initial=false;
 if(!*restored)bb_save_refuse(UI_PC_LOAD_FAILED,NULL);
 return true;
}

void bb_card_postcards_handoff(const char *path)
{
 if(requested)snprintf(requested->path,sizeof(requested->path),"%s",path);
}

void bb_card_postcards_clear(void)
{
 initial=NULL;
 free(requested);
 requested=NULL;
}

static inline const bb_postcard_inventory_api *inventory_api(void)
{return bb_resident_exports_get()->postcard_inventory;}

static void dispose_board(void)
{
 if(!deferred_close || !aptMainLoop() || !gspHasGpuRight())return;
#ifdef __3DS__
 if(bb_ingame_image_acquire()) {
  pc_close(deferred_close);
  bb_ingame_image_release_ref();
 }
#else
 pc_close(deferred_close);
#endif
 free(deferred_close);
 deferred_close=NULL;
}

void bb_card_postcards_leave(void)
{
 dispose_board();
 if(shelf_read)inventory_api()->leave(&shelf_read);
}

/* The PS1 publisher can try again next frame while the worker unwinds. An open picker holds a finished
 * inventory (its own copy, no worker reading the list): that one stays. */
static bool picker_open;
bool bb_card_postcards_stop_ps1(void)
{
#if BB_PS1_FOLDERS
 if(!bb_save_slots_stop_look())return false;
#endif
 return !shelf_read || !shelf_read->pick.ps1 || picker_open || inventory_api()->leave(&shelf_read);
}

bool bb_card_postcards_ready(void)
{
 dispose_board();
 bool settled=!shelf_read || inventory_api()->leave(&shelf_read);
#if R15_SAVE_SLOTS
 if(!bb_save_slots_stop_look())return false;
#endif
 return settled;
}

/* Both shelf reads can use the game's owner or lease. Queued reads cancel
 * immediately. A running reader acknowledges after it has unwound. */
void bb_card_postcards_drain(const char *title,void (*top)(void *))
{
 if(bb_card_postcards_ready())return;
 if(aptMainLoop() && !bb_loading_active())ui_menu_read_frame(title,top,NULL);
 do {
  bb_loading_tick(false);
  svcSleepThread(1000000);
 } while(!bb_card_postcards_ready());
}

#if R15_SAVE_SLOTS
static bool file_absent(const char *path)
{
 struct stat st;
 return !safe_read_cancelled(NULL) && stat(path,&st)<0 && errno==ENOENT;
}
#endif

const char *bb_card_postcards_value(const bb_library_game *game,unsigned slot)
{
 if(!game || !shelf_read)return "";
 const bb_postcard_inventory *r=inventory_api()->result(shelf_read,game->system,game->key,slot);
 if(!r)return "";
 return r->present?">":"None";
}

static int resolve_inventory(const void *game,bb_catalog_item *item)
{return bb_library_resolve(game,item);}

static const bb_postcard_inventory_io inventory_io={
 .allocate=calloc,.release=free,.defer=bb_index_defer_low,.resolve=resolve_inventory,
 .read_cancel=safe_set_read_cancel,.format=snprintf,.candidates=safe_candidates,.state_path=bbp_shared_state_path,
 .clock=svcGetSystemTick,.retry_delay=SYSCLOCK_ARM11/2,.path=bbp_path,
 .list=postcard_scan_shared_slots,
#if R15_SAVE_SLOTS
 .peek=bbp_visit_owner,.slots=bbp_slot_peek,.playthrough_path=bbp_playthrough_path,.absent=file_absent,
#endif
};

static bool board_poll(u32 *edges)
{
 if(!aptMainLoop() || !gspHasGpuRight())return false;
 dev_tick_keys();
 input_poll();
 *edges=input_keys_down();
 return true;
}

static void board_present(pc_view *v,uint64_t elapsed_ticks)
{
 pc_tick(v,(float)elapsed_ticks/SYSCLOCK_ARM11);
 ui_pause_frame();
 ui_begin();
 ui_page_present(false,postcards_top,postcards_bottom,v);
}

static const bb_postcard_picker_imports picker_io={
 .allocate=malloc,.release=free,.linear_allocate=linearAlloc,.linear_release=linearFree,
 .open=fopen,.read=fread,.close=fclose,.seek=fseek,.tell=ftell,.format=snprintf,
 .candidates=safe_candidates,.candidate_path=safe_candidate_path,.state_path=bbp_shared_state_path,
 .stamp=bb_state_read_stamp,
 .fill_start=pc_fill_start,.fill_done=pc_fill_done,.fill_wait=pc_fill_wait,.fill_guard=pc_fill_guard,
 .fill_unguard=pc_fill_unguard,.board_open=pc_open,.board_close=pc_close,.picture=pc_picture,
 .bar=pc_bar_build,.bar_keys=pc_bar_keys,.input=pc_input,.poll=board_poll,
 .older_list=history_older,.keep=history_keep_current,
 .get_byte=fgetc,.read_error=ferror,
 .clock=svcGetSystemTick,.navigate=ui_page_navigate,.present=board_present,
};

static bool run_picker(bb_postcard_picker_args *args,unsigned *result)
{
#ifdef __3DS__
 if(!bb_ingame_image_acquire())return false;
#endif
 const bb_overlay_imports imports={BB_POSTCARD_PICKER_ABI,sizeof(picker_io),&picker_io};
 bool ok=bb_menu_overlay_call("postcard_picker",BB_POSTCARD_PICKER_TAG,&imports,args,result)==BB_OVERLAY_OK;
#ifdef __3DS__
 bb_ingame_image_release_ref();
#endif
 return ok;
}

/* No core or writer depends on the optional picker image. A missing or
 * quarantined image leaves Continue and Start over available. */
bool history_choose(const char *group,const char *path,const char *ext,
 hist_probe probe,hist_picker pick,hist_entry_t *out)
{
 if(!bb_menu_overlay_available())return false;
 if(!pick)return history_older(group,path,out,1,probe)>0;
 const bb_older_request older={group,path,ext,probe,pick,out};
 bb_postcard_picker_args args={.older=&older};
 unsigned result=0;
 return run_picker(&args,&result) && result;
}

/* The shelf already polled input. Keep a postcard press until this visit's scan answers. */
int bb_card_postcards_step(const bb_library_game *game,unsigned slot,bool *open)
{
 if(!game || !bb_menu_overlay_available())return 0;
 const bb_shell_ops *shell=game->system?game->system->shell:NULL;
 const bb_legacy_continue_ops *legacy=shell?shell->legacy_continue:NULL;
 /* This kind of system resolves a game through its published list rows on the worker: wait until that list is
  * final. The publisher stops a running inventory before it changes rows (bb_card_postcards_stop_ps1). */
 if(legacy && legacy->postcard_preview && shell->library_final && !shell->library_final())return 0;
 dispose_board();
 const bb_postcard_inventory *r=inventory_api()->update(&shelf_read,&inventory_io,game->system,game->key,slot,game);
 if(!*open || !r)return 0;
 *open=false;
 if(!r->present)return 0;
 bb_card_postcards_clear();
 bb_postcard_picker_args args={game,r,&requested,&deferred_close,NULL};
 unsigned result=0;
 picker_open=true;
 bool picked=run_picker(&args,&result) && result;
 picker_open=false;
 if(picked)return 3;
 bb_card_postcards_clear();
 return 2;
}

#include "backup_overlay.h"
static bool backup_poll(u32 *edges,u32 *held)
{
 if(!aptMainLoop() || !gspHasGpuRight() || dev_tick(true))return false;
 input_poll();
 *edges=input_keys_down();
 *held=input_keys_held();
 return true;
}

void backup_present(pc_view *v,void (*bottom)(void *))
{
 pc_tick(v,0);
 ui_pause_frame();
 ui_begin();
 ui_page_present(false,postcards_top,bottom,v);
}

backup_result backup_open(const backup_request *request)
{
 static const backup_io io BB_MENU_TEXT_CONST={
  .reader={history_older,history_game_saves,cards_list,free},.allocate=malloc,
  .open=fopen,.read=fread,.close=fclose,.seek=fseek,.get_byte=fgetc,.read_error=ferror,.format=snprintf,
  .age=history_age_text,.tag=history_ring_tag,.kind=history_card_kind,.why=history_ring_why,
  .init=pc_open,.finish=pc_close,.picture=pc_picture,.clear=pc_card_clear,.keys=pc_bar_keys,
  .baseline=ui_face_baseline,.text=ui_text_ex,.fit=ui_fit,.rect=ui_rect,.navigate=ui_page_navigate,.swap=ui_swap_keys,
  .poll=backup_poll,.touch=hidTouchRead,.present=backup_present,.paper=backup_paper
 };
 const bb_overlay_imports imports={BACKUP_ABI,sizeof(io),&io};
 unsigned result=BACKUP_UNAVAILABLE;
#ifdef __3DS__
 if(!bb_ingame_image_acquire())return BACKUP_UNAVAILABLE;
#endif
 if(bb_menu_overlay_call("backups",BACKUP_TAG,&imports,(void *)request,&result)!=BB_OVERLAY_OK)
  result=BACKUP_UNAVAILABLE;
#ifdef __3DS__
 bb_ingame_image_release_ref();
#endif
 return result;
}
