static void undo_quick_load(void){assert(0);}
/* Exercise the shared session boundaries and the cartridge Pause controller
 * together. The PlayStation fixture checks the producer of this callback. */
#include "bb_session_undo.h"
const bb_system_t *const bb_systems[]={NULL};
const unsigned bb_system_count=0;
bool bb_platform_release_menu(void){return true;}
void bb_platform_restore_menu(void){}
bool bb_platform_claim(const bb_system_t *s){return s!=NULL;}
bool bb_platform_budget(const bb_system_t *s){return s!=NULL;}
void bb_platform_drop(void){}
static bb_system_t quick_system;
static const char *quick_group(void){static char group[32];snprintf(group,sizeof group,"%s-%s",quick_system.id,quick_system.id);return group;}
static void quick_play(unsigned tag){memset(core_state,tag,sizeof(core_state));}
static unsigned quick_live(void){return core_state[0];}
static void quick_setup(char fixed[][512],char quick[512])
{
 const char *name=quick_system.id;
 bb_system_t ps1={.abi=BB_SYSTEM_ABI,.models=BB_MODEL_ALL,.id="ps1"};
 assert(bb_session_begin(&ps1,NULL));
 bb_session_undo=undo_quick_load;
 bb_session_end();
 assert(!bb_session_undo);
 quick_system.abi=BB_SYSTEM_ABI;
 quick_system.models=BB_MODEL_ALL;
 assert(bb_session_begin(&quick_system,NULL));
 start_game_for(&quick_system,name,0x5959);
 rows_build();
 assert(!bb_session_undo && items[1].kind==K_SAVE);
 for(int i=0;i<BB_SLOTS;i++) {
  seed(i,0x70+i);
  snprintf(fixed[i],512,"%s/%s.state%d",dir,name,bb_slot_file(i));
 }
 quick_play(0x33);
 assert(bb_save_state(BB_SLOT_CONTINUE,true));
 bb_save_settle();
 snprintf(fixed[BB_SLOTS],512,"%s/%s.state%d",dir,name,BB_SLOT_CONTINUE);
 snprintf(quick,512,"%s/%s.state%d",dir,name,BB_SLOT_QUICK);
}
static void quick_command(unsigned command)
{
 if(command==4){undo_checked=false;undo_delete=true;history_fake_now=time(NULL)-130;}
 quick_expected=command;
 assert(bb_pause_quick(command==2));
 assert(!quick_expected && !strcmp(notice,command==2?quick_saved:quick_loaded));
 if(command==4){
  history_fake_now=0;
  assert(!strcmp(bb_undo_age(),"2 min ago"));
 }
 bb_save_settle();
 if(command==4)assert(undo_checked && !undo_delete && undo_ready && bb_save_exists(BB_SLOT_UNDO));
}
static void quick_undo(void)
{
 rows_build();
 assert(!bb_session_undo && items[1].kind==K_UNDO);
 assert(undo_ready && load_state(BB_SLOT_UNDO));
}
#include "quick_script.h"

static void quick_then_pause(void)
{
 pc_view v={.sel=2};
 bb_slot_token tokens[PC_SLOTS+1]={0};
 uint32_t shown=0;
 quick_command(4);
 quick_play(0x59);
 slot_read(&v,tokens,2,NULL,true);
 assert(board_load_card(&v,tokens,&shown,NULL)==2 && quick_live()==0x72);
 assert(undo_ready && !undo_card.file_plus_one);
 quick_undo();
 assert(quick_live()==0x59);

 quick_command(4);
 quick_play(0x61);
 slot_read(&v,tokens,2,NULL,true);
 bool failed=false;
 assert(board_save_sync(&v,tokens,&tokens[2],&shown,NULL,&failed)==2 && !failed);
 /* A different card can finish writing before the original Undo is used. */
 assert(bb_save_state(file_of(3),true));bb_save_settle();
 assert(undo_ready && undo_card.file_plus_one && undo_saved_card() && quick_live()==0x61);
 assert(load_state(file_of(2)) && quick_live()==0x72);

 quick_command(4);
 quick_play(0x67);
 pause_reset_game();
 quick_play(0);
 assert(undo_ready && !undo_card.file_plus_one);
 quick_undo();
 assert(quick_live()==0x67);

 /* Even when the core refuses Quick, the new safety copy supersedes a
  * previously recorded card. Undo must leave the replacement on disk. */
 slot_read(&v,tokens,2,NULL,true);
 assert(board_save_sync(&v,tokens,&tokens[2],&shown,NULL,&failed)==2 && !failed);
 assert(undo_card.file_plus_one);
 quick_play(0x68);
 reject_quick_load=true;quick_expected=4;
 assert(!bb_pause_quick(false) && !quick_expected);
 reject_quick_load=false;
 assert(undo_ready && !undo_card.file_plus_one);
 quick_play(0x69);
 quick_undo();
 assert(quick_live()==0x68);
 assert(load_state(file_of(2)) && quick_live()==0x67);

 assert(bb_save_runnable());
 for(int game=0;game<2;game++){
  quick_command(4);
  board_fill fill={.job.card=-1};
  int result=-1;
  restore_test_action=game?BACKUP_GAME:BACKUP_STATE;
  assert(board_visit_backups(&v,tokens,&fill,&shown,&result));
  assert(result==PC_CONTINUE && !undo_ready && !undo_delete && !undo_card.file_plus_one);
  restore_test_action=BACKUP_POSTCARDS;
 }
}
