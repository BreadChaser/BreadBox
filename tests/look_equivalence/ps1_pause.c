/* The PS1 pause controller runs against a deterministic game and disk. */
#define BB_PS1_EQ
#include "dialogs.c"
#include "drawn_row.inc"
#include "bb_pause.h"
#include "bb_slots.h"
#include "postcards.h"
#include "ui_format.h"
#include "savestates.h"
#include "history.h"
#include "devtools.h"
#include <unistd.h>
static unsigned effects[12];
uint32_t bb_heap_available(void){return 1024*1024;}
void retro_reset(void){effects[3]++;}
static void recover_postcard_undo(void){}
bool states_slot_used(const char *p){return access(p,F_OK)==0;}
static bool game_menu_open,clip_game_enabled=true,have_disk=true;
static int state_slot;
static unsigned game_frames,menu_disc;
static const char *const undo_names[]={"","load","save","reset","start game","delete","restore"};
enum {UNDO_NONE,UNDO_LOAD,UNDO_SAVE,UNDO_RESET,UNDO_START,UNDO_DELETE,UNDO_RESTORE};
static struct {int what;bool redo;u64 at;} undo={.what=UNDO_SAVE};
typedef struct {hist_entry_t e;unsigned id;} save_ref_t;
static save_ref_t ref_entry(const hist_entry_t *e){save_ref_t r={.e=*e};return r;}
static unsigned disk_count(void){return 2;}
static unsigned disk_index(void){return 0;}
static bool disk_eject(bool b){effects[0]++;return true;}
static bool disk_select(unsigned i){effects[1]=i;return true;}
static struct {unsigned (*get_num_images)(void);unsigned (*get_image_index)(void);bool (*set_eject_state)(bool);bool (*set_image_index)(unsigned);} disk={disk_count,disk_index,disk_eject,disk_select};
states_deleted_t states_deleted;
static u64 osGetTime(void){return host_script_tick/(SYSCLOCK_ARM11/1000)+60000;}
int dev_ui_slot;static int state_last_result;
#define STATE_PARTLY 4
#define PAUSE_REWIND_STEPS 18
#define LIST_BACK(k) ((k)&KEY_START?((k)|KEY_B):(k))
static bool aptShouldClose(void){return false;}
static void menu_draw_top(void *ud){}
static void menu_draw_bottom(void *ud);
static void menu_game(void *ud){}
static const char *card_title(void){return "Test PS1";}
static const char *game_title="Test PS1";
void video_game_box(float *box){memset(box,0,4*sizeof(float));}
void bb_pause_scene_set(const char *title,void (*box)(float *),void (*game)(void *)){}
void playlog_pause(bool on){}
static void bottom_backlight(bool on){}
void audio_pause(bool on){}
static void cards_save_now(void){}
static bool autosave_is_due(void){return false;}
static void autosave_start(const char *why){}
bool dev_remote_game(void){return false;}
int dev_ui_take(void){return 0;}
static bool rewind_active(void){return true;}
static int rewind_step(void){effects[2]++;return 0;}
static void rewind_reset(void){effects[3]++;}
static void undo_run(void){effects[4]++;}
static void undo_set(int what,int slot,const save_ref_t *r){undo.what=what;}
static bool safety_copy(hist_kind_t kind,const save_ref_t *a,save_ref_t *b){return true;}
void emu_osd_alert(const char *message){effects[5]++;}
static void osd(const char *format,...){effects[5]++;}
bool emu_record_start(void){effects[6]++;return true;}
static bool continue_prompt(const char *prefix){effects[7]++;return false;}
static void slot_paths(int i,char *p,char *t,size_t n){snprintf(p,n,"slot%d",i);snprintf(t,n,"thumb%d",i);}
/* menu_scan's one listing (savestates.c), here by name per slot as the look traces always did */
void states_slots_scan(const char *prefix,int *used,int *free_card)
{(void)prefix;*used=0;*free_card=-1;for(int i=0;i<12;i++){char p[32],t[40];slot_paths(i,p,t,sizeof(p));if(states_slot_used(p))(*used)++;else if(*free_card<0)*free_card=i;}}
static void slot_save_over(const states_token_t *t){(void)t;char p[64];snprintf(p,sizeof(p),"slot%u",state_slot);FILE *f=fopen(p,"wb");assert(f);fputs("state",f);fclose(f);effects[8]++;}
static void state_load(const states_token_t *t){(void)t;effects[9]++;}
static void ring_restore(const hist_entry_t *e){effects[9]++;}
static void card_put_back(const hist_entry_t *e){effects[9]++;}
static int states_result=STATES_PAGE_SLOTS;   /* -1: the board was left with B */
static void child_page(void *ud){(void)ud;}   /* a page the pause opens draws a few frames before it returns */
static void child_frames(void){for(int i=0;i<3;i++)ui_page_present(false,NULL,child_page,NULL);}
int states_run(bool saving,const char *prefix,const char *title,int *slot,states_pick_t *pick){effects[10]++;child_frames();return states_result;}
static bool fade_back;   /* the settings hand-over dims back in, as on the console */
bool settings_ui_run(bool game,void (*top)(void *)){effects[11]++;ui_page_navigate(PAGE_SETTINGS_OPEN);child_frames();ui_page_navigate(PAGE_SETTINGS_BACK);if(fade_back){ui_resume_pending=UI_MOTION_PHASE_WAIT<<24;script_step=SYSCLOCK_ARM11/60;}return false;}
bool settings_ui_cheats(void){effects[11]++;ui_page_navigate(PAGE_CHEATS_OPEN);child_frames();ui_page_navigate(PAGE_CHEATS_BACK);return false;}   /* as bb_cheats_ui does */
static void make_path(char *out,size_t n,const char *a,const char *b){snprintf(out,n,"%s/%s",a,b);}
#define kind_name pause_kind_names
#include "ps1-menu.inc"
#undef kind_name
static void menu_draw_bottom(void *ud)
{
 menu_t *m=ud;ui_button_t bar[UI_BAR_MAX];ui_card_t card={.title="PS1 Pause"};
 ui_card_draw(&m->fl,m->nitems,m->sel,menu_card_row,m,&card);ui_bar_draw(bar,menu_bar(m,bar));
}
static int run_case(const char *name,const char *keys)
{
 setup(name,keys);int answer=menu_run(DEV_UI_NONE);printf("%u %s result=%d sound=%u effects",step++,name,answer,sound);
 for(unsigned i=0;i<12;i++)printf("/%u",effects[i]);printf(" slot=%u\n",state_slot);
 return answer;
}
static int run_row(int kind,const char *name,const char *tail)
{
 menu_t m={0};menu_build(&m);int row=-1;
 for(int i=0;i<m.nitems;i++)if(m.items[i]==kind)row=i;
 assert(row>=0);char keys[128]="..";
 for(int i=0;i<row;i++)strcat(keys,"d.");
 /* Let the paper finish the last move before pressing the row's action. */
 strcat(keys,"..");
 strcat(keys,tail);
 return run_case(name,keys);
}
int main(int argc,char **argv)
{
 assert(argc==2&&!FT_Init_FreeType(&ft));assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 config_reset_defaults();g_cfg.theme=theme_from_saved_id(argv[1]);host_menu_frames=100000;
 for(int model=0;model<2;model++) {
  g_new3ds=model;
  menu_t order={0};menu_build(&order);
  const int prefix[]={M_RESUME,M_UNDO,M_SAVE,M_LOAD,M_RESET,M_EXIT,M_SETTINGS,M_CHEATS};
  for(unsigned i=0;i<sizeof(prefix)/sizeof(*prefix);i++)assert(order.items[i]==prefix[i]);
  char all_rows[128]="..";
  for(int i=1;i<order.nitems;i++)strcat(all_rows,"d.");
  for(int i=1;i<order.nitems;i++)strcat(all_rows,"u.");
  strcat(all_rows,"b...");
  run_case("all-rows",all_rows);
  run_case("resume","..a...");run_case("undo","..d.a...");run_case("quick-save","..x...b...");
  /* X saves from any row: Up from Resume wraps the Room sheet to the last row, which is not in view yet; the
     card input must still pass X on (every look wraps a fresh press) */
  {unsigned kept=sound;menu_t m={0};menu_build(&m);ui_card_update(&m.fl,0,m.nitems);m.fl.lift[0]=1;
   u32 k=menu_card_input(&m,KEY_UP|KEY_X);assert(k&KEY_X);
   assert(m.sel==m.nitems-1);sound=kept;}   /* its move sound is the Room's alone */
  /* the whole menu: Down from the last row wraps to Resume, two quick Downs reach Save, A saves: never dropped */
  {unsigned kept=sound;menu_t m={0};menu_build(&m);m.sel=m.nitems-1;
   for(int f=0;f<30;f++){host_script_tick+=SYSCLOCK_ARM11/60;ui_card_update(&m.fl,m.sel,m.nitems);menu_draw_bottom(&m);}
   for(int press=0;press<3;press++){menu_card_input(&m,KEY_DOWN);host_script_tick+=SYSCLOCK_ARM11/60;ui_card_update(&m.fl,m.sel,m.nitems);menu_draw_bottom(&m);}
   assert(m.items[m.sel]==M_SAVE && (menu_card_input(&m,KEY_A)&KEY_A));sound=kept;}
  run_case("save-board","..d.d.a...");run_case("load-board","..d.d.d.a...");
  states_result=-1;run_case("page-save-board","..d.d.a.....");run_case("page-load-board","..d.d.d.a.....");states_result=STATES_PAGE_SLOTS;
  /* As on the GBA card: a press on a settled, highlighted Quit or Reset row acts at once, also 250 ms after
   * moving there; buttons and touch. Each script step is 1/4 s. */
 int quit_row=-1,reset_row=-1;for(int i=0;i<order.nitems;i++){if(order.items[i]==M_EXIT)quit_row=i;if(order.items[i]==M_RESET)reset_row=i;}
 assert(reset_row+1==quit_row && quit_row<6);
 char quick[96]="..";for(int i=0;i+1<quit_row;i++)strcat(quick,"d.");strcat(quick,"da....");
 assert(!run_case("quit-a-quarter-second-after-moving",quick) && script[frame]);   /* quits by the press */
 unsigned resets_before=effects[3];
 char rquick[96]="..";for(int i=0;i+1<reset_row;i++)strcat(rquick,"d.");strcat(rquick,"da....a....");
 assert(run_case("reset-a-quarter-second-after-moving",rquick) && script[frame] && effects[3]==resets_before+2);   /* one reset counts twice */
 {const u64 slow=script_step;script_step=SYSCLOCK_ARM11/60;   /* Reset game asks first: the same press 1, 2 or 20 frames later only asks, B cancels */
  static const int gaps[]={1,2,20};
  for(unsigned g=0;g<sizeof(gaps)/sizeof(*gaps);g++){
   char keys[96],name[40];strcpy(keys,"..");for(int i=0;i+1<reset_row;i++)strcat(keys,"d.");
   size_t n=strlen(keys);keys[n++]='a';for(int i=0;i<gaps[g];i++)keys[n++]='.';keys[n++]='a';memcpy(keys+n,".b.b..",7);
   snprintf(name,sizeof(name),"reset-gap-%d",gaps[g]);
   const unsigned before=effects[3];run_case(name,keys);assert(effects[3]==before);
  }
  script_step=slow;}
 script_touch=drawn_row_touch;touch_row=quit_row;   /* taps land on Quit where the last frame drew it */
 assert(!run_case("quit-tap-then-tap","..tt....") && script[frame]);
 /* A press that closes the card keeps its row: A on Resume, then a tap on Quit or Down while it fades out. */
 assert(run_case("resume-then-tap-quit","..at....") && script[frame]);
 touch_row=-1;script_touch=NULL;
 assert(run_case("resume-then-down","..ad....") && script[frame]);
 /* Back from Settings the card dims in: A during that fade, then Up to Quit, must not quit. */
 {char back[160]="..";for(int i=0;i<quit_row+1;i++)strcat(back,"d.");strcat(back,"a...au..............................b..............................");
  fade_back=true;unsigned before=effects[11];
  assert(order.items[quit_row+1]==M_SETTINGS && run_case("settings-fade-then-quit-row",back) && script[frame] && effects[11]==before+1);
  fade_back=false;script_step=SYSCLOCK_ARM11/4;}
 {char back[160]="..";for(int i=0;i<quit_row+1;i++)strcat(back,"d.");strcat(back,"a...(au)..............................b..............................");
  fade_back=true;unsigned before=effects[11];
  assert(order.items[quit_row+1]==M_SETTINGS && run_case("settings-fade-then-quit-row-same-poll",back) && script[frame] && effects[11]==before+1);
  fade_back=false;script_step=SYSCLOCK_ARM11/4;}
  run_row(M_SETTINGS,"settings","a..b...");run_row(M_CHEATS,"cheats","a..b...");
  run_row(M_DISC,"disc","r.l.a...");run_row(M_CLIP,"clip","a...");
  run_row(M_FF,"fast-forward","a...");
  if(model)run_row(M_REWIND,"rewind","a..b...");
  run_case("touch","..t.b...");
  unsigned resets=effects[3];
  assert(run_row(M_RESET,"reset-cancel","a..b..b..."));assert(effects[3]==resets);
  assert(run_row(M_RESET,"reset-confirm","a....a..."));assert(effects[3]==resets+2);
  assert(!run_row(M_EXIT,"quit-game","a..."));
 }
 return 0;
}
