#pragma once

#include "bb_forwarder_arg.h"

typedef struct {
	void *ctx;
	int count;
	bool (*hint_matches)(void *, int row, const char *hint);
	bool (*identity)(void *, int row, uint8_t out[32]);
	bool (*canceled)(void *);
} bb_forwarder_catalog;

enum { BB_FW_SEARCH_MISSING = -1, BB_FW_SEARCH_CANCELED = -2 };

// Searches only rows published by the configured library and returns the first
// row whose identity is verified: the rows the hint names first, then (all) the
// rest. all=false computes no identity of any other game.
int bb_forwarder_find(const bb_forwarder_catalog *, const uint8_t arg[BB_FORWARDER_ARG_SIZE], bool all);
