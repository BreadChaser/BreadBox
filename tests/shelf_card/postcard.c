/* Drive the production card input and inventory scheduler with a worker that
 * publishes only when the fixture asks it to. */
#include <assert.h>
#include <stdio.h>
#include <pthread.h>
#include <sched.h>
#include <stdatomic.h>
#include "bb_slot_ui.h"
#include "../../app/services/bb_move_internal.h"
#include <stdlib.h>
#include <string.h>
#include "bb_card_postcards.h"
#include "bb_progress_owner.h"
#include "question_text.h"
#include "postcard_picker_overlay.h"
#include "shelf.h"
#include "shelf_card_selection.h"

#define BB_MENU_CODE
#define SYSCLOCK_ARM11 1000u
static bb_postcard_inventory *shelf_read;
static pc_view *deferred_close;
static bb_postcard_launch *requested;
static void (*worker)(void *);
static void *work;
static uint64_t now;
static bool busy, empty;
static unsigned scans, boards, reads, shortcuts;
static pthread_t menu, scan_thread;
static _Thread_local bool (*cancel_read)(void *);
static _Thread_local void *cancel_arg;
static atomic_bool in_owner;
static bool overlap, pause_listing, started;
static atomic_bool exited;
static unsigned slots_opened, earlier_opened, launches;
static unsigned waits;
static bool owner_job_each, owner_job_read_only;
static unsigned owner_job_mode;
static bbp_owner_job owner_job;
static void *owner_job_context;
bool bbp_publish_game_folder(char *out, size_t cap, const bbp_folder_owner *spec) { (void)out; (void)cap; (void)spec; return false; }
bbm_result bbm_move_cartridge(char *out, size_t cap, bbp_folder_owner *spec, const bbm_game *game, void *ctx) { (void)out; (void)cap; (void)spec; (void)game; (void)ctx; return BBM_FAILED; }

void mod_postcard_inventory_read(void *);
void bb_card_postcards_clear(void){free(requested);requested=NULL;}
static bool overlay_available=true;
bool bb_menu_overlay_available(void){return overlay_available;}
static bool picker_open;
static uint64_t svcGetSystemTick(void){return now;}
static bool bb_index_defer_low(void (*fn)(void *),void *arg)
{
 assert(!worker);
 worker=fn;work=arg;
 return true;
}
static void read_cancel(bool (*fn)(void *),void *arg){cancel_read=fn;cancel_arg=arg;}
static void finish_read(void)
{
 assert(worker);
 worker(work);worker=NULL;
}
#include "../../modules/resident/parts/23_postcard_inventory.h"
#include "../../modules/resident/parts/23_postcard_inventory_runtime.inc"
static const bb_postcard_inventory_api *inventory_api(void){return &postcard_inventory_api;}
void bb_card_postcards_leave(void){inventory_api()->leave(&shelf_read);}
static void dispose_board(void){assert(!deferred_close);}
static const char xenodisc[]="sdmc:/roms/Xenogears (USA) (Disc 1).cue";
static int grouped_owner(const char *path){assert(!strcmp(path,xenodisc));return 0;}
static bool grouped_key(const char *path,char *out,size_t cap,const char *key,unsigned seen[2])
{
 assert(!key && !seen);
 assert(!strcmp(path,xenodisc) && !busy);
 snprintf(out,cap,"Xenogears _USA_ _Disc 1_");
 return true;
}
static bool grouped_preview(const char *base,int card,char *path,size_t cap,
 struct bb_slot_info *info,struct bb_numbered_state_token *token,uint16_t *pixels)
{
 (void)base;(void)card;(void)path;(void)cap;(void)info;(void)token;(void)pixels;
 abort();
}
static safe_name_t grouped_file(const char *path,unsigned *copies)
{
 assert(strstr(path,"sdmc:/states/Xenogears _USA_ _Disc 1_.st")==path);
 *copies=1;
 return !strcmp(path+strlen(path)-4,".st1")?SAFE_NAME_PRESENT:SAFE_NAME_ABSENT;
}
static int peek(int (*earlier)(const char *),const char *path,
 int (*job)(const bbg_game *,const bbp_game *,void *),void *arg,bool read_only)
{
 if(!strcmp(path,xenodisc)){assert(earlier==grouped_owner);return busy?BBP_EARLIER_BUSY:earlier(path);}
 assert(earlier && job && arg && read_only && strstr(path,".gba"));
 scans++;
 return busy?BBP_EARLIER_BUSY:overlap?bbp_visit_owner(earlier,path,job,arg,read_only):0;
}
int bb_library_resolve(const bb_library_game *game,bb_catalog_item *item)
{
 assert(game);strcpy(item->path,game->system->shell->legacy_continue?xenodisc:"sdmc:/test.gba");return 0;
}
static const bbp_folder_owner fixture_owner={.system_folder="GBA"};
static bool continue_preview(const char *path,uint32_t *saved,bool (*cancel)(void *),void *arg);
static int earlier(const char *path)
{
 assert(!strcmp(path,"sdmc:/test.gba"));
 return bbp_earlier_saves(&fixture_owner);
}
static const bb_shell_ops shell={.earlier_saves=earlier,.continue_path=continue_preview};
static const bb_system_t game_system;
static bool identify(const char *p,const bb_entry *entry,bb_content_id *id,char *error,size_t cap)
{
 (void)p;(void)entry;(void)error;(void)cap;strcpy(id->key,"game");return true;
}
static const bb_save_ops save_ops={0};
static const bb_system_t game_system={.id="gba",.shell=&shell,.identify=identify,.save=&save_ops};
int bbp_path(char *out,size_t cap,bbp_kind kind,const bbp_game *game,unsigned n,const char *suffix)
{
 assert(kind==BBP_STATE_BASE && !n && !suffix);
 return snprintf(out,cap,"sdmc:/states/%s",game->key);
}
static int unused_path(char *out,size_t cap,const char *base,unsigned slot,const char *suffix)
{(void)out;(void)cap;(void)base;(void)slot;(void)suffix;assert(0);return -1;}
static void wait_for_cancel(void)
{
 assert(cancel_read && !pthread_equal(menu,pthread_self()));
 atomic_store(&in_owner,true);
 while(!cancel_read(cancel_arg))sched_yield();
}
static bool read_slots(const char *folder,bb_slot_manifest *m)
{
 assert(!strcmp(folder,"sdmc:/test-owner"));
 *m=(bb_slot_manifest){0};
 m->slot[0].generation=BBP_INITIAL_GENERATION;
 return true;
}
static int playthrough_path(char *out,size_t cap,bbp_kind kind,const bbp_playthrough *slot,unsigned n,const char *suffix)
{
 return bbp_path(out,cap,kind,slot->game,n,suffix);
}
static bool list(const char *base,uint32_t *present,uint32_t *recovery)
{
 assert(!strcmp(base,"sdmc:/states/game"));
 reads++;*present=empty?0:1u<<1;*recovery=0;
 if(pause_listing)wait_for_cancel();  /* The directory gave us a partial list. */
 return true;
}
static int resolve_inventory(const void *game,bb_catalog_item *item)
{return bb_library_resolve(game,item);}
static const bb_postcard_inventory_io inventory_io={
 .allocate=calloc,.release=free,.defer=bb_index_defer_low,.resolve=resolve_inventory,
 .format=snprintf,.peek=peek,.clock=svcGetSystemTick,.retry_delay=SYSCLOCK_ARM11/2,
 .path=bbp_path,.list=list,.candidates=grouped_file,.state_path=unused_path,.read_cancel=read_cancel,
 .slots=read_slots,.playthrough_path=playthrough_path,
};
static int offers;
static unsigned older_overlay_calls;
static int dummy_older_pick(const hist_entry_t *points,int count,hist_preview picture)
{(void)points;(void)count;(void)picture;return 0;}
int history_older(const char *group,const char *path,hist_entry_t *out,int limit,hist_probe probe)
{
 (void)group;(void)path;(void)out;(void)probe;
 assert(limit==1);
 return offers;
}
static bool run_picker(bb_postcard_picker_args *args,unsigned *result)
{
 if(args->older){older_overlay_calls++;assert(offers && !args->inventory && args->older->pick);*result=1;return false;}
 assert(args->inventory->present==2 && args->requested);
 boards++;*result=1;
 return true;
}

typedef enum { OWNER_SETTLED, OWNER_ABSENT, OWNER_HOLD, OWNER_HOLD_NAME_USED, OWNER_BLOCKED } owner_kind;
bool aptMainLoop(void) { return true; }
static void svcSleepThread(uint64_t ns)
{
 (void)ns;
 if(started) {
  assert(!pthread_join(scan_thread,NULL));
  started=false;
 }
}
static bool bbp_route_spec(bbg_game *g,const bbp_folder_owner *owner,const char *folder)
{
 assert(owner==&fixture_owner && folder);
 *g=(bbg_game){0};strcpy(g->owner,"test-owner");return true;
}
static uint32_t lease;
static unsigned owner_id_drops;
uint32_t bbg_lease_take(const char *o){assert(!lease && !strcmp(o,"test-owner"));return lease=1;}
void bbg_lease_drop(const char *o,uint32_t l){assert(lease==l && l && !strcmp(o,"test-owner"));lease=0;}
__attribute__((weak)) void bbg_owner_id_drop(void){owner_id_drops++;}
bool bbg_owner_id_peek_enter(void){return false;}
void bbg_owner_id_peek_leave(bool entered){(void)entered;}
static bool bbg_names_held(void){return false;}
static bool bb_index_cancelled(void){return false;}
unsigned bb_later_epoch(void){return 0;}
bool bb_later_continue_idle(void){return true;}
void safe_set_read_cancel(bool (*fn)(void *),void *arg){read_cancel(fn,arg);}
unsigned bb_continue_slot_seen(bool reset){(void)reset;return 1;}
unsigned bb_continue_used_seen(void){return 1;}
static bool continue_preview(const char *path,uint32_t *saved,bool (*cancel)(void *),void *arg)
{
 assert(!strcmp(path,"sdmc:/test.gba") && saved);
 uint32_t l=bbg_lease_take("test-owner");
 wait_for_cancel();
 assert(cancel(arg));
 bbg_lease_drop("test-owner",l);
 return false;
}
static owner_kind owner_state(char *out,size_t cap,const bbp_folder_owner *owner,bbg_game *g,uint32_t l,bool settle,bool visiting,bbm_folder_probe *probe)
{
 assert(!probe && l==lease && owner==&fixture_owner && !strcmp(g->owner,"test-owner"));
 assert(settle==!!pthread_equal(menu,pthread_self()) && visiting==!!owner_job);
 if(!settle && !pause_listing) {
  wait_for_cancel();
  return OWNER_BLOCKED;
 }
 snprintf(out,cap,"sdmc:/test-owner");
 return OWNER_SETTLED;
}
bool bbp_launch_armed(void) __attribute__((weak));
const char *bbp_launch_end(void) __attribute__((weak));
bool bbp_launch_skips_look(const bbp_folder_owner *) __attribute__((weak));
bbp_legacy_result bbp_legacy_saves(const bbp_game *g,size_t cards){(void)g;(void)cards;assert(0);return BBP_LEGACY_CLEAR;}
bool bbp_slot_game(const bbp_folder_owner *owner,const char *folder,bbp_game *out)
{
 assert(owner==&fixture_owner && !strcmp(folder,"sdmc:/test-owner"));
 *out=(bbp_game){.key="game",.progress_dir=folder};
 return true;
}
static int pick_and_restore(const bbg_game *g,bbm_pick_reason reason)
{
 assert(pthread_equal(menu,pthread_self()) && exited && !shelf_read);
 assert(reason==BBM_PICK_OPTIONS && !strcmp(g->owner,"test-owner"));
 earlier_opened++;
 return 0;
}

typedef struct {const shelf_box *b; void (*draw_top)(void *);} shortcut_call;
static void draw_top(void *arg){assert(!arg);}
#define bb_loading_active() false
#define bb_loading_tick(c) ((void)0)
#define bb_loading_visible() false
void ui_menu_read_frame(const char *title,void (*draw)(void *),void *arg)
{
 assert(pthread_equal(menu,pthread_self()) && draw==draw_top && !arg);
 if(overlap){assert(title);waits++;return;}
 assert(!strcmp(title,"Home Menu shortcut") && !reads);
 reads++;
}
bool bb_session_active(void){return false;}
bool aptShouldClose(void){return false;}
static void shortcut_editor(const bb_system_t *s,const char *path,const char *key,const char *title,
 void (*draw)(void *),void *arg)
{
 assert(s==&game_system && !strcmp(path,"sdmc:/test.gba") && !strcmp(key,"game") && !strcmp(title,"Game"));
 assert(draw==draw_top && !arg && reads==1);
 shortcuts++;
}
static shelf_card_selection shelf_slots;
unsigned shelf_card_slot(void){return shelf_card_launch_slot(&shelf_slots);}
static int show_slots(const bbg_game *owner,const bbp_game *game,void *ctx)
{
 assert(pthread_equal(menu,pthread_self()) && exited && !shelf_read);
 assert(!strcmp(owner->owner,"test-owner") && !strcmp(game->progress_dir,"sdmc:/test-owner"));
 assert(*(const bool *)ctx==false);
 slots_opened++;
 return 1;
}
bb_slot_ui_result bb_slot_ui_open_game(const char *id,const char *path,const char *key,const char *title,
 int active,bool import,int (*owner_read)(const char *),void (*draw)(void *))
{
 assert(!strcmp(id,"gba") && !strcmp(key,"game") && !strcmp(title,"Game") && !active && draw==draw_top);
 assert(bbp_visit_owner(owner_read,path,show_slots,&import,false)==1);
 return BB_SLOT_UI_UNCHANGED;
}
typedef struct {const bb_system_t *system;const bb_catalog_item *item;void (*draw_top)(void *);} options_call;
void bb_settings_game(const bb_system_t *system,const char *path,const char *key,const char *title,
 void (*draw)(void *),void *arg)
{
 assert(system==&game_system && key && title && draw==draw_top && !arg);
 assert(system->shell->earlier_saves(path)==0);
}
static shelf_box test_game;
static shelf_view view;
static const shelf_box *chosen_box(void){return &test_game;}
const shelf_box *shelf_pulled_box(const shelf_view *v){assert(v==&view);return &test_game;}
bool theme_is_room(void){return true;}
static const bb_system_t *launched_sys;
static char launched_path[512];
static struct {bool launched_here;} visit;
static const char *launch_why;
bool bb_library_launch(const bb_library_game *game,char *path,size_t cap,const char **why,int *row)
{
 assert(game==&test_game && exited && !shelf_read && !requested && !lease && !owner_job);
 assert(why && pthread_equal(menu,pthread_self()));
 snprintf(path,cap,"sdmc:/test.gba");
 *row=0;
 launches++;
 return true;
}
bool bb_library_item(const bb_system_t *system,int row,bb_catalog_item *item)
{
 assert(system==&game_system && !row);
 strcpy(item->path,"sdmc:/test.gba");return true;
}
#pragma GCC diagnostic push
#pragma GCC diagnostic ignored "-Waddress"
#include "picker-controller.inc"
#pragma GCC diagnostic pop

static void *read_in_thread(void *arg)
{
 (void)arg;
 finish_read();
 exited=true;
 return NULL;
}
static void begin_overlap(bool listing)
{
 pause_listing=listing;
 exited=false;
 atomic_store(&in_owner,false);
 bool open=false;
 assert(!bb_card_postcards_step(&test_game,1,&open) && worker);
 assert(!pthread_create(&scan_thread,NULL,read_in_thread,NULL));
 started=true;
 while(!atomic_load(&in_owner))sched_yield();
}
static void owner_handoffs(const bb_library_game *game)
{
 overlap=true;
 test_game=*game;
 begin_overlap(false);
 shelf_card_open_slots(game,false,draw_top);
 assert(slots_opened==1 && earlier_opened==0 && waits==1);

 begin_overlap(false);
 bb_catalog_item item={.path="sdmc:/test.gba",.key="game",.title="Game"};
 options_call options={&game_system,&item,draw_top};
 options_open(&options);
 assert(earlier_opened==1 && waits==2);

 begin_overlap(false);
 char path[256];
 assert(launch(path,sizeof(path)) && !strcmp(path,"sdmc:/test.gba"));
 assert(launches==1 && waits==3 && !requested);

 begin_overlap(true);
 assert(!inventory_api()->leave(&shelf_read));
 svcSleepThread(0);
 assert(shelf_read && !*bb_card_postcards_value(game,1));
 assert(inventory_api()->leave(&shelf_read) && !shelf_read);

 /* A queued scan must not block the menu behind another job. */
 bool open=false;
 assert(!bb_card_postcards_step(game,1,&open) && worker);
 bb_card_postcards_drain("Save slots",draw_top);
 assert(!shelf_read && worker && waits==3);
 finish_read();
 assert(!owner_job && !lease);

 /* The Continue lookup for the pills also holds a cartridge's game lease. */
 atomic_store(&in_owner,false);
 exited=false;
 assert(!bb_save_slots_active(&game_system,"sdmc:/test.gba","gba:game",NULL) && worker);
 assert(!pthread_create(&scan_thread,NULL,read_in_thread,NULL));
 started=true;
 while(!atomic_load(&in_owner))sched_yield();
 shelf_card_open_slots(game,false,draw_top);
 assert(slots_opened==2 && waits==4 && !lease && !owner_job);
 /* The canceled look was never displayed and the next frame can retry it. */
 assert(!bb_save_slots_active(&game_system,"sdmc:/test.gba","gba:game",NULL) && worker);
 bb_card_postcards_drain("Save slots",draw_top);
 assert(waits==4);
 finish_read();
 /* bb_save_slots_forget and game switches in bb_save_slots_active drop the cached game.id. */
 unsigned drops_before=owner_id_drops;
 bb_save_slots_forget();
 assert(owner_id_drops>drops_before);
 drops_before=owner_id_drops;
 assert(!bb_save_slots_active(&game_system,"sdmc:/other.gba","gba:other",NULL));
 assert(owner_id_drops>drops_before);
 bb_card_postcards_drain("Save slots",draw_top);
 finish_read();
}

int main(void)
{
 menu=pthread_self();
 hist_entry_t point={0};
 assert(!history_choose("game","game.sta",".sta",NULL,NULL,&point) && !older_overlay_calls);
 offers=1;
 /* Availability probe (pick=NULL) does not open the postcard_picker overlay. */
 assert(history_choose("game","game.sta",".sta",NULL,NULL,&point) && !older_overlay_calls);
 /* Quarantined/unavailable overlays keep the exact fallback (no Earlier saves). */
 overlay_available=false;
 assert(!history_choose("game","game.sta",".sta",NULL,NULL,&point) && !older_overlay_calls);
 overlay_available=true;
 /* Opening the picker (pick!=NULL) still falls back cleanly when the overlay fails to load. */
 assert(!history_choose("game","game.sta",".sta",NULL,dummy_older_pick,&point) && older_overlay_calls==1);
 const bb_library_game game={.system=&game_system,.key="game",.title="Game"};
 bool open=false;
 assert(bb_card_postcards_step(&game,0,&open)==0 && worker);
 int row=R15_GC_ROW_CONTINUE;
 u32 keys=KEY_DDOWN,held=0;
 assert(shelf_game_card_step(&row,&keys,&held,true,R15_GC_ROWS_MAX)==1 && row==R15_GC_ROW_POSTCARD);
 keys=KEY_A;
 open=shelf_game_card_step(&row,&keys,&held,true,R15_GC_ROWS_MAX)==7;
 assert(open && !keys && !*bb_card_postcards_value(&game,0));
 assert(bb_card_postcards_step(&game,0,&open)==0 && open && boards==0);
 finish_read();
 assert(bb_card_postcards_step(&game,0,&open)==3 && !open && boards==1 && reads==1);
 bb_card_postcards_leave();

 busy=true;scans=0;
 for(unsigned i=0;i<=BB_POSTCARD_BUSY_RETRIES;i++){
  assert(bb_card_postcards_step(&game,0,&open)==0 && worker);
  finish_read();now+=SYSCLOCK_ARM11;
 }
 open=true;
 assert(bb_card_postcards_step(&game,0,&open)==0 && !worker && scans==4 && !open);
 assert(!*bb_card_postcards_value(&game,0) && boards==1);
 busy=false;empty=true;
 assert(bb_card_postcards_step(&game,1,&open)==0 && worker);
 finish_read();
 assert(!strcmp(bb_card_postcards_value(&game,1),"None"));
 open=true;
 assert(bb_card_postcards_step(&game,1,&open)==0 && !open && boards==1);
 bb_card_postcards_leave();

 reads=0;
 row=R15_GC_ROW_SHORTCUT;keys=KEY_A;
 assert(shelf_game_card_step(&row,&keys,&held,true,R15_GC_ROWS_MAX)==6);
 shortcut_call shortcut={&game,draw_top};
 shortcut_open(&shortcut);
 assert(shortcuts==1);
 empty=false;
 owner_handoffs(&game);
 bb_card_postcards_leave();
 overlap=false;
 const bb_legacy_continue_ops legacy={.card_earlier=grouped_owner,.card_lookup=grouped_key,.postcard_preview=grouped_preview};
 const bb_shell_ops ps_shell={.earlier_saves=earlier,.legacy_continue=&legacy};
 const bb_system_t ps={.id="ps1",.shell=&ps_shell};
 const bb_library_game xeno={.system=&ps,.key="ps1:Xenogears (USA) (Disc 1)",.title="Xenogears"};
 unsigned before=boards;
 busy=true;
 open=true;
 assert(!bb_card_postcards_step(&xeno,0,&open) && worker);
 finish_read();
 assert(!bb_card_postcards_step(&xeno,0,&open) && before==boards);
 busy=false;now+=SYSCLOCK_ARM11;open=true;
 assert(!bb_card_postcards_step(&xeno,0,&open) && worker);
 finish_read();
 assert(bb_card_postcards_step(&xeno,0,&open)==3 && boards==before+1 && !open);
 bb_card_postcards_leave();
 puts("Shelf postcard input, retries, ownership handoffs and canceled inventory PASS");
}
