#pragma once

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "bb_forwarder.h"

enum {
	BB_FW_CLIP_RATE = 22050,
	BB_FW_CLIP_RATE_LOW = 16000,
	BB_FW_CLIP_SECONDS = 3,
	BB_FW_CLIP_MAX_FRAMES = BB_FW_CLIP_RATE * BB_FW_CLIP_SECONDS,
	BB_FW_CLIP_FADE_MS = 150,
	BB_FW_CLIP_MAX_SLOTS = 4,

	BB_FW_ART_DIM = 128,
	BB_FW_ICON_DIM = BB_FORWARDER_ICON_WIDTH,

	BB_FW_WAV_MAX_BYTES = 16u * 1024u * 1024u,
	BB_FW_IMG_MAX_BYTES = 4u * 1024u * 1024u,
	BB_FW_QR_IMG_MAX_BYTES = 2u * 1024u * 1024u,
	BB_FW_IMG_MAX_DIM = 4096u,

	BB_FW_TURBO_WALL_MS = 7000u,
};

typedef struct {
	int16_t *samples;
	unsigned frames;
	unsigned rate;
	unsigned score;
} bb_fw_clip;

typedef struct {
	bb_fw_clip clips[BB_FW_CLIP_MAX_SLOTS];
	unsigned count;
	bool canceled;
	bool fast_path;
} bb_fw_clip_set;

typedef void *(*bb_fw_alloc_fn)(size_t);
typedef void (*bb_fw_dealloc_fn)(void *);

// Streaming sink handed to universal turbo-boot sound extractors.
typedef struct {
	void *ctx;
	bool (*push)(void *ctx, const int16_t *stereo_pcm, size_t frames, unsigned sample_rate);
	bool (*enough)(void *ctx);
	bool (*canceled)(void *ctx);
} bb_fw_turbo_sink;

typedef bool (*bb_fw_turbo_extract_fn)(const char *path, const bb_fw_turbo_sink *sink);
