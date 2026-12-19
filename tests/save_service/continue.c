/* The Continue point around a pause and the Continue question,
 * on the real save service, final files, later thread and safe files.
 * 1: a pause makes the Continue point (taken at once, written by the later thread), so a crash, a flat
 *    battery or a stalled game after it loses nothing; quitting or HOME while still paused writes it once.
 * 2: while the question is unanswered (or after Back) nothing replaces the Continue point or its backup;
 *    Start over moves both to the backups.
 * 3: a Continue the system refuses at launch (a GBA state made with a BIOS file that is not here), before the load
 *    or inside it, stops the launch: nothing the game's teardown asks for writes anything; Continue, backup, battery
 *    and RTC stay byte for byte. Refused during play (the pause's Load board, a quick load), any load only says why
 *    (the whole reason on the pause card, one line on the game screen): the game goes on and its saves, its RTC and
 *    a new Continue point are written as usual at quit. */
#define main legacy_check_main
#include "check.c"
#undef main
#include <utime.h>
static int file_position(const char *path)
{
 FILE *f=fopen(path,"rb");if(!f)return -1;
 int p=fseek(f,28,SEEK_SET)?-1:fgetc(f);fclose(f);return p;
}
static long file_bytes(const char *path,unsigned char *out,long cap)
{
 FILE *f=fopen(path,"rb");if(!f)return -1;
 long n=(long)fread(out,1,(size_t)cap,f);fclose(f);return n;
}
static bool exists(const char *path){struct stat st;return !stat(path,&st);}
/* Continue at 99, its backup at 98: two finished sessions */
static void two_sessions(void)
{
 begin();position=98;assert(bb_save_checkpoint(true));assert(bb_save_end(false));
 begin();position=99;assert(bb_save_checkpoint(true));assert(bb_save_end(false));bb_save_settle();
 assert(file_position("game.state10")==99 && file_position("game.state10.bak")==98);
}
static unsigned char kept[2][4096];static long kept_n[2];
static void remember(void){kept_n[0]=file_bytes("game.state10",kept[0],4096);kept_n[1]=file_bytes("game.state10.bak",kept[1],4096);assert(kept_n[0]>0 && kept_n[1]>0);}
static void unchanged(const char *when)
{
 unsigned char now[4096];
 for(int i=0;i<2;i++){
  long n=file_bytes(i?"game.state10.bak":"game.state10",now,4096);
  if(n!=kept_n[i] || memcmp(now,kept[i],(size_t)n)){fprintf(stderr,"%s: the %s changed\n",when,i?"backup":"Continue point");assert(0);}
 }
}
static char top[512];
static char said[160];static bool pause_open;
static void capture(const char *s){snprintf(said,sizeof(said),"%s",s);}
bool bb_pause_active(void){return pause_open;}
static void same_file(const char *path,const unsigned char *was,long n,const char *when)
{
 unsigned char now[512];
 if(file_bytes(path,now,512)!=n || memcmp(now,was,(size_t)n)){fprintf(stderr,"%s: %s changed\n",when,path);assert(0);}
}
static void fresh_dir(const char *name){assert(!chdir(top) && !mkdir(name,0700) && !chdir(name));history_set_root("history");}
static void block_state(bool on)
{
 if(on){assert(!mkdir("game.state10.tmp",0700));FILE *f=fopen("game.state10.tmp/x","w");assert(f);fclose(f);}
 else{assert(!unlink("game.state10.tmp/x") && !rmdir("game.state10.tmp"));}
}
#include "bb_postcard_launch.h"
#include "bb_paths.h"
#include "ui_words.h"
#include <errno.h>
static bool refuse_archive_write;
static unsigned refused_archive_writes;
size_t __real_fwrite(const void *,size_t,size_t,FILE *);
size_t __wrap_fwrite(const void *bytes,size_t size,size_t count,FILE *file)
{
 if(refuse_archive_write) {
  char fd[64],path[512];
  snprintf(fd,sizeof(fd),"/proc/self/fd/%d",fileno(file));
  ssize_t n=readlink(fd,path,sizeof(path)-1);
  if(n>=0){path[n]=0;if(strstr(path,"/history/")){refused_archive_writes++;errno=ENOSPC;return 0;}}
 }
 return __real_fwrite(bytes,size,count,file);
}
static bb_postcard_launch selection;
static bool picker_armed;
const bb_postcard_launch *bb_card_postcards_initial(bool ps1)
{
 if(ps1 || !picker_armed)return NULL;
 picker_armed=false;
 return &selection;
}
bool bb_card_postcards_match(const bb_postcard_launch *pick,const char *path)
{return !strcmp(pick->state,path);}
#include "card-start.inc"

static void postcard_start(bool archive_blocked)
{
 fresh_dir(archive_blocked?"postcard-full":"postcard-start");
 two_sessions();
 begin();position=42;assert(bb_save_state(1,true));
 bb_slot_info info;
 assert(bb_save_slot_info(1,&info,NULL) && info.used);
 assert(bb_save_end(false));bb_save_settle();
 remember();
 unsigned char postcard[512],battery[512],rtc_on_disk[512];
 long postcard_n=file_bytes("game.state1",postcard,sizeof(postcard));
 long battery_n=file_bytes("battery.sav",battery,sizeof(battery));
 long rtc_n=file_bytes("battery.rtc",rtc_on_disk,sizeof(rtc_on_disk));
 assert(postcard_n>0 && battery_n>0 && rtc_n>0);
 begin();
 selection=(bb_postcard_launch){.card=1,.token.shared=info.token,.state="game.state1"};
 picker_armed=true;
 refuse_archive_write=archive_blocked;
 bool ok=bb_save_state(BB_SLOT_CONTINUE,false);
 refuse_archive_write=false;
 assert(!picker_armed);
 if(archive_blocked) {
  assert(refused_archive_writes>0 && !ok && bb_save_stopped() && !bb_save_runnable());
  assert(!strcmp(bb_save_refusal(),UI_PC_LOAD_FAILED));
  assert(!bb_save_state_end(BB_SLOT_CONTINUE,false));
  assert(bb_save_end(true));bb_save_settle();
  unchanged("archive refused");
  same_file("battery.sav",battery,battery_n,"archive refused");
  same_file("battery.rtc",rtc_on_disk,rtc_n,"archive refused");
  hist_entry_t entries[1];assert(!history_list("test-test-unique",false,entries,1));
 } else {
  assert(ok && position==42 && bb_save_runnable());
  unchanged("postcard launch archived Continue without moving it");
  for(position=51;position<=53;position++)assert(bb_save_state(BB_SLOT_CONTINUE,true));
  assert(file_position("game.state10")==53 && file_position("game.state10.bak")==52);
  assert(bb_save_end(false));bb_save_settle();
  hist_entry_t entries[HIST_RING];
  int count=history_list("test-test-unique",false,entries,HIST_RING);
  /* Three normal rotations retire 98, 99 and 51 alongside the start copy. */
  assert(count==4);
  int start=-1;
  for(int i=0;i<count;i++)if(entries[i].kind==HIST_START){assert(start<0);start=i;}
  assert(start>=0 && !strcmp(entries[start].ext,".state10"));
  same_file(entries[start].path,kept[0],kept_n[0],"three later writes");
  assert(history_take(&entries[start],"restored.state10"));
  same_file("restored.state10",kept[0],kept_n[0],"restored from Earlier saves");
  assert(file_position("restored.state10")==99);
 }
 same_file("game.state1",postcard,postcard_n,"postcard start");
}

static int cancel_pick(const hist_entry_t *e,int n,hist_preview picture)
{
 assert(picture && n==2 && e[0].kind==HIST_TIMER && e[1].kind==HIST_TIMER);
 assert(file_position(e[0].path)==32 && file_position(e[1].path)==31);
 return -1;
}
static int take_first(const hist_entry_t *e,int n,hist_preview picture){cancel_pick(e,n,picture);return 0;}
int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]) && getcwd(top,sizeof(top)));
 postcard_start(false);
 postcard_start(true);

 /* Between-frame poll: no capture at a question, no timer before 210 s,
  * half a second quiet, then a forced checkpoint despite held buttons. */
 fresh_dir("timer");begin();
 assert(!bb_save_timer_tick(0,true));
 assert(bb_save_runnable());
 assert(!bb_save_timer_tick(1,false));
 assert(!bb_save_timer_tick(210000,false));
 assert(!bb_save_timer_tick(210499,true));
 position=31;memset(ram,31,128);
 assert(!bb_save_timer_tick(210500,true) && access("game.state10",F_OK));
 assert(bb_save_flush());disk(31);
 assert(bb_save_timer_tick(210501,true));position=32;bb_save_settle();
 assert(file_position("game.state10")==31);
 assert(!bb_save_timer_tick(510500,false));
 bb_save_continue_hold(true);
 assert(!bb_save_timer_tick(510501,false));
 bb_save_continue_hold(false);pause_open=true;
 assert(!bb_save_timer_tick(510502,false));
 pause_open=false;
 assert(bb_save_flush());
 assert(bb_save_timer_tick(510503,false));bb_save_settle();
 assert(file_position("game.state10")==32 && file_position("game.state10.bak")==31);
 position=33;assert(bb_save_checkpoint(true));
 hist_entry_t timed[HIST_RING];
 assert(history_list("test-test-unique",false,timed,HIST_RING)==1);
 assert(timed[0].kind==HIST_TIMER && file_position(timed[0].path)==31);
 assert(bb_save_end(false));bb_save_settle();

 begin();bb_save_continue_hold(true);remember();
 assert(bb_save_older(NULL) && !bb_save_older(cancel_pick));unchanged("Older Back");
 assert(bb_save_older(take_first) && position==32);
 assert(history_list("test-test-unique",false,timed,HIST_RING)==2);
 assert(timed[0].kind==HIST_RESTORE && file_position(timed[0].path)==33);
 unchanged("Older loaded");assert(bb_save_end(false));bb_save_settle();

 fresh_dir("old-stamp");two_sessions();begin();
 struct utimbuf old={1700000000,1700000000};
 assert(!utime("game.state10.bak",&old) && bb_save_time_write("game.state10",42,1700000001));
 position=3;assert(bb_save_checkpoint(true));
 assert(history_list("test-test-unique",false,timed,HIST_RING)==1 && timed[0].when==old.modtime);
 assert(bb_save_end(false));bb_save_settle();

 fresh_dir("causes");begin();
 position=1;assert(bb_save_pause_take());bb_save_pause_put();bb_save_settle();bb_save_pause_over();
 for(int i=0;i<4;i++){position++;bb_save_suspend_event(i==0,i==1);assert(bb_save_checkpoint(true));}
 assert(history_list("test-test-unique",false,timed,HIST_RING)==3);
 assert(timed[0].kind==HIST_SLEEP && timed[1].kind==HIST_HOME && timed[2].kind==HIST_PAUSE);
 assert(bb_save_end(false));bb_save_settle();

 fresh_dir("before-load");begin();
 position=42;assert(bb_save_state(1,true));
 position=55;bool undo=false;
 assert(bb_save_state_expected(1,false,NULL,NULL,&undo) && undo && position==42);
 assert(history_list("test-test-unique",false,timed,HIST_RING)==1);
 assert(timed[0].kind==HIST_LOAD && file_position(timed[0].path)==55);
 assert(bb_save_end(false));bb_save_settle();

 fresh_dir("retire-retry");two_sessions();begin();remember();
 FILE *blocked=fopen("blocked","wb");assert(blocked);fclose(blocked);
 history_set_root("blocked");position=44;
 assert(bb_save_checkpoint(true) && !bb_save_final_failed());
 assert(file_position("game.state10")==44 && file_position("game.state10.bak")==98);
 history_set_root("history");position=45;assert(bb_save_checkpoint(true));
 assert(file_position("game.state10")==45 && file_position("game.state10.bak")==44);
 assert(history_list("test-test-unique",false,timed,HIST_RING)==1 && file_position(timed[0].path)==98);
 assert(bb_save_end(false));bb_save_settle();

 fresh_dir("protected");begin();memset(ram,7,128);assert(bb_save_end(false));
 begin();assert(history_list("test-test-unique",true,timed,HIST_RING)==2);
 for(int i=0;i<2;i++){
  memset(ram,i?255:0,128);assert(bb_save_flush());
  assert(history_list("test-test-unique",true,timed,HIST_RING)==3+i);
  assert(timed[0].kind==HIST_CARD_PIN && file_position(timed[0].path)==7+i);
  memset(ram,8+i,128);assert(bb_save_flush());
 }
 assert(bb_save_end(false));bb_save_settle();

 /* 1a: pause, resume, play on, then the app dies (no HOME, no end): the pause's point is on the card */
 fresh_dir("crash");two_sessions();
 begin();position=42;assert(bb_save_flush() && bb_save_pause_take());
 assert(file_position("game.state10")==99);   /* taken, nothing written before the card's first frame */
 bb_save_pause_put();bb_save_pause_over();position=50;bb_save_settle();
 assert(file_position("game.state10")==42 && file_position("game.state10.bak")==99);
 assert(bb_save_end(false));bb_save_settle();   /* (the test's own cleanup) */

 /* 1b: Quit from the pause card: one write, the pause's (the end makes none) */
 fresh_dir("quit");two_sessions();
 begin();position=42;assert(bb_save_pause_take());bb_save_pause_put();position=7;
 assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 assert(file_position("game.state10")==42 && file_position("game.state10.bak")==99);

 /* 1c: resumed, then quit: the end's own point, the pause's as its backup */
 fresh_dir("resume");two_sessions();
 begin();position=42;assert(bb_save_pause_take());bb_save_pause_put();bb_save_settle();bb_save_pause_over();position=60;
 assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 assert(file_position("game.state10")==60 && file_position("game.state10.bak")==42);

 /* 1d: HOME and sleep while paused: on the card before the handoff, written once */
 fresh_dir("home");two_sessions();
 begin();position=42;assert(bb_save_pause_take());bb_save_pause_put();
 assert(bb_save_checkpoint(true));assert(file_position("game.state10")==42);
 assert(bb_save_checkpoint(true));assert(bb_save_checkpoint(true));
 assert(file_position("game.state10")==42 && file_position("game.state10.bak")==99);
 assert(bb_save_end(false));bb_save_settle();assert(file_position("game.state10.bak")==99);

 /* 1e: a load from the board changes the game: the end makes its own point again */
 fresh_dir("load");two_sessions();
 begin();position=42;assert(bb_save_state(3,true));position=43;assert(bb_save_pause_take());bb_save_pause_put();bb_save_settle();
 assert(bb_save_state(3,false) && position==42);
 assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 assert(file_position("game.state10")==42 && file_position("game.state10.bak")==43);

 /* 1f: pause after pause while the card is busy: the waiting one is replaced, never more than two held,
  * the final files never fill; only the newest lands */
 fresh_dir("rapid");two_sessions();
 begin();bb_later(BB_JOB_STATE,slow_job,NULL);
 for(position=1;position<=20;position++){assert(bb_save_pause_take());bb_save_pause_put();bb_save_pause_over();}
 bb_save_settle();
 assert(file_position("game.state10")==20 && file_position("game.state10.bak")==99);
 assert(!bb_save_final_failed() && !bb_save_final_uncaptured());
 assert(bb_save_end(false));bb_save_settle();

 /* 1g: a pause's write that failed is kept to try again; a newer end's point supersedes it (no retry
  * puts the older one back over the newer) */
 fresh_dir("failed");two_sessions();
 begin();block_state(true);position=42;assert(bb_save_pause_take());bb_save_pause_put();bb_save_settle();
 assert(bb_save_final_failed() && file_position("game.state10")==99);
 block_state(false);bb_save_pause_over();position=60;
 assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 assert(!bb_save_final_failed() && file_position("game.state10")==60);
 assert(bb_save_final_retry() && file_position("game.state10")==60);

 /* 2a: the question unanswered: HOME (suspend + exit), sleep and wake again and again, a pause attempt,
  * the end and a libretro end with make_continue: the Continue point and its backup stay byte for byte */
 fresh_dir("held");two_sessions();remember();
 begin();bb_save_continue_hold(true);position=0;   /* the core just loaded: the boot state */
 for(int i=0;i<4;i++)assert(bb_save_checkpoint(true));   /* sleep, wake, sleep, suspend, ... */
 assert(!bb_save_pause_take());
 assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();unchanged("HOME / sleep / end at the question");
 begin();bb_save_continue_hold(true);position=0;assert(bb_save_checkpoint(true));assert(bb_save_end(true));bb_save_settle();
 unchanged("power-off at the question (libretro end)");
 /* the answer given (Continue): from then on points are made again */
 begin();bb_save_continue_hold(true);bb_save_continue_hold(false);position=5;assert(bb_save_checkpoint(true));
 assert(file_position("game.state10")==5 && file_position("game.state10.bak")==99);assert(bb_save_end(false));bb_save_settle();

 /* 2b: Start over: the old point and its backup go to the backups, the next point has no older one beside it */
 fresh_dir("over");two_sessions();
 begin();bb_save_continue_hold(true);assert(bb_save_continue_aside());
 assert(!exists("game.state10") && !exists("game.state10.bak") && !exists("game.state10.time"));
 hist_entry_t e[4];assert(history_list("test-test-unique",false,e,4)==2);
 position=7;assert(bb_save_pause_take());bb_save_pause_put();bb_save_settle();
 assert(file_position("game.state10")==7 && !exists("game.state10.bak"));
 assert(bb_save_end(false));bb_save_settle();
 /* 3: the system refuses the Continue point before touching the game (a GBA state made with another BIOS) */
 fresh_dir("refused");two_sessions();remember();
 unsigned char bat[2][512],clock_[2][64];long bat_n=file_bytes("battery.sav",bat[0],512),clock_n=file_bytes("battery.rtc",clock_[0],64);
 assert(bat_n>0 && clock_n>0);
 begin();memset(ram,0x77,128);rtc[0]=4321;refuse=true;
 assert(!bb_save_state(BB_SLOT_CONTINUE,false));refuse=false;
 assert(bb_save_stopped() && !bb_save_runnable() && bb_save_refusal() && strstr(bb_save_refusal(),"BIOS"));
 /* everything the GBA session's teardown and a player could still ask for: no write, no snapshot */
 assert(!bb_save_queue());assert(bb_save_flush());assert(!bb_save_pause_take());
 bb_save_checkpoint(true);assert(!bb_save_state(3,true));assert(!bb_save_state(BB_SLOT_QUICK,true));
 assert(!bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 unchanged("a refused Continue");
 /* after the end the run adapter takes it once (then a later launch of another kind sees no stopped session) */
 assert(!bb_save_stopped() && bb_save_take_stopped() && !bb_save_take_stopped());
 assert(file_bytes("battery.sav",bat[1],512)==bat_n && !memcmp(bat[0],bat[1],(size_t)bat_n));
 assert(file_bytes("battery.rtc",clock_[1],64)==clock_n && !memcmp(clock_[0],clock_[1],(size_t)clock_n));
 assert(!exists("game.state3") && !exists("game.state12"));
 /* the next session is an ordinary one */
 begin();assert(!bb_save_stopped() && bb_save_runnable());assert(bb_save_end(false));bb_save_settle();
 config.notice=capture;
 /* 3b: refused inside the system's load (BB_STATE_OTHER with a reason) at launch: stopped the same way */
 fresh_dir("refused-late");two_sessions();remember();
 bat_n=file_bytes("battery.sav",bat[0],512);clock_n=file_bytes("battery.rtc",clock_[0],64);
 begin();refuse_late=true;said[0]=0;   /* at launch: the battery and RTC as begin read them (nothing ran) */
 assert(!bb_save_state(BB_SLOT_CONTINUE,false));refuse_late=false;
 assert(bb_save_stopped() && !bb_save_runnable() && strstr(bb_save_refusal(),"inside the load") && !said[0]);
 assert(!bb_save_queue());assert(!bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
 unchanged("a Continue refused inside the load");assert(bb_save_take_stopped());
 same_file("battery.sav",bat[0],bat_n,"a Continue refused inside the load");same_file("battery.rtc",clock_[0],clock_n,"a Continue refused inside the load");
 /* 3c: the Continue card refused from the pause's Load board during play: the reason, the game goes on, and quit
  * writes the battery, the RTC and a new Continue point (nothing holds the Continue point) */
 for(int late=0;late<2;late++){
  fresh_dir(late?"in-game-late":"in-game");two_sessions();
  clock_n=file_bytes("battery.rtc",clock_[0],64);
  begin();assert(bb_save_runnable());   /* the run loop's first ask: the game is playing */
  memset(ram,0x5a,128);rtc[0]++;position=61;   /* played: the save and the clock moved on */
  pause_open=true;said[0]=0;refuse=!late;refuse_late=late;
  assert(!bb_save_state(BB_SLOT_CONTINUE,false));refuse=refuse_late=false;pause_open=false;
  assert(!bb_save_stopped() && bb_save_runnable() && bb_save_refusal() && !strcmp(said,bb_save_refusal()));
  assert(file_position("game.state10")==99 && position==61);   /* nothing loaded */
  assert(bb_save_queue());
  assert(bb_save_state_end(BB_SLOT_CONTINUE,true));assert(bb_save_end(false));bb_save_settle();
  disk(0x5a);
  unsigned char r[64];assert(file_bytes("battery.rtc",r,64)==clock_n && memcmp(r,clock_[0],(size_t)clock_n));   /* the RTC written */
  assert(file_position("game.state10")==61 && file_position("game.state10.bak")==99);
 }
 /* 3d: a quick load refused during play, outside the pause: the one-line form on the game screen; in the pause the whole reason */
 fresh_dir("quick");two_sessions();
 begin();assert(bb_save_runnable());position=30;assert(bb_save_state(BB_SLOT_QUICK,true));
 refuse=true;said[0]=0;assert(!bb_save_state(BB_SLOT_QUICK,false));assert(!strcmp(said,"needs its BIOS"));
 pause_open=true;said[0]=0;assert(!bb_save_state(BB_SLOT_QUICK,false));assert(!strcmp(said,"made with a BIOS file that is not here"));
 refuse=pause_open=false;
 /* a later save's result is its own: no stale reason */
 assert(bb_save_state(BB_SLOT_UNDO,true) && !bb_save_refusal());
 assert(!bb_save_stopped() && bb_save_runnable());assert(bb_save_end(false));bb_save_settle();
 config.notice=NULL;
 puts("Continue: a pause's point on the card after the first frame (crash, Quit once, HOME once, resume, load, rapid pauses, failed write superseded); unanswered question / Back / power-off keep Continue + backup byte for byte; Start over keeps both in the backups; a Continue refused at launch (before or inside the load) stops it and writes nothing; refused during play only says why (whole on the pause card, one line on the game screen) and quit saves as usual: PASS");
 return 0;
}
