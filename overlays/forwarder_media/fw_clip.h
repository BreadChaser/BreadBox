#pragma once

#include "bb_forwarder_media.h"

enum {
	FW_CLIP_SILENCE_RMS = 260,
	FW_CLIP_MIN_MS = 500,
};

typedef struct {
	unsigned target_rate;
	unsigned max_clips;
	unsigned max_frames;
	unsigned min_frames;
	unsigned gap_frames;
	unsigned gap_left;
	unsigned total_out_frames;
	bb_fw_alloc_fn alloc;
	bb_fw_dealloc_fn dealloc;

	// Resampler state (Q16 fractional position in source stream).
	unsigned src_rate;
	uint64_t frac_pos;
	int16_t prev_sample;
	bool has_prev;

	// Staging buffer for current candidate 3-second clip.
	int16_t *stage;
	unsigned stage_len;
	bool stage_active;
	uint64_t win_energy;
	unsigned win_count;

	// Accepted clips.
	bb_fw_clip clips[BB_FW_CLIP_MAX_SLOTS];
	unsigned count;
} fw_clip_collector;

// Integer RMS of PCM16 mono samples.
uint32_t fw_clip_rms(const int16_t *samples, unsigned frames);

// Smooth fade-in (~5 ms) and smooth cubic fade-out (~150 ms) in place.
void fw_clip_apply_fade(int16_t *samples, unsigned frames, unsigned rate);

// Gentle normalization for quiet clips (never clips or amplifies silence).
void fw_clip_normalize(int16_t *samples, unsigned frames);

// Initialize streaming collector. target_rate must be 22050 or 16000.
bool fw_clip_collector_init(fw_clip_collector *c, unsigned target_rate, unsigned max_clips,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc);

// Reset only the resampler/staging state when switching tracks/channels (keeps accepted clips).
void fw_clip_collector_break(fw_clip_collector *c);

// Push interleaved PCM16 (channels = 1 or 2) at src_rate Hz.
bool fw_clip_collector_push(fw_clip_collector *c, const int16_t *pcm, unsigned frames,
	unsigned channels, unsigned src_rate);

// True once enough distinct clips and emulated audio have been captured.
bool fw_clip_collector_enough(const fw_clip_collector *c);

// Finalize staging clip, apply normalization + fade-out, transfer ownership to out.
void fw_clip_collector_finish(fw_clip_collector *c, bb_fw_clip_set *out);

// Free any un-transferred buffers owned by the collector.
void fw_clip_collector_free(fw_clip_collector *c);

// Free all clip buffers in a clip set.
void fw_clip_set_free(bb_fw_clip_set *set, bb_fw_dealloc_fn dealloc);
