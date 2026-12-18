static void ui_begin(void){}
static void game_in_glass(void *unused){(void)unused;assert(0);}
static const char saving_postcard[]="Saving...";
static void video_present_vsync(bool show,void (*top)(void *),void (*bot)(void *),void *data)
{assert(show && top && !bot);top(data);}
#include "quick-wait.inc"
void bb_undo_mark(void){}
void (*bb_session_undo)(void);
#include "../../systems/ps1/ps1_button_states.c"
static void undo_quick_load(void){assert(!strcmp(quick_run(game_name,8),"Undid load"));}
static void quick_play(unsigned tag){live_tag=tag;}
static unsigned quick_live(void){return live_tag;}
static void quick_setup(char fixed[][512],char quick[512])
{
 one_block=true;
 g_new3ds=false;
 for(int i=0;i<BB_SLOTS;i++) {
  quick_play(0x70+i);
  assert(state_save_to(i));
  snprintf(fixed[i],512,"game.st%d",i);
 }
 quick_play(0x33);
 assert(state_save_to(STATE_AUTO));
 strcpy(fixed[BB_SLOTS],"game.sta");
 strcpy(quick,"game.st12");
}
static void quick_command(unsigned command)
{
 quick_expected=command;
 const char *msg=quick_run(game_name,command);
 assert(!quick_expected);
 assert(msg && !strcmp(msg,command==2?"Quick saved.":"Quick loaded. Undo is available in Pause."));
 assert(!full_block && !refused);
 if(command==4)assert(bb_session_undo);
}
static void quick_undo(void)
{
 assert(bb_session_undo);bb_session_undo();
 assert(!bb_session_undo && !full_block && !refused);
}
static const char *quick_group(void){return game_name;}
#include "quick_script.h"

PcsxConfig Config;
static struct { bool pending; } boot_bios;
static struct { char file[2]; unsigned crc; } active_bios;
static void reset_with_choice(void){assert(false);}
static bool load_pick(const char *file,unsigned crc){(void)file;(void)crc;retro_reset();return true;}
#include "reset.inc"

static void quick_then_pause(void)
{
 g_new3ds=true;
 state_slot=2;
 states_token_t tok;
 u32 saved;
 assert(state_probe(game_name,2,&saved,&tok,true,0));
 quick_command(4);
 quick_play(0x59);
 states_token_t stale=tok;
 stale.crc++;
 state_load(&stale);
 assert(bb_session_undo && live_tag==0x59);
 state_load(&tok);
 assert(!bb_session_undo && undo.what==UNDO_LOAD && live_tag==0x72);
 assert(undo_run() && live_tag==0x59);

 quick_command(4);
 quick_play(0x61);
 unsigned long original=quick_digest("game.st2");
 slot_save_over(&tok);
 assert(!bb_session_undo && undo.what==UNDO_SAVE && quick_digest("game.st2")!=original);
 assert(!undo_run() && undo.redo && quick_digest("game.st2")==original && live_tag==0x61);

 quick_command(4);
 quick_play(0x67);
 save_ref_t copy;
 assert(safety_copy(HIST_RESET,NULL,&copy));
 expect_card_reset=true;
 __wrap_psxMemReset();
 undo_set(UNDO_RESET,-1,&copy);
 assert(!bb_session_undo && !live_tag && undo_run() && live_tag==0x67);

 /* The two Backups results reach the same production load and reset hooks. */
 quick_command(4);
 quick_play(0x69);
 ring_restore(&copy.e);
 assert(!bb_session_undo && undo.what==UNDO_RESTORE && quick_live()==0x67);
 assert(undo_run() && quick_live()==0x69);
 quick_command(4);
 quick_play(0x6a);
 hist_entry_t card={0};
 card_put_back(&card);
 assert(!bb_session_undo && undo.what==UNDO_RESET && !quick_live());
 assert(undo_run() && quick_live()==0x6a);
}
