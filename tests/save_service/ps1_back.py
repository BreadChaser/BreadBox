#!/usr/bin/env python3
"""PS1 Back at Continue? runs nothing (including card and HLE early-exit paths
under the same lifecycle checks). run_game()'s launch section, from the memory cards' start to the end of the Continue question, and
leave_unplayed() are compiled verbatim from systems/ps1/emu.c and run with the real memory card code (cards.c,
final files, safe files, history) and a model guest: one that writes its memory card before its first vblank,
one that stalls in its first frame (an alarm ends the test if it ever runs). After the launch section comes a
model of the rest of run_game: the APT hook, guest frames and the end's card finalization.
In the folder layout's host profile this suite still builds the release launch section (it names BB_NEW_GAME_FOLDERS
here, so the profile leaves its compiler alone): Back at a folder build's save question is
tests/sd_paths/ps1_launch_route.c test_back_at_question.

Back (B), and Close from the HOME Menu (no GPU right), must leave with zero guest frames, no APT hook, no play
session and no room note (config.ini byte-identical), the memory card and the Continue point byte-identical, and
no core/renderer teardown without the GPU right. Quit at the memory card question leaves the same way. A
(Continue) is the positive control: frames run and the guest's card write lands, so the harness sees a frame.
The source check: every launch exit comes before home_note_game, playlog_begin, the APT hook and retro_run().
PS1's own Start over (continue_declined, verbatim, real history): an SD error looking at the point or its backup,
or a backup that could not be moved, keeps the old spot (the point stays when its backup does, as on GBA), freezes
the Continue point and says no (the question stays up: tests/save_service/ps1_continue_question.py; R1c-2)."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(__file__).resolve().parents[2]
emu = (root / 'systems/ps1/emu.c').read_text()


def function(text, name):
    m = re.search(r'(?:(?:PSX3D_COLD_FN\(\w+\)|BB_MENU_(?:TAIL_)?CODE) )?(?:static )?(?:bool|void|int) ' + name + r'\([^;{}]*?\)\s*\{', text)
    assert m, name
    i = text.index('{', m.start()) + 1
    depth = 1
    while depth:
        depth += (text[i] == '{') - (text[i] == '}')
        i += 1
    return re.sub(r'BB_MENU_(?:TAIL_)?CODE ', '', text[m.start():i])


bad = []
run_game = function(emu, 'run_game')
# from run_game's own owner decision (saveid_confirm with the core's serial) on: removing it fails the refusal cases
start = run_game.index("\t{\n\t\t// another game's saves are never read or written (saveid.c)")
end = run_game.index('\tif (clip_requested<0 && game_capabilities().rewind')
launch = run_game[start:end]
rest = run_game[end:]
# every way out of the launch section before play is a leave_unplayed(), and nothing that plays or notes the game
# comes before the last of them
exits = [m.start() for m in re.finditer(r'core_initialized = leave_unplayed\(\);\s*return (?:true|!load_error\[0\]);', launch)]
if len(exits) != 2:
    bad.append(f'run_game: {len(exits)} early leaves in the launch section, expected the card question and Continue?')
for what in ('home_note_game(', 'playlog_begin(', 'aptHook(', 'retro_run('):
    first = run_game.find(what)
    if first < 0 or first < start + max(exits or [0]):
        bad.append(f'run_game: {what} comes before the Continue question\'s leave')
if 'retro_run(' in launch or 'aptHook(' in launch:
    bad.append('run_game: the launch section runs the guest or hooks APT')
if 'continue_prompt(prefix)' not in launch:
    bad.append('run_game: the Continue question moved out of the launch section')
# a start refused after loading (saveid_confirm, dev_game_refused): the remote route has no question, so it ends at
# the first dev_tick, which run_game's loop asks before it runs a frame; dev_game_started comes before the loop
loop = run_game.find('while (initial_state_ok && aptMainLoop()) {')
if loop < 0 or not re.match(r'\s*if \(dev_enabled\(\) && dev_tick\(true\)\) break;', run_game[loop + 43:]):
    bad.append('run_game: the game loop no longer asks dev_tick before its first frame (a refused remote load would run)')
if not 0 <= run_game.find('dev_game_started(') < loop:
    bad.append('run_game: dev_game_started no longer comes before the game loop')
if not 0 <= run_game.find('PS1_SAVEID_CONFIRM(CdromId, game_name') < run_game.find('cards_begin(srm)'):   # saveid_confirm, or its folder step
    bad.append('run_game: the owner decision no longer comes before the memory cards')
if not 0 <= run_game.find('PS1_SAVEID_BEGIN(path, save_name, game_name, sizeof(game_name));') < run_game.find('retro_load_game('):   # saveid_begin, or its folder step
    bad.append('run_game: the owner reading no longer comes before the core loads')

code = r'''
#define main legacy_cards_main
#include "cards.c"
#undef main
#include "saveid.h"
#include "ps1_launch_routes.h"
#include <signal.h>
#include <errno.h>
#define PSX3D_COLD_FN(x)
#define PSX3D_SAVE_DIR "saves"
#define PSX3D_STATE_DIR "states"
#define STATE_AUTO 10
#define BBP_LOOSE_AUTO_EXT ".sta"
#define PATH_LEN 512
static char game_name[64]="game";
static int sw_wsscreen=-1, sw_state=-1;int clip_requested=-1;static bool sw_prof,psx3d_prof_on;
bool emu_continue_now;static bool core_initialized,gpu_right,quit_at_card,answer_back,went_back;
bool emu_launch_home_continue;
static bool continue_frozen;
int emu_launch_postcard=-1;
static bool refuse_load;
static unsigned load_attempts;
static char load_error[320];
#include "ui_words.h"
static int guest;   /* 0: writes its memory card before its first vblank; 1: stalls in its first frame */
static int frames,hooks,notes,sessions,unloads,deinits,video_ends,card_ends,config_ends;
static void make_path(char *out,size_t n,const char *dir,const char *ext){(void)dir;snprintf(out,n,"%s%s",game_name,ext);}
static int remote;static bool dev_remote_game(void){return remote;}
/* the real card question (systems/ps1/card_question.c, Restore) for the combined cases; its dialog answers
 * from a script (1: A, 0: B); otherwise the stub's answer */
bool real_cards_question(void);   /* card_question.c, included at the end (its headers redefine this file's paths) */
static bool real_card;static int script[8],asked;
bool ui_confirm_choice(const char *t,const char *m,const char *a,const char *b,bool g){(void)t;(void)m;(void)a;(void)b;(void)g;return script[asked++];}
bool ui_confirm_destructive(const char *t,const char *m,const char *a,const char *b,bool g){return ui_confirm_choice(t,m,a,b,g);}
static int dialogs;void ui_confirm_ok(const char *t,const char *m,bool g){(void)t;(void)m;(void)g;dialogs++;}
/* the real saveid.c decides; devcontrol.c's refusal: dev_game_started ends a refused load and the loop's first
 * dev_tick leaves (tests/app/dev), so its first dev_tick here is the refusal saveid.c told */
static bool dev_refused;static bool dev_tick_first(void){return dev_refused;}
void dev_game_refused(const char *w){(void)w;dev_refused=true;}
void bb_continue_went_back(void){went_back=true;}
static const char *owner_serial="SLUS00001";   /* the core's serial for the next launch */
static char CdromId[16];
static void config_game_begin(const char *g){(void)g;}
static void options_mark_updated(void){}
bool cards_question(void){return real_card?real_cards_question():!quit_at_card;}
static void cheats_unload(void){}
static void cheats_load(const char *g){(void)g;}
void retro_cheat_reset(void){}
static void config_set_screen_mode(int m){(void)m;}
static void config_ws_sync(void){}
static void osd(const char *f,...){(void)f;}
enum { CONTINUE_BACK, CONTINUE_PLAY, CONTINUE_FAILED };
const char bb_save_continue_failed[]=UI_CONTINUE_LOAD_FAILED;
static bool continue_loaded(bool playing)
{assert(!playing);load_attempts++;return !refuse_load;}
static int continue_question(const char *prefix,bool playing)
{
 (void)prefix;assert(!playing);
 if(answer_back){bb_continue_went_back();return CONTINUE_BACK;}
 if(refuse_load){continue_frozen=true;return continue_loaded(false)?CONTINUE_PLAY:CONTINUE_FAILED;}
 return CONTINUE_PLAY;
}
static bool load_requested_postcard(int slot){(void)slot;return false;}
static bool state_load_from(int slot){(void)slot;return false;}
static bool gspHasGpuRight(void);
bool aptMainLoop(void){return true;}
''' + function(emu, 'launch_continue') + '\n' + function(emu, 'continue_prompt') + r'''
static void home_note_game(const char *path,const char *save_name,const char *title,const char *state)
{(void)save_name;(void)title;(void)state;notes++;FILE *f=fopen("config.ini","w");assert(f);fprintf(f,"last_game_path=%s\n",path);fclose(f);}
static void playlog_begin(const char *g){(void)g;sessions++;}
static bool gspHasGpuRight(void){return gpu_right;}
void retro_unload_game(void){unloads++;}
static void config_game_end(void){config_ends++;}
static void audio_exit(void){}
void retro_deinit(void){deinits++;}
static void video_game_end(void){video_ends++;}
void clip_close(void){clip_replay_session=false;}   /* clip.c: a closed replay is no replay session */
void retro_run(void)
{
 frames++;
 if(guest==1)for(;;)pause();   /* a game that never reaches its vblank: SIGALRM ends the test */
 pattern(ram,7);   /* the guest's own card write, before its first vblank */
}
''' + function(emu, 'leave_unplayed').replace('cards_end();', 'cards_end();card_ends++;') + r'''
/* PS1 Start over on the real history with injected stat faults. */
#define PSX3D_COLD
#define STATE_WHY_TIMER 2
static void autosave_wait(void){}
typedef struct { hist_entry_t e; unsigned id; } save_ref_t;
enum { UNDO_START = 1 };
static int undos,alerts_before;
static void archive_stat_fault(const char *name)
{sd_err.name=name;sd_err.error=EIO;sd_err.on=ON_STAT;}
static void state_file_info(const char *p,unsigned *r,unsigned *s,unsigned *id){(void)p;*r=0;*s=1;*id=0;}
static unsigned saved_at(const char *p){(void)p;return 1;}
static save_ref_t ref_entry(const hist_entry_t *e){save_ref_t r={*e,0};return r;}
static void undo_set(int kind,int slot,const save_ref_t *r){(void)kind;(void)slot;(void)r;undos++;}
''' + function(emu, 'continue_declined') + r'''
/* run_game from its launch section on: the section verbatim, then a model of the rest (APT hook, frames, the end) */
static bool launch(const char *path,const char *save_name,const char *title)
{
	saveid_begin(path,save_name,game_name,sizeof(game_name));   /* run_game's first owner step (source-checked) */
	snprintf(CdromId,sizeof CdromId,"%s",owner_serial);         /* the serial the core read */
''' + launch + r'''
	hooks++;
	for(int i=0;i<3;i++){if(dev_tick_first())break;retro_run();}
	cards_finalize();cards_end();card_ends++;
	return true;
}
static unsigned char card_old[CARD],cont[64],cfg[64];
static bool same_file(const char *p,const unsigned char *want,size_t n)
{
 unsigned char now[64];FILE *f=fopen(p,"rb");if(!f)return false;size_t k=fread(now,1,sizeof now,f);fclose(f);
 return k==n && !memcmp(now,want,n);
}
/* the base record and the cut-off record of the name this serial would get, written as fixtures */
const char *owner_dir(void);   /* saveid.c's PSX3D_SAVE_DIR (this file renames it for the card code) */
static char owner_base[512],owner_alias[512];
static void owner_path(char *out,size_t n,const char *name){snprintf(out,n,"%s/%s",owner_dir(),name);}
static void owner_mkdir(void)
{
 char p[512];snprintf(p,sizeof p,"%s",owner_dir());
 for(char *c=p+1;*c;c++)if(*c=='/'){*c=0;mkdir(p,0700);*c='/';}
 mkdir(p,0700);
}
static void owner_records(const char *base,const char *alias)
{
 owner_mkdir();snprintf(owner_base,sizeof owner_base,"%s",base);snprintf(owner_alias,sizeof owner_alias,"%s",alias);
 char p[600];owner_path(p,sizeof p,"game.id");
 FILE *f=fopen(p,"w");assert(f && fputs(base,f)>=0 && !fclose(f));
 owner_path(p,sizeof p,"game [SLUS00002].id");
 f=fopen(p,"w");assert(f && fputs(alias,f)>=0 && !fclose(f));
}
static bool owner_records_kept(void)
{
 static char got[512];bool same=true;
 const char *names[]={"game.id","game [SLUS00002].id"},*want[]={owner_base,owner_alias};
 for(int i=0;i<2;i++){char p[600];owner_path(p,sizeof p,names[i]);FILE *f=fopen(p,"r");size_t n=f?fread(got,1,sizeof got-1,f):0;if(f)fclose(f);got[n]=0;same&=f && !strcmp(got,want[i]);}
 return same;
}
static void setup(const char *name)
{
 static char top[512];if(!top[0])assert(getcwd(top,sizeof top));
 assert(!chdir(top) && !mkdir(name,0700) && !chdir(name));history_set_root("hist");
 pattern(card_old,3);put("game.srm",card_old,CARD);blank(ram);
 memset(cont,0x99,sizeof cont);put("game.sta",cont,sizeof cont);
 memcpy(cfg,"last_game_path=sdmc:/roms/other.gba\n",36);put("config.ini",cfg,36);
 frames=hooks=notes=sessions=unloads=deinits=video_ends=card_ends=config_ends=0;core_initialized=true;went_back=false;
 load_error[0]=0;load_attempts=0;continue_frozen=false;
}
static int check(const char *name,bool played)
{
 bool nothing=!frames && !hooks && !notes && !sessions && file_is("game.srm",card_old) && same_file("config.ini",cfg,36);
 bool torn=card_ends==1 && config_ends==1 && !core_initialized && unloads==(gpu_right?1:0) && deinits==unloads && video_ends==unloads;
 if(!same_file("game.sta",cont,sizeof cont) || (played?nothing:!(nothing && torn))){
  fprintf(stderr,"%s: frames %d hooks %d notes %d sessions %d card same %d config same %d torn %d (unload %d deinit %d video %d)\n",
   name,frames,hooks,notes,sessions,file_is("game.srm",card_old),same_file("config.ini",cfg,36),torn,unloads,deinits,video_ends);
  return 1;
 }
 return 0;
}
int main(int argc,char **argv)
{
 assert(argc==2 && !chdir(argv[1]));
 alarm(20);
 int fails=0;char name[64];
 for(guest=0;guest<2;guest++)for(int gpu=1;gpu>=0;gpu--){
  gpu_right=gpu;
  snprintf(name,sizeof name,"back-guest%d-gpu%d",guest,gpu);setup(name);answer_back=true;quit_at_card=false;
  launch("sdmc:/roms/game.cue",NULL,"Game");fails+=check(name,false);fails+=!went_back;
  snprintf(name,sizeof name,"card-quit-guest%d-gpu%d",guest,gpu);setup(name);answer_back=false;quit_at_card=true;
  launch("sdmc:/roms/game.cue",NULL,"Game");fails+=check(name,false);
 }
 /* A refused load reaches the same exit with a shelf answer or the Home shortcut. */
 for(int home=0;home<2;home++){
  const char *route=home?"continue-load-home":"continue-load-shelf";
  setup(route);gpu_right=true;guest=1;quit_at_card=false;answer_back=false;
  refuse_load=true;emu_launch_home_continue=home;
  assert(launch("sdmc:/roms/game.cue",NULL,"Game"));
  assert(load_attempts==1 && continue_frozen && went_back);
  assert(!strcmp(load_error,UI_CONTINUE_LOAD_FAILED));
  emu_launch_home_continue=false;
  fails+=check(route,false);
  refuse_load=false;
 }
 /* PS1 Start over with SD errors: the old spot stays where it is or in the backups, the point frozen */
 static const struct {const char *name,*fails;bool frozen;} over[]={{"over",NULL,false},{"over-eio-backup","game.sta.bak",true},{"over-eio-point","game.sta",true}};
 for(unsigned i=0;i<3;i++){
  setup(over[i].name);put("game.sta.bak",cont,sizeof cont-1);continue_frozen=false;undos=0;alerts_before=alerts;
  archive_stat_fault(over[i].fails);bool started=continue_declined();archive_stat_fault(NULL);
  int left=(access("game.sta",F_OK)==0)+(access("game.sta.bak",F_OK)==0),in_backups;{hist_entry_t e[8];in_backups=history_list("game",false,e,8);}
  bool point_stays=!strcmp(over[i].name,"over-eio-backup")?access("game.sta",F_OK)==0 && !undos:true;
  if(continue_frozen!=over[i].frozen || started==over[i].frozen || alerts>alerts_before || !point_stays || left+in_backups!=2 || (!over[i].frozen && (left || undos!=1))){
   fprintf(stderr,"%s: frozen %d left %d in backups %d undos %d\n",over[i].name,continue_frozen,left,in_backups,undos);fails++;
  }
 }
 setup("over-all-copies");
 put("game.sta.bak",cont,sizeof cont-1);
 put("game.sta.tmp",cont,sizeof cont-2);
 assert(continue_declined() && !continue_frozen);
 hist_entry_t copies[8];assert(history_list("game",false,copies,8)==3);
 for(unsigned i=0;i<3;i++){
  bool found=false;
  for(unsigned j=0;j<3;j++)found|=same_file(copies[j].path,cont,sizeof cont-i);
  assert(found);
 }
 assert(access("game.sta",F_OK) && access("game.sta.bak",F_OK) && access("game.sta.tmp",F_OK));
 /* A damaged card with a good copy in Backups, then Continue?. Quit at the card
  * question, start again, Restore, then Back (or Close without the GPU right) at Continue?: nothing played, the card
  * the restored copy, the damaged file kept as .bad, Continue and config.ini byte-identical; Restore then a Start
  * over that hits an SD error keeps the old spot and the restored card */
 static unsigned char good[CARD];pattern(good,5);
 for(int gpu=1;gpu>=0;gpu--){
  gpu_right=gpu;guest=0;snprintf(name,sizeof name,"card-quit-restore-back-gpu%d",gpu);setup(name);
  history_fake_now=2000;assert(history_add("game",HIST_CARD_SESSION,".srm",good,CARD));history_fake_now=0;
  put("game.srm",card_old,40000);real_card=true;answer_back=true;
  asked=0;script[0]=0;script[1]=0;   /* B Other choices, B Quit */
  launch("sdmc:/roms/game.cue",NULL,"Game");
  bool quit_ok=asked==2 && !frames && !hooks && !notes && !sessions && size_of("game.srm")==40000 && size_of("game.srm.bad")<0 && same_file("game.sta",cont,sizeof cont) && !went_back;
  frames=hooks=notes=sessions=unloads=deinits=video_ends=card_ends=config_ends=0;core_initialized=true;
  asked=0;script[0]=1;   /* A Restore; then B (or Close) at Continue? */
  launch("sdmc:/roms/game.cue",NULL,"Game");
  bool back_ok=asked==1 && went_back && !frames && !hooks && !notes && !sessions && file_is("game.srm",good) && size_of("game.srm.bad")==40000 &&
   same_file("game.sta",cont,sizeof cont) && same_file("config.ini",cfg,36) && card_ends==1 && unloads==(gpu?1:0);
  if(!quit_ok || !back_ok){fprintf(stderr,"%s: quit %d back %d (asked %d frames %d bad %ld)\n",name,quit_ok,back_ok,asked,frames,size_of("game.srm.bad"));fails++;}
 }
 gpu_right=true;setup("card-restore-continue");
 history_fake_now=2000;assert(history_add("game",HIST_CARD_SESSION,".srm",good,CARD));history_fake_now=0;
 put("game.srm",card_old,40000);real_card=true;answer_back=false;asked=0;script[0]=1;
 launch("sdmc:/roms/game.cue",NULL,"Game");
 {unsigned char seven[CARD];pattern(seven,7);
  if(frames!=3 || hooks!=1 || notes!=1 || !file_is("game.srm",seven) || size_of("game.srm.bad")!=40000){fprintf(stderr,"card-restore-continue: frames %d card written %d\n",frames,file_is("game.srm",seven));fails++;}}
 setup("card-restore-over-eio");
 history_fake_now=2000;assert(history_add("game",HIST_CARD_SESSION,".srm",good,CARD));history_fake_now=0;
 put("game.srm",card_old,40000);put("game.sta.bak",cont,sizeof cont-1);real_card=true;answer_back=true;asked=0;script[0]=1;
 launch("sdmc:/roms/game.cue",NULL,"Game");
 continue_frozen=false;undos=0;archive_stat_fault("game.sta.bak");bool started=continue_declined();archive_stat_fault(NULL);
 if(started || !continue_frozen || undos || !same_file("game.sta",cont,sizeof cont) || !file_is("game.srm",good) || size_of("game.srm.bad")!=40000){
  fprintf(stderr,"card-restore-over-eio: started %d frozen %d\n",started,continue_frozen);fails++;}
 real_card=false;
 /* the positive control: Continue plays, the guest's card write lands, the room notes the game */
 guest=0;gpu_right=true;setup("continue");answer_back=false;quit_at_card=false;
 launch("sdmc:/roms/game.cue",NULL,"Game");
 if(frames!=3 || hooks!=1 || notes!=1 || sessions!=1 || file_is("game.srm",card_old)){fprintf(stderr,"positive control: the harness did not see the frames\n");fails++;}
 /* Launch reproductions (launch-repro.py, replay-review.c):  the real owner decision refuses after loading (a
  * readable base record of another disc 1 serial, the name this serial would get cut off), the card only as a
  * backup (a load would repair it). Manual, Home Continue, remote and a local replay (replay= in switches.txt, no
  * developer mode): no frame, no card read, repaired or written, no Backups copy, no record written; the local
  * routes and the replay say why */
 for(int mode=0;mode<4;mode++){
  gpu_right=true;guest=0;real_card=true;answer_back=false;quit_at_card=false;dialogs=0;remote=mode==2;dev_refused=false;
  snprintf(name,sizeof name,"refused-%s",mode==0?"manual":mode==1?"home":mode==2?"remote":"replay");setup(name);
  owner_records("# BreadBox: the game these saves belong to\nversion=1\nsize=0\nfirst=SLUS00001\nserial=SLUS00001\ndisc=roms/game.cue\n",
   "# BreadBox: the game these saves belong to\nversion=1\n");
  emu_continue_now=mode==1;clip_replay_session=mode==3;owner_serial="SLUS00002";
  assert(!rename("game.srm","game.srm.bak"));
  launch("sdmc:/roms/game.cue",NULL,"Game");
  if(frames || dialogs!=(mode!=2) || !saveid_unreadable || dev_refused!=(mode==2 || dev_refused) || !access("game.srm",F_OK) ||
     !file_is("game.srm.bak",card_old) || !access("hist",F_OK) || notes || sessions || clip_replay_session ||
     !same_file("game.sta",cont,sizeof cont) || !same_file("config.ini",cfg,36) || !owner_records_kept()){
   fprintf(stderr,"%s: frames %d dialogs %d refused %d card published %d history %d records kept %d\n",name,frames,dialogs,saveid_unreadable,
    !access("game.srm",F_OK),!access("hist",F_OK),owner_records_kept());fails++;
  }
  remote=0;emu_continue_now=false;real_card=false;clip_replay_session=false;owner_serial="SLUS00001";dev_refused=false;
 }
 if(fails)return 1;
 puts("PS1 Back / Close at Continue? and Quit at the card question: zero guest frames (a card-writing and a stalling guest), no APT hook, no session, no room note; card, Continue and config.ini byte-identical; no teardown without the GPU right; Continue plays (positive control); PS1 Start over with SD errors keeps the old spot; a damaged card restored from Backups then Back / Close / Continue / failed Start over (after a Quit at the card question): PASS");
 return 0;
}
#undef PSX3D_COLD
#undef PSX3D_SAVE_DIR
#undef PSX3D_STATE_DIR
#define cards_question real_cards_question
#include "card_question.c"
'''
with tempfile.TemporaryDirectory() as td:
    td = Path(td)
    src = td / 'ps1_back.c'
    src.write_text(code)
    (td / 'library_stub.c').write_text('#include "library.h"\n#include "app_paths.h"\nconst char *owner_dir(void){return PSX3D_SAVE_DIR;}\nint library_count(void){return 0;}\nconst game_t *library_get(int i){(void)i;return 0;}\n')
    (td / 'sd').mkdir()
    # the real owner code, built as it is in the app (no forced host header before its own feature macro)
    owner = subprocess.run(['cc', '-std=gnu11', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-format-truncation',
                            '-fsanitize=address,undefined', '-DSAFEFILE_TEST', '-Itests/app/host', '-Isystems/ps1', '-Iapp/ui',
                            '-Iinclude/breadbox', '-Iplatform/3ds', '-Icore/deps/libretro-common/include', '-c', 'systems/ps1/saveid.c', '-o', str(td / 'saveid.o')], cwd=root)
    if owner.returncode:
        sys.exit('ps1_back: saveid.c did not compile')
    r = subprocess.run(['cc', '-std=gnu11', '-g', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-Wno-format-truncation',
                        '-fsanitize=address,undefined', '-DSAFEFILE_TEST', '-include', 'tests/app/save/host.h', '-Itests/app/save',
                        '-Itests/app/host', '-Isystems/ps1', '-Iapp/ui', '-Iinclude/breadbox', '-Iplatform/3ds', '-Icore/deps/libretro-common/include',
                        str(src), 'systems/ps1/cards.c', 'app/ui/bb_final.c', 'app/ui/safefile.c', 'app/ui/history.c', 'app/services/bb_paths.c',
                        str(td / 'saveid.o'), str(td / 'library_stub.c'),
                        '-Wl,--wrap=stat,--wrap=fopen', '-o', str(td / 'ps1_back')], cwd=root)   # cards.c test: SD error hooks
    if r.returncode:
        sys.exit('ps1_back: the launch section did not compile')
    if subprocess.run([str(td / 'ps1_back'), str(td / 'sd')]).returncode:
        bad.append('PS1 Back ran the game or changed a file')
if bad:
    sys.exit('\n'.join(bad))
print('PS1 Back PASS: run_game leaves before anything plays (source order checked; launch section run on the real card code)')
