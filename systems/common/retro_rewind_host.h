/* The rewind history of a libretro-hosted game. GPL-2.0-or-later. Only in builds with BB_RETRO_SPEED (Game Boy builds).
 * The states are the core's own serialized states (retro_rewind.c keeps their differences); this file supplies the
 * state calls for one host and makes the history's ONE block of memory. */
#ifndef BB_RETRO_REWIND_HOST_H
#define BB_RETRO_REWIND_HOST_H
#ifdef BB_RETRO_SPEED
#include <stddef.h>
#include "retro_host.h"
enum {BB_RETRO_REWIND_OFF,BB_RETRO_REWIND_ON,BB_RETRO_REWIND_MEMORY};   /* not asked for / running / asked but not possible */
/* Starts the history for the loaded game of `h` in a block of exactly `bytes` made with one malloc, here, now (0: no rewind,
 * BB_RETRO_REWIND_OFF). The cartridge battery's size comes out of the same block (a step back keeps the battery bytes
 * as they are now). BB_RETRO_REWIND_MEMORY: the block does not hold the game's states, malloc failed, or there is no worker
 * core `core`: nothing was started and nothing is held. BB_REWIND_INLINE runs the history without a worker. */
int bb_retro_rewind_open(bb_retro_host *h,size_t bytes,int core);
void bb_retro_rewind_close(void);   /* stops the history and gives the block back */
#endif
#endif
