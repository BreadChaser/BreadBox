/* Shared dialogs execute their real input loops against a finite HID stream. */
#define BB_UI_TRACE_HOST
#define BB_MENU_SCRIPT
#define main host_contract_main
#include "../app/host/check.c"
#undef main
#include "../../app/ui/ui_trace.c"
#include "../../app/ui/card_scroll.c"
#include "page_turn.h"
extern char *program_invocation_short_name;
bool ps1_3d_available(void){return g_new3ds;}
static bool test_session_active;
bool bb_session_active(void){return test_session_active;}
static unsigned sound,step;
void sfx_play(int n){sound=sound*16777619u+(unsigned)n+1;}
void sfx_now(int n){sfx_play(n);}void sfx_default(int n){sfx_play(n);}
void sfx_cancel(void){}void sfx_flush(void){}void sfx_new_frame(void){}void sfx_page_turn(void){}void sfx_card_closes(void){}
bool sfx_close_said(void){return false;}
static const char *script;
static char scenario[128];
static unsigned frame;
static void (*script_event)(void);   /* an event of a fixture, run where the script has an S (a lid closing, a writer finishing) */
static void (*script_touch)(void);   /* a fixture's own tap point, taken when the script taps */
static char last_trace[8192];   /* the last drawn frame, for checks of what the screen showed */
static u64 script_step=SYSCLOCK_ARM11/4;   /* one poll: a quarter second, or 1/60 s for the true-frame and fade cases */
static bool take_gpu_on_poll;
static bool host_script_poll(void)
{
 if(take_gpu_on_poll){host_gpu_lost=true;take_gpu_on_poll=false;}
 return script[frame]!=0;
}
static u32 host_script_key(char c)
{return c=='a'?KEY_A:c=='b'?KEY_B:c=='x'?KEY_X:c=='y'?KEY_Y:c=='d'?KEY_DOWN:c=='u'?KEY_UP:c=='l'?KEY_LEFT:c=='r'?KEY_RIGHT:c=='t'?KEY_TOUCH:
  c=='R'?KEY_R:c=='L'?KEY_L:c=='q'?KEY_DOWN|KEY_A:c=='w'?KEY_DOWN|KEY_X:
  c=='Q'?KEY_LEFT|KEY_A:c=='P'?KEY_R|KEY_A:c=='T'?KEY_TOUCH|KEY_A:c=='Z'?KEY_A|KEY_Y:0;}
/* q, w: a move and a button in one frame; Q, P, T: Left, R and a tap with A (the move wins, app_input.h); Z: A with Y */
/* One step per character; "(ad)" sends A and Down in the same poll. */
static void host_script_input(void)
{
 char c=script[frame];assert(c);frame++;host_script_tick+=script_step;ui_resume_sample(ui_resume_pending);
 fake_down=host_script_key(c);
 if(c=='S' && script_event)script_event();
 if(c=='(')while(script[frame] && script[frame++]!=')')fake_down|=host_script_key(script[frame-1]);
 if((fake_down&KEY_TOUCH) && script_touch)script_touch();
 fake_held=fake_down;host_menu_key=0;
}
static bool script_quiet;   /* a look-only check: its frames are not part of the compared trace */
static char quiet_seen[64];static bool quiet_found;   /* ... which may look for a word on its screens */
static void host_script_present(void)
{
 snprintf(last_trace,sizeof(last_trace),"%s",ui_trace_json());
 if(script_quiet){if(quiet_seen[0] && strstr(last_trace,quiet_seen))quiet_found=true;return;}
 printf("%u %s %u %s sound=%u\n",step++,scenario,frame,last_trace,sound);
}
/* The frames of the page a menu returns to: a harness that calls one page function has no caller to draw them. */
static void caller_page(void *ud){(void)ud;}
static void caller_frames(void){for(int i=0;i<3;i++){ui_page_present(false,NULL,caller_page,NULL);}}
/* Each scenario's page turns go to the page-turn log (tests/page_turn/transitions.py): the previous one is reported
 * when the next starts, the last one at exit. */
static void page_turn_flush(void){if(scenario[0])page_turn_host_report(program_invocation_short_name,scenario);}
static void setup(const char *name,const char *keys)
{
 static bool hooked;
 if(!hooked){hooked=true;atexit(page_turn_flush);}
 page_turn_flush();
 snprintf(scenario,sizeof(scenario),"%s",name);
 script=keys;frame=0;fake_down=fake_held=0;confirm_step=0;ui_resume_pending=swap_keys=swap_buffer=0;
}
static void result(int answer){printf("%u %s result=%d sound=%u\n",step++,scenario,answer,sound);}

#if !defined(BB_PAUSE_EQ) && !defined(BB_CARDS_EQ) && !defined(BB_WELCOME_EQ) && !defined(BB_SHARE_EQ) && !defined(BB_PS1_EQ) && !defined(BB_FEATURES_EQ) && !defined(BB_BROWSER_EQ)
static bool gba_save_declined;
bool dev_remote_game(void){return false;}
static void gba_saveid_finish_launch(void){}
#include "question_text.h"
#include "gba-ownership-dialog.inc"
int main(int argc,char **argv)
{
 assert(argc==2 && !FT_Init_FreeType(&ft));
 assert(!FT_New_Face(ft,getenv("PSX3D_TITLE_FONT"),0,&title_face));
 assert(!FT_New_Face(ft,getenv("PSX3D_BODY_FONT"),0,&body_face));
 config_reset_defaults();g_cfg.theme=theme_from_saved_id(argv[1]);
 test_session_active=true;
 host_text_begin();ui_dialog_draw("Restart game?",NULL,"Restart?",NULL,0);host_text_on=false;
 int body=host_text_find("Restart?");
 assert(body>=0 && host_texts[body].x==(theme_is_room()?UI_CARD_TEXT_X:UI_DIALOG_TEXT_X));
 test_session_active=false;
 static const char *const titles[]={"Quit BreadBox?","Restart game?","Delete postcard?","Replace postcard?","Update available","Could not start game","Collection updated","Install BreadBox","Button mappings"};
 for(unsigned i=0;i<sizeof(titles)/sizeof(*titles);i++)for(int answer=0;answer<2;answer++){
  setup(titles[i],answer?"..a":"..b");result(ui_confirm_choice(titles[i],"Your saved games will be kept.","A  Continue","B  Back",false));
 }
 /* a question over a Settings page or a paused game is a page of the notebook: it turns in and back */
 host_settings_active=true;setup("page-question-in-settings","..b...");result(ui_confirm_choice("Reset to recommended?","Saved games stay.","A  Reset","B  Back",false));caller_frames();host_settings_active=false;
 setup("page-question-over-game","..b...");result(ui_confirm_choice("Restart game?","Saved games stay.","A  Reset","B  Back",true));caller_frames();
 setup("Notice A","..a");ui_confirm_notice("Notice","Collection updated","A  OK",NULL,false);result(1);
 setup("Notice B","..b");ui_confirm_ok("Notice","Collection updated",false);result(0);
 setup("Quit safe default","..a");result(ui_confirm_pick("Quit?","Leave BreadBox?","Quit","Stay"));
 setup("Quit left confirm","..l.a");result(ui_confirm_pick_exit("Quit?","Leave BreadBox?","Quit","Stay"));
 setup("Quit touch confirm","..t.a");fake_touch=(touchPosition){80,220};result(ui_confirm_pick("Quit?","Leave BreadBox?","Quit","Stay"));
 setup("Quit B","..b");result(ui_confirm_pick_exit("Quit?","Leave BreadBox?","Quit","Stay"));
 /* A second A 1, 2 or 20 frames after the question opened picks the lit answer, Stay: it never quits */
 {const u64 slow=script_step;script_step=SYSCLOCK_ARM11/60;
  static const char *const gaps[]={"..a.a.b","..a..a.b","..a....................a.b"};
  for(unsigned g=0;g<3;g++){char name[24];snprintf(name,sizeof(name),"Quit-gap-%u",g);setup(name,gaps[g]);
   {bool quit=ui_confirm_pick_exit("Quit?","Leave BreadBox?","Quit","Stay");assert(!quit);result(quit);}}
  script_step=slow;}
 /* HOME takes the GPU while the question is up: the safe answer, and no frame is drawn without the GPU */
 {setup("Erase while HOME","..l.a");script_quiet=true;host_gpu_lost_after=2;bool erase=ui_confirm_pick("Erase?","","Erase","Keep");
  assert(!erase);host_gpu_lost=false;host_gpu_lost_after=-1;script_quiet=false;}
 /* The same picker handles every system. A repeated press cannot publish a slot. */
 {static const char *const files[]={"Adventure.sav","Island.mcr"}, *const slots[]={"Slot 1\tIn use","Slot 2\tEmpty","Slot 3\tEmpty"};
  static const char *const answers[]={"Import","Back"};
  setup("Import list","..b");result(ui_confirm_pick_n("Import save","Choose a file from Saves/Import.",files,2,0));
  setup("Import slot","..d...a");result(ui_confirm_pick_n("Choose a save slot","Adventure.sav",slots,3,0));
  setup("Import Back","..a");result(ui_confirm_pick_n("Import into Slot 2?","Adventure.sav",answers,2,1));
  const u64 slow=script_step;script_step=SYSCLOCK_ARM11/60;script_quiet=true;
  setup("Import quick A","..u.a.b");assert(ui_confirm_pick_n("Import into Slot 2?","",answers,2,1)==-1);
  setup("Import after wait","..u.a......................................a");
  assert(ui_confirm_pick_n("Import into Slot 2?","",answers,2,1)==0);
  script_quiet=false;script_step=slow;}
 /* Both drawing questions (a list: Up moves to Erase) start on Keep and require a fresh A after the destructive delay. */
 {static const char *const erase[]={"Erase","Keep"}, *const erase_all[]={"Erase all","Keep"};
  const u64 slow=script_step;script_step=SYSCLOCK_ARM11/60;script_quiet=true;
  setup("Erase page quick A","..u.a.b");assert(ui_confirm_pick_n(Q_ERASE_PAGE_TITLE,"",erase,2,1)==-1);
  setup("Erase all quick A","..u.a.b");assert(ui_confirm_pick_n(Q_ERASE_ALL_TITLE,"",erase_all,2,1)==-1);
  setup("Erase all after wait","..u.a......................................a");
  assert(ui_confirm_pick_n(Q_ERASE_ALL_TITLE,"",erase_all,2,1)==0);
  setup("Keep after wait","..........................................a");
  assert(ui_confirm_pick_n(Q_ERASE_PAGE_TITLE,"",erase,2,1)==1);
  setup("Guarded erase while HOME","..u.a");host_gpu_lost_after=2;
  assert(ui_confirm_pick_n(Q_ERASE_PAGE_TITLE,"",erase,2,1)==-1 && host_gpu_lost);
  host_gpu_lost=false;host_gpu_lost_after=-1;script_quiet=false;script_step=slow;}
 /* Left and A in one poll: Quit is only lit, Stay was what the drawn frame showed; then Back: stays */
 setup("Quit left with A","..Q..b");{bool quit=ui_confirm_pick("Quit?","Leave BreadBox?","Quit","Stay");assert(!quit);result(quit);}
 char text[3000]={0};for(int i=0;i<30;i++)strcat(text,"One line of help.\n");
 setup("Long text paging","..d..u..a..b");result(ui_confirm_choice("Notes",text,"A  Done","B  Back",false));
 setup("Dialog touch","..t");fake_touch=(touchPosition){240,220};result(ui_confirm_choice("Update available","Saved games stay.","A  Update","B  Later",false));
 setup("Shared GBA save: use","..u.a");assert(gba_legacy_choose("River Quest","River Quest Plus",false)==1);result(1);
 setup("Shared GBA save: start empty","....a");assert(gba_legacy_choose("River Quest","River Quest Plus",false)==0);result(0);
 setup("Shared GBA save: decide later","..b");
 if(getenv("PSX3D_MOCKUPS")){char path[64];snprintf(path,sizeof(path),"legacy-dialog-%s",argv[1]);shot(path);}
 assert(gba_legacy_choose("River Quest","River Quest Plus",false)==-1 && gba_save_declined);result(-1);
 if(getenv("PSX3D_MOCKUPS"))shot_end();
 return 0;
}

#endif
