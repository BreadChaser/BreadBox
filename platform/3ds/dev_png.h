#pragma once
#include <stddef.h>

enum { SHOT_BLOCK = 8192 };
typedef struct shot_block {
	struct shot_block *next;
	unsigned used;
	unsigned char data[SHOT_BLOCK + 12 + 33 + 12]; /* IDAT, first IHDR and final IEND */
} shot_block;

shot_block *shot_encode(const unsigned char *pixels, unsigned width, unsigned height, size_t *bytes);
void shot_free(shot_block *block);
