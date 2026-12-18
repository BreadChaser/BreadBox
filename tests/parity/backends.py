"""Execute gpSP's actual parser/processor with RAM devices and the feature list controller."""
from pathlib import Path
SPLIT_HEADERS=['app_paths.h', 'cold_code.h', 'app_log.h', 'app_config.h', 'settings_ui.h', 'last_picture.h', 'bb_platform.h', 'core_options.h', 'platform_video.h', 'core_hooks.h', 'dev_switches.h', 'pmu.h', 'csnd_out.h', 'rewind.h', 'gamecfg.h', 'cheat_codes.h', 'dsp_firmware.h', 'memory_cards.h', 'emu.h', 'saveid.h', 'savestates.h', 'stereo.h', 'audio.h', 'app_input.h', 'presets.h', 'ui_list.h', 'ui_pause.h', 'ui.h', 'library.h', 'covers.h', 'uisound.h', 'libui.h', 'share_about.h', 'play_together.h', 'playlog.h', 'hand_styles.h', 'home.h', 'games_dir.h', 'browser.h', 'app_main.h']
import re,subprocess,tempfile
r=Path(__file__).resolve().parents[2]
s=(r/'gba-core/cheats.c').read_text().replace('#include "common.h"',r'''
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <assert.h>
typedef uint8_t u8;typedef uint16_t u16;typedef int16_t s16;typedef uint32_t u32;
#include "cheats.h"
static uint8_t ram[256];
static u16 read_memory16(u32 a){return ram[a&255]|ram[(a+1)&255]<<8;}
static u32 read_memory32(u32 a){return read_memory16(a)|((u32)read_memory16(a+2)<<16);}
static void write_memory8(u32 a,u8 v){ram[a&255]=v;}
static void write_memory16(u32 a,u16 v){ram[a&255]=v;ram[(a+1)&255]=v>>8;}
static void write_memory32(u32 a,u32 v){write_memory16(a,v);write_memory16(a+2,v>>16);}
#define REG_P1 0
static u16 p1_reg;   /* REG_P1: a 1 bit is a button NOT pressed */
static u16 read_ioreg(unsigned a){(void)a;return p1_reg;}
''')
VEC=[l.split('\t')[1] for l in (r/'tests/cheatdb/gba_code_vectors.txt').read_text().split('\n') if l.startswith('ok\t')]
s+='static const char *const ok_codes[]={'+','.join('"%s"'%v for v in VEC)+'};\n'
s+=r'''
int main(void){
 cheat_clear();assert(cheat_parse(0,"32000010 0063")==CheatNoError);
 process_cheats();assert(ram[16]==99);
 cheat_disable(0);ram[16]=1;process_cheats();assert(ram[16]==1);
 assert(cheat_parse(0,"82000010 1234")==CheatNoError);process_cheats();assert(read_memory16(16)==0x1234);
 cheat_clear();ram[16]=3;process_cheats();assert(ram[16]==3);
 assert(cheat_parse(20,"32000010 0063")==CheatErrorTooMany);
 assert(cheat_parse(0,"92000010 0063")==CheatErrorEncrypted);
 /* The code forms the bundled GBA list ships (tools/cheats/pack.py): several "XXXXXXXX YYYY" words joined by '+' */
 cheat_clear();ram[16]=ram[17]=ram[18]=0;
 assert(cheat_parse(0,"82000010 1234+32000012 0063")==CheatNoError);process_cheats();assert(read_memory16(16)==0x1234 && ram[18]==99);
 cheat_clear();ram[16]=0x0f;ram[17]=0;assert(cheat_parse(0,"20000010 00F0")==CheatNoError);process_cheats();assert(ram[16]==0xff);   /* OR */
 cheat_clear();ram[16]=0xff;ram[17]=0;assert(cheat_parse(0,"60000010 0F0F")==CheatNoError);process_cheats();assert(ram[16]==0x0f);   /* AND */
 cheat_clear();ram[16]=1;ram[17]=0;assert(cheat_parse(0,"E0000010 0004")==CheatNoError);process_cheats();assert(read_memory16(16)==5);   /* add */
 cheat_clear();ram[16]=5;ram[17]=0;ram[18]=0;assert(cheat_parse(0,"70000010 0005+32000012 0063")==CheatNoError);   /* if equal, run next */
 process_cheats();assert(ram[18]==99);ram[16]=6;ram[18]=0;process_cheats();assert(ram[18]==0);
 cheat_clear();ram[16]=5;ram[17]=0;ram[18]=0;assert(cheat_parse(0,"A0000010 0005+32000012 0063")==CheatNoError);   /* if not equal */
 process_cheats();assert(ram[18]==0);ram[16]=6;process_cheats();assert(ram[18]==99);
 cheat_clear();ram[18]=0;assert(cheat_parse(0,"D0000020 0004+32000012 0063")==CheatNoError);   /* pad check: one button (Select, 0x004) */
 p1_reg=0x3ff;process_cheats();assert(ram[18]==0);                       /* nothing pressed: the next code is skipped */
 p1_reg=0x3ff^0x008;process_cheats();assert(ram[18]==0);                  /* another button */
 p1_reg=0x3ff^0x004;process_cheats();assert(ram[18]==99);                 /* the button */
 p1_reg=0;ram[18]=0;process_cheats();assert(ram[18]==99);                 /* everything pressed includes it */
 p1_reg=0x3ff;
 /* the master hook (1...): installed once, ROM address of the code */
 cheat_clear();assert(cheat_master_hook==0xffffffff);assert(cheat_parse(0,"1A083DBC D816")==CheatNoError);assert(cheat_master_hook==0x08083DBC);
 cheat_clear();assert(cheat_master_hook==0xffffffff);
 /* slide (4...): value, address step and value step from the next word */
 cheat_clear();memset(ram,0,sizeof ram);assert(cheat_parse(0,"40000020 0001+00030002 0004")==CheatNoError);process_cheats();   /* count 2 (low half), value step 3 (high half), address step 4 */
 assert(read_memory16(0x20)==1 && read_memory16(0x24)==1+3 && read_memory16(0x28)==0);
 /* super code (5...): value*2 bytes copied from the words that follow */
 cheat_clear();memset(ram,0,sizeof ram);assert(cheat_parse(0,"50000030 0003+11223344 5566")==CheatNoError);process_cheats();
 assert(ram[0x30]==0x11 && ram[0x31]==0x22 && ram[0x32]==0x33 && ram[0x33]==0x44 && ram[0x34]==0x55 && ram[0x35]==0x66 && ram[0x36]==0);
 /* compares: greater/less/and */
 cheat_clear();ram[16]=5;ram[17]=0;ram[18]=0;assert(cheat_parse(0,"B0000010 0006+32000012 0063")==CheatNoError);process_cheats();assert(ram[18]==0);   /* skip the next code if mem <= value (5 <= 6) */
 cheat_clear();ram[18]=0;assert(cheat_parse(0,"B0000010 0004+32000012 0063")==CheatNoError);process_cheats();assert(ram[18]==99);
 cheat_clear();ram[18]=0;assert(cheat_parse(0,"C0000010 0004+32000012 0063")==CheatNoError);process_cheats();assert(ram[18]==0);   /* skip if mem >= value (5 >= 4) */
 cheat_clear();ram[18]=0;assert(cheat_parse(0,"F0000010 0001+32000012 0063")==CheatNoError);process_cheats();assert(ram[18]==99);   /* mem & 1 != 0: run next */
 assert(cheat_parse(1,"D8BAE4D9 4864DCE5")==CheatErrorNotSupported);   /* 8+8 digits: refused, not mis-read */
 /* every code the app calls valid is one the core takes whole (the validator is a port of cheat_parse: tests/cheatdb/gba_code_vectors.txt) */
 for(unsigned k=0;k<sizeof(ok_codes)/sizeof(*ok_codes);k++){cheat_clear();assert(cheat_parse(0,ok_codes[k])==CheatNoError);}
 /* what the validator refuses for framing, the core does not take either (it would show On and do nothing) */
 cheat_clear();assert(cheat_parse(0," 32000012 0063")!=CheatNoError);
 cheat_clear();assert(cheat_parse(0,"32000012   0063")!=CheatNoError);
 puts("gpSP real CodeBreaker parser + RAM writes, disable/reset, invalid indices/encrypted codes PASS");
}
'''
with tempfile.TemporaryDirectory() as td:
 p=Path(td);(p/'check.c').write_text(s)
 subprocess.run(['cc','-std=gnu11','-g','-fsanitize=address,undefined','-I'+str(r/'gba-core'),str(p/'check.c'),'-o',str(p/'check')],check=True)
 subprocess.run([str(p/'check')],check=True)
# Run the production shared list controller with deterministic key events.
s=(r/'app/ui/bb_feature_ui.c').read_text()
s=s[s.index('static bool run_pages(bool game);'):s.index('bool bb_controls_ui(')]
prefix=r'''
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include "bb_controls.h"
#include "bb_system.h"
#include "ui_words.h"
#include "page_turn.h"
#include <sys/stat.h>
typedef uint32_t u32;typedef struct {bool init;} flist_t;
#define KEY_B 1
#define KEY_X 2
#define KEY_A 4
#define KEY_LEFT 8
#define KEY_RIGHT 16
#define KEY_L 32
#define KEY_R 64
#define UI_LIST_ROWS 8
#define UI_CARD_ROWS 8
static flist_t feature_list;static int feature_row;
static bb_controls *controls;static const bb_cheat_ops *cheat_ops;
static const char *feature_notice;typedef struct {const char *label;int icon;} ui_button_t;static ui_button_t feature_bar[3];static bool feature_game;enum {UI_ICON_CHANGE=1,UI_ICON_TOGGLE,UI_ICON_RESET,UI_ICON_PLUS};
static unsigned cursor,toggles,adds,draws,card_updates,list_updates;static u32 events[8];
static bool room;static bool bb_text_open(void){return true;}static void bb_text_close(void){}static const char *bb_text(const char *k){(void)k;return NULL;}
static bool aptMainLoop(void){return cursor<8;}
static bool dev_tick(bool b){(void)b;return false;}
static int dev_ui_pending(void){return 0;}
static void input_poll(void){}
static u32 input_keys_down(void){return events[cursor++];}
static u32 ui_bar_input(ui_button_t *b,int n,u32 k){(void)b;(void)n;return k;}
static u32 ui_list_input(flist_t *f,int n,int *row,u32 k,bool b){(void)f;(void)row;(void)b;return n?k:k&~KEY_A;}
static u32 ui_list_input_wrap(flist_t *f,int n,int *row,u32 k,bool b){return ui_list_input(f,n,row,k,b);}
static u32 ui_card_input(flist_t *f,int n,int *r,u32 k){return ui_list_input(f,n,r,k,false);}
static void ui_swap_enter(void){}
static u32 ui_swap_keys(u32 keys,u32 mask);
__attribute__((unused)) static void ui_question_open(void){ui_swap_enter();}
__attribute__((unused)) static u32 ui_question_swap_keys(u32 k,u32 m){return ui_swap_keys(k,m);}
__attribute__((unused)) static bool ui_question_aside(void){return true;}
static u32 ui_header_back(u32 k){return k;}
static bool gspHasGpuRight(void){return true;}
static bool aptShouldClose(void){return false;}
#include "settings_turn.h"
static bool theme_is_room(void){return room;}
static void ui_card_update(flist_t *f,int row,int n){(void)f;(void)row;(void)n;card_updates++;}
static void flist_update(flist_t *f,int row,int n,int count){(void)f;(void)row;(void)n;(void)count;list_updates++;}
static void music_update(void){}
static u32 ui_swap_keys(u32 keys,u32 mask){(void)mask;return keys;}
#define UI_SWAP_MENU 0u
enum {SFX_SELECT,SFX_VALUE,SFX_TOGGLE,SFX_ERROR,SFX_MOVE};static void sfx_play(int e){(void)e;}
static void ui_begin(void){}
static void feature_top(void *p){(void)p;}
static void feature_bottom(void *p){(void)p;}
static void video_present_vsync(bool b,void(*top)(void*),void(*bottom)(void*),void *p){(void)b;(void)top;(void)bottom;(void)p;draws++;}
static int long_n;static int count(void){return long_n?long_n:adds?1:0;}
static const char *toggle(int i){assert(i==0);toggles++;return NULL;}
static const char *add(void){adds++;return "Added";}
'''
s=prefix+s+r'''
int main(void){
 static const bb_cheat_ops ops={.count=count,.toggle=toggle,.add=add};cheat_ops=&ops;
 room=true;events[0]=KEY_A;events[1]=KEY_A;events[2]=KEY_B;
 assert(!run(true));assert(adds==1 && toggles==1 && draws==2 && cursor==3 && card_updates==2 && !list_updates);
 room=false; long_n=100;feature_row=0;cursor=0;events[0]=KEY_R;events[1]=KEY_R;events[2]=KEY_L;events[3]=KEY_B;
 assert(!run(true) && feature_row==10);   /* L / R jump a tenth of a long list */
}
'''
with tempfile.TemporaryDirectory() as td:
 p=Path(td);(p/'check.c').write_text(s)
 subprocess.run(['cc','-std=gnu11','-fsanitize=address,undefined','-I'+str(r/'app/ui'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'platform/3ds'),str(p/'check.c'),str(r/'app/ui/bb_profile.c'),str(r/'app/services/bb_paths.c'),str(r/'app/ui/bb_controls.c'),str(r/'app/ui/config_scope.c'),str(r/'app/ui/safefile.c'),'-I'+str(r/'core/deps/libretro-common/include'),'-o',str(p/'check')],check=True)
 subprocess.run([str(p/'check')],cwd=td,check=True)
print('Shared cheat UI controller: empty list, add, toggle, Back, long-list jumps PASS')
# PS1 compatibility: user files remain authoritative; .on/.txt stay readable by old builds.
s=(r/'systems/ps1/cheats.c').read_text()

s=s[:s.index("static const char *manager_value")].replace('#include "bb_pause.h"', "")
s=re.sub(r'(#include "(?:%s)"\n)+' % '|'.join(re.escape(h) for h in SPLIT_HEADERS), '@HOST_HEADERS@\n', s, count=1)
s=re.sub(r'#include "(?:%s)"\n' % '|'.join(re.escape(h) for h in SPLIT_HEADERS), '', s)
s=s.replace('@HOST_HEADERS@',r'''
#define BB_MENU_CODE
#define BB_MENU_OBJECT
#define BB_MENU_TEXT_STRINGS
#include <stdint.h>
#include <stdbool.h>
#include <stdarg.h>
#include <stdio.h>
#include <unistd.h>
#include <assert.h>
#include <libretro.h>
#define PATH_LEN 512
#include "bb_paths.h"
#define PSX3D_DIR BBP_ROOT
#ifndef LEGACY_DIR
#define LEGACY_DIR BBP_CHEATS_DIR
#endif
typedef int SwkbdState;
#define SWKBD_TYPE_QWERTY 0
#define SWKBD_MULTILINE 0
#define SWKBD_BUTTON_CONFIRM 1
static unsigned keyboard;
bool aptMainLoop(void){return true;}
bool aptShouldClose(void){return false;}
bool gspHasGpuRight(void){return true;}
static void swkbdInit(SwkbdState *s,int a,int b,int c){(void)s;(void)a;(void)b;(void)c;}
static void swkbdSetHintText(SwkbdState *s,const char *t){(void)s;(void)t;}
static void swkbdSetFeatures(SwkbdState *s,int f){(void)s;(void)f;}
static int swkbdInputText(SwkbdState *s,char *out,size_t n){(void)s;snprintf(out,n,"%s",keyboard++%2?"80000020 0007":"Added");return 1;}
void cheats_toggle(int);
static unsigned applied;
static unsigned char memory[0x200000];
char CdromId[10]="SLUS12345";uint32_t CdromExeHash;
void (*psx3d_widescreen_hook)(void),(*psx3d_widescreen_state_hook)(void);
void *retro_get_memory_data(unsigned id){(void)id;return memory;}
void retro_cheat_reset(void){applied=0;}
static char first_applied[32];
void retro_cheat_set(unsigned i,bool on,const char *code){assert(i==applied++ && on && code[0]);if(!i)snprintf(first_applied,sizeof(first_applied),"%s",code);}
static void log_printf(const char *fmt,...){(void)fmt;}
static void config_ws_sync(void){}
void psx3d_patch_clear(uint32_t a,unsigned n){(void)a;(void)n;}
typedef struct {int widescreen;} caps;
static caps game_capabilities(void){return (caps){0};}
''')
s+=r'''
bool ws_load(const char *a,const char *b,uint32_t c,int d){(void)a;(void)b;(void)c;(void)d;return false;}
void ws_unload(void){}
void ws_state_loaded(void){}
bool ws_enable(bool b){return b;}
bool ws_available(void){return false;}
void ws_frame(void){}
static bool sw_wsbundle;
static long fail_at=-1,allocs;
static size_t heap_now,heap_peak;
typedef struct {size_t size,pad;} hdr;
void *__real_malloc(size_t),*__real_calloc(size_t,size_t),*__real_realloc(void *,size_t);
void __real_free(void *);
static int fails(void){return fail_at>=0 && allocs++==fail_at;}
static void *counted(void *raw,size_t n){if(!raw)return NULL;((hdr *)raw)->size=n;heap_now+=n;if(heap_now>heap_peak)heap_peak=heap_now;return (hdr *)raw+1;}
void *__wrap_malloc(size_t n){return fails()?NULL:counted(__real_malloc(n+sizeof(hdr)),n);}
void *__wrap_calloc(size_t a,size_t b){void *p=fails()?NULL:__real_calloc(1,a*b+sizeof(hdr));return counted(p,a*b);}
void __wrap_free(void *p){if(!p)return;hdr *h=(hdr *)p-1;heap_now-=h->size;__real_free(h);}
void *__wrap_realloc(void *p,size_t n){if(!p)return __wrap_malloc(n);hdr *h=(hdr *)p-1;if(fails())return NULL;size_t old=h->size;hdr *g=__real_realloc(h,n+sizeof(hdr));if(!g)return NULL;heap_now=heap_now-old+n;g->size=n;if(heap_now>heap_peak)heap_peak=heap_now;return g+1;}
char *__wrap_strdup(const char *s){size_t n=strlen(s)+1;char *p=__wrap_malloc(n);return p?memcpy(p,s,n):NULL;}
static size_t rchar_now(void){FILE *f=fopen("/proc/self/io","r");char l[128];size_t v=0;while(f && fgets(l,sizeof(l),f))if(sscanf(l,"rchar: %zu",&v)==1)break;if(f)fclose(f);return v;}
int main(void){
 mkdir("sdmc:",0700);mkdir("sdmc:/3ds",0700);mkdir(PSX3D_DIR,0700);mkdir(LEGACY_DIR,0700);
 mkdir("romfs:",0700);mkdir("romfs:/cheats",0700);
 // a cheat file far bigger than any real one (256 MiB hung the start) is skipped unread
 {FILE *big=fopen(LEGACY_DIR "/Big.cht","w");assert(big);fputs("cheat0_desc = \"x\"\ncheat0_code = \"80000010 0001\"\n",big);fclose(big);assert(!truncate(LEGACY_DIR "/Big.cht",8<<20));
  size_t before=rchar_now();cheats_load("Big");assert(cheats_count()==0 && rchar_now()-before<64*1024);cheats_unload();}
 FILE *f=fopen(LEGACY_DIR "/Test.cht","w");assert(f);
 fputs("cheat0_desc = \"Health\"\ncheat0_code = \"80000010 0063\"\n",f);fclose(f);
 f=fopen(LEGACY_DIR "/Test.on","w");assert(f);fputs("Health\n",f);fclose(f);
 cheats_load("Test");cheats_enter();assert(cheats_count()==2 && cheats_on(0) && applied==1);   /* its own and the bundled Health */
 cheats_toggle(0);assert(!cheats_on(0) && !applied);
 // A downgrade reads only this file: Off must be visible immediately.
 f=fopen(LEGACY_DIR "/Test.on","r");assert(f);assert(fgetc(f)==EOF);fclose(f);
 cheats_load("Test");cheats_enter();assert(cheats_count()==2 && !cheats_on(0) && !applied);
 cheats_toggle(0);cheats_load("Test");cheats_enter();assert(cheats_on(0) && applied==1);
 assert(!strcmp(cheats[0].code,"80000010 0063"));
 struct stat st;assert(stat(LEGACY_DIR "/ps1",&st)); // no merged database snapshot
 CdromId[0]=0;CdromExeHash=0;cheats_disc_changed();cheats_load("Test");cheats_enter();assert(cheats_on(0));
 f=fopen(LEGACY_DIR "/Test.on","r");assert(f);char flags[512];assert(fgets(flags,sizeof(flags),f) && !strcmp(flags,"Health\n"));fclose(f);
 // User edits must remain authoritative after a successful toggle.
 f=fopen(LEGACY_DIR "/Test.cht","w");assert(f);fputs("cheat0_desc = \"Health\"\ncheat0_code = \"80000010 0008\"\ncheat0_enable = true\ncheat1_desc = \"New\"\ncheat1_code = \"80000011 0009\"\ncheat1_enable = true\n",f);fclose(f);
 cheats_load("Test");cheats_enter();assert(cheats_count()==3 && !strcmp(cheats[0].code,"80000010 0008") && !cheats_on(0) && !cheats_on(1));   /* an edited code is another cheat: off */
 assert(cheats_add_dialog());cheats_load("Test");cheats_enter();assert(cheats_count()==4);int added=-1;for(int i=0;i<cheats_count();i++)if(!strcmp(cheats_desc(i),"Added"))added=i;assert(added>=0 && cheats_on(added));
 f=fopen(LEGACY_DIR "/Test.txt","r");assert(f);char text[2048];size_t len=fread(text,1,sizeof(text)-1,f);text[len]=0;fclose(f);assert(strstr(text,"Added") && strstr(text,"80000020 0007"));
 cheats_unload();unlink(LEGACY_DIR "/Test.on");unlink(LEGACY_DIR "/Test.codes");cheats_load("Test");
 for(int i=0;i<cheats_count();i++)assert(!cheats_on(i));
 // a state file or a list too big to read is never written over (toggle, add)
 {FILE *dbig=fopen(LEGACY_DIR "/Bigon.cht","w");assert(dbig);fputs("cheat0_desc = \"Health\"\ncheat0_code = \"80000010 0001\"\n",dbig);fclose(dbig);
  FILE *bon=fopen(LEGACY_DIR "/Bigon.on","w");assert(bon);fputs("Health\n",bon);fclose(bon);assert(!truncate(LEGACY_DIR "/Bigon.on",3<<20));
  cheats_load("Bigon");cheats_enter();assert(cheats_count()==1 && !cheats_on(0));
  cheats_toggle(0);cheats_toggle(0);assert(!cheats_on(0));
  struct stat bst;assert(!stat(LEGACY_DIR "/Bigon.on",&bst) && bst.st_size==3<<20 && stat(LEGACY_DIR "/Bigon.on.bak",&bst));
  cheats_unload();
  cheats_load("Test");FILE *btx=fopen(LEGACY_DIR "/Test.txt","w");assert(btx);fputs("Old\n80000010 0001\n",btx);fclose(btx);assert(!truncate(LEGACY_DIR "/Test.txt",3<<20));
  const char *added=cheats_add_dialog();assert(added && !strcmp(added,"Could not save the code"));
  assert(!stat(LEGACY_DIR "/Test.txt",&bst) && bst.st_size==3<<20);}
 // a readable .codes does not hide an oversized .on: both are rewritten by a save, neither may be written over
 {FILE *c3=fopen(LEGACY_DIR "/Both.cht","w");assert(c3);fputs("cheat0_desc = \"Health\"\ncheat0_code = \"80000010 0001\"\n",c3);fclose(c3);
  c3=fopen(LEGACY_DIR "/Both.codes","w");assert(c3);fputs("0000000000000001\n",c3);fclose(c3);
  c3=fopen(LEGACY_DIR "/Both.on","w");assert(c3);fputs("Health\n",c3);fclose(c3);assert(!truncate(LEGACY_DIR "/Both.on",3<<20));
  cheats_load("Both");cheats_enter();assert(cheats_count()==1 && !cheats_on(0));cheats_toggle(0);assert(!cheats_on(0));
  struct stat bs;assert(!stat(LEGACY_DIR "/Both.on",&bs) && bs.st_size==3<<20);cheats_unload();}
 // what the cheats on wrote over: kept across "Add code", forgotten when a state puts other RAM in place
 {FILE *c4=fopen(LEGACY_DIR "/Undo.cht","w");assert(c4);fputs("cheat0_desc = \"Poke\"\ncheat0_code = \"80000010 0001\"\n",c4);fclose(c4);
  cheats_load("Undo");cheats_enter();memory[0x10]=0x11;memory[0x11]=0;
  cheats_toggle(0);assert(cheats_on(0));memory[0x10]=1;memory[0x11]=0;   /* the core's frame wrote the value */
  assert(cheats_add_dialog());   /* reloads the lists: what was on keeps what it wrote over */
  int poke=-1;for(int i=0;i<cheats_count();i++)if(!strcmp(cheats_desc(i),"Poke"))poke=i;assert(poke>=0 && cheats_on(poke));
  cheats_toggle(poke);assert(!cheats_on(poke) && memory[0x10]==0x11 && memory[0x11]==0);   /* put back */
  cheats_toggle(poke);memory[0x10]=1;memory[0x11]=0;psx3d_widescreen_state_hook();   /* a state loaded: other RAM, other bytes */
  cheats_toggle(poke);assert(!cheats_on(poke) && memory[0x10]==1);   /* not put back over the new state */
  cheats_unload();}
 // a reset or a disc swap puts the game back to its start: what the cheats wrote over is not put back into the new game
 for(int how=0;how<2;how++){
  FILE *c6=fopen(LEGACY_DIR "/Reset.cht","w");assert(c6);fputs("cheat0_desc = \"Poke\"\ncheat0_code = \"80000010 0001\"\n",c6);fclose(c6);
  cheats_load("Reset");cheats_enter();memory[0x10]=0x11;memory[0x11]=0;cheats_toggle(0);assert(cheats_on(0));memory[0x10]=1;memory[0x11]=0;
  if(how)cheats_disc_changed();else cheats_game_reset();
  cheats_toggle(0);assert(!cheats_on(0) && memory[0x10]==1);cheats_unload();}
 // a switch file that reads with an error (a folder where it should be) is never saved over
 {FILE *c7=fopen(LEGACY_DIR "/Dir.cht","w");assert(c7);fputs("cheat0_desc = \"Poke\"\ncheat0_code = \"80000010 0001\"\n",c7);fclose(c7);
  mkdir(LEGACY_DIR "/Dir.codes",0700);cheats_load("Dir");cheats_enter();cheats_toggle(0);
  struct stat ds;assert(!stat(LEGACY_DIR "/Dir.codes",&ds) && S_ISDIR(ds.st_mode) && !cheats_on(0));cheats_unload();}
 // out of memory while the list is applied: what is on stays on and nothing is put back
 for(long k=0;k<12;k++){
  FILE *c8=fopen(LEGACY_DIR "/Apply.cht","w");assert(c8);fputs("cheat0_desc = \"A\"\ncheat0_code = \"80000010 0001\"\ncheat1_desc = \"B\"\ncheat1_code = \"80000020 0002\"\n",c8);fclose(c8);
  unlink(LEGACY_DIR "/Apply.codes");unlink(LEGACY_DIR "/Apply.on");
  cheats_load("Apply");cheats_enter();memory[0x10]=0x11;memory[0x11]=0;cheats_toggle(0);assert(cheats_on(0));memory[0x10]=1;memory[0x11]=0;
  allocs=0;fail_at=k;cheats_toggle(1);fail_at=-1;
  assert(cheats_on(0) && applied>=1 && memory[0x10]==1);cheats_unload();}
 // out of memory copying the game's name: no cheats at all, and nothing is written under an empty name
 for(long k=0;k<40;k++){allocs=0;fail_at=k;cheats_load("Test");cheats_enter();fail_at=-1;if(cheats_count()>0)cheats_toggle(0);cheats_unload();}
 {struct stat ns;assert(stat(LEGACY_DIR "/.codes",&ns)!=0 && stat(LEGACY_DIR "/.on",&ns)!=0 && stat("/.codes",&ns)!=0);}
 // a long list of the player's own: a running game holds none of it (the core has the codes that are on), the screen reads it and gives it back
 {FILE *c9=fopen(LEGACY_DIR "/Own.cht","w");assert(c9);
  for(int i=0;i<3000;i++)fprintf(c9,"cheat%d_desc = \"Own cheat %d\"\ncheat%d_code = \"80002000 %04X\"\n",i,i,i,i);
  fputs("cheat16383_desc = \"Far\"\ncheat16383_code = \"80003000 0001\"\n",c9);fclose(c9);
  cheats_unload();unlink(LEGACY_DIR "/Own.codes");unlink(LEGACY_DIR "/Own.on");size_t b0=heap_now;
  cheats_load("Own");size_t running=heap_now-b0;assert(running<2048 && cheats_count()==0);
  cheats_enter();assert(cheats_count()==3001 && heap_now-b0>100000 && !strcmp(cheats_desc(3000),"Far"));
  cheats_toggle(5);assert(applied==1 && cheats_on(5));cheats_leave();
  assert(heap_now-b0<=running+1024 && applied==1 && cheats_count()==1 && cheats_on(0));   /* the switch is kept, the list is gone */
  cheats_load("Own");assert(heap_now-b0<=running+1024 && applied==1);cheats_enter();assert(cheats_on(5) && !cheats_on(6));cheats_leave();
  cheats_unload();assert(heap_now==b0);unlink(LEGACY_DIR "/Own.cht");unlink(LEGACY_DIR "/Own.codes");unlink(LEGACY_DIR "/Own.on");}
 // out of memory anywhere in "Add code": no crash, nothing leaked
 {FILE *c5=fopen(LEGACY_DIR "/Oom.cht","w");assert(c5);fputs("cheat0_desc = \"One\"\ncheat0_code = \"80000010 0001\"\n",c5);fclose(c5);
  for(long k=0;k<80;k++){cheats_unload();size_t b0=heap_now;cheats_load("Oom");allocs=0;fail_at=k;cheats_add_dialog();fail_at=-1;cheats_unload();assert(heap_now==b0);}}
 /* Remembered by code, not by description: a reworded description keeps its switch; an older build's .on is converted once */
 f=fopen(LEGACY_DIR "/Reword.cht","w");assert(f);fputs("cheat0_desc = \"Old wording\"\ncheat0_code = \"80000020 0001\"\n",f);fclose(f);
 cheats_load("Reword");cheats_enter();assert(cheats_count()==1 && !cheats_on(0));cheats_toggle(0);assert(cheats_on(0));
 struct stat codes_stat;assert(!stat(LEGACY_DIR "/Reword.codes",&codes_stat) && !stat(LEGACY_DIR "/Reword.on",&codes_stat));
 cheats_unload();f=fopen(LEGACY_DIR "/Reword.cht","w");assert(f);fputs("cheat0_desc = \"New wording\"\ncheat0_code = \"80000020  0001\"\n",f);fclose(f);
 cheats_load("Reword");cheats_enter();assert(cheats_count()==1 && cheats_on(0));   /* same code (spacing aside): still on */
 cheats_unload();unlink(LEGACY_DIR "/Reword.codes");f=fopen(LEGACY_DIR "/Reword.on","w");assert(f);fputs("New wording\n",f);fclose(f);
 cheats_load("Reword");cheats_enter();assert(cheats_on(0) && !stat(LEGACY_DIR "/Reword.codes",&codes_stat));   /* the older file, converted */
 cheats_unload();unlink(LEGACY_DIR "/Reword.on");cheats_load("Reword");cheats_enter();assert(cheats_on(0));   /* the converted file alone is enough */
 /* The data pack: an installed PlayStation list is read in place of the shipped one; one that no longer opens gives way to the
  * shipped list with its own record numbers (the pack's numbers would show other games' cheats: 6,000 rows, not 7 and not 5,000). */
 {const char *pf=BBP_DATA_CURRENT_DIR "/cheats-ps1.bbc";
  assert(!mkdir(BBP_CACHE_DIR,0700) && !mkdir(BBP_DATA_DIR,0700) && !mkdir(BBP_DATA_CURRENT_DIR,0700));
  cheats_unload();size_t pb=heap_now;bb_cheatdb_set_packs(BB_CHEAT_PACK_PS1,0);
  {FILE *in=fopen("pack-ps1.bbc","rb"),*out=fopen(pf,"wb");assert(in && out);char buf[4096];size_t got;while((got=fread(buf,1,sizeof(buf),in))>0)assert(fwrite(buf,1,got,out)==got);fclose(in);fclose(out);}
  /* A pre-pack .on must resolve through ROMFS even when the same description appears in a pack. */
  f=fopen(LEGACY_DIR "/Legacy.on","w");assert(f);fputs("Shared switch\nUnmatched legacy\n",f);fclose(f);
  cheats_load("Legacy");assert(applied==1 && !strcmp(first_applied,"80000030 0001"));
  cheats_enter();assert(cheats_count()==3 && !cheats_on(0) && cheats_on(2));cheats_toggle(1);assert(applied==2);
  f=fopen(LEGACY_DIR "/Legacy.codes","r");assert(f);bool kept=false;
  while(fgets(flags,sizeof(flags),f))if(!strcmp(flags,"legacy\tUnmatched legacy\n"))kept=true;
  fclose(f);assert(kept);cheats_unload();
  /* Break only the first game table's CRC. Its header and length still look correct. */
  f=fopen(pf,"r+b");assert(f);uint32_t dat,off;assert(!fseek(f,20,SEEK_SET)&&fread(&dat,4,1,f)==1);
  assert(!fseek(f,64,SEEK_SET)&&fread(&off,4,1,f)==1&&!fseek(f,dat+off,SEEK_SET));
  int table_crc=fgetc(f);assert(table_crc>=0&&!fseek(f,dat+off,SEEK_SET)&&fputc(table_crc^1,f)>=0&&!fclose(f));
  cheats_load("Big (USA)");cheats_enter();assert(cheats_count()==6000 && !strcmp(cheats_desc(0),"Big cheat 0"));cheats_leave();
  f=fopen(pf,"r+b");assert(f&&!fseek(f,dat+off,SEEK_SET)&&fputc(table_crc,f)>=0&&!fclose(f));
  cheats_load("Big (USA)");cheats_enter();assert(cheats_count()==7 && !strcmp(cheats_desc(0),"Pack cheat 0"));
  cheats_toggle(0);assert(applied==1 && cheats_on(0));cheats_leave();cheats_unload();
  f=fopen(LEGACY_DIR "/Big (USA).codes","r");assert(f && fgets(flags,sizeof(flags),f) && strstr(flags,"Pack cheat 0"));fclose(f);
  cheats_load("Big (USA)");assert(applied==1);cheats_enter();assert(cheats_count()==7 && cheats_on(0));cheats_leave();
  {FILE *in=fopen("romfs:/cheats/ps1.bbc","rb"),*out=fopen(pf,"wb");assert(in && out);char buf[4096];size_t got;while((got=fread(buf,1,sizeof(buf),in))>0)assert(fwrite(buf,1,got,out)==got);fclose(in);fclose(out);}
  cheats_enter();assert(cheats_count()==6001 && !strcmp(cheats_desc(6000),"Pack cheat 0") && cheats_on(6000));cheats_leave();
  cheats_unload();cheats_load("Big (USA)");assert(applied==1);
  cheats_enter();assert(cheats_count()==6001 && cheats_on(6000));cheats_toggle(6000);assert(!applied && cheats_count()==6000);cheats_leave();
  unlink(LEGACY_DIR "/Big (USA).codes");unlink(LEGACY_DIR "/Big (USA).on");
  assert(!truncate(pf,40));
  cheats_enter();assert(cheats_count()==6000 && !strcmp(cheats_desc(5500),"Other cheat 500"));cheats_leave();
  cheats_unload();assert(heap_now==pb);bb_cheatdb_set_packs(0,0);unlink(pf);rmdir(BBP_DATA_CURRENT_DIR);rmdir(BBP_DATA_DIR);
  cheats_load("Big (USA)");cheats_enter();assert(cheats_count()==6000);cheats_leave();cheats_unload();assert(heap_now==pb);}
 /* No limit on a game's list: two lists of 5,000 and 3,000 entries share 2,000 (kept once): 6,000 rows. A running game
  * holds nothing of them; the cheats screen reads them row by row from the packed file. */
 cheats_unload();size_t base=heap_now;
 cheats_load("Big (USA)");assert(cheats_count()==0 && heap_now-base<1024);
 heap_peak=heap_now;clock_t t0=clock();cheats_enter();double ms=(clock()-t0)*1000.0/CLOCKS_PER_SEC;
 fprintf(stderr,"big list: %d rows in %.0f ms, screen open %zu B (peak %zu B)\n",cheats_count(),ms,heap_now-base,heap_peak-base);
 assert(cheats_count()==6000 && ms<1500 && heap_now-base<96*1024 && heap_peak-base<160*1024);
 assert(!strcmp(cheats_desc(0),"Big cheat 0") && !strcmp(cheats_desc(4999),"Big cheat 4999") && !strcmp(cheats_desc(5500),"Other cheat 500"));
 cheats_toggle(5500);assert(applied==1);cheats_toggle(300);assert(applied==2 && cheats_on(5500) && cheats_on(300) && !cheats_on(301) );   /* each bundled switch reaches the core */
 cheats_toggle(300);assert(applied==1 && !cheats_on(300));cheats_toggle(5500);assert(applied==0);cheats_toggle(5500);cheats_toggle(300);assert(applied==2);   /* and off takes it out again */
 cheats_leave();assert(heap_now-base<4096 && cheats_count()==2);   /* two cheats on is all a running game holds */
 cheats_load("Big (USA)");assert(nact==2 && cheats_count()==2 && heap_now-base<4096);   /* remembered by code, found without opening a screen */
 cheats_enter();assert(cheats_on(5500) && cheats_on(300) && !cheats_on(301));cheats_leave();
 cheats_unload();assert(heap_now==base);
 /* Out of memory at any allocation: the whole list or none of it, nothing leaked */
 for(long k=0;k<120;k++){allocs=0;fail_at=k;cheats_load("Big (USA)");cheats_enter();fail_at=-1;int n=cheats_count();assert(n==0 || n==6000);cheats_unload();assert(heap_now==base);}
 cheats_unload();puts("PS1 user edits, ignored exported enables, title .on toggles and .txt additions stay downgrade-safe PASS");
}
'''
# The bundled PlayStation list the loader finds in romfs: one game "Test" with the cheat "Health" (the player's own file wins)
import importlib.util,tempfile as _tf
_spec=importlib.util.spec_from_file_location('cheatpack',r/'tools/cheats/pack.py');_pack=importlib.util.module_from_spec(_spec);_spec.loader.exec_module(_pack)
big1=[('p','Big cheat %d'%i,'8001%04X %04X'%(i,i)) for i in range(5000)]
big2=[('p','Big cheat %d'%i,'8001%04X %04X'%(i,i)) for i in range(2000)]+[('p','Other cheat %d'%i,'8002%04X %04X'%(i,i)) for i in range(1000)]
with _tf.TemporaryDirectory() as _d:
 _pack.write_db(_d+'/ps1.bbc',32,[(b'Test',[('p','Health','80000010 0001')]),(b'Legacy',[('p','Shared switch','80000030 0001')]),(b'Big (USA) (GameShark)',big1),(b'Big (USA) (Xploder)',big2)])
 ps1db_bytes=open(_d+'/ps1.bbc','rb').read()
 _pack.write_db(_d+'/pack.bbc',32,[(b'Big (USA) (GameShark)',[('p','Pack cheat %d'%i,'8003%04X %04X'%(i,i)) for i in range(7)]),(b'Test',[('p','Packed health','80000010 0001')]),(b'Legacy',[('p','Shared switch','80000030 0002'),('p','Other switch','80000032 0003')])])
 ps1pack_bytes=open(_d+'/pack.bbc','rb').read()
# The widescreen feature flag is declared by the frontend header in production.
s=s.replace('static unsigned applied;','static bool sw_wsbundle;\nstatic unsigned applied;').replace('void ws_frame(void){}\nstatic bool sw_wsbundle;','void ws_frame(void){}')
with tempfile.TemporaryDirectory() as td:
 p=Path(td);(p/'check.c').write_text(s);(p/'romfs:/cheats').mkdir(parents=True);(p/'romfs:/cheats/ps1.bbc').write_bytes(ps1db_bytes);(p/'pack-ps1.bbc').write_bytes(ps1pack_bytes)
 subprocess.run(['cc','-std=gnu11','-fsanitize=address,undefined','-I'+str(r/'app/ui'),'-I'+str(r/'include/breadbox'),'-I'+str(r/'platform/3ds'),'-I'+str(r/'systems/ps1'),'-I'+str(r/'core/deps/libretro-common/include'),str(p/'check.c'),str(r/'app/ui/safefile.c'),str(r/'app/ui/bb_cheatdb.c'),str(r/'app/services/bb_paths.c'),str(r/'systems/ps1/cheat_undo.c'),'-Wl,--wrap=malloc,--wrap=calloc,--wrap=realloc,--wrap=free,--wrap=strdup','-lz','-o',str(p/'check')],check=True)
 subprocess.run([str(p/'check')],cwd=td,check=True)
