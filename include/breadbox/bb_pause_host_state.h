/* App-owned Pause & Dialog session state shared with romfs:/modules/ingame.bbp.
 * Lives permanently in BreadBox.elf BSS so gameplay hot paths (bb_pause_active,
 * APT suspend/restore, notices, Continue note, Quit mark, last picture) never
 * load ingame.bbp and zero state is lost across transient unload/poison.
 * GPL-2.0-or-later. */
#ifndef BB_PAUSE_HOST_STATE_H
#define BB_PAUSE_HOST_STATE_H
#include <stdbool.h>
#include <stdint.h>
#include "bb_pause.h"
#include "bb_save.h"

typedef struct {
 bb_pause_config config;
 bool paused;
 bool quit_chosen;
 bool went_back;
 bool continue_older;
 const char *session_continue_note;
 char notice[192];
 uint64_t notice_until;
 bb_pause_point pause_point;
 uint32_t undo_time;
 struct { unsigned file_plus_one; uint32_t crc, saved; } undo_card;
 bool undo_ready, undo_delete, undo_checked;
 unsigned menu_row, state_slot;
 flist_t menu_list;
 int closing_row, pressed_row;
 int *open_card_row;
 struct { const char *title; void (*box)(float *); void (*game)(void *); } paused_scene;
 uint16_t *quit_px;
 unsigned quit_w, quit_h;
 void (*pick_bg)(void *);
 void *pick_bg_ud;
} bb_pause_host_state;

bb_pause_host_state *bb_pause_host_state_get(void);
#endif
