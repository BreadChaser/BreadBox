#pragma once
#include <stdbool.h>
#define BB_COVER_TRANSFERS 3
typedef enum {
	BB_ART_NO_TRANSFER, BB_ART_BOX_TRANSFER, BB_ART_SPINE_TRANSFER, BB_ART_SYSTEM_TRANSFER, BB_ART_DATA_TRANSFER
} bb_art_transfer_kind;
typedef struct {
	bb_art_transfer_kind kind;
	int game;
	unsigned bytes, size;
	char title[128];
} bb_art_transfer;
typedef struct { unsigned total, ready, missing, unverified; bool planned, offline; } bb_cover_totals;
