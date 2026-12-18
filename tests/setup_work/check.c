#include <assert.h>
#include <string.h>
#include "bb_index.h"
#include "bb_setup.h"
#include "games_dir.h"

static bb_games_dir_probe discovery;
static bb_index_status_t scan;
static bool cache;
static bb_setup_save_progress move;
static unsigned move_starts;

bb_games_dir_probe bb_games_dir_discover_poll(void){return discovery;}
bb_index_status_t bb_index_scan_progress(char *folder,size_t cap,unsigned *found,bool *has_cache)
{
 assert(!folder && !cap);
 *found=0;
 *has_cache=cache;
 return scan;
}
void bb_setup_saves_start(void){move_starts++;}
void bb_setup_read_saves(bb_setup_save_progress *progress){*progress=move;}
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
static bool cancelled;
static unsigned checkpoints, settings_busy;
bool bb_index_cancelled(void){return cancelled;}
bool bb_index_move_checkpoint(void){checkpoints++;if(settings_busy)settings_busy--;return false;}   /* a queued job ran */
bool bb_later_settings_idle(void){return !settings_busy;}
bool bb_save_final_failed(void){return false;}
#endif

int main(void)
{
 discovery=BB_GAMES_DIR_CHECKING;
 bb_setup_arm(true,false);
 assert(bb_setup_tick() && !bb_setup_moving_saves());
 bb_setup_dismiss();
 assert(!bb_setup_tick());
 discovery=BB_GAMES_DIR_FOUND;
 scan=BB_INDEX_SCANNING;
 assert(!bb_setup_tick());

 /* No migration starts until the worker finishes its cache write. */
 bb_setup_arm(true,true);
 cache=true;
 assert(bb_setup_tick() && bb_setup_moving_saves() && !move_starts);
 bb_setup_dismiss();
 assert(bb_setup_tick() && bb_setup_moving_saves() && !move_starts);
 scan=BB_INDEX_COMPLETE;
 move.state=BB_WORK_WAITING;
 assert(bb_setup_tick() && bb_setup_moving_saves() && move_starts==1);
 move.state=BB_WORK_ACTIVE;
 assert(bb_setup_tick());
 move.state=BB_WORK_DONE;
 assert(!bb_setup_tick() && !bb_setup_moving_saves());

 bb_setup_arm(false,false);
 discovery=BB_GAMES_DIR_CHECKING;
 assert(!bb_setup_tick());  /* warm discovery stays in the background */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 /* Folder builds: Back during the save move leaves Setup; the move is still polled until it ends, from every menu
  * screen (the index poll), so one a launch stopped (waiting again) is admitted again in the Library too. */
 bb_setup_arm(false,true);
 discovery=BB_GAMES_DIR_FOUND;
 scan=BB_INDEX_COMPLETE;
 cache=false;
 move.state=BB_WORK_ACTIVE;
 assert(bb_setup_tick() && bb_setup_moving_saves());
 bb_setup_leave();
 unsigned starts=move_starts;
 assert(!bb_setup_tick() && bb_setup_moving_saves() && move_starts==starts+1);
 bb_setup_poll_saves();
 move.state=BB_WORK_WAITING;
 bb_setup_poll_saves();
 assert(move_starts==starts+3 && bb_setup_moving_saves() && !bb_setup_tick());
 move.state=BB_WORK_DONE;
 bb_setup_poll_saves();
 assert(!bb_setup_moving_saves());
 bb_setup_poll_saves();
 assert(move_starts==starts+5);   /* ended: no longer polled */

 /* Menus that hold saves (game Settings, Save Slots): holds nest, each one moves the generation; the batch's wait
  * between items services queued jobs until a queued settings write has landed, and a launch's or close's cancel
  * ends it at once even while a menu holds. */
 unsigned generation=bb_menu_saves_generation();
 assert(!bb_menu_saves_held());
 bb_menu_saves_hold(true);
 bb_menu_saves_hold(true);
 assert(bb_menu_saves_held() && bb_menu_saves_generation()==generation+2);
 bb_menu_saves_hold(false);
 assert(bb_menu_saves_held());
 cancelled=true;
 bb_menu_saves_wait(false);
 cancelled=false;
 bb_menu_saves_hold(false);
 assert(!bb_menu_saves_held());
 settings_busy=3;
 checkpoints=0;
 bb_menu_saves_wait(false);
 assert(!settings_busy && checkpoints==3);
 bb_menu_saves_wait(false);
 assert(checkpoints==3);   /* nothing held, nothing written: no wait */
 /* The batch's check under the lease: clear only with no hold, no hold since its generation, no settings write. */
 generation=bb_menu_saves_generation();
 assert(bb_menu_saves_clear(generation));
 bb_menu_saves_hold(true);
 assert(!bb_menu_saves_clear(generation) && !bb_menu_saves_clear(generation+1));
 bb_menu_saves_hold(false);
 assert(!bb_menu_saves_clear(generation) && bb_menu_saves_clear(generation+1));   /* opened and closed since */
 settings_busy=1;
 assert(!bb_menu_saves_clear(generation+1));
 settings_busy=0;
 cancelled=true;checkpoints=0;
 bb_menu_saves_wait(true);
 assert(!checkpoints);   /* a launch's cancel: no nap, no wait */
 cancelled=false;
#endif
}
