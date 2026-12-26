#pragma once
#include "app_paths.h"
#include "bb_system.h"
#include <3ds.h>

typedef struct {
 unsigned serial,epoch,key;   /* epoch: the save writer's when the read began; key: the game it was asked for */
 const unsigned *current_serial;
 int done;
 bool ok, thumb, picture, during_save_move;
 const bb_shell_ops *wait_catalog;
 u32 saved;
 char path[PATH_LEN], prefix[PATH_LEN], save[PATH_LEN], title[PATH_LEN];
 bb_path_snapshot moved;
 u16 *pixels, *tv, *card;
 bool baked;const bb_system_t *system;   // the game's system, found here: the stamp never probes on the menu thread
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 unsigned slot;   // the slot whose Continue point this check read (0: not a game folder's)
 unsigned used;   // 0x80 | the occupied slots' bits it read (0: no Slots.ini)
#endif
} continue_job;
void cont_probe(void *arg);
bool bb_home_continue_defer(continue_job *j);
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
unsigned bb_continue_slot_seen(bool reset);   // bb_continue_read.c
const char *bb_continue_seen_state(uint32_t *crc);   // the Continue point it read (base; NULL: none), its checksum
bool bb_slot_picture(u16 *px);   // bb_slot_look.c: that Continue point's own picture, fitted (false: none)
/* The slot of the Continue point Home shows (shown; 0: not a slot folder's): its pills start there, until the player
 * picks one (no second route), and its Continue plays it. */
#define HOME_CONTINUE_SLOT(job, pill, chosen, shown) \
	((void)((shown) = (job)->slot, r15_continue_occupied((job)->used), !(chosen) ? ((pill) = (job)->slot ? (int)(job)->slot : 1) : 0))
/* Home's Continue poll, every frame before its input: the snapshot this frame shows is the one presented last frame
 * (shown), and slots changed anywhere (a slot action on its own screen or the Collection's card, a launch) ask for a
 * fresh check. The page keeps its layout meanwhile: nothing moves under the player's cursor. */
unsigned bb_save_slots_epoch(void);   // bb_slot_look.c
#define HOME_SLOTS_SEEN static unsigned home_slots_seen BB_LATE_BSS; HOME_CONT_SNAPSHOTS
#define HOME_SLOTS_FOLLOW() do { home_cont_shown = home_cont_snap; unsigned e_ = bb_save_slots_epoch(); \
 if (e_ != home_slots_seen) { home_slots_seen = e_; cont_request_refresh(); } } while (0)
#define HOME_SLOTS_SAVE(o) ((o)->cont_slot = home_cont_slot, (o)->cont_slots_seen = home_slots_seen)
#define HOME_SLOTS_RESTORE(i) ((void)(home_cont_slot = (i)->cont_slot, home_slots_seen = (i)->cont_slots_seen))
unsigned bb_continue_used_seen(void);   // bb_continue_read.c
#else
#define HOME_CONTINUE_SLOT(job, pill, chosen, shown) ((void)0)
#define HOME_SLOTS_SEEN HOME_CONT_SNAPSHOTS
#define HOME_SLOTS_FOLLOW() (home_cont_shown = home_cont_snap)
#define HOME_SLOTS_SAVE(o) ((o)->cont_slot = 0u, (o)->cont_slots_seen = 0u)
#define HOME_SLOTS_RESTORE(i) ((void)0)
#endif
#define HOME_CONT_SNAPSHOTS static unsigned home_cont_snap BB_LATE_BSS, home_cont_shown BB_LATE_BSS, home_press_snap BB_LATE_BSS
#define HOME_SLOTS_FRESH() (home_cont_snap++)
/* Keep the last answer visible while checking. A launch or Slots visit may use only a settled snapshot that has
 * already appeared on screen, and the launch must still have that same snapshot after the dim. */
#define HOME_CONT_PRESS() (home_press_snap = home_cont_snap)
#define HOME_CONT_SAME() (home_press_snap == home_cont_snap && home_continue_ready())
#define HOME_CONT_GATE(act) ({ int act_ = (act); act_ == E_CONTINUE && !home_continue_ready() ? (sfx_play(SFX_ERROR), -1) : act_; })
