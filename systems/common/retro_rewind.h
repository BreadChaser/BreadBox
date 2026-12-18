/* Rewind history for libretro-hosted systems. GPL-2.0-or-later.
 * Same engine as PS1's systems/ps1/rewind.c (XOR run deltas, ring of about
 * `budget` bytes, comparing/compressing on a worker core), with the state
 * calls supplied by the system. Main thread only, except the worker. */
#ifndef BB_RETRO_REWIND_H
#define BB_RETRO_REWIND_H
#include <stdbool.h>
#include <stddef.h>
#include "bb_system.h"
#define BB_REWIND_INTERVAL 10   /* emulated frames between captures (6 per second) */
typedef struct {
 size_t (*size)(void);
 bool (*save)(void *buf,size_t n);
 bb_state_result (*load)(const void *buf,size_t n);   /* BB_STATE_PARTLY: half-restored */
} bb_rewind_ops;
/* false: not enough memory or no worker core (rewind stays off) */
bool bb_rewind_start(const bb_rewind_ops *ops,size_t budget,int core);
#ifdef BB_RETRO_SPEED
/* The same engine over one block the caller made once (any alignment, `bytes` long, kept until bb_rewind_stop
 * returns): the two newest states, the compressing scratch and the ring of deltas are all carved out of it, and
 * nothing is allocated or freed while playing; a full ring drops its oldest steps. False (and nothing started) when
 * the block cannot hold two states, the scratch and BB_REWIND_BLOCK_RING of history, or no worker core. BB_REWIND_INLINE encodes on the caller at a lower capture rate. */
enum { BB_REWIND_INLINE = -1, BB_REWIND_OLD_INTERVAL = 30 };
#define BB_REWIND_BLOCK_RING (32u * 1024)
size_t bb_rewind_block_need(size_t state_size);   /* bytes for the working copies, without the ring */
bool bb_rewind_start_block(const bb_rewind_ops *ops,void *block,size_t bytes,int core);
#endif
void bb_rewind_stop(void);
bool bb_rewind_active(void);
void bb_rewind_capture(void);   /* after each emulated frame */
/* one step back: 1 done, 0 the history is used up, -1 the step could not be
 * loaded (history dropped; *result says whether the game was half-restored) */
/* 1 a step back, 0 none to go back to, -1 failed, BB_REWIND_REFUSED: the save the game just made did not reach the card (no step, no history
 * used; the card's own notice is up: callers say nothing of their own, and the next step asks again) */
#define BB_REWIND_REFUSED (-3)
int bb_rewind_step(bb_state_result *result);
void bb_rewind_reset(void);     /* a state was loaded or the game reset */
size_t bb_rewind_bytes(void);   /* history held now */
#endif
