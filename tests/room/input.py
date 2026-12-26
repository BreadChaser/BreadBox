#!/usr/bin/env python3
"""Execute the shipped shelf_run loop against fake clock, catalog, HID and renderer."""
from pathlib import Path
import subprocess,sys,tempfile
r=Path(__file__).resolve().parents[2];s=(r/'app/ui/shelf.c').read_text();h=(r/'app/ui/shelf.h').read_text()
model=(r/'app/ui/library_model.h').read_text()
hands_src=(r/'app/ui/room_hands.c').read_text()
scene=(r/'app/ui/shelf_scene.c').read_text()
presentation=(r/'app/ui/shelf_presentation.c').read_text()
scan_error=presentation[presentation.index('BB_MENU_CODE bool shelf_present_scan_error('):presentation.index('PSX3D_COLD static void list_preload_neighbors(')]
hands_file=next(line for line in hands_src.splitlines() if line.startswith('const hands_file *room_hands_file('))
hands_pull=next(line for line in hands_src.splitlines() if line.startswith('void room_hands_pull('))
case_ready=scene[scene.index('bool shelf_scene_case_ready('):scene.index('static void room_hands_cb(')]
types=model[model.index('#define BB_LIBRARY_TITLE'):model.index('bool bb_library_item(')]
types+=h[h.index('#define SHELF_TITLE'):h.index('int shelf_run(char *path, size_t cap SHELF_SLOT_OUT);')]
actions=(r/'app/ui/library_actions.c').read_text();actions=actions[actions.index('static const ui_button_t actions'):]

helpers=s[s.index('static void pull('):s.index('// the box a game was started')]
bars=s[s.index('static const ui_button_t *bar(int *count)'):s.index('static bool built, stats_stale')]
run=s[s.index('static BB_MENU_CODE int shelf_publications('):s.index('// Before a game:')]
prefix=r'''
#include <assert.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <math.h>
#include "3ds.h"
#include "ui_motion.h"
#include "shelf_input.h"
#include "ui_follow.h"
#include "doodle.h"
#define PSX3D_COLD
#define BB_MENU_CODE
#define BB_LATE_BSS
#define BB_LIBRARY_ACTIONS 4
enum { BB_LIBRARY_SYSTEMS,BB_LIBRARY_GAMES,BB_LIBRARY_HELD,BB_LIBRARY_LIST };
#define BB_TITLE_LEN 96
#define BB_KEY_LEN 32
#define MAX_ROWS 8
#define DT (1.0f/120)
#define SYSCLOCK_ARM11 1000000
#define UI_SWAP_REMOTE (1u<<20)
#define UI_SWAP_MENU 0u
typedef struct {const char *id,*name;} bb_system_t;   /* as bb_system.h: the id is a string */
typedef struct {char key[256],path[128],title[96];} bb_catalog_item;
typedef struct {unsigned key;const char *label;int icon;bool on;} ui_button_t;
typedef struct {int unused;} room_pose;
enum {SFX_MOVE,SFX_BACK,SFX_SELECT,SFX_LAUNCH,SFX_JUMP,SFX_ERROR,UI_ICON_SORT,UI_ICON_RESCAN,UI_ICON_TOGGLE,UI_ICON_OPEN,UI_ICON_BACK,UI_ICON_STAR,UI_ICON_PLAY};
enum {DEV_UI_SETTINGS=1,BB_SAVES_MENU,BB_SAVES_CLOSE,BB_SAVES_SUSPENDED,BB_SAVES_ASKED,BB_SAVES_WAITING,BB_INDEX_SCANNING,LIBRARY_EMPTY,LIBRARY_CANCELLED,ROOM_PACE_PRELOAD,ROOM_PACE_LOGIC,BB_INDEX_LIMITED,BB_INDEX_ERROR,BB_INDEX_COMPLETE};
typedef int library_result;
'''
fakes=r'''
static shelf_view view;static shelf_row rows[8];static shelf_box data[24],*boxes=data;static int nboxes=24;
static int frame,frames,scenario,polls,builds,toggles,options,rescans,edge_sounds,settings_open,launch_calls;static bool hands=true,hands_late,case_warm=true,pull_drew_hands;
enum { HANDS_ARRIVE=100, HANDS_TIMEOUT, HANDS_REPEAT, HANDS_ALREADY_LATE, CASE_WARMUP, SLOW_COVER, PULL_SCOPE, PULL_EXIT, CASE_WHILE_SKIPPED };
#define HANDS_CAP_FRAMES ((int)(UI_SHELF_HANDS_WAIT_S*60))   /* the hands' wait in frames (the fake clock runs at 60) */
static int case_warms,case_warms_while_waiting;
typedef struct {int unused;} hands_file;
static struct {bool ok,skip;hands_file f;} H={.ok=true};
#define hands_loaded H.ok
#define pulled_with (!H.skip)
static int modal_kind,modal_frame=-1,modal_from=1<<30,hook_frame=-1,hook_kind;   /* a scripted HOME / save question / scan error card at a frame, and an apt hook (sleep) at a frame */
static float fade_started,launched;
static u64 clock_us;static u32 keys[512],held_keys[512];static int touch_action;
static bool invalidated;
static void return_try(bool arriving,bool expired){assert(!arriving && !expired);}static void return_clear(void){}static u64 view_place(void){return (u64)view.level<<48|(u64)view.hsel<<40|(u64)view.row<<32;}   /* shelf.c: the pending return */
static void shelf_library_changed(void){invalidated=true;}
static ui_follow follow,follow_back;   /* shelf.c's (a tentative definition twice) */
static bool paused,worker_busy,cover_drain_pending;static unsigned catalog_key=1;
static bool favorite_rebuild_pending;static unsigned generation=1;
#define return_catalog_ready() true
static struct {char games_dir[16];} g_cfg;
static bool g_new3ds,ui_wants_3d,ui_wants_plain,ui_room_eyes;
static const char *sort_names[]={"A","B","C"};
static float clampf(float v,float a,float b){return v<a?a:v>b?b:v;}
static float ease(float v){return ui_motion_ease(v);}
static float lerpf(float a,float b,float k){return a+(b-a)*k;}
static int sounds;
static void sfx_play(int s){sounds++;if(s==SFX_BACK)edge_sounds++;}
static void sfx_cancel(void){}
static bool bb_library_item(const bb_system_t *s,int row,bb_catalog_item *i){(void)s;snprintf(i->key,sizeof(i->key),"%d",row);return true;}
static void bb_library_key(const bb_system_t*s,bb_catalog_item*i){(void)s;(void)i;}
static bool bb_library_favorite(shelf_box *b,int n,const shelf_box *chosen){(void)b;(void)n;(void)chosen;toggles++;return true;}
static int build_frame=-1;static bool list_unseen;
static void refresh_favorites(void){assert(view.pull<.002f || view.row!=0);}
static void build(void){assert(view.pull<.002f || view.row!=0);builds++;build_frame=frame;generation=catalog_key;if(scenario==34 || scenario==35)strcpy(rows[1].box[0].key,"different-game");}
static int bb_library_resolve(const shelf_box*b,bb_catalog_item*i){return bb_library_item(b->system,b->row,i)?b->row:-1;}
bool aptMainLoop(void){return frame<frames;}
static bool gspHasGpuRight(void){return true;}
static void svcSleepThread(int64_t ns){(void)ns;assert(0);}
static void shelf_preload_end(bool menu){(void)menu;}
static u64 svcGetSystemTick(void){return clock_us;}
static void check_frame(void);
static int stall_frame=-1;   /* a frame after which the clock jumped 2 s: sleep, or HOME */
static void video_present_vsync(bool b,void(*top)(void*),void(*bottom)(void*),void*p){(void)b;(void)top;(void)bottom;(void)p;check_frame();if(frame==stall_frame)clock_us+=2000000;frame++;clock_us+=16667;}
static void input_poll(void){polls++;if(frame==hook_frame && host_apt_hook)host_apt_hook(hook_kind,NULL);if(frame==0){
 if(scenario==27 || scenario==39 || scenario==46 || scenario==47){view.pull=view.pto=1;view.pt0=-2;view.pdur=1;view.prow=view.row;view.pidx=view.sel[view.row];}
 if(scenario==1 || scenario==2 || scenario==3 || scenario==180){view.pull=view.pto=1;view.side=scenario==3?1:2;view.pt0=-2;view.pdur=1;}
 if(scenario==4 || scenario==5 || scenario==6 || scenario==17 || scenario==31){view.row=0;view.prow=0;view.pto=0;view.pull=.8f;view.pfrom=1;view.pt0=-.1f;view.pdur=.7f;}
 if(scenario==7 || scenario==8 || scenario==16 || scenario==19 || scenario==33){view.pto=1;view.pull=.2f;view.pfrom=0;view.pt0=0;view.pdur=1;}
 if(scenario==8)ui_follow_begin(&follow,KEY_A,(u32)view.prow<<16|(u32)view.pidx,view.t);
 }}
static u32 input_keys_down(void){return keys[frame];}
static u32 input_keys_held(void){return held_keys[frame];}
static int touch_y=225;
void hidTouchRead(touchPosition*p){*p=(touchPosition){80,touch_y};}
static u32 ui_bar_input(const ui_button_t*b,int n,u32 k){(void)b;(void)n;return (k&KEY_TOUCH)&&touch_action?(k&~KEY_TOUCH)|touch_action:k;}
static const shelf_box *shelf_pulled_box(const shelf_view*v){return v->pull>.002f?&rows[v->prow].box[v->pidx]:NULL;}
static bool shelf_scene_hands(void){return hands;}
static void bb_settings_game(const bb_system_t*s,const char*p,const char*k,const char*t,void(*draw)(void*),void*ud){(void)s;(void)p;(void)k;(void)t;(void)draw;(void)ud;options++;}
static library_result library_load_result(const char*p,bool b){(void)p;(void)b;rescans++;if(scenario==29)frames=frame;return scenario==26?LIBRARY_EMPTY:scenario==30?LIBRARY_CANCELLED:0;}
static int launch_frame=-1,out_frame=-1;
static bool launch(char*p,size_t n){(void)p;(void)n;launch_calls++;launch_frame=frame;if(scenario==27){paused=true;cover_drain_pending=true;}launched=view.t-view.play_t0;return true;}
#define log_printf(...) ((void)0)
#define ensure_built() ((void)0)
#define ui_swap_enter() ((void)0)
#define visit_begin() false
#define bb_loading_begin(t,p) ((void)0)
#define bb_loading_active() false
#define bb_loading_end() ((void)0)
#define ui_swap_launch_cover() ((void)0)
static void gspWaitForVBlank(void){assert(0);}
typedef struct {bool (*library_final)(void);} bb_shell_ops;
static const struct {const struct {const bb_shell_ops *shell;} *sys;} ret;
#define show_played() ((void)0)
#define shelf_scene_in_room() true
#define datapack_poll() ((void)0)
#define datapack_pause_validation() ((void)0)
static bool modal_hit(int kind){if(modal_kind==kind && frame==modal_frame){modal_frame=-1;clock_us+=2000000;return true;}return false;}   /* once */
#define covers_home_frame() modal_hit(1)
#define aptSetHomeAllowed(x) ((void)0)
#define shelf_scene_wall_pose(...) true
#define room_pace_priority(...) false
#define shelf_scene_begin(...) ((void)0)
static bool prime_ready=true;static int settled_asks;
#define shelf_scene_prime(...) true
#define shelf_scene_settled(...) (settled_asks++,prime_ready)
#define shelf_scene_prepare(...) ((void)0)
#define video_room_3d() false
#define music_play(...) ((void)0)
#define music_stream(...) ((void)0)
static void covers_resume(void){paused=false;}
#define bb_after_game_reveal() ((void)0)
static bool shelf_scene_launch,shelf_scene_launch_settled;
static void bb_shelf_set_launch_settled(bool settled){shelf_scene_launch_settled=settled;}
static bool shelf_apt_suspended;
static void shelf_apt_cb(APT_HookType hook,void *param){(void)param;if(hook==APTHOOK_ONSUSPEND || hook==APTHOOK_ONSLEEP)shelf_apt_suspended=true;}
static aptHookCookie shelf_apt_cookie;
static void bb_shelf_apt_hook_ensure(void){aptHook(&shelf_apt_cookie,shelf_apt_cb,NULL);}
static bool bb_shelf_apt_suspended_take(void){bool s=shelf_apt_suspended;shelf_apt_suspended=false;return s;}
static bool built=true,settled_colors,capture_colors;
static bool adapters_final=true;
static bool shelf_adapters_final(void){return adapters_final;}
static void shelf_colors_prepare_capture(bool capture,bool settled){capture_colors=capture;settled_colors=settled;}
#define shelf_colors_queue_save() ((void)0)
static int notes;static void covers_spine_note_shelf(void){notes++;}
static void covers_priming(bool on){(void)on;}
static void covers_spine_return(const void *sys){(void)sys;}
static bool covers_spine_kept_for(const void *sys){(void)sys;return false;}
static bool room_theme=true;
#define theme_is_room() room_theme
#define list_look_library_hit(...) -1
#define list_look_library_in_rows(...) false
#define chosen_box() ((const shelf_box *)0)   /* the list themes' game (tests/shelf) */
#define theme_room(...) false
#define theme() 0
#define room_pace_restart() ((void)0)
static bool bb_index_poll(bool refresh){assert(refresh);return ((scenario==37 || scenario==38) && frame==1) || (scenario==77 && frame<50);}
#define bb_index_status() (modal_kind==3 && frame>=modal_from?BB_INDEX_ERROR:BB_INDEX_COMPLETE)
#define bb_index_scans() 1u
typedef int bb_index_status_t;
#define ui_confirm_action(...) modal_hit(3)
#define ui_confirm_notice(...) modal_hit(3)
#define dev_tick(...) false
#define dev_ui_take() 0
static int fake_saves(void){return modal_hit(2)?BB_SAVES_ASKED:0;}
#define bb_platform_saves(...) fake_saves()
#define settle_input() ((void)0)
#define library_key() catalog_key
static void bb_card_postcards_clear(void){}
static void bb_card_postcards_leave(void){}
static void bb_card_postcards_drain(const char *title,void (*top)(void *)){(void)title;(void)top;}
static void bb_card_postcards_handoff(const char *path){(void)path;}
#define room_scene_library_follow(...) ((void)0)
#define shelf_colors_restore(...) ((void)0)
#define shelf_colors_ready(...) true
#define shelf_colors_forget(...) ((void)0)
#define shelf_colors_covers_changed(...) ((void)0)
#define refresh_played() ((void)0)
#define room_hands_prepare_ms(...) ((void)0)
#define room_hands_preload_step() true
#define room_pace_add(...) ((void)0)
static bool library_settled(int still);
static bool covers_stop(void){paused=true;return !worker_busy;}
#define covers_library_try_begin() true
#define covers_library_end() ((void)0)
#define bb_system_total() (scenario==26?0:24)
#define bb_index_complete() true
#define bb_index_busy() false
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
unsigned shelf_card_slot(void){return 0;}   /* shelf_card.c (Save Slots): the Active slot */
#endif
#define shelf_scene_launch_seconds(...) .5f
static u32 ui_swap_keys(u32 keys,u32 mask){
 if(scenario!=39 || mask!=UI_SWAP_REMOTE)return keys;
 float elapsed=view.t-view.play_t0;
 if(keys & UI_SWAP_REMOTE){fade_started=elapsed;return 0;}
 return elapsed-fade_started>=UI_MOTION_DIM_S?UI_SWAP_REMOTE:0;
}
static u32 ui_moved(u32 keys){return keys&~KEY_A;}   /* ui.c: a move with A is the move only (no hand-over here) */
#define settings_ui_run(...) ((void)(settings_open++))
#define shelf_scene_strip_hit(...) -1
#define shelf_scene_card_hit(...) -1
#define shelf_room_letter_hit(...) -1
u32 shelf_r15_touch(shelf_view *v, u32 k, void (*draw_top)(void *)) __attribute__((weak));
static bool search_results(void){return false;}
static bool search_card(void){return false;}
static void search_close(void){}
static void search_restore(shelf_view *v){(void)v;}
static void search_labels(void){}
static bool search_keys(shelf_view *v,u32 *k,u32 held){(void)v;(void)k;(void)held;return false;}
static u32 search_touch(shelf_view *v,u32 k){(void)v;return k;}
int shelf_r15_card_keys(shelf_view *v, u32 *kp, u32 *heldp, void (*draw_top)(void *)) __attribute__((weak));
bool shelf_r15_rescan_held(const shelf_view *v) __attribute__((weak));
#define bb_library_letter_jump(row,selected,direction) (selected)   /* one letter: L / R stay (tests/library_letters) */
#define covers_stop_wait() covers_stop()
#define covers_reset() ((void)0)
#define bb_games_dir_retry() ((void)0)
static bool take_folders;
#define settings_ui_take_folders() take_folders
static int cover_ready_frame;   /* the full-size cover is made from this frame on (a slow SD card: later than UI_SHELF_COVER_WAIT_S) */
#define covers_full(...) (frame>=cover_ready_frame)
#define covers_takeout_ready(...) covers_full(__VA_ARGS__)
typedef int Tex3DS_SubTexture;
typedef struct {const void *cover;} room_hands_case;
static struct {const void *rt;unsigned who,tier;} shelf_scene_case_back;
static bool in_room(void){return true;}
/* the Room scene (shelf_scene_live): live, or made and not drawn yet, or not made (a failed prepare) */
static bool scene_live=true;static struct {bool ready;} shelf_scene_state={true};
static bool shelf_scene_live(void){return scene_live && room_theme;}
static int shelf_scene_cell_of(const shelf_box *box){(void)box;return 0;}
static unsigned back_who(const shelf_box *box){return box->row;}
static void case_of(const shelf_box *box,room_hands_case *out,Tex3DS_SubTexture *sub){
 (void)box;(void)sub;out->cover=&cover_ready_frame;
}
static bool room_hands_case_warm(const room_hands_case *box,u64 budget){
 assert(box->cover && budget==SYSCLOCK_ARM11/1000*4);case_warms++;return case_warm;
}
#define room_hands_loaded() hands_loaded
#define room_hands_failed() false
#define room_hands_late() hands_late
#define room_hands_set_late() (hands_late=true)
#define room_hands_late_clear() (hands_late=false)
#define covers_focus(...) ((void)0)
#define COVER_HINT_MAX_ASK 512
#define covers_hint(...) ((void)0)
#define covers_hint_stale(...) false
#define covers_offline_frames() 0
#define ui_notice_offline(...) ((void)0)
#define covers_pump() ((void)0)
#define covers_collection_start() ((void)0)
void shelf_log_leave(const shelf_view *v,int result){(void)v;(void)result;}
#define shelf_scene_frame(...) ((void)0)
#define music_update() ((void)0)
#define room_pace_moment(...) ((void)0)
#define room_pace_hook() ((void)0)
#define room_pace_frame(...) ((void)0)
#include "page_turn.h"
#include "ui_destination.h"
static const ui_destination *entry_scene;
#define video_room_plain(...) ((void)0)
#define linearSpaceFree() 0ul
static float clip_scale=1;
#define shelf_scene_clip_seconds(v,n,fallback) ((fallback)*clip_scale)
static void draw_top(void*p){(void)p;}static void draw_bottom(void*p){(void)p;}
'''
main=r'''
static void check_frame(void){
 if(out_frame<0 && view.pto==1 && progress()>=1)out_frame=frame;   /* the box is out from this frame on */
 if(view.pto==1)pull_drew_hands=room_hands_file()!=NULL;
 if(scenario==33 && frame==0){catalog_key=2;view.pull=view.pto=1;}
 if(scenario==34 && frame==0){catalog_key=2;view.pto=1;view.pull=0;view.pfrom=0;view.pt0=view.t;view.pdur=1;}
 if(scenario==35 && frame==0){catalog_key=2;want_out=0;worker_busy=true;}
 if(scenario==36 && frame<30)assert(builds==0);
 if(scenario==HANDS_TIMEOUT){   /* the hands' file never comes (the later thread is busy): the take-out starts without it after the longer cap, never earlier, never by reading it here */
  if(frame==0){want_out=0;want_row=view.row;want_idx=view.sel[view.row];hands_loaded=false;}
  if(frame<HANDS_CAP_FRAMES-1)assert(view.pto==0 && want_out>=0);
  if(frame==HANDS_CAP_FRAMES+2)assert(view.pto==1);   /* a press after a game never waits longer than the cover wait */
 }
 if(scenario==CASE_WARMUP){if(frame<HANDS_CAP_FRAMES-6)assert(view.pto==0);if(frame==HANDS_CAP_FRAMES-6)case_warm=true;}
 if(scenario==SLOW_COVER){
  if(view.t<=UI_SHELF_COVER_WAIT_S)assert(view.pto==0);
  if(frame==11){case_warms_while_waiting=case_warms;case_warm=true;}
 }
 if(scenario==PULL_SCOPE){
  if(frame==1){assert(view.pto==1 && !pulled_with);hands_loaded=true;}
  if(frame==69)assert(!room_hands_file()); // loading completed while the first box was out
  if(frame==119)assert(view.pto==0 && view.pull<=.002f && room_hands_file());
  if(frame>=121 && frame<125)assert(view.pto==0 && want_out>=0);
  if(frame==125)case_warm=true;
 }
 if(scenario==HANDS_REPEAT){   /* a second A while the take-out waits for the hands does not start the wait again: out at the first press' cap */
  if(frame==HANDS_CAP_FRAMES-2)assert(view.pto==0 && want_out>=0);
 }
 if(scenario==HANDS_ARRIVE){   /* A before the hands' file is loaded: the take-out waits for it (the file was read on the menu thread, 319 ms) */
  if(frame==0){want_out=0;want_row=view.row;want_idx=view.sel[view.row];hands_loaded=false;}
  if(frame<3)assert(view.pto==0 && want_out>=0);
  if(frame==3)hands_loaded=true;
 }
 if((scenario==34 || scenario==35) && frame==1)assert(!strcmp(rows[1].box[0].key,"picked-game"));
 if(scenario==1 || scenario==2){assert(view.sel[1]==0 && view.pto==1 && view.side==(scenario==1?3:2));} // R from the back: on round to the edge (no hands: no turn)
 if(scenario==3)assert(view.pto==0 && view.side==1);
 if(scenario==4 && frame==0)assert(favorite_pending && builds==0 && toggles==0);
 if(scenario==4 && frame==1)assert(favorite_pending && builds==0 && toggles==0);
 if(scenario==5 && frame==1)assert(view.sped && favorite_pending && builds==0);
 if(scenario==7 && frame==0)assert(view.turn_queued==-1);
 if(scenario==23 && frame==0){assert(paused);generation=catalog_key;}
 if(scenario==23 && frame==1)assert(!paused && !cover_drain_pending);
 if(scenario==8 && frame==0){int count; const ui_button_t *buttons=bar(&count); assert(view.sped && follow.kept && count==4 && !strcmp(buttons[3].label,"Lifting..."));}
}
static void reset(int id,int count){
 invalidated=false;scenario=id;frames=count;frame=polls=builds=toggles=options=rescans=edge_sounds=settings_open=sounds=launch_calls=0;clock_us=0;hands=true;touch_action=0;clip_scale=1;touch_y=225;cover_ready_frame=0;launch_frame=-1;out_frame=-1;stall_frame=-1;modal_kind=0;modal_frame=hook_frame=-1;modal_from=1<<30;
 memset(keys,0,sizeof(keys));memset(held_keys,0,sizeof(held_keys));memset(&view,0,sizeof(view));
 view=(shelf_view){.rows=rows,.nrows=3,.total=24,.row=1,.level=SHELF_ONE,.zoom=1,.zto=1,.pdur=1};
 for(int r=0;r<3;r++){rows[r]=(shelf_row){.box=data+r*8,.n=8};for(int i=0;i<8;i++)rows[r].box[i].row=i;strcpy(rows[r].box[0].key,"picked-game");}
 favorite_rebuild_pending=false;favorite_pending=false;want_out=-1;generation=catalog_key=1;paused=worker_busy=false;cover_drain_pending=false;
 room_hands_pull(true);hands_loaded=true;hands_late=pull_drew_hands=false;case_warm=true;case_warms=case_warms_while_waiting=0;
 memset(&shelf_scene_case_back,0,sizeof(shelf_scene_case_back));
}
static void go(void){char path[32];unsigned slot=0;(void)slot;shelf_run(path,sizeof(path) SHELF_SLOT(&slot));}
static void slow_cover(void){
 reset(SLOW_COVER,48);
 cover_ready_frame=1000;case_warm=false;keys[0]=KEY_A;
 shelf_scene_case_back.rt=&cover_ready_frame;shelf_scene_case_back.tier=2;
 go();
 assert(view.pto==1 && pull_drew_hands && want_out<0);
 assert(view.pt0>UI_SHELF_COVER_WAIT_S && view.pt0<UI_SHELF_COVER_WAIT_S+.025f);
 assert(case_warms_while_waiting>0);
}
static void pull_scope(void){
 reset(PULL_SCOPE,132);hands_loaded=false;hands_late=true;case_warm=false;
 keys[0]=KEY_A;keys[70]=KEY_B;keys[120]=KEY_RIGHT;keys[121]=KEY_A;
 go();assert(view.pto==1 && pull_drew_hands && view.pidx==1 && case_warms>1);
 reset(PULL_EXIT,10);hands_loaded=false;hands_late=true;keys[0]=KEY_A;keys[1]=KEY_START;
 go();assert(view.pto==1 && frame==1);
 hands_loaded=true;
 assert(room_hands_file()); // the Room's Settings preview can use the file after leaving
}
static void case_ready_while_skipped(void){
 reset(CASE_WHILE_SKIPPED,1);case_warm=false;
 room_hands_pull(false);
 assert(!room_hands_file());
 assert(!shelf_scene_case_ready(&view) && case_warms==1);
 case_warm=true;
 assert(shelf_scene_case_ready(&view) && case_warms==2);
}
int main(int argc,char **argv){
 if(argc>1){
  if(!strcmp(argv[1],"slow-cover"))slow_cover();
  else if(!strcmp(argv[1],"pull-scope"))pull_scope();
  else if(!strcmp(argv[1],"case-ready"))case_ready_while_skipped();
  else return 2;
  return 0;
 }
 reset(180,1);keys[0]=KEY_L;go();assert(view.side==1 && view.turn_steps==-1 && view.pto==1 && view.sel[1]==0); // card open, back to spine
 reset(1,1);keys[0]=KEY_R;go();assert(polls==1); // endpoint never pages
 reset(2,1);hands=false;keys[0]=KEY_R;go();assert(view.sel[1]==0 && view.pto==1); // fallback consumes
 reset(3,1);keys[0]=KEY_B;go(); // B from spine puts back, never turns first
 reset(4,2);keys[0]=KEY_Y;keys[1]=KEY_Y;go();assert(toggles==0 && builds==0); // second Y cannot rebuild returning Favorite
 reset(5,2);keys[0]=KEY_Y;keys[1]=KEY_B;go();assert(polls==2); // B polled and speeds pending return
 reset(6,3);keys[0]=KEY_Y;keys[1]=KEY_START;go();assert(polls==2 && toggles==1 && builds==0); // START polled, commits target and exits
 reset(7,80);keys[0]=KEY_L;go();assert(view.side==3 && view.turn_steps==-1 && view.turn_queued==0 && view.sel[1]==0); // L during the lift: after it, round the other way to the edge
 reset(8,1);keys[0]=KEY_A;go(); // A while the box comes out hurries it and is kept
 reset(40,150);keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==1); // A, A quickly: take out, then play (the repeat is kept until the box is out)
 reset(41,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[5]=KEY_A;keys[9]=KEY_A;go();assert(launch_calls==1); // more repeats are still one
 reset(42,150);keys[0]=KEY_A;keys[3]=KEY_B;go();assert(launch_calls==0 && view.pto==0); // B reverses and calls the kept A off
 reset(43,150);keys[0]=KEY_A;keys[3]=KEY_DOWN;go();assert(launch_calls==0); // a move calls it off
 reset(44,150);keys[0]=KEY_A;go();assert(launch_calls==0 && view.pto==1); // a single A only takes the box out
 reset(46,150);keys[0]=KEY_B;keys[3]=KEY_B;go();assert(view.level==SHELF_ALL); // B, B quickly: put back, then the wall (the repeat is kept until the box is in)
 reset(47,150);keys[0]=KEY_B;go();assert(view.level==SHELF_ONE && view.pto==0); // a single B only puts the box back
 reset(48,150);clip_scale=3;keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==0 && view.pto==1); // the box takes 3 s: the kept A is dropped after its short life, nothing launches
 reset(49,150);touch_y=100;keys[0]=KEY_TOUCH;keys[3]=KEY_TOUCH;go();assert(launch_calls==1); // two taps on the card are A, A: take out, play (the repeat is kept the same way)
 reset(50,150);touch_y=100;keys[0]=KEY_TOUCH;go();assert(launch_calls==0 && view.pto==1); // a single tap on the card takes the box out only
 reset(45,150);keys[0]=KEY_A;keys[100]=KEY_A;go();assert(launch_calls==1); // a patient second A plays too

 /* the box is out on the very frame the kept A is applied: B (or a move) on that frame calls it off, nothing launches */
 reset(51,150);keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==1);int done=launch_frame,out=out_frame;assert(done>5 && out>40 && out<done);
 int due=-1;   /* the last frame on which B still calls the kept A off: the completion frame */
 for(int f=10;f<=done;f++){reset(52,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[f]=KEY_B;go();if(launch_calls==0){assert(view.pto==0);due=f;}}
 assert(due==out);   /* the last frame before the box is out is the last on which B still beats the kept A: the completion frame itself */ // B on the completion frame reverses the box
 reset(53,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[due+1]=KEY_B;go();assert(launch_calls==1); // one frame later the game was asked for already
 reset(54,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[due]=KEY_DOWN;go();assert(launch_calls==0); // a move on that frame
 reset(55,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[due]=KEY_X;go();assert(launch_calls==0); // another key on that frame
 /* a kept A leaves with every route that leaves the box screen: Settings (SELECT), the shoulder keys (turn or page), START */
 reset(60,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[out-5]=KEY_SELECT;go();assert(settings_open==1 && launch_calls==0); // Settings during the lift: closing it plays nothing
 reset(61,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[out-10]=KEY_R;go();assert(launch_calls==0); // R during the lift (a queued turn)
 reset(62,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[out-5]=KEY_L;go();assert(launch_calls==0); // L during the lift
 reset(63,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[due]=KEY_R;go();assert(launch_calls==0); // R on the completion frame
 reset(64,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[due]=KEY_SELECT;go();assert(launch_calls==0 && settings_open==1); // Settings on the completion frame
 reset(65,150);keys[0]=KEY_A;keys[3]=KEY_A;keys[out-5]=KEY_START;go();assert(launch_calls==0); // START leaves the shelf
 reset(68,150);stall_frame=out-5;keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==0); // the console slept during the lift: nothing plays on waking
 reset(66,400);cover_ready_frame=1000;keys[0]=KEY_A;keys[2]=KEY_A;keys[6]=KEY_L;go();assert(launch_calls==0); // L while the cover loads
 reset(67,400);cover_ready_frame=1000;keys[0]=KEY_A;keys[2]=KEY_A;keys[6]=KEY_SELECT;go();assert(launch_calls==0 && settings_open==1); // Settings while the cover loads
 /* a card or HOME that takes the screen restarts the frame clock: the kept A must not come back with it */
 reset(69,150);modal_kind=1;modal_frame=out-5;keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==0); // HOME while the covers use the network
 reset(70,150);modal_kind=2;modal_frame=out-5;keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==0); // a save question card
 reset(71,400);cover_ready_frame=1000;modal_kind=3;modal_frame=modal_from=6;keys[0]=KEY_A;keys[2]=KEY_A;go();assert(launch_calls==0); // a rescan error card during the cover wait
 reset(72,150);hook_kind=APTHOOK_ONSLEEP;hook_frame=out-5;keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==0); // sleep is told by the system hook, the clock is not consulted
 reset(73,150);hook_kind=APTHOOK_ONSUSPEND;hook_frame=out-5;keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==0); // HOME suspend
 reset(74,150);hook_kind=APTHOOK_ONWAKEUP;hook_frame=out-5;keys[0]=KEY_A;keys[3]=KEY_A;go();assert(launch_calls==1); // waking is no reason to drop it
 assert(host_apt_hook == shelf_apt_cb); // app-owned hook stays registered (sets flag only, never calls into home.bbh)
 /* A, A and then L or R on the same frame as the second A or the next one, for every spacing: nothing may start */
 static const int ready[]={0,3,10,30,50};
 for(int cv=0;cv<5;cv++)for(int gap=1;gap<=8;gap++)for(int after=0;after<=2;after++)for(int sh=0;sh<2;sh++){
  reset(80,260);cover_ready_frame=ready[cv];keys[0]=KEY_A;keys[gap]=KEY_A;keys[gap+after]|=sh?KEY_R:KEY_L;go();
  if(launch_calls!=0){fprintf(stderr,"shoulder window: cover ready at %d, A at 0 and %d, %s %d frames later started the game\n",ready[cv],gap,sh?"R":"L",after);}
  assert(launch_calls==0);
 }
 /* the shoulder key is seen only as a hold (its tap fell between two polls): still another key */
 for(int sh=0;sh<2;sh++)for(int gap=1;gap<=6;gap++)for(int after=0;after<=1;after++){
  reset(81,200);keys[0]=KEY_A;keys[gap]=KEY_A;for(int f=gap+after;f<gap+after+4;f++)held_keys[f]=sh?KEY_R:KEY_L;go();
  if(launch_calls!=0)fprintf(stderr,"held shoulder: A at 0 and %d, %s held %d frames after started the game\n",gap,sh?"R":"L",after);
  assert(launch_calls==0);
 }
 /* a slow cover (the wait ends after UI_SHELF_COVER_WAIT_S): the repeats made while it loads still play the game once the box is out */
 reset(56,400);cover_ready_frame=1000;keys[0]=KEY_A;keys[2]=KEY_A;keys[4]=KEY_A;go();assert(launch_calls==1);
 reset(58,400);cover_ready_frame=1000;keys[0]=KEY_A;go();assert(launch_calls==0);int slow_out=out_frame;assert(slow_out>80);   // one A, a slow cover: the plain lift
 reset(57,400);cover_ready_frame=1000;keys[0]=KEY_A;keys[2]=KEY_A;go();assert(launch_calls==1 && out_frame<slow_out-10);   // a repeat during the cover wait hurries the lift once it starts
 /* the box in the hand is the one that counts: a move puts it back and selects another; A during that return does not bring the old one out */
 reset(59,200);keys[0]=KEY_A;keys[due+10]=KEY_DOWN;keys[due+12]=KEY_A;go();assert(launch_calls==0 && view.pto==0 && view.pull<.01f);
 reset(9,80);view.level=SHELF_ALL;view.zoom=view.zto=0;keys[0]=KEY_Y;held_keys[0]=KEY_Y;go();assert(rescans==0);
 reset(10,90);view.level=SHELF_ALL;view.zoom=view.zto=0;keys[0]=KEY_Y;for(int i=0;i<90;i++)held_keys[i]=KEY_Y;go();assert(rescans==1);
 reset(11,90);view.level=SHELF_ALL;view.zoom=view.zto=0;touch_action=KEY_Y;keys[0]=KEY_TOUCH;for(int i=0;i<90;i++)held_keys[i]=KEY_TOUCH;go();assert(rescans==1);
 reset(12,1);keys[0]=KEY_LEFT;go();assert(view.row==1 && view.sel[1]==0 && view.cv<0 && edge_sounds==0 && sounds==0); // the end of a shelf leans, silent
 reset(21,90);keys[0]=KEY_LEFT;for(int i=0;i<90;i++)held_keys[i]=KEY_LEFT;go();assert(edge_sounds==0 && sounds==0); // repeats nudge silently
 reset(22,3);keys[0]=KEY_L;keys[2]=KEY_L;go();assert(edge_sounds==0 && sounds==0); // a page press at the end is silent too
 reset(13,1);keys[0]=KEY_UP;go();assert(view.row==1);
 reset(14,1);keys[0]=KEY_DOWN;go();assert(view.row==1 && view.sel[1]==1);
 reset(16,1);keys[0]=KEY_X;go();assert(options==1 && builds==0); // early X opens options
 reset(17,90);keys[0]=KEY_Y;go();assert(toggles==1 && builds==0 && !favorite_pending);
 reset(19,80);keys[0]=KEY_R;keys[3]=KEY_L;go();assert(view.side==0 && view.turn_queued==0); // R then L during the lift: no turn
 reset(33,80);keys[0]=KEY_R;keys[2]=KEY_R;go();assert(view.side==2 && view.turn_steps==2 && view.turn_queued==0); // two presses during the lift: half round, once
 reset(20,2);view.sel[1]=4;keys[0]=KEY_LEFT;held_keys[0]=KEY_LEFT;keys[1]=KEY_CPAD_LEFT;held_keys[1]=KEY_LEFT|KEY_CPAD_LEFT;go();assert(view.sel[1]==3);
 reset(23,2);catalog_key=2;worker_busy=true;go();assert(!paused);
 reset(24,1);catalog_key=2;worker_busy=true;go();assert(paused && !cover_drain_pending); // APT exit transfers pause
 reset(25,2);catalog_key=2;worker_busy=true;keys[0]=KEY_START;go();assert(!paused); // room exit gives pause back
 reset(26,90);view.level=SHELF_ALL;view.zoom=view.zto=0;keys[0]=KEY_Y;for(int i=0;i<90;i++)held_keys[i]=KEY_Y;go();assert(rescans==1 && !paused);
 reset(27,90);keys[0]=KEY_A;go();assert(paused && !cover_drain_pending); // launch never wakes a draining worker
 reset(39,90);keys[0]=KEY_A;go();
 assert(!fade_started && launched>=.5f && launched<.54f); // finish opening, keep the box until the game paints
 reset(28,1);catalog_key=2;view.pull=0;worker_busy=true;keys[0]=KEY_Y;go();assert(toggles==1 && builds==0 && favorite_rebuild_pending); // changed catalog cannot bypass slot invalidation
 reset(29,90);view.level=SHELF_ALL;view.zoom=view.zto=0;keys[0]=KEY_Y;for(int i=0;i<90;i++)held_keys[i]=KEY_Y;go();assert(rescans==1 && paused); // close transfers the rescan pause
 reset(31,90);keys[0]=KEY_Y;keys[1]=KEY_SELECT;go();assert(settings_open==1 && toggles==1 && builds==0 && !favorite_pending); // Settings during Favorite put-back preserves and completes the target
 reset(32,90);catalog_key=2;go();assert(builds==1 && generation==catalog_key); // populated early visit follows later publication
 reset(37,3);go();assert(builds==1 && generation==catalog_key); // presentation completes after shared counts are already final
 /* a rebuilt list takes no row input until one frame of it has been presented: an A on the frame that rebuilt it answers a list the player has not seen */
 reset(80,90);room_theme=false;catalog_key=2;go();room_theme=true;assert(builds==1 && launch_calls==0);int rb=build_frame;
 reset(81,90);room_theme=false;catalog_key=2;keys[rb]=KEY_A;go();room_theme=true;assert(builds==1 && launch_calls==0); // that frame's A is no answer
 reset(82,90);room_theme=false;catalog_key=2;keys[rb+1]=KEY_A;go();room_theme=true;assert(builds==1 && launch_calls==1); // the next frame's A is: not lost
 reset(38,2);worker_busy=true;go();assert(builds==0 && invalidated); // exit before a consumed notice can rebuild
 reset(34,2);go();assert(builds==0 && view.pidx==0 && view.pto==1); // first lift frames retain the picked game
 reset(35,2);go();assert(builds==0); // pending take-out blocks geometry too
 reset(HANDS_ARRIVE,8);go();assert(view.pto==1 && want_out<0 && pull_drew_hands);hands_loaded=true; // out once the hands are there, not before, and with them
 reset(HANDS_TIMEOUT,260);go();assert(view.pto==1 && want_out<0 && !pull_drew_hands && hands_late);hands_loaded=true;hands_late=false; // out without them after the cap; the load goes on, the menu remembers the wait did not pay
 reset(HANDS_REPEAT,HANDS_CAP_FRAMES+40);hands_loaded=false;keys[0]=KEY_A;keys[HANDS_CAP_FRAMES/2]=KEY_A;go();assert(view.pto==1 && want_out<0 && !pull_drew_hands);hands_loaded=true;hands_late=false; // the repeat A kept the first time: out at the first press' cap, not later
 reset(HANDS_ALREADY_LATE,6);hands_loaded=false;hands_late=true;keys[0]=KEY_A;go();assert(view.pto==1 && !pull_drew_hands);hands_loaded=true;hands_late=false; // after one slow load the next box goes at once, without the hands
 reset(CASE_WARMUP,140);hands_loaded=true;case_warm=false;keys[0]=KEY_A;go();assert(view.pto==1 && pull_drew_hands);case_warm=true; // loaded, the take-out waits for the case texture's budgeted frames (no 34-84 ms bake in one frame)
 reset(77,85);go();assert(builds==1 && build_frame>=79); // unchanged count, 50 batches, one rebuild
 reset(36,32);catalog_key=36;go();assert(builds==1); // real 30-frame settling
 // the Room scene failed to be made (no memory): A takes the box out at once, never an endless wait
 reset(67,10);case_warm=false;scene_live=false;shelf_scene_state.ready=false;keys[0]=KEY_A;go();assert(view.pto==1 && case_warms==0);
 // made, not drawn yet (an A on the shelf's first frame): it waits for that frame, and never past the hands' cap
 reset(68,10);scene_live=false;shelf_scene_state.ready=true;keys[0]=KEY_A;go();assert(view.pto==0);
 reset(69,260);scene_live=false;keys[0]=KEY_A;go();assert(view.pto==1 && !pull_drew_hands);
 scene_live=true;shelf_scene_state.ready=true;hands_late=false;
 reset(33,2);go();assert(builds==0); // defer geometry while a box is held
 reset(30,90);view.level=SHELF_ALL;view.zoom=view.zto=0;keys[0]=KEY_Y;for(int i=0;i<90;i++)held_keys[i]=KEY_Y;go();assert(rescans==1 && !paused && !view.notice); // cancel clears the hold hint
 slow_cover();pull_scope();case_ready_while_skipped();
 shelf_repeat rep={0};assert(shelf_browse_step(&rep,KEY_LEFT,KEY_LEFT,0)==-1);
 assert(shelf_browse_step(&rep,KEY_CPAD_LEFT,KEY_LEFT|KEY_CPAD_LEFT,.01f)==0);
 assert(shelf_browse_step(&rep,0,KEY_LEFT,.41f)==-1);
 // the shelf's file is written on leaving only from a settled open shelf (not the wall, not an unsettled shelf)
 reset(60,20);keys[0]=KEY_START;notes=0;go();assert(notes==1);
 reset(61,20);keys[0]=KEY_START;notes=0;prime_ready=false;go();prime_ready=true;assert(notes==0);
 reset(62,20);view.level=SHELF_ALL;view.zoom=view.zto=0;keys[0]=KEY_START;notes=0;go();assert(notes==0);
 // a list look (PSX3D, Simple): leaving an open list (START, or SELECT to the folders) never asks the Room scene
 reset(63,20);room_theme=false;keys[0]=KEY_START;notes=0;settled_asks=0;go();room_theme=true;assert(notes==0 && settled_asks==0);
 reset(64,20);room_theme=false;take_folders=true;keys[0]=KEY_SELECT;notes=0;settled_asks=0;go();room_theme=true;take_folders=false;
 assert(frame<frames && notes==0 && settled_asks==0); // left early to the folders, the app still running
 // a game started from a list look keeps no shelf (a Room frame earlier this session left a stale view)
 reset(65,20);room_theme=false;shelf_scene_launch=true;keys[0]=KEY_A;keys[2]=KEY_A;go();room_theme=true;assert(launch_calls==1 && !shelf_scene_launch && !capture_colors && !settled_colors);
 reset(66,300);shelf_scene_launch=false;keys[0]=KEY_A;keys[150]=KEY_A;go();
 assert(launch_calls==1 && shelf_scene_launch && shelf_scene_launch_settled && settled_colors && capture_colors);
 reset(67,300);prime_ready=false;keys[0]=KEY_A;keys[150]=KEY_A;go();prime_ready=true;
 assert(launch_calls==1 && shelf_scene_launch && !shelf_scene_launch_settled && !settled_colors);
 reset(68,300);adapters_final=false;keys[0]=KEY_A;keys[150]=KEY_A;go();adapters_final=true;
 assert(launch_calls==1 && shelf_scene_launch && !shelf_scene_launch_settled && !settled_colors);
 shelf_scene_launch=false;
 puts("Shipped shelf_run with fake HID/clock/catalog: endpoints, fallback, return identity, pending START/B, lift, hold/touch rescan and shelf bounds PASS");
}
'''
with tempfile.TemporaryDirectory() as td:
 p=Path(td)
 settled=s[s.index('static bool library_settled(int still)'):s.index('static bool first_view_started;')].replace('library_settled(', 'real_library_settled(')+ '\nstatic bool library_settled(int still){return (scenario!=36 && scenario!=77) || real_library_settled(still); }\n'
 deadline='\n'.join(line for line in s.splitlines() if line.startswith('#define SHELF_RETURN_'))+'\n'
 follow_src=(r/'app/ui/ui_follow.c').read_text().replace('#include "ui_follow.h"','').replace('#include "cold_code.h"','')
 source=prefix+types+actions+fakes+'\n'+hands_file+'\n'+hands_pull+'\n'+case_ready+follow_src+deadline+settled+s[s.index("static bool cover_drain_pending;"):s.index("// App-owned shelf_scene_launch_settled",s.index("static bool cover_drain_pending;"))].replace("static bool cover_drain_pending;", "")+helpers+bars+scan_error+run+main
 (p/'test.c').write_text(source)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-Wno-unused-variable','-fsanitize=address,undefined','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'test.c'),'-lm','-o',str(p/'test')],check=True)
 subprocess.run([str(p/'test'),*sys.argv[1:]],check=True)
 if len(sys.argv)>1: sys.exit(0)

 # Restore the orphaned-pause call site in a private source copy: the real loop
 # must fail at the cancel-frame assertion, not at unrelated cache setup.
 bad=source.replace('cover_drain(rebuild)', 'rebuild && covers_stop()')
 assert bad!=source
 (p/'negative.c').write_text(bad)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'negative.c'),'-lm','-o',str(p/'negative')],check=True)
 result=subprocess.run([str(p/'negative')],capture_output=True,text=True)
 assert result.returncode!=0 and '!paused && !cover_drain_pending' in result.stderr,result.stderr
 print('Negative control: restored && covers_stop() fails the production-loop drain ownership assertion PASS')

 # An unconditional exit give-back must be caught on launch/APT close too.
 bad=source.replace('if(result != 1 && aptMainLoop() && gspHasGpuRight())cover_drain(false);\n\telse cover_drain_pending=false;', 'cover_drain(false);')
 assert bad!=source, 'production exit guard changed; update the mutation'
 (p/'exit-negative.c').write_text(bad)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'exit-negative.c'),'-lm','-o',str(p/'exit-negative')],check=True)
 result=subprocess.run([str(p/'exit-negative')],capture_output=True,text=True)
 assert result.returncode!=0 and 'paused && !cover_drain_pending' in result.stderr,result.stderr
 print('Negative control: unconditional exit resume fails the production launch/close ownership assertion PASS')

 # A settled shared count is insufficient when an adapter's rows arrive later.
 bad=source.replace('(*publication_changed || generation != library_key())', '(generation != library_key())')
 assert bad!=source
 (p/'publication-negative.c').write_text(bad)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'publication-negative.c'),'-lm','-o',str(p/'publication-negative')],check=True)
 result=subprocess.run([str(p/'publication-negative')],capture_output=True,text=True)
 assert result.returncode!=0 and 'builds==1 && generation==catalog_key' in result.stderr,result.stderr
 print('Negative control: shared counts without adapter notice strand shelf geometry PASS')

 # A kept repeat that is never applied is the lost press: A, A must fail to start the game.
 bad=source.replace('if (play_now) k |= KEY_A;', '')
 assert bad!=source
 (p/'follow-negative.c').write_text(bad)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'follow-negative.c'),'-lm','-o',str(p/'follow-negative')],check=True)
 result=subprocess.run([str(p/'follow-negative')],capture_output=True,text=True)
 assert result.returncode!=0 and 'launch_calls==1' in result.stderr,result.stderr
 print('Negative control: a kept repeat press never applied loses the second A PASS')

 # The same for B: a kept repeat never applied leaves B, B on the shelf.
 bad=source.replace('if (back_now) k |= KEY_B;', '')
 assert bad!=source
 (p/'follow-back-negative.c').write_text(bad)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'follow-back-negative.c'),'-lm','-o',str(p/'follow-back-negative')],check=True)
 result=subprocess.run([str(p/'follow-back-negative')],capture_output=True,text=True)
 assert result.returncode!=0 and 'view.level==SHELF_ALL' in result.stderr,result.stderr
 print('Negative control: a kept B never applied loses the second B PASS')

 # B on the completion frame: dropping the keys check of the due frame lets the kept A play first
 bad=source.replace('const bool play_now = ui_follow_due(&follow, forward, k | shoulder, moved, object, view.t);','const bool play_now = ui_follow_due(&follow, forward, 0, false, object, view.t);')
 assert bad!=source
 (p/'follow-late.c').write_text(bad)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'follow-late.c'),'-lm','-o',str(p/'follow-late')],check=True)
 result=subprocess.run([str(p/'follow-late')],capture_output=True,text=True)
 assert result.returncode!=0 and 'due==out' in result.stderr,result.stderr
 print('Negative control: a kept A that ignores the completion frame\'s keys plays after B PASS')
 # the life counted from the lift, not from the cover wait
 bad=source.replace('ui_follow_stage(&follow, view.t);','').replace('if (follow.kept) hurry();','')
 assert bad!=source
 (p/'follow-stage.c').write_text(bad)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'follow-stage.c'),'-lm','-o',str(p/'follow-stage')],check=True)
 result=subprocess.run([str(p/'follow-stage')],capture_output=True,text=True)
 assert result.returncode!=0 and 'launch_calls==1' in result.stderr,result.stderr
 print('Negative control: a repeat\'s life counted from the cover wait expires before a slow cover\'s lift ends PASS')

 # A during the return of another box than the selected one brings it out again (the old behavior): the box in the hand is not the one chosen
 bad=source.replace('if (view.prow == view.row && view.pidx == view.sel[view.row]) { take_back_out();','if (true) { take_back_out();')
 assert bad!=source
 (p/'follow-hand.c').write_text(bad)
 subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/'follow-hand.c'),'-lm','-o',str(p/'follow-hand')],check=True)
 result=subprocess.run([str(p/'follow-hand')],capture_output=True,text=True)
 assert result.returncode!=0 and 'view.pto==0' in result.stderr,result.stderr
 print('Negative control: A during the return of another box brings that box out again PASS')

 # a kept A that Settings or a shoulder key does not call off
 for name,old,new in (('shoulder-hold','(k | held) & (KEY_L | KEY_R)','k & (KEY_L | KEY_R)'),('clock','if (covers_home_frame()) { clock_restart(last); return -2; }','if (covers_home_frame()) { *last = svcGetSystemTick(); return -2; }'),('saves','{ settle_input(); clock_restart(last); }\n\t\t// the library changed','{ settle_input(); *last = svcGetSystemTick(); }\n\t\t// the library changed'),('scan','settle_input(); clock_restart(last);\n\t\t}\n\t\tif (covers_home','settle_input(); *last = svcGetSystemTick();\n\t\t}\n\t\tif (covers_home'),('hook','if (bb_shelf_apt_suspended_take()) follow_off();','(void)bb_shelf_apt_suspended_take();'),('settings','follow_off();   // Settings opened: a repeat kept for the box would play it when Settings closes','/**/'),('stall','if (elapsed > .5f) follow_off();   // the console slept or HOME was used: a repeat kept before it is stale','/**/'),
  ('shoulder','ui_follow_filter(&follow, k | shoulder, moved, object,','ui_follow_filter(&follow, k, moved, object,')):
  bad=source.replace(old,new,1)
  assert bad!=source,name
  if name=='shoulder':
   due='ui_follow_due(&follow, forward, k | shoulder,'
   assert due in bad
   bad=bad.replace(due,'ui_follow_due(&follow, forward, k,',1)
  if name=='settings': bad=bad.replace('settle_input(); clock_restart(&last); goto present;','settle_input(); last = svcGetSystemTick(); goto present;',1)   # Settings is called off twice: before it opens and when the clock restarts after it
  (p/('follow-'+name+'.c')).write_text(bad)
  subprocess.run(['cc','-std=gnu11','-Werror=implicit-function-declaration','-I'+str(r/'tests/app/host'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'app/ui'),str(p/('follow-'+name+'.c')),'-lm','-o',str(p/('follow-'+name))],check=True)
  result=subprocess.run([str(p/('follow-'+name))],capture_output=True,text=True)
  assert result.returncode!=0 and 'launch_calls==0' in result.stderr,(name,result.stderr)
  print('Negative control: a kept A that survives '+name+' PASS')
