#!/usr/bin/env python3
"""Exercise actual cartridge map macro and APT/menu functions against strict fakes."""
from pathlib import Path
import re,subprocess,tempfile
root=Path(__file__).resolve().parents[2]
def function(text,name):
 m=re.search(r'(?:static )?(?:const bb_pause_row |bool |void |int |unsigned )\*?'+name+r'\([^\n]*\)\s*\{',text);assert m,name
 a=m.start();n=text.index('{',a);depth=1;i=n+1
 while depth:
  if text[i]=='{':depth+=1
  if text[i]=='}':depth-=1
  i+=1
 return text[a:i]
with tempfile.TemporaryDirectory(prefix='breadbox-gba-check-') as td:
 td=Path(td)
 def run(name,code):
  f=td/(name+'.c');f.write_text(code)
  subprocess.run(['cc','-std=gnu11','-Wall','-Wextra','-Werror','-Wno-unused-function','-Wno-unused-variable','-Wno-unused-parameter','-fsanitize=address,undefined','-g','-I'+str(root/'systems/gba'),'-I'+str(root/'include/breadbox'),str(f),'-o',str(td/name)],check=True)
  subprocess.run([str(td/name)],check=True)
 s=(root/'gba-core/gba_memory.c').read_text();a=s.index('#define map_rom_entry');b=s.index('#define map_region',a)
 run('rom-map',r'''
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
static void *memory_map_read[8192];
'''+s[a:b]+r'''
int main(void) {
 for(unsigned pages=1;pages<=1024;pages++) {
  memset(memory_map_read,0,sizeof(memory_map_read));
  for(unsigned page=0;page<pages;page++) {
   void *p=(void *)(uintptr_t)(page+1);
   map_rom_entry(read,page,p,pages);
  }
  for(unsigned i=0;i<4096;i++) assert(!memory_map_read[i]);
  for(unsigned i=7168;i<8192;i++) assert(!memory_map_read[i]);
  for(unsigned i=0;i<1024;i++) {
   assert((uintptr_t)memory_map_read[4096+i]==i%pages+1);
   assert((uintptr_t)memory_map_read[5120+i]==i%pages+1);
  }
  for(unsigned i=0;i<512;i++) assert((uintptr_t)memory_map_read[6144+i]==i%pages+1);
 }
 puts("ROM map: all 1024 page counts (32 KiB through 32 MiB), no cross-window overwrite: PASS");
}
''')
 s=(root/'systems/gba/gba.c').read_text()
 pause=(root/'app/ui/bb_pause.c').read_text()
 ui=(root/'systems/gba/gba_settings_ui.c').read_text()
 run('lifecycle',r'''
#include <assert.h>
#include <string.h>
#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <stdio.h>
typedef unsigned u32;
typedef enum {APTHOOK_ONSUSPEND,APTHOOK_ONSLEEP,APTHOOK_ONEXIT,APTHOOK_ONRESTORE,APTHOOK_ONWAKEUP} APT_HookType;
static bool menu_paused,clock_reset,audio_paused,log_paused,game_active=true,run_stalled;
static bool apt_alive,remote_quit,gpu_right,g_new3ds;
static unsigned menu_row;
static unsigned state_slot,saves,gpu_calls,setting_saves,resumes,continues;
static unsigned test_input,present_count,close_after=1,last_settings_count;
typedef struct {unsigned key;const char *label;unsigned icon;bool disabled;} ui_button_t;
static const ui_button_t pause_bar[1];
#define PAUSE_BAR 1
#define PC_SLOTS 12
#define SYSCLOCK_ARM11 268111856ULL
enum {SFX_SELECT,SFX_BACK,SFX_MOVE,SFX_ERROR,SFX_VALUE,SFX_SAVE,SFX_LOAD,SFX_DIALOG,SFX_CONFIRM,SFX_DENY};
static void sfx_play(int s) {(void)s;}
static void sfx_now(int s) {(void)s;}
static void sfx_cancel(void) {}
static void sfx_flush(void) {}__attribute__((unused)) static void sfx_new_frame(void){}__attribute__((unused)) static void sfx_page_turn(void){}
static void sfx_card_closes(void) {}
static bool sw_framelog;
static unsigned long long test_tick;   /* advanced one 60th of a second per presented frame while frame_clock is set */
static unsigned long long svcGetSystemTick(void) {return test_tick;}
static unsigned file_of(int card) {return (unsigned)card;}
static bool bb_save_exists(unsigned file) {return file==1;}   /* slot 2 holds a save */
static const char *bb_save_refusal(void){return NULL;}   /* no load refused for a reason here */
static bool slow_slot_scan;
static unsigned bb_save_slots_present(void) {
 if(slow_slot_scan)test_tick+=SYSCLOCK_ARM11;
 return 1u<<1;
}
static bool bb_save_absent(unsigned file) {return file!=1;}
static char notice[192];
#define pause_notice_buf notice   /* the name bb_pause.c gives it (a host-state field in the home image build) */
static unsigned long long notice_until;
#define log_printf(...) ((void)0)
static unsigned long long linearSpaceFree(void) {return 0;}
static unsigned bb_heap_available(void) {return 0;}
#define UI_ICON_BACK 0
#define UI_ICON_LEFT 0
#define UI_ICON_RIGHT 0
#define DEV_UI_NONE 0
#define DEV_UI_RESUME 1
#define KEY_START 512
#define KEY_Y 256
#define KEY_X 1
#define KEY_TOUCH 2
#define KEY_A 4
#define KEY_B 8
#define KEY_UP 16
#define KEY_DOWN 32
#define KEY_LEFT 64
#define KEY_RIGHT 128
#define KEY_DUP KEY_UP
#define KEY_DDOWN KEY_DOWN
#define KEY_CPAD_UP KEY_UP
#define KEY_CPAD_DOWN KEY_DOWN
#include "gba_settings.h"
#include "page_turn.h"
#include "ui_words.h"
#include "quick_notices.h"
GbaSettings gba_settings;
const char *gba_color_name(int c){return "Original (vivid)";}
bool gba_settings_solar_game;
static unsigned changed_field=99,cleared;
static bool undo_ready,undo_delete,undo_checked;
static struct {unsigned file_plus_one;} undo_card;
void bb_undo_mark(void){}
static bool undo_saved_card(void){abort();}
static bool bb_save_deleted(bool restore){(void)restore;return false;}
typedef struct {bool init;} flist_t;
static flist_t menu_list,settings_list;
#define UI_LIST_ROWS 8
static u32 ui_list_input(const flist_t *l,int n,int *sel,u32 k,bool horizontal) {
 if(l==&settings_list) last_settings_count=n;
 if(n>0){if((k&KEY_UP)&&*sel>0)--*sel;if((k&KEY_DOWN)&&*sel+1<n)++*sel;}return k;
}
typedef struct {int px,py;} touchPosition;
static void hidTouchRead(touchPosition *p) {p->px=p->py=0;}
static int flist_row_at(flist_t *l,int y,int h,int p) {return -1;}
static void flist_update(flist_t *l,int s,int n,int rows) {}
/* a tap lands on the focused row and opens it, as the card's touch does on the console */
static u32 ui_card_input(const flist_t *l,int n,int *sel,u32 k) {k=ui_list_input(l,n,sel,k,false);return k&KEY_TOUCH?k|KEY_A:k;}
static void ui_card_update(flist_t *l,int s,int n) {}
static bool ui_confirm(const char *a,const char *b,bool game) {return false;}
static void ui_confirm_ok(const char *title,const char *message,bool game) {}
static bool gba_confirm(const char *a,const char *b,const char *action) {return false;}
static void message(const char *s) {}
enum { SLOTS_MENU=-3, SLOTS_QUIT=-2, SLOTS_BACK=-1 };
static int slots_run(bool saving) {return -1;}
void gba_settings_clear(int row) {cleared++;}
bool gba_settings_set(int row,int dir) {changed_field=row;return true;}
static unsigned hotkey_cycles,hotkey_resets;
static int input_hotkey_factory(int i){return i+7;}
static void input_hotkey_set(int i,int combo){assert(combo==i+7);hotkey_resets++;}
static void input_hotkey_cycle(int i,int dir) {hotkey_cycles++;}
static void config_save(void) {}
const char *gba_settings_source(int row) {return "";}
static int setting_row;
static int texture;
static bool vars_dirty;
static bool aptMainLoop(void) {return apt_alive;}
/* Submission, GPU completion and the bottom screen swap may be separate refreshes. */
static unsigned queue_delay,swap_delay,ready_queue_delay,ready_swap_delay;
static bool close_during_swap;
static bool video_gpu_poll_idle(void){return !queue_delay;}
enum {GSP_SCREEN_BOTTOM=1};
static bool gspIsPresentPending(unsigned screen){assert(screen==GSP_SCREEN_BOTTOM);return swap_delay!=0;}
static void gspWaitForVBlank1(void){
 if(queue_delay)queue_delay--;
 else if(swap_delay)swap_delay--;
 if(close_during_swap)apt_alive=false;
}
static bool dev_tick(bool b) {return remote_quit;}
/* Scripted polls (poll_down / poll_held per input_poll; after the script nothing): an edge that no input_keys_down reads
 * before the next poll is gone, as on the console. test_input is the older one-shot edge. */
static const u32 *poll_down,*poll_held;static unsigned poll_n,poll_at;static u32 cur_down,cur_held;
static void input_poll(void) {if(!poll_n)return;cur_down=poll_at<poll_n && poll_down?poll_down[poll_at]:0;cur_held=poll_at<poll_n && poll_held?poll_held[poll_at]:0;poll_at++;}
static void gba_touch_reset(void) {}
static int dev_ui_pending(void) {return 0;}
static void dev_ui_take(void) {}
static u32 input_keys_down(void) {u32 edge=test_input|cur_down;test_input=cur_down=0;return edge;}
static u32 input_keys_held(void) {return cur_held;}
static u32 ui_bar_input(const ui_button_t *bar,int n,u32 k) {return k;}
static void audio_pause(bool b) {audio_paused=b;if(!b)resumes++;}
static void playlog_pause(bool b) {log_paused=b;}
static bool save_battery(void) {saves++;return true;}
static bool state_save(unsigned slot) {if(slot==10)continues++;return true;}
static unsigned loaded_slot;
static bool state_load(unsigned slot) {loaded_slot=slot;return true;}
bool gba_settings_save(void) {setting_saves++;return true;}
static void ui_begin(void) {assert(gpu_right);gpu_calls++;}
static void draw_top(void *p) {}
static void draw_pause(void *p) {}
static void draw_paused_top(void *p) {}
static void draw_settings_help(void *p) {}
static void draw_gba_settings(void *p) {}
static void gpsp_retro_reset(void) {}
static int gpsp_retro_get_rtc(u32 *p) {(void)p;return 0;}
static void gpsp_retro_set_rtc(const u32 *p) {(void)p;}
static u32 ui_header_back(u32 k) {return k;}
static bool gspHasGpuRight(void) {return gpu_right;}
static bool aptShouldClose(void){return !apt_alive;}
#include "settings_turn.h"
/* Presentation is covered by the exact-CIA smoke; this fixture tests lifecycle. */
static u32 ui_swap_keys(u32 keys,u32 mask) {return keys;}
static u32 ui_resume_pending;   /* the stub swap never fades: the card is never closing */
#define UI_MOTION_PHASE_OUT 1u
#define UI_MOTION_PHASE_IN 3u
#define UI_MOTION_CLOCK_HZ 1000
#define UI_MOTION_DIM_S .15f
static u32 ui_swap_confirm_keys(u32 keys,u32 mask) {return keys;}
static void ui_swap_enter(void) {}
__attribute__((unused)) static void ui_question_open(void){ui_swap_enter();}
__attribute__((unused)) static u32 ui_question_swap_keys(u32 k,u32 m){return ui_swap_keys(k,m);}
__attribute__((unused)) static bool ui_question_aside(void){return true;}
static void ui_swap_cover(void) {}
static void ui_pause_frame(void) {}
static bool ui_pause_open(void) {return apt_alive && gpu_right;}
static bool ui_pause_close(void) {return apt_alive && gpu_right;}
#define UI_SWAP_REMOTE (1u<<23)
#define UI_SWAP_MENU 0u
static u32 ui_swap_pause_keys(u32 keys) {return keys & ~(KEY_START|UI_SWAP_REMOTE);}
static void ui_pause_motion(float progress) {}
static void video_gpu_idle(void) {assert(gpu_right);}
#define GPU_LINEAR 1
#define GPU_NEAREST 0
static void C3D_TexSetFilter(void *t,int a,int b) {assert(gpu_right);}
static bool frame_clock;static unsigned long long saving_from;static unsigned saving_presents;static char presented_notice[192];
static void video_present_vsync(bool b,void(*t)(void*),void(*d)(void*),void*p) {
 assert(gpu_right);if(++present_count>=close_after)apt_alive=gpu_right=false;gpu_calls++;
 bool saving=notice_until==~0ULL && !strcmp(notice,"Saving...");   /* what the card's notice line shows on this frame */
 if(saving && !saving_presents++)saving_from=test_tick;
 snprintf(presented_notice,sizeof presented_notice,"%s",notice_until>test_tick?notice:"");
 if(frame_clock)test_tick+=SYSCLOCK_ARM11/60;}

#define bb_pause_confirm gba_confirm
#define ui_term(term) "Nothing saved yet."   /* the shared pause's words (ui_terms.h) */
#define UI_TERM_NOTHING_SAVED 0
#define bb_pause_active() menu_paused
static unsigned quit_marks;static void bb_pause_quit_mark(void){quit_marks++;}
#define paused menu_paused
#define bb_save_flush save_battery
#define save_state state_save
#define load_state state_load
#define pause_menu bb_pause_run
#define settings_run settings_menu
static void session_pause(bool p){audio_pause(p);playlog_pause(p);}
static void session_rebase(void){clock_reset=true;}
typedef struct {const char *label;const char *(*value)(void);bool (*activate)(int);bool (*visible)(void);bool (*enabled)(void);unsigned char icon,tone;bool arrows;} bb_pause_row;
static struct {bool controls;const void *cheats;unsigned npause_rows;const bb_pause_row *pause_rows;void (*picture_box)(float *);} test_system;
static bool row_hidden(void){return false;}
static int bb_active_controls;static unsigned controls_calls,cheats_calls;
static bool bb_controls_ui(void *c,bool game){assert(c==&bb_active_controls && game);controls_calls++;return false;}
static bool bb_cheats_ui(const void *c,bool game){assert(c==test_system.cheats && game);cheats_calls++;return false;}
static int extra_dir;
static bool extra_activate(int dir){extra_dir+=dir;return true;}
static const bb_pause_row extra_row={.activate=extra_activate,.arrows=true};
static const bb_pause_row hidden_row={.activate=extra_activate,.visible=row_hidden};
enum {BB_SLOT_CONTINUE=10,BB_SLOT_UNDO=11};
static int bb_slot_shown(int c) {return c+1;}
static struct {void (*pause)(bool);void (*rebase)(void);bool (*settings)(void);void (*reset)(void);unsigned (*rows)(void);typeof(test_system) *system;void (*draw_game)(void *);} config;
static void ui_game_blank(void *p){(void)p;}
static bool bb_save_checkpoint(bool make_continue){bool ok=save_battery();if(make_continue)ok=state_save(10)&&ok;return ok;}
/* the pause's Continue point (bb_save.c, tests/save_service/continue.c): taken before the card, handed on after a frame */
static unsigned pause_points,pause_puts,puts_before_frame;
static unsigned writer_busy;static bool take_while_busy;
static bool bb_save_pause_take(void){pause_points++;if(writer_busy)take_while_busy=true;return true;}
enum {BB_PAUSE_POINT_NONE,BB_PAUSE_POINT_PENDING};
static int pause_point;
static int bb_save_pause_outcome(void){return BB_PAUSE_POINT_PENDING;}
/* The pause's flush in halves, as bb_save.c's (the real writer: tests/save_service/pause_flush.c): a scripted writer here,
 * busy for writer_busy frames after the queue (0: idle, the old order); lose_at: the APT or GPU goes before that frame. */
typedef unsigned long long u64;
static unsigned busy_frames,lose_at;static bool lose_gpu,flush_fails,lose_after_drain;
static bool bb_save_pause_flush_begin(void){return writer_busy>0;}
static bool bb_save_pause_flush_finish(bool (*frame)(void *),void *ud,bool *left){
 while(!*left && frame && writer_busy){
  if(lose_at && busy_frames==lose_at){if(lose_gpu)gpu_right=false;else apt_alive=false;}
  if(!frame(ud))*left=true;else{writer_busy--;busy_frames++;}
 }
 writer_busy=0;   /* drained (closing: synchronously) */
 queue_delay=ready_queue_delay;swap_delay=ready_swap_delay;
 ready_queue_delay=ready_swap_delay=0;
 if(lose_after_drain)apt_alive=false;
 bool ok=save_battery() && !flush_fails;
 if(!ok){snprintf(notice,sizeof notice,"Not saved. Check the SD card.");notice_until=test_tick+3ULL*SYSCLOCK_ARM11;}   /* bb_pause_notice */
 return !*left && ok && bb_save_pause_take();
}
static void bb_save_pause_put(void){pause_puts++;if(!present_count)puts_before_frame++;}
static void bb_save_pause_over(void){}
'''+function(ui,'visible_fields')+'\n'+function(ui,'gba_setting_rows')+'\n'+function(ui,'gba_setting_field')+'\n'+function(ui,'gba_setting_change')+'\n'+function(ui,'gba_setting_clear')+'\n'+function(s,'apply_filter')+'\n'+function(s,'settings_menu')+'\n'+re.search(r'enum \{ BB_PAUSE_RESUME[^;]*;',(root/'include/breadbox/bb_pause.h').read_text())[0]+'\n'+re.search(r'enum \{K_RESUME[^;]*;',pause)[0]+'\ntypedef struct {unsigned char kind,index;} pause_item;static pause_item items[24];static int nitems;typedef struct {int free_card,used,saved_card;unsigned long long saved_until;} bb_pause_slots;static bb_pause_slots slots_now={-1,0,-1,0};\n#define used_count slots_now.used\n#define free_slot slots_now.free_card\nstatic void bb_pause_slots_saved(bb_pause_slots *s,int c){s->saved_card=c;}static unsigned postcard_saved_slot=~0u;static void ui_postcard_saved(unsigned slot){postcard_saved_slot=slot;}static void bb_pause_scene_set(const char *t,void (*b)(float *),void (*g)(void *)){(void)t;(void)b;(void)g;}\nstatic void quit_picture_take(void){}\n#define menu_title "test"\nstatic void game_in_glass(void *p){(void)p;}\n#define PAUSE_ITEMS 24\n#define SAVED_SECONDS 3\n'+'\n'.join(function(pause,n) for n in ('system_row_shown','rows_build','system_row','pause_count','slots_scan','save_now'))+'\n'+re.sub(r'(?m)^#(?:ifndef BB_HOME_IMAGE_BUILD|endif)\n','',pause[pause.index('static int closing_row=-1'):pause.index('const char *bb_pause_row_name')]).replace('PSX3D_COLD ','')+'\n'+function(pause,'pause_present')+'\n'+function(pause,'pause_ready_visible')+'\n'+re.search(r'typedef struct \{ u64 entered, first_frame; \} pause_wait;',pause)[0]+'\n'+re.search(r'const char saving_postcard\[\][^;]*;',pause)[0].replace('BB_MENU_CONST','')+'\n'+function(pause,'pause_saving_frame')+'\n'+function(pause,'pause_ms')+'\nunsigned bbp_first_folder_pending(void) __attribute__((weak));\n'+function(pause,'folder_wait')+'\n'+function(pause,'pause_open_and_save')+'\n'+function(pause,'pause_reset_game')+'\n'+function(pause,'bb_pause_run')+'\n'+function(pause,'bb_pause_suspend')+'\n'+function(pause,'bb_pause_restore')+'\n'+function(s,'apt_event')+r'''
int main(void) {
 config.pause=session_pause;config.rebase=session_rebase;config.settings=settings_menu;config.reset=gpsp_retro_reset;config.system=&test_system;
 /* HOME > Close wakes with no GPU right. Must exit without unpausing/rendering. */
 apt_alive=false;gpu_right=false;
 assert(pause_menu());assert(!gpu_calls && !resumes && audio_paused && log_paused && saves==1);
 assert(pause_points==0 && pause_puts==0);   /* no Continue capture after Close */
 /* HOME > Resume while paused stays paused; wake in gameplay resumes. */
 menu_paused=true;apt_event(APTHOOK_ONRESTORE,0);
 assert(clock_reset && audio_paused && log_paused);
 menu_paused=false;clock_reset=false;apt_event(APTHOOK_ONWAKEUP,0);
 assert(clock_reset && !audio_paused && !log_paused);
 apt_event(APTHOOK_ONSLEEP,0);assert(audio_paused && saves==2);
 apt_event(APTHOOK_ONSUSPEND,0);assert(audio_paused && saves==3);
 apt_event(APTHOOK_ONEXIT,0);assert(audio_paused && saves==4);
 assert(continues==3); /* sleep + suspend + exit, including without GPU rights; opening the pause card writes no
                        Continue point before it shows (it held the card back ~3 s on the Old: deep UI test Old F2) */
 /* Normal pause, then aptMainLoop false: no frame after the exit signal. */
 apt_alive=gpu_right=true;resumes=0;
 assert(pause_menu());assert(gpu_calls==2 && !resumes && audio_paused);
 assert(pause_points==0 && pause_puts==0);   /* Close at the first bottom swap */
 present_count=0;
 /* Settings itself propagates Close without any GPU call. */
 gpu_calls=0;gpu_right=apt_alive=false;assert(settings_menu());assert(!gpu_calls);
 /* Close after a settings frame propagates before the parent pause redraw. */
 apt_alive=gpu_right=true;test_input=0;assert(settings_menu());assert(gpu_calls==2);
 menu_row=5;test_input=KEY_A;gpu_calls=present_count=0;close_after=2;   /* Resume Save Load Reset Quit Settings */
 apt_alive=gpu_right=true;resumes=0;
 assert(pause_menu());assert(gpu_calls==4 && !resumes && audio_paused);
 /* Rows: 4 display rows + fast-forward hotkey; Rewind and its hotkey on the New
  * only; Sunlight only for a solar-sensor game; never a 3D row. */
 close_after=1;test_input=KEY_UP;present_count=0;g_new3ds=true;
 apt_alive=gpu_right=true;assert(settings_menu());assert(last_settings_count==7 && setting_row==0);
 present_count=0;g_new3ds=false;apt_alive=gpu_right=true;
 assert(settings_menu());assert(last_settings_count==5 && setting_row==0);
 gba_settings_solar_game=true;present_count=0;apt_alive=gpu_right=true;
 assert(settings_menu());assert(last_settings_count==6 && gba_setting_field(4)==GBA_SET_SOLAR && gba_setting_field(5)==GBA_SET_HOTKEY_FF);
 g_new3ds=true;assert(gba_setting_rows()==8 && gba_setting_field(5)==GBA_SET_REWIND && gba_setting_field(7)==GBA_SET_HOTKEY_REWIND);
 for(int r=0;r<gba_setting_rows();r++)assert(gba_setting_field(r)!=GBA_SET_STEREO);
 gba_setting_change(5,1);assert(changed_field==GBA_SET_REWIND);
 gba_setting_change(6,1);assert(hotkey_cycles==1 && changed_field==GBA_SET_REWIND);
 cleared=0;gba_setting_clear(6);gba_setting_clear(0);assert(cleared==1 && hotkey_resets==1);   /* X restores a shared hotkey factory value */
 gba_settings_solar_game=false;assert(gba_setting_rows()==7 && gba_setting_field(4)==GBA_SET_REWIND);
 /* Shared Undo and descriptor extension rows execute inside the same pause shell. */
 close_after=100;present_count=0;apt_alive=gpu_right=true;test_input=KEY_A;menu_row=1;undo_ready=true;
 assert(!pause_menu() && loaded_slot==11 && !undo_ready && !audio_paused);
 test_system.npause_rows=1;test_system.pause_rows=&extra_row;
 menu_row=6;test_input=KEY_LEFT;present_count=0;apt_alive=gpu_right=true;   /* Resume Save Load Reset Quit Settings extra */
 assert(!pause_menu() && extra_dir==-1 && !audio_paused);
 /* Optional Controls/Cheats shift descriptor rows without replacing them. */
 test_system.controls=true;test_system.cheats=&extra_row;close_after=3;
 menu_row=6;test_input=KEY_A;present_count=0;apt_alive=gpu_right=true;
 assert(pause_menu() && controls_calls==1 && !cheats_calls);
 menu_row=7;test_input=KEY_A;present_count=0;apt_alive=gpu_right=true;
 assert(pause_menu() && controls_calls==1 && cheats_calls==1);
 menu_row=8;test_input=KEY_LEFT;present_count=0;apt_alive=gpu_right=true;
 assert(!pause_menu() && extra_dir==-2);
 puts("GBA/shared HOME Close, nested settings Close, pause/sleep/wake, Undo, descriptor pause rows, no GPU after exit: PASS");
 /* A game can hide the system's rows (GBA Sunlight outside Boktai): its row is gone. */
 test_system.controls=false;test_system.cheats=0;undo_ready=false;test_system.pause_rows=&hidden_row;rows_build();assert(nitems==6);   /* Resume Save Load Reset Quit Settings */
 test_system.pause_rows=&extra_row;rows_build();assert(nitems==7);undo_ready=true;rows_build();assert(nitems==8 && items[1].kind==K_UNDO);
 /* A battery write still under way when the card opens (a slow SD card): the real pause_saving_frame and bb_pause_run on
  * a scripted writer busy for 40 frames (60 a second). The card is drawn every frame and says "Saving..." from half a
  * second; A, B, X and a touch during the wait and a B held through its end do nothing; the pause point is taken after
  * the drain; a fresh B then resumes. */
 {
  static const u32 down[46]={[3]=KEY_A,[5]=KEY_B,[7]=KEY_X,[9]=KEY_TOUCH,[44]=KEY_B};
  static u32 held[46];for(int i=30;i<42;i++)held[i]=KEY_B;
  test_system.npause_rows=0;test_system.pause_rows=0;undo_ready=false;menu_row=0;
  apt_alive=gpu_right=true;close_after=1000;present_count=gpu_calls=0;resumes=0;
  unsigned points=pause_points,battery=saves,slots=state_slot,posts=postcard_saved_slot;
  poll_down=down;poll_held=held;poll_n=46;poll_at=0;frame_clock=true;test_tick=0;
  writer_busy=40;busy_frames=0;saving_presents=0;take_while_busy=false;notice_until=0;slow_slot_scan=true;
  assert(!pause_menu() && resumes==1);   /* resumed by the fresh B, nothing else */
  assert(busy_frames==40 && present_count>=40 && poll_at==45);   /* drawn every waiting frame; B on poll 44 resumed */
  assert(saving_presents==40 && saving_from<SYSCLOCK_ARM11*3/10);
  assert(notice_until!=~0ULL);   /* "Saving..." went with the wait */
  assert(pause_points==points+1 && !take_while_busy && saves==battery+1);
  assert(state_slot==slots && postcard_saved_slot==posts);   /* X saved no postcard */
  poll_n=0;poll_down=poll_held=0;slow_slot_scan=false;
 }
 /* A touch on the first poll after the last busy frame (page turns off: no first-frame touch guard) was aimed at the
  * "Saving..." card: it must not open the focused row (Resume). A fresh B after the ready card resumes. */
 {
  static const u32 down[46]={[40]=KEY_TOUCH,[44]=KEY_B};
  menu_row=0;apt_alive=gpu_right=true;close_after=1000;present_count=gpu_calls=0;resumes=0;
  poll_down=down;poll_held=0;poll_n=46;poll_at=0;frame_clock=true;test_tick=0;
  writer_busy=40;busy_frames=0;
  assert(!pause_menu() && resumes==1 && poll_at==45);   /* only the B resumed */
  poll_n=0;poll_down=0;
 }
 /* With turns off a late GPU frame can leave Saving visible through several polls.
  * A touch before the swap is ignored. Only the fresh B can resume. */
 {
  static const u32 down[48]={[41]=KEY_TOUCH,[42]=KEY_A,[46]=KEY_B};
  menu_row=0;apt_alive=gpu_right=true;close_after=1000;present_count=gpu_calls=0;resumes=0;
  poll_down=down;poll_held=0;poll_n=48;poll_at=0;frame_clock=true;test_tick=0;
  writer_busy=40;busy_frames=0;ready_queue_delay=2;ready_swap_delay=1;
  assert(!pause_menu() && resumes==1 && poll_at==47 && !queue_delay && !swap_delay);
  poll_n=0;poll_down=0;
  writer_busy=40;busy_frames=0;ready_swap_delay=1;close_during_swap=true;present_count=0;
  assert(pause_menu() && !apt_alive && present_count==41);
  close_during_swap=false;
 }
 /* The GPU or the APT goes during the wait: no frame after it, the battery is drained, no pause point, out of the game. */
 for(int gpu=0;gpu<2;gpu++){
  apt_alive=gpu_right=true;close_after=1000;present_count=gpu_calls=0;frame_clock=true;test_tick=0;
  unsigned points=pause_points,battery=saves;
  writer_busy=40;busy_frames=0;lose_at=10;lose_gpu=gpu;
  assert(pause_menu());
  assert(busy_frames==10 && present_count==10 && pause_points==points && saves==battery+1);
  lose_at=0;
 }
 /* The APT goes right after the drain, before the ready frame: no frame after it; the pause point is handed on at the end. */
 {
  apt_alive=gpu_right=true;close_after=1000;present_count=gpu_calls=0;frame_clock=true;test_tick=0;
  unsigned points=pause_points,puts=pause_puts;
  writer_busy=40;busy_frames=0;lose_after_drain=true;
  assert(pause_menu() && busy_frames==40 && present_count==40 && pause_points==points+1 && pause_puts==puts+1);
  lose_after_drain=false;
 }
 /* The card cannot open at all (closing): drained, no frame, no pause point. */
 {
  apt_alive=gpu_right=false;present_count=gpu_calls=0;unsigned points=pause_points,battery=saves;
  writer_busy=40;busy_frames=0;
  assert(pause_menu() && busy_frames==0 && !gpu_calls && pause_points==points && saves==battery+1);
 }
 /* The write fails: its notice stays on the card after "Saving..." (no pause point); B resumes. */
 {
  static const u32 down[44]={[43]=KEY_B};
  apt_alive=gpu_right=true;close_after=1000;present_count=gpu_calls=0;resumes=0;frame_clock=true;test_tick=0;
  unsigned points=pause_points;poll_down=down;poll_held=0;poll_n=44;poll_at=0;
  writer_busy=40;busy_frames=0;flush_fails=true;saving_presents=0;
  assert(!pause_menu() && resumes==1 && saving_presents>0);
  assert(!strcmp(presented_notice,"Not saved. Check the SD card.") && pause_points==points);
  flush_fails=false;poll_n=0;poll_down=0;frame_clock=false;
 }
 /* One tap: the first empty slot (slot 1; slot 2 holds a save); all used: the board. */
 slots_scan();assert(used_count==1 && free_slot==0);assert(save_now()==0 && slots_now.saved_card==0 && state_slot==0 && postcard_saved_slot!=~0u);
 puts("GBA/shared HOME Close, nested settings Close, pause/sleep/wake, Undo, descriptor pause rows, Controls/Cheats rows, hidden rows, Undo only after a load, one-tap save, visible settings rows, the card while a battery write finishes, no GPU after exit: PASS");
}
''')
 ps1_pause=root/'systems/ps1/ps1_pause_save.c'
 run('ps1-pause-save', r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#include "ui_words.h"
typedef uint64_t u64;
#define SYSCLOCK_ARM11 268111856ULL
#define log_printf(...) ((void)0)
typedef enum { CARD_WRITE_CLEAN, CARD_WRITE_SAVED, CARD_WRITE_FAILED } card_write_result;
static const char saving_postcard[]="Saving...";
static unsigned frames, busy, close_on, refreshed, polls;
static bool drained, queued;
static card_write_result result;
static bool aptMainLoop(void){return frames!=close_on;}
static bool gspHasGpuRight(void){return aptMainLoop();}
static bool pause_ready_visible(void){return gspHasGpuRight();}
static u64 svcGetSystemTick(void){return frames*(SYSCLOCK_ARM11/60);}
static unsigned playing, starts;
static bool cards_play_pending(void){return playing!=0;}
static bool cards_pause_save_start(void){assert(!playing);starts++;return queued;}
static bool cards_pause_save_pending(void){return busy!=0;}
static card_write_result cards_save_now(void){assert(frames>0);drained=true;playing=busy=0;return result;}
static void input_poll(void){polls++;}
static void present(void *card,const char *note)
{
 assert(aptMainLoop());
 if(!drained){
  assert(!refreshed && note==saving_postcard);
  if(playing)playing--;else if(busy)busy--;
 }else{
  assert(refreshed==1);
  assert(result!=CARD_WRITE_FAILED || (note && strstr(note,"Check the SD card")));
 }
 frames++;
}
static void refresh(void *card){assert(drained && !busy);refreshed++;}
'''+function(ps1_pause.read_text(),'ps1_pause_save')+r'''
int main(void)
{
 queued=true;playing=4;busy=3;close_on=100;
 assert(ps1_pause_save(NULL,present,refresh));
 assert(frames==8 && polls==7 && starts==1 && drained && refreshed==1);
 frames=polls=refreshed=starts=0;playing=4;close_on=2;drained=false;
 assert(!ps1_pause_save(NULL,present,refresh));
 assert(frames==2 && polls==1 && !starts && drained && !playing && !refreshed);
 frames=polls=refreshed=0;drained=false;
 queued=true;busy=5;close_on=100;
 assert(ps1_pause_save(NULL,present,refresh));
 assert(frames==6 && polls==5 && drained && refreshed==1);
 frames=polls=refreshed=0;busy=5;close_on=2;drained=false;
 assert(!ps1_pause_save(NULL,present,refresh));
 assert(frames==2 && polls==1 && drained && !refreshed);
 frames=polls=refreshed=0;close_on=100;drained=queued=false;result=CARD_WRITE_FAILED;
 assert(ps1_pause_save(NULL,present,refresh));
 assert(frames==2 && drained && refreshed==1);
}
''')
 subprocess.run(['cc','-std=c11','-Wall','-Wextra','-Werror','-fsanitize=address,undefined',str(root/'tests/gba/timing.c'),'-o',str(td/'timing')],check=True)
 subprocess.run([str(td/'timing')],check=True)

# Execute the real core guard cadence and frontend deadline against a fake clock.
with tempfile.TemporaryDirectory(prefix='breadbox-watchdog-') as td:
 td=Path(td)
 core=(root/'gba-core/main.c').read_text()
 front=(root/'systems/gba/gba.c').read_text()
 code=r'''#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
typedef uint64_t u64;
static bool (*run_guard)(void);static unsigned run_guard_polls;
static u64 run_deadline,tick;static bool run_stalled;
static u64 svcGetSystemTick(void){return tick;}
''' + function(core,'retro_set_run_guard') + function(core,'run_guard_abort') + function(front,'frame_guard') + r'''
int main(void){
 run_deadline=100;tick=99;retro_set_run_guard(frame_guard);
 assert(!run_guard_abort() && !run_stalled);
 tick=100;for(int i=0;i<1023;i++)assert(!run_guard_abort());
 assert(run_guard_abort() && run_stalled);
 retro_set_run_guard(0);for(int i=0;i<2048;i++)assert(!run_guard_abort());
 puts("GBA cooperative frame deadline, poll cadence and guard removal: PASS");
}
'''
 (td/'guard.c').write_text('#include <stdio.h>\n'+code)
 subprocess.run(['cc','-Wall','-Werror','-fsanitize=address,undefined',str(td/'guard.c'),'-o',str(td/'guard')],check=True)
 subprocess.run([str(td/'guard')],check=True)

subprocess.run(['python3',str(root/'tests/gba/stereo.py')],check=True)
