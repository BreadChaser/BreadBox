#!/usr/bin/env python3
"""PS1's Continue question: the production states_resume_prompt()
(savestates.c) and continue_prompt() (emu.c) on scripted frames. B, HOME > Close and power-off at the question are
a Back: continue_prompt() answers false (run_game then leaves before anything runs: tests/save_service/ps1_back.py)
and the shell keeps the room as it was. Every other PS1 Continue writer stops at continue_frozen (a Start over
that could not move the old spot), which this checks in their source."""
from pathlib import Path
import re, subprocess, sys, tempfile

root = Path(__file__).resolve().parents[2]


def function(text, name):
    qualifiers = r'(?:(?:static|BB_MENU_(?:TAIL_)?CODE|PSX3D_COLD(?:_FN\(\w+\))?) )*'
    returns = r'(?:(?:bool|void|int) |const char \*)'
    m = re.search(qualifiers + returns + name + r'\([^;{}]*?\)\s*\{', text)
    assert m, name
    i = text.index('{', m.start()) + 1
    depth = 1
    while depth:
        depth += (text[i] == '{') - (text[i] == '}')
        i += 1
    return re.sub(r'BB_MENU_(?:TAIL_)?(?:CODE|CONST) ?', '', text[m.start():i])


states = (root / 'systems/ps1/savestates.c').read_text()
emu = (root / 'systems/ps1/emu.c').read_text()
header = (root / 'include/breadbox/bb_pause.h').read_text()
bad = []
code = r'''
#include <assert.h>
#define bb_loading_pause(p) ((void)0)
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "ui_words.h"
typedef uint32_t u32;typedef uint16_t u16;
#define PSX3D_COLD_FN(x)
#define BB_MENU_CODE
enum {KEY_A=1,KEY_B=2,KEY_X=4,KEY_Y=8,SFX_SELECT,SFX_MOVE,SFX_BACK,TW=8,TH=8,STATE_AUTO=10,NO_SLOT=-1};
''' + re.search(r'enum \{ BB_CONTINUE_ASK[^;]*;\n#define BB_CONTINUE_BUTTONS[^\n]*\n', header)[0] + \
    re.search(r'enum \{ RESUME_NONE[^;]*;', (root / 'systems/ps1/savestates.h').read_text())[0] + r'''
enum {STATES_PAGE_RING=2};
typedef struct {int unused;} C3D_Tex;typedef struct {u32 saved;} thm_hdr_t;typedef struct {char path[8];} hist_entry_t;
typedef struct {int page;hist_entry_t entry;} states_pick_t;
typedef struct {u32 key;const char *label;int icon;bool on;} ui_button_t;
static const ui_button_t bb_continue_bar[4];
static const char *script;static unsigned frame;static bool confirm_yes;
static bool went_back,decline_fails,shown_failed,older_available,older_load,load_fails,shown_note;
static int older_cards,prompts;static int declined,loaded;static char game_title[8]="game";
static bool aptMainLoop(void){return script[frame]!='C';}
static bool gpu_right=true;
static bool gspHasGpuRight(void){return gpu_right;}
static void dev_tick_keys(void){}
static void input_poll(void){}
static u32 input_keys_down(void){char c=script[frame++];return c=='A'?KEY_A:c=='B'?KEY_B:c=='X'?KEY_X:c=='Y'?KEY_Y:0;}
static int ps1_older(const char *p,states_pick_t *pick){(void)p;(void)pick;return older_available;}
static bool point_unseen,continue_frozen;
static bool state_at_resume(const char *p,int s,u32 *saved)
{(void)p;(void)s;*saved=1;return continue_frozen=!point_unseen;}
static bool thumb_read(const char *p,int s,u16 *px,thm_hdr_t *h,bool k){(void)p;(void)s;(void)px;(void)h;(void)k;return false;}
static bool make_tex(C3D_Tex *t,const u16 *px){(void)t;(void)px;return false;}
static void C3D_TexDelete(C3D_Tex *t){(void)t;}
static u32 ui_bar_input(const ui_button_t *b,int n,u32 k){(void)b;(void)n;return k;}
static u32 states_bar_touch(const ui_button_t *b,int n,bool r15,bool empty,int nrows,int *sel,u32 k){(void)r15;(void)empty;(void)nrows;(void)sel;return ui_bar_input(b,n,k);}
static u32 ui_swap_keys(u32 k,u32 m){(void)m;return k;}
static void ui_swap_enter(void){}
static void ui_question_open(void){ui_swap_enter();}
static u32 ui_question_swap_keys(u32 k,u32 m){return ui_swap_keys(k,m);}
static bool bb_save_continue_aside(void);
static bool ui_question_aside(void){if(bb_save_continue_aside())return true;ui_question_open();return false;}
#include "page_turn.h"
static bool ui_question_turn_pending(unsigned r){return ui_page_turn_pending(r);}
static void ui_pause_frame(void){}
static void ui_begin(void){}
static void resume_top(void *p){(void)p;}
static void resume_bottom(void *p);
static void video_present_vsync(bool b,void (*t)(void*),void (*d)(void*),void *p){(void)b;(void)t;d(p);}
static void sfx_play(int s){(void)s;}
static void sfx_now(int s){(void)s;}
static void sfx_flush(void){}__attribute__((unused)) static void sfx_new_frame(void){}__attribute__((unused)) static void sfx_page_turn(void){}
static bool ui_confirm_action(const char *a,const char *b,const char *c,bool d){(void)a;(void)b;(void)c;(void)d;return confirm_yes;}
static bool ui_confirm_destructive_action(const char *a,const char *b,const char *c,bool d){return ui_confirm_action(a,b,c,d);}
static bool older_partial;
static bool state_load_impl(const char *p,int s,const void *expected,void *undo,void *context,bool *kept,
                           bool playing,bool *partly)
{
 (void)p;(void)s;(void)expected;(void)undo;(void)context;(void)kept;(void)playing;
 *partly=older_partial;
 if(older_load)loaded++;
 return older_load;
}
static bool reset_partial;
static const char bb_continue_over_failed[]=UI_CONTINUE_OVER_FAILED;
static const char *ps1_bios_continue_note(void){return "Start over to use your BIOS choice.";}
static bool continue_loaded(bool playing){loaded++;reset_partial=playing;if(load_fails)return false;continue_frozen=false;return true;}
static void osd(const char *f,...){(void)f;}
static void log_printf(const char *f,...){(void)f;}
static bool unseen_after_fail;
static bool continue_declined(void){declined++;continue_frozen=decline_fails;bool ok=!decline_fails;point_unseen=!ok && unseen_after_fail;decline_fails=false;return ok;}
static bool bb_save_continue_aside(void){return continue_declined();}
static int states_run(bool s,const char *p,const char *t,int *slot,states_pick_t *pick)
{
 (void)s;(void)p;(void)t;(void)slot;
 assert(pick->page == STATES_PAGE_RING && ui_page_turn_pending(PAGE_OLDER_OPEN));
 older_cards++;
 page_turn_host_frame(&older_cards);
 return older_load || older_partial ? STATES_PAGE_RING : -1;
}

static void bb_continue_went_back(void){went_back=true;}
''' + re.search(r'typedef struct \{ C3D_Tex tex;[^}]*\} resume_t;', states)[0] + r'''
static void resume_bottom(void *p){const resume_t *r=p;prompts++;shown_failed|=r->note && !strcmp(r->note,UI_CONTINUE_OVER_FAILED);shown_note|=r->note!=NULL;}
''' + function(re.search(r'int bb_continue_input\(u32 keys,bool older\)\n\{.*?\n\}', (root / 'app/ui/bb_pause.c').read_text(), re.S)[0], 'bb_continue_input') \
    + '\n' + function(states, 'states_resume_prompt') + '\n' \
    + re.search(r'enum \{ CONTINUE_BACK[^;]*;', emu)[0] + '\n' \
    + function(emu, 'continue_note') + '\n' + function(emu, 'continue_question') + r'''
static int run(const char *keys,bool yes)
{
 script=keys;frame=0;confirm_yes=yes;went_back=shown_failed=shown_note=continue_frozen=false;declined=loaded=older_cards=0;
 page_turn_host=(page_turn_host_t){0};
 return continue_question("prefix",false);
}
int main(void)
{
 static const char *const back[]={"B","..B","C","..C","XB"};   /* B, Close (power-off is aptMainLoop false too), X then No then B */
 for(unsigned i=0;i<5;i++)assert(!run(back[i],false) && went_back && !declined && !loaded);
 assert(run(".A",false) == CONTINUE_PLAY && shown_note && !went_back && loaded==1 && !reset_partial);
 load_fails=true;assert(run(".A",false) == CONTINUE_FAILED && loaded==1 && continue_frozen);load_fails=false;
 assert(run("AC",false) == CONTINUE_BACK && !loaded && went_back);
 gpu_right=false;assert(run(".A",false) == CONTINUE_BACK && !loaded && went_back);gpu_right=true;
 script="A";frame=0;
 assert(continue_question("prefix",true) == CONTINUE_PLAY && reset_partial);
 assert(run("X",true) && !went_back && declined==1 && !loaded && !shown_failed);
 /* Start over that could not move the old spot: the question stays up and says so; nothing starts over */
 decline_fails=true;assert(!run("X.B",true) && went_back && declined==1 && !loaded && shown_failed);
 decline_fails=true;assert(!run("X..C",true) && went_back && declined==1 && shown_failed);
 decline_fails=true;assert(run("X.A",true) && declined==1 && loaded==1 && shown_failed && !continue_frozen);   /* A: plays on, unfrozen */
 decline_fails=true;assert(run("X.X",true) && !went_back && declined==2 && !loaded && shown_failed);   /* a second try that works */
 decline_fails=unseen_after_fail=true;assert(!run("X",true) && went_back && declined==1 && !loaded);   /* no point to show: back */
 unseen_after_fail=point_unseen=false;
 older_available=older_load=true;
 assert(run(".Y.",false) && older_cards==1 && loaded==1 && continue_frozen && page_turn_host.started[0]==2);
 older_load=false;
 assert(!run(".Y.B.",false) && older_cards==1 && !loaded && went_back);
 assert(page_turn_host.started[0]==2 && page_turn_host.started[1]==1);
 older_partial=true;
 assert(run(".Y.",false) == CONTINUE_FAILED && !loaded);
 puts("PS1 Continue question: B and Close answer leave (nothing runs); A loads the point; X starts over; a failed Start over keeps the question up with the failure words: PASS");
 return 0;
}
'''
with tempfile.TemporaryDirectory() as td:
    src = Path(td) / 'ps1.c'
    src.write_text(code)
    subprocess.run(['cc', '-std=gnu11', '-Wall', '-Wextra', '-Werror', '-Wno-unused-function', '-fsanitize=address,undefined', '-I'+str(root/'include/breadbox'), str(src), '-o', str(Path(td) / 'ps1')], check=True)
    if subprocess.run([str(Path(td) / 'ps1')]).returncode:
        bad.append('the PS1 Continue question answers wrongly')
# every PS1 Continue writer stops at continue_frozen (sleep, HOME, timer/pause auto-save, the end's)
for name in ('sleep_save', 'home_save_take', 'autosave_start', 'save_put'):
    if 'continue_frozen' not in function(emu, name):
        bad.append(f'{name}() writes the Continue point without checking continue_frozen')
if not re.search(r'!continue_frozen\)\s*\n\s*log_printf\("auto-save: %s\\n", state_save_auto_later\(\)', emu):
    bad.append('the end of a PS1 game makes its Continue point without checking continue_frozen')
restore = function(emu, 'state_load_impl')
if not 0 < restore.index('if (!playing) return ok;') < min(restore.index(effect) for effect in
        ('retro_reset()', 'rewind_reset()', 'emu_osd_alert(', 'osd(msg')):
    bad.append('a pre-play restore must return before the in-play reset and notice')
if bad:
    sys.exit('\n'.join(bad))
print('PS1 Continue question PASS: B / Close answer leave; A loads; X starts over (a failed one asks again); every other Continue writer checks continue_frozen')
