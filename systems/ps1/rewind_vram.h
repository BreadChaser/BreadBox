#pragma once

// The encoder and capture helpers keep their normal optimisation levels.
#define PS1_REWIND_CONTROL __attribute__((optimize("Oz")))

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include "video_gpu_copy.h"

typedef struct {
	uint16_t *tiles;
	video_gpu_copy_status status;
	bool coarse;
	union {
		uint16_t blocks[32];
		uint32_t tiles[64][4];
	} debt;
} rewind_vram;

enum { REWIND_VRAM_BYTES = 1024 * 512 * 2 };

rewind_vram *rewind_vram_alloc(void);
void rewind_vram_free(rewind_vram *capture);
bool rewind_vram_pending(const rewind_vram *capture);
bool rewind_vram_submit(rewind_vram *capture);
void rewind_vram_begin(rewind_vram *capture);
void rewind_vram_end(void);
bool rewind_vram_finish(const rewind_vram *capture, void *state);
