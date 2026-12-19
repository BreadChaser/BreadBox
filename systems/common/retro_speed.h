/* Fast forward and rewind for systems that run in the shared libretro runner (retro_ctr.c). GPL-2.0-or-later.
 * Only in builds with BB_RETRO_SPEED (Game Boy builds). The keys are the app's two hotkey pairs (Select+R fast
 * forward, Select+L rewind unless the player chose others); this module only decides what the keys mean for one
 * frame: the runner passes the pairs' masks in, so nothing here reads the device. Main thread only. */
#ifndef BB_RETRO_SPEED_H
#define BB_RETRO_SPEED_H
#ifdef BB_RETRO_SPEED
#include <stdbool.h>
#include <stdint.h>
#define BB_SPEED_FF_EXTRA 3          /* more frames per shown frame while fast-forwarding (as GBA and PS1) */
#define BB_SPEED_RESTART (-2)        /* bb_speed_back: failed half-way, the game must be restarted */
#define BB_SPEED_BACK_REFUSED (-3)  /* bb_speed_back: the card did not take the game's save (its notice is up): no step, say nothing */
enum { BB_SPEED_REWIND_OFF, BB_SPEED_REWIND_STEPPED, BB_SPEED_REWIND_END, BB_SPEED_REWIND_FAILED, BB_SPEED_REWIND_REFUSED };

void bb_speed_begin(uint32_t held, bool slow_capture);                                  /* the game and its Continue state loaded */
void bb_speed_pause(uint32_t held);                                  /* back from the pause card */
uint32_t bb_speed_input(uint32_t held,uint32_t ff_mask,uint32_t rewind_mask);   /* returns the buttons the game gets */
bool bb_speed_ff(void);
bool bb_speed_rewinding(void);
int bb_speed_rewind_frame(bool *restart);                            /* BB_SPEED_REWIND_*, once per shown frame */
void bb_speed_capture(void);                                         /* after each emulated frame, not while stepping back */
void bb_speed_reset(void);                                           /* a state was loaded or the game reset */
void bb_speed_ff_next(void);                                         /* the pause card's Fast forward row: starts when it closes */
int bb_speed_back(void);                                   /* pause card rewind: steps made, 0 none, -1 failed, BB_SPEED_RESTART */
unsigned bb_speed_history_kib(void);
#endif
#endif
