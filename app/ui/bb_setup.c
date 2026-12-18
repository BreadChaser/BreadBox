/* GPL-2.0-or-later. Setup can close while an index scan is in progress.
 * A save move still owns Setup until its worker settles, except in folder builds: there Back leaves it during the
 * move too, which goes on behind the menu and is polled on every menu frame (bb_index_publish, from ui_begin), so a move a launch
 * stopped is admitted again wherever the player is. */
#include "bb_setup.h"
#include "bb_index.h"
#include "bb_save.h"
#include "cold_code.h"
#include "games_dir.h"
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
bool bb_later_settings_idle(void);   /* bb_save.c */
#ifdef __3DS__
#include <3ds.h>
#else
#include <time.h>
#endif
#endif
BB_MENU_OBJECT_TEXT_CONST;

enum { SETUP_SCAN=1, SETUP_SAVES=2, SETUP_LEFT=4 };
static unsigned char startup_work BB_LATE_BSS;

void bb_setup_arm(bool first_scan,bool move_saves)
{
 startup_work=(first_scan?SETUP_SCAN:0) | (move_saves?SETUP_SAVES:0);
}

bool bb_setup_moving_saves(void)
{
 return (startup_work&SETUP_SAVES)!=0;
}

void bb_setup_dismiss(void)
{
 startup_work&=~SETUP_SCAN;
}

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
void bb_setup_leave(void)
{
 bb_setup_dismiss();
 if(startup_work&SETUP_SAVES)startup_work|=SETUP_LEFT;
}

void bb_setup_poll_saves(void)
{
 if(startup_work&SETUP_SAVES)(void)bb_setup_tick();
}

/* A menu that reads or writes one game's saves or settings outside the journal (game Settings, Save Slots) holds the
 * move while open, nested or not. The batch checks the hold again under the game's lease before it publishes
 * (bbp_route_game_folder), so a menu that took the hold first always wins; the generation tells the batch that
 * what it planned may have changed. */
static int menu_holds BB_LATE_BSS;
static unsigned menu_generation BB_LATE_BSS;
void bb_menu_saves_hold(bool on)
{
 if(on)__atomic_add_fetch(&menu_generation,1,__ATOMIC_SEQ_CST);
 __atomic_add_fetch(&menu_holds,on?1:-1,__ATOMIC_SEQ_CST);
}
bool bb_menu_saves_held(void){return __atomic_load_n(&menu_holds,__ATOMIC_SEQ_CST)>0;}
unsigned bb_menu_saves_generation(void){return __atomic_load_n(&menu_generation,__ATOMIC_SEQ_CST);}
/* The batch's check under the game's lease: no menu holds, none opened since `generation` (it may have queued a
 * write and closed meanwhile), and no settings write is queued or running. */
bool bb_menu_saves_clear(unsigned generation)
{
 return !bb_menu_saves_held() && bb_menu_saves_generation()==generation && bb_later_settings_idle() && !bb_save_final_failed();
}

/* The batch between its items (index worker): it waits while a menu holds or a settings write is queued or running,
 * running queued index jobs meanwhile; a launch, close or shutdown (the index stopping) ends the wait at once. */
static void nap(void)
{
 if(bb_index_move_checkpoint())return;   /* a queued job ran: that was the pause */
#ifdef __3DS__
 svcSleepThread(20000000LL);
#else
 struct timespec ts={0,20000000L};nanosleep(&ts,NULL);
#endif
}
void bb_menu_saves_wait(bool backoff)
{
 if(backoff && !bb_index_cancelled())nap();   /* the game's lease was taken by another owner: come back later */
 while(!bb_index_cancelled() && (bb_menu_saves_held() || !bb_later_settings_idle()))nap();
}
#endif

/* The save-folder lane will supply this from its worker. Until that route is
 * linked, the existing save layout remains authoritative. */
#if (!defined(BB_NEW_GAME_FOLDERS) || !BB_NEW_GAME_FOLDERS) && !defined(BB_SETUP_TEST)
bool bb_setup_needs_save_move(void){return false;}
void bb_setup_saves_start(void){}
void bb_setup_read_saves(bb_setup_save_progress *progress)
{
 *progress=(bb_setup_save_progress){0};
}
#endif

bool bb_setup_tick(void)
{
 bb_games_dir_probe discovery=bb_games_dir_discover_poll();
 if(!startup_work)return false;
 unsigned found;
 bool cache;
 bb_index_status_t scan=bb_index_scan_progress(NULL,0,&found,&cache);
 bool checking=discovery==BB_GAMES_DIR_CHECKING || scan==BB_INDEX_SCANNING;
 if(!checking || (cache && discovery!=BB_GAMES_DIR_CHECKING))bb_setup_dismiss();
 if(bb_setup_moving_saves() && !checking){
  bb_setup_saves_start();
  bb_setup_save_progress saves;
  bb_setup_read_saves(&saves);
  if(saves.state!=BB_WORK_WAITING && saves.state!=BB_WORK_ACTIVE)
   startup_work&=~SETUP_SAVES;
 }
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 if(!(startup_work&SETUP_SAVES))startup_work&=~SETUP_LEFT;
 return (startup_work&SETUP_SCAN) || (startup_work&(SETUP_SAVES|SETUP_LEFT))==SETUP_SAVES;   /* left: polled only */
#else
 return startup_work!=0;
#endif
}
