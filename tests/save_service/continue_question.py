#!/usr/bin/env python3
"""The Continue question against the real save service (including lifecycle
edge cases). The production bb_pause_prompt(), bb_continue_input(), bb_pause_suspend()/restore() and the
GBA apt_event() run on scripted frames and APT events, linked with the real bb_save.c, final files, later thread,
safe files and history on a temporary SD card. Before every case the game has a Continue point (99) and its
backup (98); B, sleep/wake again and again, HOME > Close and power-off at the unanswered question, then the GBA
teardown's own calls, must leave both byte for byte. A plays on (points are made again); X + confirm moves both
to the backups."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(__file__).resolve().parents[2]


def function(text, name):
    qualifiers = r'(?:(?:static|BB_MENU_(?:TAIL_)?(?:CODE|NAMED_CODE\(\w+\))) )*'
    returns = r'(?:(?:bool|void|int|size_t) |const unsigned char \*|const char \*)'
    m = re.search(qualifiers + returns + name + r'\([^;{}]*?\)\s*\{', text)
    assert m, name
    i = text.index('{', m.start()) + 1
    depth = 1
    while depth:
        depth += (text[i] == '{') - (text[i] == '}')
        i += 1
    return re.sub(r'BB_MENU_(?:TAIL_)?(?:CODE|CONST|NAMED_(?:CODE|CONST)\(\w+\)) ?', '', text[m.start():i])


presenter = (root / 'app/ui/r15_screens.c').read_text()
cards = (root / 'app/ui/bb_card_postcards.c').read_text()
pause = (root / 'app/ui/bb_pause.c').read_text()
gba = (root / 'systems/gba/gba.c').read_text()
gba_adapter = (root / 'systems/gba/sys_gba.c').read_text()
went_back = re.search(r'static bool went_back;\n.*?\n.*?\n', pause)[0]
# This is the launch route used by gba_run, including its actual availability gate.
launch_route = gba[gba.index('        bool resume=!dev_remote_game()'):gba.index('    audio_muted=false;speed_icon=0;', gba.index('        bool resume=!dev_remote_game()'))]
launch_route = launch_route.rsplit('    }', 1)[0]

code = r'''
#define main legacy_check_main
#include "check.c"
#undef main
#define TRACE_DIRECTORIES
#include "../common/launch_trace.h"
typedef uint32_t u32;
typedef enum {APTHOOK_ONSUSPEND,APTHOOK_ONSLEEP,APTHOOK_ONEXIT,APTHOOK_ONRESTORE,APTHOOK_ONWAKEUP} APT_HookType;
enum {KEY_A=1,KEY_B=2,KEY_X=4,KEY_Y=8,SFX_SELECT,SFX_MOVE,SFX_BACK};
#include "bb_pause_answers.h"
#include "ui_words.h"
#include "bb_paths.h"
#include "bb_postcard_launch.h"
static const bb_postcard_launch *initial;
static bool reading_initial;
''' + cards[cards.index('const bb_postcard_launch *bb_card_postcards_initial'):cards.index('static bool reading_initial;')] + function(cards,'bb_card_postcards_reading') + function(cards,'bb_card_postcards_start') + r'''
typedef struct {int unused;} pc_card;
typedef struct {u32 key;const char *label;int icon;bool on;} ui_button_t;
static const ui_button_t bb_continue_bar[4];
static struct {pc_card card;u32 saved;} continue_view;
static struct {void (*pause)(bool);void (*rebase)(void);} pause_config;   /* bb_pause.c's config */
static bool game_active=true,run_stalled,paused;
/* the script: one letter a frame. B/A/X a key; S sleep and wake; H HOME and back; C HOME > Close; P power-off */
static const char *script;static unsigned frame;static bool confirm_yes;
static void apt_event(APT_HookType,void*);
static bool aptMainLoop(void)
{
 char c=script[frame];
 if(c=='S'){apt_event(APTHOOK_ONSLEEP,NULL);apt_event(APTHOOK_ONWAKEUP,NULL);}
 if(c=='H'){apt_event(APTHOOK_ONSUSPEND,NULL);apt_event(APTHOOK_ONRESTORE,NULL);}
 if(c=='C'){apt_event(APTHOOK_ONSUSPEND,NULL);apt_event(APTHOOK_ONEXIT,NULL);return false;}
 if(c=='P'){apt_event(APTHOOK_ONEXIT,NULL);return false;}
 return c!=0;
}
static void input_poll(void){}
static u32 input_keys_down(void){char c=script[frame++];return c=='A'?KEY_A:c=='B'?KEY_B:c=='X'?KEY_X:c=='Y'?KEY_Y:0;}
static void gba_touch_reset(void){}
static void game_pause(bool p){(void)p;}
static void game_rebase(void){}
static void *linearAlloc(size_t n){return malloc(n);}
static void linearFree(void *p){free(p);}
static void pc_picture(pc_card *c,void *p,unsigned w,unsigned h){(void)c;(void)p;(void)w;(void)h;}
static void pc_card_clear(pc_card *c){(void)c;}
static void dev_tick_keys(void){}
static u32 ui_bar_input(const ui_button_t *b,int n,u32 k){(void)b;(void)n;return k;}
static u32 ui_swap_keys(u32 k,u32 m){(void)m;return k;}
static void ui_swap_enter(void){}
/* the guard of question_press.c, as far as the callers are concerned: the card opens (enter) and its first polls are blind (a
 * press made before the card was seen does not count); the real rule is tests/card_dim_in */
static unsigned blind_at_enter,blind,entered;
static void ui_question_enter(void){entered++;blind=blind_at_enter;}
static u32 ui_question_keys(u32 k){if(blind){blind--;return k&~(KEY_A|KEY_B|KEY_X|KEY_Y);}return k;}
static void ui_question_open(void){ui_swap_enter();ui_question_enter();}
static u32 ui_question_swap_keys(u32 k,u32 m){return ui_swap_keys(ui_question_keys(k),m);}
static bool ui_question_aside(void){if(bb_save_continue_aside())return true;ui_question_open();return false;}
static bool loading=true,visible;
static unsigned covered,painted,depth;
#define bb_loading_active() loading
#define bb_loading_visible() visible
#define video_gpu_frame_open() false
#define aptIsActive() true
#define aptShouldClose() false
#define bb_loading_tick(c) ((void)(visible && ++painted))
static void ui_swap_cover(void){covered++;}
static void load_event(int kind,const char *title,unsigned at){(void)kind;(void)title;(void)at;}
#define R15_LOAD_PAUSE 1
#define R15_LOAD_RESUME 2
#define osGetTime() 0
''' + function(presenter, 'bb_loading_pause').replace('request.depth','depth').replace('request.active','loading') + r'''
static void ui_pause_frame(void){}
static void ui_begin(void){}
static void draw_continue_top(void *p){(void)p;}
static bool continue_older;
int bb_older_pick(const hist_entry_t *points,int count,hist_preview picture){(void)picture;
 assert(count==1 && points[0].kind==HIST_EXIT);
 return input_keys_down()==KEY_A?0:-1;
}
static const char *session_continue_note;
static const char bb_continue_over_failed[]=UI_CONTINUE_OVER_FAILED;
static bool shown_note;
static bool missing_bios;
static unsigned missing_note_frames;
#include "bb_bios.h"
static uint32_t gba_bios_choice_at_launch(void){return missing_bios?0x12345678u:BB_BIOS_AUTOMATIC;}
static bool gba_state_bios_launch_failed(void){return missing_bios;}
static uint32_t gba_state_bios_file_crc(void){assert(missing_bios);return 0;}
void gba_bios_notice(const char *note){assert(note);}   /* the transient gameplay notice is not the card */
static const char *gba_state_bios_continue_text(void){return "Your Continue point was made with a GBA BIOS file that is not on the SD card now. Your Continue point and saves are kept.";}
static bool gba_state_bios_memory_refusal(const char *reason){return !strcmp(reason,"Not enough memory");}
static bool shown_failed;   /* the question's words said Start over did not happen */
static void draw_continue(void *p){
 const char *note=p;
 shown_failed=note && !strcmp(note,UI_CONTINUE_OVER_FAILED);shown_note|=note!=NULL;
 if(missing_bios){
  assert(note && !strcmp(note,UI_CONTINUE_BIOS_MISSING));
  missing_note_frames++;
 }
}
#include <errno.h>
static bool unreadable_points;
static const char *stat_fails,*next_stat_fails;   /* this file's stat says EIO (an SD error, not "not there"): set at the question */
static unsigned state10_stats;
int __real_stat(const char *,struct stat *);
static bool unreadable_point(const char *p)
{return unreadable_points && (!strcmp(p,"game.state10") || !strcmp(p,"game.state10.bak"));}
int __wrap_stat(const char *p,struct stat *s)
{trace_op("stat %s",p);if(!strcmp(p,"game.state10")||!strcmp(p,"game.state10.bak")||!strcmp(p,"game.state10.tmp"))state10_stats++;if(unreadable_point(p) || (stat_fails && !strcmp(p,stat_fails))){errno=EIO;return -1;}return trace_stat(__real_stat(p,s),s);}
FILE *__real_fopen(const char *,const char *);
FILE *__wrap_fopen(const char *p,const char *mode)
{trace_op("%s %s",mode,p);if(unreadable_point(p)){errno=EIO;return NULL;}return __real_fopen(p,mode);}
static void video_present_vsync(bool b,void (*t)(void*),void (*d)(void*),void *p){(void)b;(void)t;if(d==draw_continue)d(p);}
#include "page_turn.h"
static void sfx_play(int s){(void)s;}
static void sfx_now(int s){(void)s;}
static void sfx_flush(void){}__attribute__((unused)) static void sfx_new_frame(void){}__attribute__((unused)) static void sfx_page_turn(void){}
/* The owner-approved Start over question, word for word. */
static bool ui_confirm_action(const char *a,const char *b,const char *c,bool d){
 assert(!strcmp(a,"Start over?") && !strcmp(b,"Continue goes to Backups.\nPostcards & saves stay.") && !strcmp(c,"A  Start over") && !d);
 return confirm_yes;}
static bool ui_confirm_destructive_action(const char *a,const char *b,const char *c,bool d){return ui_confirm_action(a,b,c,d);}
''' + went_back + '\n'.join(function(pause, n) for n in ('bb_continue_input', 'bb_pause_continue_note_set', 'prompt_loop', 'bb_pause_prompt', 'bb_pause_suspend', 'bb_pause_restore')).replace('config.', 'pause_config.') + '\n' + function(gba, 'apt_event') + '\n' + function(gba_adapter, 'gba_bios_finish_launch') + '\n' + '\nstatic int gba_launch_slot;\n' + function(gba_adapter, 'launch_state_error') + '\n' + function(gba_adapter, 'continue_failure') + '\n' + function(gba_adapter, 'gba_continue_available') + r'''
static bool remote_game, emu_continue_now, test_frames, audio_ready;
static unsigned test_mode;
static char remote_error[256];
static bool reported_state_ok;
static bool dev_remote_game(void){return remote_game;}
void playlog_drop(void){}
static void audio_pause(bool paused){(void)paused;}
static void home_note_game(const char *p,const char *n,const char *t,const char *name)
{(void)p;(void)n;(void)t;(void)name;}
void dev_game_refused(const char *why){snprintf(remote_error,sizeof(remote_error),"%s",why);}
static void dev_game_started(const char *title,bool ok){(void)title;reported_state_ok=ok;}
static void gba_state_bios_session(void){}
static bool state_load(unsigned slot){return bb_save_state(slot,false);}
''' + function(gba_adapter, 'remote_launch_refused') + '\n' + function(gba_adapter, 'begin_bios_session') + r'''
static bool launch(int slot,bool remote)
{
 const char *path="test.gba",*base="test",*name=base,*menu_title=base;
 bool went_back=false;
 gba_launch_slot=slot;remote_game=remote;remote_error[0]=0;
 reported_state_ok=true;
 const bb_launch request={.remote=remote};
 begin_bios_session(&request);
''' + launch_route + r'''
 return !went_back && bb_save_runnable();
}

static int file_bytes(const char *path,unsigned char *out){FILE *f=fopen(path,"rb");if(!f)return -1;int n=(int)fread(out,1,4096,f);fclose(f);return n;}
static unsigned char kept[2][4096];static int kept_n[2];
static char top[512];
static void setup(const char *name)
{
 assert(!chdir(top) && !mkdir(name,0700) && !chdir(name));history_set_root("history");
 begin();position=98;assert(bb_save_checkpoint(true));assert(bb_save_end(false));
 begin();position=99;assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_save_settle();
 kept_n[0]=file_bytes("game.state10",kept[0]);kept_n[1]=file_bytes("game.state10.bak",kept[1]);assert(kept_n[0]>0 && kept_n[1]>0);
}
static void teardown(void)   /* gba.c after the run loop: the Continue state (deferred) and the session's end */
{
 bb_save_queue();(void)bb_save_state_end(BB_SLOT_CONTINUE,true);bb_save_flush();assert(bb_save_end(false));bb_save_settle();
}
static bool same(void)
{
 unsigned char now[4096];
 for(int i=0;i<2;i++){int n=file_bytes(i?"game.state10.bak":"game.state10",now);if(n!=kept_n[i] || memcmp(now,kept[i],(size_t)n))return false;}
 return true;
}
static size_t older_bytes;
size_t __real_fread(void *,size_t,size_t,FILE *);
size_t __wrap_fread(void *p,size_t z,size_t n,FILE *f){
 size_t got=__real_fread(p,z,n,f);trace_bytes("fread",p,got*z);older_bytes+=got*z;return got;
}
static int ask(const char *name,const char *keys,bool yes)
{
 setup(name);script=keys;frame=0;confirm_yes=yes;entered=0;
 begin();position=0;   /* the core just loaded: the boot state */
 assert(!gba_bios_finish_launch(NULL));
 if(!strcmp(name,"older-back")){
  bb_save_continue_hold(true);older_bytes=0;
  assert(bb_save_older(NULL) && older_bytes>0 && older_bytes<144);
  bb_save_continue_hold(false);
 }
 stat_fails=next_stat_fails;
 covered=painted=0;
 int answer=bb_pause_prompt();
 assert(!depth && covered==1 && painted==(unsigned)visible);
 stat_fails=NULL;
 if(answer==BB_CONTINUE_YES)position=99;   /* the Continue point loaded */
 return answer;
}
int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]) && getcwd(top,sizeof(top)));
 bb_loading_pause(true);bb_loading_pause(true);bb_loading_pause(false);
 assert(!covered && !painted && depth==1);
 bb_loading_pause(false);assert(covered==1 && painted==0);
 visible=true;
 pause_config.pause=game_pause;pause_config.rebase=game_rebase;
 /* From the production launch decision through the real state restore. */
 for(int card=0;card<2;card++){
  setup(card?"postcard-route":"continue-route");
  bb_postcard_launch pick={.card=1,.state="game.state1"};
  if(card){
   begin();position=42;assert(bb_save_state(1,true));
   bb_slot_info info;assert(bb_save_slot_info(1,&info,NULL) && info.used);
   pick.token.shared=info.token;initial=&pick;
   assert(bb_save_end(false));bb_save_settle();
  }
  script=".A";frame=position=0;
  trace_start();
  begin();
  assert(launch(card?BB_SLOT_CONTINUE:-1,false) && !initial);
  bb_save_settle();
  assert(position==(card?42:99));
  if(card)trace_end("postcard",
      "a4ed7d6bc6e40c668db1749530b49e199314bd1041c1571db2a4311a8c09e892",
      "4c13c209187d15ec1607eb96cdd9cf66ba3e33be5890bd584fe532b97193b7a2");
  else trace_end("continue",
      "a541a0087962fd22f57a0b0ecd4cf5483233331082c07c91b1bc8b4ea2930402",
      "51735076416e1b59a3bc0a16fbf103b2a8eba7952a54dcce9f24a5b316ebf8c6");
  assert(same());
  teardown();
 }
 static const struct {const char *name,*keys;} back[]={
  {"b","..B"},{"sleep","SSSSB"},{"home","HHB"},{"close","..C"},{"sleep-close","SSC"},{"power","P"},{"sleep-power","S.SP"}};
 for(unsigned i=0;i<sizeof(back)/sizeof(*back);i++){
  int answer=ask(back[i].name,back[i].keys,false);
  if(answer!=BB_CONTINUE_BACK || !bb_continue_went_back_take()){fprintf(stderr,"%s: answer %d, not Back\n",back[i].name,answer);return 1;}
  teardown();
  if(!same()){fprintf(stderr,"%s: the Continue point or its backup changed at the unanswered question\n",back[i].name);return 1;}
 }
 assert(ask("older-back","..YB..B",false)==BB_CONTINUE_BACK && frame==7);
 teardown();assert(same());
 assert(ask("older-load","..YA",false)==BB_CONTINUE_OLDER && position==98);
 teardown();
 /* X, then No at "Start over?": still asking; then B */
 assert(ask("x-no","XB",false)==BB_CONTINUE_BACK);teardown();assert(same());
 /* an unseen press never answers it: the first polls are blind (the guard), the first A is dropped; X then No: it dims in
  * again and the card counts nothing until it is seen again */
 blind_at_enter=2;assert(ask("blind-a","AAA",false)==BB_CONTINUE_YES && frame==3 && entered==1);teardown();
 assert(ask("blind-b","BBB",false)==BB_CONTINUE_BACK && frame==3);teardown();assert(same());
 assert(ask("blind-xno","..XBB",false)==BB_CONTINUE_BACK && frame==5 && entered==2);teardown();assert(same());
 blind_at_enter=0;
 /* A: points are made again (the hold is let go): HOME writes the loaded game */
 session_continue_note="Start over to use your BIOS choice.";
 assert(ask("a",".SA",false)==BB_CONTINUE_YES && shown_note);position=55;apt_event(APTHOOK_ONSUSPEND,NULL);
 assert(file_position("game.state10")==55);teardown();
 /* Run longer than the gameplay notice's three seconds even at 60 Hz, including sleep and wake. */
 char wait_for_choice[242];memset(wait_for_choice,'.',240);wait_for_choice[60]='S';
 wait_for_choice[240]='B';wait_for_choice[241]=0;
 missing_bios=true;
 assert(ask("missing-bios",wait_for_choice,false)==BB_CONTINUE_BACK && missing_note_frames==240);
 assert(bb_continue_went_back_take());teardown();assert(same());
 missing_bios=false;bb_pause_continue_note_set(NULL);
 /* Both Continue routes refuse invalid data or an unavailable BIOS. Also
  * check an SD read error and the remote's Continue and postcard paths. */
 for(int route=0;route<4;route++)for(int issue=0;issue<3;issue++){
  if((route==2 && issue!=1) || (route==3 && issue!=0))continue;
  char name[32],error[256];snprintf(name,sizeof(name),"refused-%d-%d",route,issue);
  setup(name);
  if(route==3){begin();assert(bb_save_state(1,true));assert(bb_save_end(false));}
  if(issue==1){
   const char *paths[]={"game.state10","game.state10.bak"};
   for(unsigned i=0;i<2;i++){
    FILE *f=fopen(paths[i],"wb");assert(f && fputs("damaged state",f)>=0 && !fclose(f));
    kept_n[i]=file_bytes(paths[i],kept[i]);assert(kept_n[i]>0);
   }
  }
  unsigned char battery[4096],rtc_file[4096],postcard[4096],now[4096];
  int n=file_bytes("battery.sav",battery),nr=file_bytes("battery.rtc",rtc_file);
  int np=route==3?file_bytes("game.state1",postcard):0;
  assert(n>0 && nr>0 && (route!=3 || np>0));
  begin();
  script=".A";frame=0;refuse=issue==0;position=0;unreadable_points=issue==2;
  int slot=route==0?-1:route==3?1:BB_SLOT_CONTINUE;
  bool frame_allowed=launch(slot,route>=2);
  unreadable_points=false;
  if(frame_allowed || reported_state_ok){
   fprintf(stderr,"%s: refused state must stop the launch before frame zero\n",name);
   return 1;
  }
  if(route>=2)assert(!strcmp(remote_error,issue?UI_CONTINUE_LOAD_FAILED:"made with a BIOS file that is not here"));
  assert(!bb_continue_went_back_take() && position==0);
  refuse=false;teardown();bb_save_initial_state_policy(false,NULL);
  assert(bb_save_take_stopped());
  continue_failure(error,sizeof(error));
  assert(bb_continue_went_back_take() && same());
  assert(!strcmp(error,issue?UI_CONTINUE_LOAD_FAILED:route==3?"made with a BIOS file that is not here":gba_state_bios_continue_text()));
  assert(file_bytes("battery.sav",now)==n && !memcmp(now,battery,(size_t)n));
  assert(file_bytes("battery.rtc",now)==nr && !memcmp(now,rtc_file,(size_t)nr));
  if(route==3)assert(file_bytes("game.state1",now)==np && !memcmp(now,postcard,(size_t)np));
 }
 /* X + Start over: the old point and its backup in the backups, the new game's own from then on */
 assert(ask("over","X",true)==BB_CONTINUE_OVER);
 struct stat st;assert(stat("game.state10",&st) && stat("game.state10.bak",&st));
 hist_entry_t e[4];assert(history_list("test-test-unique",false,e,4)==2);
 position=7;teardown();assert(file_position("game.state10")==7);
 /* X + Start over while the SD card cannot say whether the backup (or the point) is there: nothing starts over,
  * the question says so and stays; B then goes back with both kept (R1b-3) */
 static const char *const eio[]={"game.state10.bak","game.state10"};
 for(int i=0;i<2;i++){
  shown_failed=false;next_stat_fails=eio[i];
  int answer=ask(i?"over-eio-point":"over-eio-backup","XB",true);next_stat_fails=NULL;
  if(entered!=2){fprintf(stderr,"a failed Start over did not reopen the question (entered %d)\n",entered);return 1;}   /* by the call, not by the 560 ms wait outlasting the stall timer */
  if(answer!=BB_CONTINUE_BACK || !shown_failed || !bb_continue_went_back_take()){fprintf(stderr,"Start over with %s unreadable: answer %d, said %d\n",eio[i],answer,shown_failed);return 1;}
  teardown();
  assert(file_position("game.state10")==99 || history_list("test-test-unique",false,e,4)==1);
  assert(file_position("game.state10.bak")==98 || history_list("test-test-unique",false,e,4)==1);
  if(!i)assert(same() && history_list("test-test-unique",false,e,4)==0);
 }
 /* Regression: gba_continue_available() reuses the held state from bb_save_begin() (0 stats)
  * and bb_pause_prompt() probes game.state10* once (<=4 stats, down from 12+). */
 setup("probe-count");script="..B";frame=0;confirm_yes=false;entered=0;
 begin();position=0;assert(!gba_bios_finish_launch(NULL));
 state10_stats=0;
 assert(gba_continue_available("game.gba",NULL));
 if(state10_stats>1){fprintf(stderr,"expected <=1 state10 stats in gba_continue_available, got %u\n",state10_stats);return 1;}
 assert(bb_pause_prompt()==BB_CONTINUE_BACK);
 if(state10_stats>4){fprintf(stderr,"expected <=4 state10 stats across continue check+prompt, got %u\n",state10_stats);return 1;}
 teardown();
 puts("Continue question (production prompt + GBA APT hook, real save service): B, sleep/wake, HOME, HOME > Close, power-off keep Continue + backup byte for byte; A makes points again; Start over keeps both in the backups, and when the SD card errs it does not start over and says so: PASS");
 return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    answers = re.search(r'enum \{ BB_CONTINUE_ASK[^;]*;\n#define BB_CONTINUE_BUTTONS[^\n]*\n', (root / 'include/breadbox/bb_pause.h').read_text())[0]
    (td / 'bb_pause_answers.h').write_text(answers)
    src = td / 'question.c'
    src.write_text(code.replace('static int file_bytes', 'static int file_position(const char *path){FILE *f=fopen(path,"rb");if(!f)return -1;int p=fseek(f,28,SEEK_SET)?-1:fgetc(f);fclose(f);return p;}\nstatic int file_bytes'))
    sd = td / 'sd'
    sd.mkdir()
    subprocess.run(['cc', '-std=gnu11', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-misleading-indentation',
                    '-DSAVE_WRITER_TEST', '-DBB_CARD_POSTCARD_TEST', '-fsanitize=address,undefined', '-pthread', '-Wl,--wrap=closedir,--wrap=readdir,--wrap=fstat,--wrap=stat,--wrap=fopen,--wrap=fread,--wrap=fwrite,--wrap=fclose,--wrap=fseek,--wrap=rename,--wrap=remove,--wrap=mkdir,--wrap=time', '-I' + str(td), '-Itests/save_service',
                    '-Iapp/ui', '-Iinclude/breadbox', '-Iplatform/3ds', '-Itests/gba_saves', str(src),
                    'app/ui/bb_save.c', 'app/ui/bb_later.c', 'app/ui/older_points.c', 'app/ui/battery_seal.c', 'app/ui/bb_continue_read.c', 'app/services/bb_paths.c', 'app/ui/postcard_files.c', 'app/ui/bb_final.c', 'app/ui/save_writer.c', 'app/ui/safefile.c', 'app/ui/history.c',
                    '-lcrypto', '-lz', '-o', str(td / 'question')], cwd=root, check=True)
    sys.exit(subprocess.run([str(td / 'question'), str(sd)]).returncode)
