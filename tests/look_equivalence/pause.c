/* Production pause and postcard controllers, with the real save service. */
#define BB_PAUSE_EQ
#define video_present_vsync host_video_present_vsync
#define dev_tick host_dev_tick
#include "dialogs.c"
#undef video_present_vsync
#undef dev_tick
#include "drawn_row.inc"
#undef main
#include "postcards.h"
#include "bb_pause.h"
#include "bb_save.h"
#include "history.h"
#include "ui_trace_postcards.h"
#include "gba_settings.h"
#include "gba_speed.h"
#include <errno.h>
#include <pthread.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include "shelf.h"
#include "app_paths.h"
#define SNAPSHOT_SIZE (28 + 16 + sizeof(ram))
static unsigned char position=7,ram[128];
static bool fail_snapshot, allow_state_linear;
static bool check_snapshot_order;
static unsigned capture_phase;
static unsigned char picture_memory[BB_THUMB_BYTES] __attribute__((aligned(4)));
void *linearAlloc(size_t n){return fail_snapshot && n==SNAPSHOT_SIZE && !allow_state_linear?NULL:calloc(1,n);}
void linearFree(void *p){free(p);}
static bool kept_failure_notice(void)
{
 notice_scan scan;
 assert(notice_read(&scan, false));
 return scan.newest>=0 && !(scan.record.flags&NOTICE_DISMISSED);
}
static unsigned quit_on_frame, shelf_frames;
static bool stereo_presents;
bool gfxIs3D(void){return stereo_presents;}
static bool shown_postcard_failure;
static char import_notice[160], import_notice_next[160];
static u64 import_notice_until;
#define notice import_notice
#define notice_next import_notice_next
#define notice_until import_notice_until
#include "overlays.inc"
#undef notice
#undef notice_next
#undef notice_until
/* The device compositor draws the shared overlay after the screen's top callback. */
static void paint_notice(void)
{
 host_text_begin();
 breadbox_import_notice();
 host_text_on=false;
 shown_postcard_failure |= host_text_find(ui_term(UI_TERM_SAVE_FAILED))>=0;
}
void video_present_vsync(bool game,void (*top)(void *),void (*bottom)(void *),void *data)
{
 host_video_present_vsync(game,top,bottom,data);
 paint_notice();
}
bool dev_tick(bool playing){return playing && quit_on_frame && frame==quit_on_frame;}
bool aptShouldClose(void){return !script[frame];}

static shelf_view view;
static const ui_destination *entry_scene;
void shelf_scene_top(const shelf_view *v){assert(v==&view);shelf_frames++;}
void list_look_library_top(const shelf_view *v){shelf_scene_top(v);}
void home_slow_banner(void){}
void bb_update_draw_notice(void){}
int covers_offline_frames(void){return 0;}
int covers_list_preload_reach(void){return 0;}
void covers_preload(int game){(void)game;}
void bb_setup_draw_selected_cover(int game){(void)game;}
#include "../../app/ui/shelf_presentation.c"
#include "shelf-top.inc"
static void retire_failure_notice(void)
{
 for(unsigned i=0;i<240;i++)paint_notice();
 ui_postcard_failure_sync(false);
 assert(!kept_failure_notice());
}
static void check_failure_restart(const char *exe,const char *look)
{
 assert(kept_failure_notice());
 pid_t child=fork();
 assert(child>=0);
 if(!child){execl(exe,exe,look,"restart",(char *)NULL);_exit(127);}
 int status;
 assert(waitpid(child,&status,0)==child && WIFEXITED(status) && WEXITSTATUS(status)==0);
 assert(!kept_failure_notice());
}
#define kind_name pause_kind_names
#include "page_turn.h"
void ui_question_open(void){ui_swap_enter();}
u32 ui_question_swap_keys(u32 k,u32 m){return ui_swap_keys(k,m);}
bool ui_question_aside(void){return bb_save_continue_aside();}
#include "pause-controller.inc"
int bb_older_pick(const hist_entry_t *points,int count,hist_preview picture){(void)picture;(void)points;(void)count;abort();}
#undef kind_name
int dev_ui_take(void){return 0;}bool sw_framelog;
#include "postcards-trace.inc"
time_t __wrap_time(time_t *out){time_t t=1762905540;if(out)*out=t;return t;}
static unsigned saved_actions,loaded_actions,deleted_actions,reset_actions,control_actions,cheat_actions,setting_actions;
static bool fail_undo_write, shown_failure,fail_continue_write,fail_numbered_write;
static bool fail_thread, board_save_failed, close_during_write;
static unsigned board_saving_frames;
static bool hold_numbered_write, numbered_write_started;
static bool bottom_continue_failure;
static bool shown_sunlight_failure;
static const char *sunlight_problem;
void *__real_malloc(size_t size);
void *__wrap_malloc(size_t size){return fail_snapshot && size==SNAPSHOT_SIZE?NULL:__real_malloc(size);}
int __real_pthread_create(pthread_t *,const pthread_attr_t *,void *(*)(void *),void *);
int __wrap_pthread_create(pthread_t *thread,const pthread_attr_t *attr,void *(*fn)(void *),void *arg)
{return fail_thread?EAGAIN:__real_pthread_create(thread,attr,fn,arg);}
FILE *__real_fopen(const char *,const char *);
FILE *__wrap_fopen(const char *path,const char *mode)
{
 if(fail_undo_write && !strcmp(path,"game.state11.tmp") && *mode=='w'){errno=EIO;return NULL;}
 if(fail_continue_write && !strcmp(path,"game.state10.tmp") && *mode=='w'){errno=EIO;return NULL;}
 if(!strcmp(path,"game.state1.tmp") && *mode=='w'){
  if(check_snapshot_order)assert(capture_phase==2);   // the queued SD work sees a complete snapshot and picture
  __atomic_store_n(&numbered_write_started,true,__ATOMIC_RELEASE);
  while(__atomic_load_n(&hold_numbered_write,__ATOMIC_ACQUIRE))usleep(1000);
  if(fail_numbered_write){errno=EIO;return NULL;}
 }
 return __real_fopen(path,mode);
}
static size_t state_size(void){return 16;}
/* A capture callback may ask the save service about its worker: the numbered capture must
 * not hold the worker's queue lock (another thread asks, so a held lock is a timeout, not a hang). */
static bool probe_later_lock;
static volatile bool later_probe_done;
static void *later_probe(void *unused){(void)unused;(void)bb_save_background_idle();later_probe_done=true;return NULL;}
static void check_later_lock_free(void)
{
 pthread_t t;later_probe_done=false;
 assert(!__real_pthread_create(&t,NULL,later_probe,NULL));
 for(int i=0;i<500 && !later_probe_done;i++)usleep(1000);
 assert(later_probe_done && "state capture ran under the later queue lock");
 pthread_join(t,NULL);
}
static bool state_save(void *out,size_t n,size_t *used)
{
 assert(n==16);memset(out,position,n);*used=n;saved_actions++;
 if(probe_later_lock)check_later_lock_free();
 if(check_snapshot_order){assert(capture_phase==0);capture_phase=1;}
 return true;
}
static bool state_picture(uint16_t *pixels,unsigned *w,unsigned *h)
{
 if(!check_snapshot_order || !capture_phase)return false;
 assert(capture_phase==1);capture_phase=2;
 *w=*h=1;*pixels=0x1234;
 return true;
}
/* Undo loads while its card is still up: a load waiting on the SD card must not leave a faded, dark card (White preview 5). */
static bool undo_card_up;
static bb_state_result state_load(const void *p,size_t n,bool keep){assert(n==16&&!keep);
 if(undo_card_up){u32 phase=ui_resume_pending>>24;assert(phase!=UI_MOTION_PHASE_OUT && phase!=UI_MOTION_PHASE_WAIT);}position=*(const unsigned char *)p;loaded_actions++;return BB_STATE_OK;}
static bool battery(void **p,size_t *n){*p=ram;*n=sizeof(ram);return true;}
static const bb_save_ops save_ops={.state_size=state_size,.state_save=state_save,.state_load=state_load,.battery=battery,.state_magic="BBGBAST1"};
static void game_pause(bool on){(void)on;}
static void game_rebase(void){}
static void game_reset(void){reset_actions++;}
void pc_card_clear(pc_card *c){memset(c,0,sizeof(*c));}
bool pc_picture(pc_card *c,const u16 *p,unsigned w,unsigned h){(void)c;(void)p;(void)w;(void)h;return true;}
static bool board_opened_saving;   /* how the board last opened: bb_pause.c's slots_run keeps its view local */
void pc_open(pc_view *v,bool saving,bool cont,const char *title,const char *stamp){board_opened_saving=saving;memset(v,0,sizeof(*v));v->saving=saving;v->has_continue=cont;v->game=title;v->stamp=stamp;}
void pc_close(pc_view *v){(void)v;}
void pc_notice(pc_view *v,const char *text){v->notice=text;v->notice_t=2.5f;sfx_play(SFX_ERROR);}
void pc_animate(pc_view *v,int anim,int card){v->anim=anim;v->anim_card=card;sfx_play(anim==PC_ANIM_TOSS?SFX_TOSS:SFX_SAVE);if(anim==PC_ANIM_TOSS)deleted_actions++;}
bool pc_animating(const pc_view *v){return v->anim!=PC_ANIM_NONE;}
static void big_update(pc_view *v){(void)v;}   /* the top screen's picture: no texture here; the real pc_tick runs the lift and animations */
#include "postcards-controller.inc"
void postcards_top(void *v){(void)v;}
static unsigned board_frames;   /* frames the postcard board was drawn (a row that opened it) */
static bool test_saving,menu_during_write;
static unsigned saving_frames,captures_before;
void postcards_bottom(void *data)
{
 pc_view *v=data;
 board_frames++;
 if(v->notice && v->notice_t>0 && !strcmp(v->notice,ui_term(UI_TERM_SAVE_FAILED)))board_save_failed=true;
 if(v->notice==saving_postcard){
  board_saving_frames++;
  if(close_during_write) {
   if(!script[frame] || frame==quit_on_frame){
    if(fail_numbered_write){
     for(int i=0;i<2000 && !__atomic_load_n(&numbered_write_started,__ATOMIC_ACQUIRE);i++)usleep(1000);
     assert(__atomic_load_n(&numbered_write_started,__ATOMIC_ACQUIRE));
    }
    __atomic_store_n(&hold_numbered_write,false,__ATOMIC_RELEASE);
   }
   return;
  }
  if(!test_saving || (fake_down&KEY_TOUCH && fake_touch.py<30)){
   __atomic_store_n(&hold_numbered_write,false,__ATOMIC_RELEASE);
   bb_save_settle();
  }
  if(test_saving){
   if(!saving_frames)assert(saved_actions==captures_before+1);
   if(fake_down&KEY_TOUCH && fake_touch.py<30){
    assert(saved_actions==captures_before+1 && v->anim==PC_ANIM_NONE);
    menu_during_write=true;
   }
   saving_frames++;
  }
 }
 if(v->notice==tossing_postcard)bb_save_settle();
 ui_trace_postcards(v,pc_layout);ui_bar_draw(v->bar,v->nbar);
}
static void game_in_glass(void *v){(void)v;}
void bb_pause_present_top(const char *title,const float *box,void (*game)(void *),const bb_pause_slots *slots){}
#define draw_paused_top production_pause_top
#include "pause-top.inc"
#undef draw_paused_top
static void draw_paused_top(void *v)
{
 host_text_begin();
 production_pause_top(v);
 host_text_on=false;
 int at=host_text_find("Continue not saved");
 if(at>=0){assert(host_texts[at].y>=UI_NOTICE_TOP);shown_failure=true;}
}
void bb_pause_present_card(const flist_t *list,int n,int row,void (*render)(int,void *,ui_card_row_t *),void *ud,
 const char *title,const char *status,const ui_button_t *bar,int nbar)
{
 (void)title;
 if(status && !strcmp(status,"Continue not saved"))bottom_continue_failure=true;
 if(status && sunlight_problem && !strcmp(status,sunlight_problem))shown_sunlight_failure=true;
 /* The first card can draw before the Continue job is submitted. Join it on a later frame. */
 if(fail_continue_write)bb_save_settle();
 ui_card_t card={.title="Pause",.notice=status};
 ui_card_draw(list,n,row,render,ud,&card);
 ui_bar_draw(bar,nbar);
}
#include "pause-draw.inc"
static void draw_confirm(void *data){bb_confirm_t *c=data;ui_dialog_draw(c->title,NULL,c->text,c->bar,2);}
static void draw_continue_top(void *unused){(void)unused;}
static void draw_continue(void *unused){(void)unused;ui_trace_begin("Continue?",1,0,0);ui_bar_draw(bb_continue_bar,3);}
void bb_pause_scene_set(const char *title,void (*box)(float *),void (*game)(void *)){(void)title;(void)box;(void)game;}
bool bb_pause_scene_top(const char *tag){(void)tag;return false;}
bool bb_controls_ui(bb_controls *c,bool game){(void)c;(void)game;control_actions++;return false;}
bool bb_cheats_ui(const bb_cheat_ops *c,bool game){(void)c;(void)game;cheat_actions++;return false;}
static unsigned shared_settings_calls;
void bb_settings_run(const bb_system_t *s,const bb_settings_context *c,void (*top)(void *),void *ud)
{
 assert(s==config.system && c->game && c->running && c->title==config.title);
 assert(top==draw_paused_top && !ud);
 shared_settings_calls++;
 if(bb_settings_turn())input_poll();
}
void bb_last_picture_save(const char *path,const void *p,int w,int h,int stride){(void)path;(void)p;(void)w;(void)h;(void)stride;}
uint32_t bb_heap_available(void){return 1024*1024;}
bb_controls bb_active_controls={0};
static uint32_t digest(const char *name){FILE *f=fopen(name,"rb");if(!f)return 0;uint32_t h=2166136261u;int c;while((c=fgetc(f))!=EOF)h=(h^(unsigned)c)*16777619u;fclose(f);return h;}
static void outcome(int answer){printf("%u %s answer=%d slot=%u position=%u save=%u load=%u delete=%u reset=%u file=%u\n",step++,scenario,answer,state_slot,position,saved_actions,loaded_actions,deleted_actions,reset_actions,digest("game.state0"));}
static bool fade_back;   /* the settings hand-over dims back in, as on the console */
static void child_page(void *ud){(void)ud;}
static bool settings_child(void){setting_actions++;for(int i=0;i<3;i++)ui_page_present(false,NULL,child_page,NULL);if(fade_back){ui_resume_pending=UI_MOTION_PHASE_WAIT<<24;script_step=SYSCLOCK_ARM11/60;}return false;}
GbaSettings gba_settings=GBA_SETTINGS_DEFAULT;
bool gba_settings_solar_game;
static unsigned fast_forwards,rewinds;
static int rewind_result;
bool gba_settings_set(int field,int direction){assert(field==GBA_SET_SOLAR);if(sunlight_problem)return false;gba_settings.solar+=direction;return true;}
const char *gba_settings_problem(void){return sunlight_problem;}
void gba_speed_ff_next(void){fast_forwards++;}
bool gba_speed_rewind_allowed(void){return g_new3ds;}
unsigned gba_speed_history_kib(void){return rewind_result>0?1024:0;}
int gba_speed_back(unsigned steps){assert(steps==GBA_PAUSE_REWIND_STEPS);rewinds++;return rewind_result;}
#include "gba-pause-rows.inc"
static void system_action(const char *label,const char *name,const char *tail)
{
 rows_build();int row=-1;
 for(int i=0;i<nitems;i++)if(items[i].kind==K_SYSTEM && !strcmp(system_row(i)->label,label))row=i;
 assert(row>=0);char keys[128]="..";
 for(int i=0;i<row;i++)strcat(keys,"d.");strcat(keys,tail);
 setup(name,keys);outcome(bb_pause_run());
 printf("SYSTEM ff=%u rewind=%u solar=%d\n",fast_forwards,rewinds,gba_settings.solar);
}
/* prefix, the press, `gap` idle polls, the press again, then B to cancel the question and B to leave */
static void gap_keys(char *out,size_t cap,const char *prefix,char press,int gap)
{
 size_t n=(size_t)snprintf(out,cap,"%s%c",prefix,press);
 for(int i=0;i<gap && n+8<cap;i++)out[n++]='.';
 out[n++]=press;memcpy(out+n,".b.b...",8);
}
static void pause_action(int kind,const char *name,const char *tail)
{
 rows_build();int row=-1;for(int i=0;i<nitems;i++)if(items[i].kind==kind)row=i;assert(row>=0);
 char keys[128]="..";for(int i=0;i<row;i++)strcat(keys,"d.");strcat(keys,tail);
 setup(name,keys);outcome(bb_pause_run());
 printf("CHILDREN %u/%u/%u\n",control_actions,cheat_actions,setting_actions);
}
static void postcard_exit_and_fallback(const char *exe,const char *look)
{
 uint32_t before=digest("game.state1");
 assert(before);
 const char *only=getenv("BB_POSTCARD_CASE");   /* select a regression when checking a negative control */
 char expected[96];snprintf(expected,sizeof(expected),ui_term(UI_TERM_SAVED),bb_slot_shown((int)state_slot));
 script_quiet=true;
 if(!only || !strcmp(only,"first-frame")){
  board_saving_frames=0;close_during_write=true;position=21;
  setup("board-close-first-saving-frame","..a...a");
  assert(slots_run(true)==SLOTS_QUIT && board_saving_frames==1 && digest("game.state1")!=before);
  close_during_write=false;before=digest("game.state1");
 }
 if(!only || !strcmp(only,"shelf-failure")){
  close_during_write=hold_numbered_write=fail_numbered_write=true;position=22;
  shown_postcard_failure=false;numbered_write_started=false;quit_on_frame=8;
  setup("postcard-fails-going-to-shelf","..a...a.......");
  assert(slots_run(true)==SLOTS_QUIT && !shown_postcard_failure && digest("game.state1")==before);
  quit_on_frame=0;close_during_write=fail_numbered_write=false;
  video_present_vsync(false,first_shelf_top,ui_game_blank,NULL);
  assert(shelf_frames==1 && shown_postcard_failure);
  retire_failure_notice();
 }
 if(!only || !strcmp(only,"failure-on-close")){
  close_during_write=hold_numbered_write=fail_numbered_write=true;position=22;
  assert(!kept_failure_notice());
  shown_postcard_failure=false;board_saving_frames=0;numbered_write_started=false;
  setup("board-close-write-failure","..a...a.");
  assert(slots_run(true)==SLOTS_QUIT && board_saving_frames==2 && digest("game.state1")==before);
  assert(!shown_postcard_failure && !bb_save_final_failed() && !kept_failure_notice());
  ui_postcard_failure_sync(true);   /* the close worker's file-only step */
  check_failure_restart(exe,look);
  retire_failure_notice();
  close_during_write=fail_numbered_write=false;
 }
 if(!only || !strcmp(only,"no-thread")){
  bb_save_settle();
  fail_thread=true;position=23;board_saving_frames=0;notice[0]=0;
  unsigned captures=saved_actions;
  setup("board-save-no-thread","..a...a........");
  assert(slots_run(true)==1 && board_saving_frames==0 && digest("game.state1")!=before);
  /* The numbered capture runs before the worker is asked for, so a worker that cannot start
   * costs one snapshot that is let go unwritten; the trunk synchronous save then captures again. */
  assert(saved_actions==captures+2 && !strcmp(notice,expected));
  fail_thread=false;before=digest("game.state1");
 }
 if(!only || !strcmp(only,"no-memory")){
  // Keep the pause's emergency snapshot while the board needs another one.
  fail_snapshot=allow_state_linear=true;
  assert(bb_save_pause_take());
  position=24;board_saving_frames=0;notice[0]=0;
  unsigned captures=saved_actions;
  setup("board-save-no-snapshot","..a...a........");
  assert(slots_run(true)==1 && board_saving_frames==0 && digest("game.state1")!=before);
  assert(saved_actions==captures+1 && !strcmp(notice,expected));
  fail_snapshot=allow_state_linear=false;
  bb_save_pause_over();
 }
 script_quiet=false;
}
int main(int argc,char **argv)
{
 assert((argc==2 || argc==3)&&!FT_Init_FreeType(&ft));assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 config_reset_defaults();g_cfg.theme=theme_from_saved_id(argv[1]);
 host_render_top=true;
 if(argc==3){
  assert(!strcmp(argv[2],"restart"));
  ui_postcard_failure_restore();
  paint_notice();
  assert(shown_postcard_failure);
  retire_failure_notice();
  return 0;
 }
 mkdir("sdmc:",0777);mkdir("sdmc:/3ds",0777);mkdir(PSX3D_DIR,0777);mkdir(BBP_LOGS_DIR,0777);
 static const bb_cheat_ops cheats={0};
 static const bb_system_t system={.id="test",.short_name="Test",.save=&save_ops,.controls=true,.cheats=&cheats,.pause_rows=pause_rows,.npause_rows=3};
 bb_save_config save_config={.system=&system,.key="equivalence",.state_base="game",.battery_path="battery.sav",.identity=1,.content_bytes=512,.notice=bb_pause_notice,.picture=state_picture,.picture_buffer=picture_memory};char error[256];history_set_root("history");assert(bb_save_begin(&save_config,error,sizeof(error)));
 bb_pause_config pc={.system=&system,.title="Test game",.pause=game_pause,.rebase=game_rebase,.reset=game_reset,.settings=settings_child};bb_pause_begin(&pc);
 rows_build();
 /* Owner's order: Restart game above Quit game, then Settings, Controls, Cheats, the system's rows. */
 const int prefix[]={K_RESUME,K_SAVE,K_LOAD,K_RESET,K_QUIT,K_SETTINGS,K_CONTROLS,K_CHEATS};
 for(unsigned i=0;i<sizeof(prefix)/sizeof(*prefix);i++)assert(items[i].kind==prefix[i]);
 assert(items[nitems-1].kind==K_SYSTEM);
 setup("page-save-board","..b...");outcome(slots_run(true));caller_frames();setup("page-load-board","..b...");outcome(slots_run(false));caller_frames();   /* the board is a page of the card: it turns in and back */
 setup("save","..a...");outcome(slots_run(true));assert(saved_actions==1 && bb_save_exists(0));
 setup("replace-cancel","..a.b.b");outcome(slots_run(true));
 setup("replace","..a...a...");position=9;outcome(slots_run(true));assert(saved_actions==2);
 {const u64 slow=script_step;script_step=SYSCLOCK_ARM11/60;   /* the confirm of a replace or a toss is the same button again: 3 frames later it must only ask */
  const unsigned saves=saved_actions;
  setup("replace-quick","..a.a....b.b");position=9;outcome(slots_run(true));assert(saved_actions==saves && bb_save_exists(0));
  setup("delete-quick","..x.x....b.b");outcome(slots_run(false));assert(deleted_actions==0 && bb_save_exists(0));
  /* 1, 2 and 20 frames: a replace or a toss only asks, whatever the gap (0.56 s of visible question is needed) */
  static const int gaps[]={1,2,20};
  for(unsigned g=0;g<sizeof(gaps)/sizeof(*gaps);g++){
   char keys[64],name[48];
   gap_keys(keys,sizeof(keys),"..",'a',gaps[g]);snprintf(name,sizeof(name),"replace-gap-%d",gaps[g]);
   setup(name,keys);position=9;outcome(slots_run(true));assert(saved_actions==saves && bb_save_exists(0));
   gap_keys(keys,sizeof(keys),"..",'x',gaps[g]);snprintf(name,sizeof(name),"delete-gap-%d",gaps[g]);
   setup(name,keys);outcome(slots_run(false));assert(deleted_actions==0 && bb_save_exists(0));
  }
  script_step=slow;}
 setup("load","..a...");position=3;outcome(slots_run(false));assert(loaded_actions==1 && position==9);
 setup("delete-cancel","..x.b.b");outcome(slots_run(false));
 setup("delete","..x...x..b");outcome(slots_run(false));assert(deleted_actions==1 && !bb_save_exists(0));
 setup("board-touch","..t.t.b");fake_touch=(touchPosition){164,83};outcome(slots_run(true));assert(saved_actions==4 && bb_save_exists(1));
 /* The board paints Saving with a queued snapshot and accepts Menu during the write.
  * A held over from the board must never activate Resume. */
 script_step=SYSCLOCK_ARM11/60;
 setup("board-stamp-menu","..a..........................................a..t.a...................................");   /* the replace asks, and its confirm comes after UI_GUARD_DESTRUCTIVE_TICKS (0.56 s: 34 frames here, counted from the first drawn frame) */
 fake_touch=(touchPosition){38,20};state_slot=1;menu_row=K_SAVE;
 check_snapshot_order=test_saving=hold_numbered_write=true;captures_before=saved_actions;
 assert(slots_run(true)==SLOTS_MENU && menu_row==0 && saved_actions==5 && state_slot==1 && bb_save_exists(1));
 assert(saving_frames>=3 && menu_during_write && capture_phase==2);check_snapshot_order=test_saving=false;
 assert(used_count==1 && free_slot==0);
 script_step=SYSCLOCK_ARM11/4;
 {uint32_t before=digest("game.state1");
  assert(before);fail_numbered_write=true;board_save_failed=shown_postcard_failure=false;position=11;
  /* polls a quarter second apart: a 3 s gap is a stall and restarts the confirm wait */
  setup("board-write-failure","..a...a........................................b.");assert(slots_run(true)==SLOTS_BACK);
  script_step=SYSCLOCK_ARM11/4;
  fail_numbered_write=false;
  assert((board_save_failed || shown_postcard_failure) && digest("game.state1")==before && !bb_save_final_failed());
  /* A successful retry of that slot supersedes its failure: no notice now, none after a restart. */
  probe_later_lock=true;
  setup("board-write-retry","..a...a......");assert(slots_run(true)==1);
  probe_later_lock=false;
  assert(digest("game.state1")!=before);
  shown_postcard_failure=false;paint_notice();assert(!shown_postcard_failure);
  ui_postcard_failure_sync(true);assert(!kept_failure_notice());}
 retire_failure_notice();
 /* The notice counts presented frames: a stereo present draws it once per eye. */
 stereo_presents=true;
 ui_postcard_failure(4,false,false);
 for(unsigned i=0;i<120;i++){paint_notice();paint_notice();}
 shown_postcard_failure=false;paint_notice();paint_notice();assert(shown_postcard_failure);
 stereo_presents=false;
 retire_failure_notice();
 /* A Menu tap during a failed write is honored after showing the failure. */
 const char *only=getenv("BB_POSTCARD_CASE");
 if(!only || !strcmp(only,"menu-failure")){
  fail_numbered_write=hold_numbered_write=test_saving=true;shown_postcard_failure=false;captures_before=saved_actions;
  setup("board-failed-write-menu","..a...a..t....");
  assert(slots_run(true)==SLOTS_MENU && shown_postcard_failure);
  test_saving=fail_numbered_write=false;
  shown_postcard_failure=false;
  setup("failure-follows-menu","....");
  video_present_vsync(false,draw_paused_top,ui_game_blank,NULL);
  assert(shown_postcard_failure);
  retire_failure_notice();
 }
 postcard_exit_and_fallback(argv[0],argv[1]);
 /* Down with A (or X) in one poll on the boards is the move only (ui_moved): the move reaches another card, nothing
    is written over, loaded or deleted there (0.9.4 wrote slot 4 from slot 0) */
 {unsigned s0=saved_actions,l0=loaded_actions,d0=deleted_actions;
  setup("board-save-down-with-a","..q...b...");outcome(slots_run(true));
  setup("board-load-down-with-a","..q...b...");outcome(slots_run(false));
  setup("board-delete-down-with-x","..w..w..b...");outcome(slots_run(false));
  assert(saved_actions==s0 && loaded_actions==l0 && deleted_actions==d0);}
 assert(!bb_save_exists(BB_SLOT_CONTINUE) && bb_pause_prompt()==BB_CONTINUE_ASK);
 assert(bb_save_state(BB_SLOT_CONTINUE,true));
 setup("continue-back","..b");outcome(bb_pause_prompt());
 setup("continue-load","..a...");int answer=bb_pause_prompt();outcome(answer);assert(answer==BB_CONTINUE_YES && strstr(last_trace,"\"screen\":\"Covered\""));
 setup("pause-all-rows","..d.d.d.d.d.d.d.u.u.u.u.u.u.u.b...");outcome(bb_pause_run());
 pause_action(K_SETTINGS,"pause-settings","a...b...");
 pause_action(K_CONTROLS,"pause-controls","a...b...");pause_action(K_CHEATS,"pause-cheats","a...b...");
 pause_action(K_RESET,"reset-cancel","a..b..b...");assert(!reset_actions);
 const char *systems[]={"gba","gb","nes"};
 for(unsigned i=0;i<3;i++){
  bb_system_t cart=system;cart.id=systems[i];config.system=&cart;
  board_frames=0;
  setup("pause-y-load","....y.....b....b...");
  assert(!bb_pause_run() && board_frames && !board_opened_saving);
  fail_undo_write=true;
  pause_action(K_RESET,"reset-no-undo","a....a....b...");
  assert(!reset_actions && !strcmp(notice,quick_failed));
  fail_undo_write=false;
  config.system=&system;
 }
 pause_action(K_RESET,"reset-confirm","a....a...");assert(reset_actions==1);
 {const unsigned loads=loaded_actions;undo_card_up=true;pause_action(K_UNDO,"undo-reset","a...");undo_card_up=false;
  assert(loaded_actions==loads+1 && !undo_ready);}
 setup("continue-over-cancel","..x..b..b");outcome(bb_pause_prompt());
 {const u64 slow=script_step;script_step=SYSCLOCK_ARM11/60;   /* Start over and Reset ask first: the same press 1, 2 or 20 frames later only asks */
  static const int gaps[]={1,2,20};
  for(unsigned g=0;g<sizeof(gaps)/sizeof(*gaps);g++){
   char keys[64],name[48];
   gap_keys(keys,sizeof(keys),"..",'x',gaps[g]);snprintf(name,sizeof(name),"continue-over-gap-%d",gaps[g]);
   setup(name,keys);{int r=bb_pause_prompt();outcome(r);assert(r!=BB_CONTINUE_OVER && bb_save_exists(BB_SLOT_CONTINUE));}
   gap_keys(keys,sizeof(keys),"",'a',gaps[g]);snprintf(name,sizeof(name),"reset-gap-%d",gaps[g]);
   {const unsigned before=reset_actions;pause_action(K_RESET,name,keys);assert(reset_actions==before);}
  }
  script_step=slow;}
 setup("continue-over-confirm","..x....a...");outcome(bb_pause_prompt());
 { /* A descriptor system uses the same running settings page as a model. */
  bb_system_t hidden=system;hidden.settings_model=NULL;
  const bb_system_t *kept_system=config.system;bool (*kept_settings)(void)=config.settings;
  config.system=&hidden;config.settings=NULL;
  setup("settings-without-gpu","a");
  take_gpu_on_poll=true;
  assert(settings_run() && !frame && host_gpu_lost);
  host_gpu_lost=false;
  setup("shared-settings","...");
  assert(!settings_run() && shared_settings_calls==2);
  config.system=kept_system;config.settings=kept_settings;}
 for(int model=0;model<2;model++) {
  g_new3ds=model;gba_settings_solar_game=true;
  system_action("Fast forward","system-fast-forward","a...");
  system_action("Sunlight","system-sunlight","r.l.a.b...");
  if(model) {
   rewind_result=0;system_action("Rewind","system-rewind-empty","a.b...");
   rewind_result=3;system_action("Rewind","system-rewind","a...");
   rewind_result=-1;system_action("Rewind","system-rewind-failed","a...");
   rewind_result=GBA_REWIND_RESTART;system_action("Rewind","system-rewind-restart","a...");
  }
 }
 int solar=gba_settings.solar;
 const char *problems[]={"Settings unavailable","Check the SD card. Retry"};
 for(unsigned i=0;i<sizeof(problems)/sizeof(*problems);i++){
  sunlight_problem=problems[i];shown_sunlight_failure=false;
  system_action("Sunlight","system-sunlight-failed","r....b...");
  assert(shown_sunlight_failure && gba_settings.solar==solar);
 }
 sunlight_problem=NULL;
 assert(bb_save_end(false));bb_save_settle();
 assert(bb_save_begin(&save_config,error,sizeof(error)));
 /* Complete the new session's first battery flush before the scripted Pause polls.
  * The busy-writer wait is covered by tests/save_service/pause_flush.c. */
 assert(bb_save_flush());
 bb_pause_begin(&pc);
 position=23;assert(bb_save_state(BB_SLOT_CONTINUE,true));
 uint32_t older=digest("game.state10");assert(older);
 fail_snapshot=true;shown_failure=false;position=71;
 setup("pause-low-memory","....b...");assert(!bb_pause_run());
 assert(shown_failure && !bottom_continue_failure && digest("game.state10")==older);
 fail_snapshot=false;shown_failure=false;
 setup("pause-retry","....b...");assert(!bb_pause_run());
 bb_save_settle();
 assert(!shown_failure && digest("game.state10")!=older);
 position=0;assert(bb_save_state(BB_SLOT_CONTINUE,false) && position==71);
 older=digest("game.state10");position=72;shown_failure=false;fail_continue_write=true;
 setup("pause-write-error","......b...");assert(!bb_pause_run());bb_save_settle();
 assert(shown_failure && !bottom_continue_failure && digest("game.state10")==older && bb_save_final_failed());
 fail_continue_write=false;assert(bb_save_final_retry());
 position=0;assert(bb_save_state(BB_SLOT_CONTINUE,false) && position==72);
 setup("pause-open-double-press","aaa.a.....");input_poll();assert(!bb_pause_run() && frame>=5);
 {rows_build();int q=-1;for(int i=0;i<nitems;i++)if(items[i].kind==K_QUIT)q=i;   /* Down and A in one poll onto Quit: the move only */
  static char keys[64];strcpy(keys,"..");for(int i=0;i+1<q;i++)strcat(keys,"d.");strcat(keys,"q.b...");
  setup("pause-quit-select-and-confirm",keys);assert(!bb_pause_run());}
 /* X saves the game from any row: never held back while the Room sheet slides to a lower row */
 uint32_t present=bb_save_slots_present();
 setup("pause-x-while-sliding","..d.d.d.d.d.d.d.d.d.d.w....b");bb_pause_run();
 assert(bb_save_slots_present()!=present);   /* a new postcard in the free slot */
 /* True 60 Hz frames (input, update, draw, as the pause loop runs) on the Old 3DS card (Fast forward and Reset after
    Cheats). A acts only on the row the last drawn frame lit whole above the bar; a move with A is the move only. */
 if(theme_is_room()) {   /* the list looks keep trunk's rule here (fix/same-frame-move-and-accept) */
  const int model=g_new3ds;const bool solar=gba_settings_solar_game;
  const bool kept_undo=undo_ready,kept_undo_delete=undo_delete;
  g_new3ds=0;gba_settings_solar_game=false;undo_ready=undo_delete=false;rows_build();   /* no Undo: nine rows */
  assert(nitems==9);
  int ff=-1;for(int i=0;i<nitems;i++)if(items[i].kind==K_SYSTEM)ff=i;
  assert(ff>=4 && ff==nitems-1 && nitems>=9);   /* Reset sits above Quit: Fast forward is the last row */
  script_step=SYSCLOCK_ARM11/60;script_quiet=true;
  const unsigned kept_sound=sound,kept_ff=fast_forwards,kept_resets=reset_actions,kept_saves=saved_actions,kept_loads=loaded_actions;
  static char keys[160];
  /* four quick Downs ending on Fast forward, A with the fourth: Fast forward is not hit */
  strcpy(keys,"....................");for(int i=0;i<ff-4;i++)strcat(keys,"d");strcat(keys,"dddq........................b..........");
  unsigned before=fast_forwards;setup("pause-60hz-down-with-a",keys);bb_pause_run();
  assert(fast_forwards==before);
  /* ... and A on its own once Fast forward is drawn lit: it is */
  strcpy(keys,"....................");for(int i=0;i<ff;i++)strcat(keys,"d");strcat(keys,"..............a..........");
  before=fast_forwards;setup("pause-60hz-then-a",keys);bb_pause_run();
  assert(fast_forwards==before+1);
  /* up, up, down, down, up to the last row (Fast forward) during the slide-in, then A
     alone: it acts */
  static const char *const reveal_paths[]={   /* the same moves at different points in the slide-in */
   ".......u.ud.dua..............................b..........b..........",
   ".....u.ud.dua..............................b..........b..........",
   "...u.ud.dua..............................b..........b.........."};   /* earlier still the row is under the bar */
  for(unsigned i=0;i<sizeof(reveal_paths)/sizeof(*reveal_paths);i++) {
   before=fast_forwards;setup("pause-60hz-reveal-last-row",reveal_paths[i]);bb_pause_run();
   if(fast_forwards!=before+1)fprintf(stderr,"reveal path %u: A on the last row dropped\n",i);
   assert(fast_forwards==before+1);
  }
  script_step=SYSCLOCK_ARM11/4;script_quiet=false;g_new3ds=model;gba_settings_solar_game=solar;
  undo_ready=kept_undo;undo_delete=kept_undo_delete;rows_build();
  sound=kept_sound;fast_forwards=kept_ff;reset_actions=kept_resets;saved_actions=kept_saves;loaded_actions=kept_loads;   /* the looks' traces stay alike */
 }
 /* A press on a settled, highlighted Quit or Reset row acts at once, also 250 ms after moving there (review of
  * a2784ad3: no time window; only a press made during a fade or a closing card is held back). Each script step
  * is 1/4 s. Rows: Resume Save Load Reset Quit. */
 rows_build();int quit_row=-1,reset_row=-1;
 for(int i=0;i<nitems;i++){if(items[i].kind==K_QUIT)quit_row=i;if(items[i].kind==K_RESET)reset_row=i;}
 assert(reset_row+1==quit_row && quit_row<6);
 char quick[96]="..",rquick[96]="..";
 for(int i=0;i+1<quit_row;i++)strcat(quick,"d.");strcat(quick,"da....");
 for(int i=0;i+1<reset_row;i++)strcat(rquick,"d.");strcat(rquick,"da....a....");
 setup("pause-quit-a-quarter-second-after-moving",quick);assert(bb_pause_run() && script[frame] && strstr(last_trace,"\"screen\":\"Covered\""));
 unsigned resets_before=reset_actions;
 setup("pause-reset-a-quarter-second-after-moving",rquick);assert(!bb_pause_run() && script[frame] && reset_actions==resets_before+1);
 /* Reset offers Undo. The earlier Toss may already have aged out of the ring. */
 rows_build();quit_row=-1;
 for(int i=0;i<nitems;i++)if(items[i].kind==K_QUIT)quit_row=i;
 assert(quit_row>0 && quit_row<6);
 script_touch=drawn_row_touch;touch_row=quit_row;   /* taps land on Quit where the last frame drew it */
 setup("pause-quit-tap-then-tap",".." "tt....");assert(bb_pause_run() && script[frame]);
 /* A press that closes the card keeps its row: A on Resume, then a tap on Quit or Down while it fades out.
  * Nothing is taken once the card is closing. */
 setup("pause-resume-then-tap-quit","..at....");assert(!bb_pause_run() && script[frame]);
 touch_row=-1;script_touch=NULL;
 setup("pause-resume-then-down","..ad....");assert(!bb_pause_run() && script[frame]);
 menu_row=quit_row;setup("pause-quit-then-up","..au....");assert(bb_pause_run() && script[frame]);
 /* Back from Settings the card dims in: A pressed during that fade, then Up to Quit, must not quit (review of
  * 7c5fb681; also 0.9.4). Settings is the row after Quit. */
 {char back[160]="..";for(int i=0;i<quit_row+1;i++)strcat(back,"d.");strcat(back,"a...au..............................b..............................");
  fade_back=true;unsigned before=setting_actions;setup("pause-settings-fade-then-quit-row",back);
  assert(!bb_pause_run() && script[frame] && setting_actions==before+1);fade_back=false;script_step=SYSCLOCK_ARM11/4;}
 {char back[160]="..";for(int i=0;i<quit_row+1;i++)strcat(back,"d.");strcat(back,"a...(au)..............................b..............................");
  fade_back=true;unsigned before=setting_actions;setup("pause-settings-fade-then-quit-row-same-poll",back);
  assert(!bb_pause_run() && script[frame] && setting_actions==before+1);fade_back=false;script_step=SYSCLOCK_ARM11/4;}
 /* a move and A in one poll is the move only, in every look (app_input.h): Down with A onto Settings opens nothing */
 {
  rows_build();int at=-1;for(int i=0;i<nitems;i++)if(items[i].kind==K_SETTINGS)at=i;assert(at>0);
  static char keys[96];strcpy(keys,"..");for(int i=0;i<at-1;i++)strcat(keys,"d.");strcat(keys,"q.....b...");
  const unsigned opened=setting_actions;setup("pause-down-with-a",keys);outcome(bb_pause_run());
  assert(setting_actions==opened);
 }
 /* A pressed while the card fades in (taken for Resume), then Down before the fade ends: the two arrive together,
    so the move wins; nothing opens on the row the Down reaches (Save), and B then resumes */
 {
  const bool kept_undo=undo_ready,kept_undo_delete=undo_delete;undo_ready=undo_delete=false;rows_build();
  assert(items[1].kind==K_SAVE);
  script_step=SYSCLOCK_ARM11/60;board_frames=0;
  setup("pause-fade-a-then-down",".ad..............................b..........");outcome(bb_pause_run());
  assert(board_frames==0);
  /* A on Resume (its hand-over starts), then Down before it ends: the hand-over is called off, Save never opens */
  board_frames=0;setup("pause-a-then-down","..........ad..............................b..........");outcome(bb_pause_run());
  assert(board_frames==0);
  script_step=SYSCLOCK_ARM11/4;undo_ready=kept_undo;undo_delete=kept_undo_delete;rows_build();
 }
 pause_action(K_QUIT,"pause-quit","a...");
 assert(bb_save_end(false));bb_save_settle();return 0;
}

#include "backup_sheet.h"
backup_result backup_open(const backup_request *r){if(!r)return BACKUP_READY;assert(!r->ps1);return BACKUP_POSTCARDS;}
bool bb_save_restore_backup(bool game,const hist_entry_t *choice)
{ assert(choice->path[0]);return false; }
