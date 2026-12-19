#pragma once

#include "bb_forwarder_media.h"

typedef struct {
	void *ctx;
	size_t (*read)(void *ctx, void *dst, size_t bytes);
	bool (*seek)(void *ctx, size_t offset);
	size_t file_size;
} fw_wav_reader;

// Decode a bounded RIFF/WAVE 16-bit PCM mono/stereo file, resample to target_rate
// (22050 or 16000 Hz) mono PCM16, cap at 3 seconds, and apply smooth fade-out.
// Rejects malformed, non-PCM, truncated, or oversized (> BB_FW_WAV_MAX_BYTES) files.
bool fw_wav_load_stream(const fw_wav_reader *reader, unsigned target_rate,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc, bb_fw_clip *out);

// Convenience wrapper for in-memory WAV buffers.
bool fw_wav_load_memory(const uint8_t *data, size_t size, unsigned target_rate,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc, bb_fw_clip *out);
