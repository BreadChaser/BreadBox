#ifndef BB_SETUP_H
#define BB_SETUP_H
#include <stdbool.h>
#include <stdint.h>

typedef enum { BB_WORK_GAMES, BB_WORK_SAVES, BB_WORK_BOX_ART, BB_WORK_SPINE_LOGOS, BB_WORK_GAME_DATA, BB_WORK_COUNT } bb_work_kind;
typedef enum { BB_WORK_IDLE, BB_WORK_WAITING, BB_WORK_ACTIVE, BB_WORK_DONE, BB_WORK_FAILED } bb_work_state;

typedef struct {
 bb_work_state state;
 bool total_known;
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
 bool receipt_failed;
#endif
 unsigned done, total, failed, unchecked, retained;
 char title[128], file[48];
} bb_setup_save_progress;

void bb_setup_arm(bool first_scan,bool move_saves);
bool bb_setup_needs_save_move(void);
void bb_setup_saves_start(void);
bool bb_setup_tick(void);
bool bb_setup_moving_saves(void);
bool bb_setup_saves_busy(void);   /* folder builds: the save move batch is running */
void bb_setup_dismiss(void);
void bb_setup_leave(void);        /* folder builds: Back during the save move: the move goes on behind the menu */
void bb_setup_poll_saves(void);
void bb_menu_saves_hold(bool on);        /* folder builds: game Settings / Save Slots open (nests) */
bool bb_menu_saves_held(void);
unsigned bb_menu_saves_generation(void); /* changes at every hold: the batch's plan may be stale */
bool bb_menu_saves_clear(unsigned generation);   /* no hold, none since generation, no settings write pending */
void bb_menu_saves_wait(bool backoff);           /* the batch between items: until no hold and no settings write */  /* folder builds: the save move polled on every menu frame (bb_index_publish, from ui_begin) */
void bb_setup_read_saves(bb_setup_save_progress *progress);
void bb_background_work_open(void (*top)(void *),void *context);

#endif
