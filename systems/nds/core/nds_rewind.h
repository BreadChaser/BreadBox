/* Single-baseline streaming XOR-RLE rewind for Nintendo DS (~5.1 MiB fixed overhead
 * vs 17.6 MiB for BreadBox's shared 3.5x retro_rewind.c). GPL-2.0-or-later. */
#ifndef BB_NDS_REWIND_H
#define BB_NDS_REWIND_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "nds_core.h"

#define BB_NDS_REWIND_DEFAULT_RING_BYTES (3u * 1024u * 1024u)
#define BB_NDS_REWIND_INTERVAL           10u /* 6 snapshots/sec at 59.83 fps -> 60 = 10s */
#define BB_NDS_REWIND_POP_DIV            4u  /* pop every 4th held frame (~15 snaps/s = 2.5x reverse) */
#define BB_NDS_SAVE_QUEUE_INTERVAL       180u /* periodic battery save queue every 3s */

typedef struct bb_nds_rewind bb_nds_rewind;

typedef struct {
	size_t   base_bytes;        /* single baseline snapshot (~4.79 MiB, excludes battery) */
	size_t   ring_bytes;        /* circular XOR-RLE delta ring */
	size_t   ring_used;         /* bytes currently occupied in ring */
	unsigned snapshots;         /* number of rewindable steps currently stored */
	size_t   last_delta_bytes;  /* compressed byte size of most recent snapshot */
	uint32_t last_dirty_pages;  /* 4 KiB Main RAM pages scanned on most recent push */
	uint64_t total_pushes;
	uint64_t dropped_oldest;
} bb_nds_rewind_stats;

/* Video-mode-agnostic per-frame cadence controller shared by both PICA and CPU routes. */
typedef struct {
	uint32_t live_frames;
	uint32_t rewind_held_frames;
} bb_nds_frame_cadence;

typedef struct {
	bool do_rewind_pop;
	bool do_emulate_frame;
	bool do_rewind_push;
	bool do_save_queue;
} bb_nds_frame_actions;

void bb_nds_cadence_reset(bb_nds_frame_cadence *c);
bb_nds_frame_actions bb_nds_cadence_step(bb_nds_frame_cadence *c, bool rewind_held, bool has_rewind);

bb_nds_rewind *bb_nds_rewind_create(size_t ring_bytes);
void bb_nds_rewind_destroy(bb_nds_rewind *rw);
void bb_nds_rewind_reset(bb_nds_rewind *rw);

/* Stream live DS state directly against the single baseline, skipping clean 4 KiB Main RAM
 * pages and unchanged VRAM banks in O(1). Never snapshots cartridge battery memory. */
bool bb_nds_rewind_push(bb_nds_rewind *rw, bb_nds *nds);

/* Pop the newest delta, XOR-apply in-place onto the baseline, and restore nds while
 * strictly preserving cartridge battery data and clearing backup SPI WEL/transaction state. */
bool bb_nds_rewind_pop(bb_nds_rewind *rw, bb_nds *nds);

unsigned bb_nds_rewind_depth(const bb_nds_rewind *rw);
void bb_nds_rewind_get_stats(const bb_nds_rewind *rw, bb_nds_rewind_stats *out);

#endif
