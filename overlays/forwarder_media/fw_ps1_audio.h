#pragma once

#include "bb_forwarder_media.h"

typedef struct {
	void *ctx;
	// Returns 0 on success: tn[0]=first track (1), tn[1]=last track (1..99).
	int (*tracks)(void *ctx, uint8_t tn[2]);
	// Returns 0 on success: msf[0..2] = {min, sec, frame}; track 0 = lead-out.
	int (*track_time)(void *ctx, int track, uint8_t msf[3]);
	// Reads 2352-byte raw sector at LBA (LBA 0 = MSF 00:02:00). True on success.
	bool (*read_raw)(void *ctx, uint32_t lba, uint8_t raw[2352]);
	// Optional cancel hook (e.g. B button).
	bool (*canceled)(void *ctx);
} fw_ps1_disc_io;

// Fast-path (<1 s) PS1 direct CD-DA and CD-XA ADPCM audio extractor.
// Scans audio tracks (track 2+) first, then ISO9660 XA/STR audio sectors.
// Returns number of extracted clips (0 if no usable audio found -> caller falls back to turbo boot).
unsigned fw_ps1_extract_audio(const fw_ps1_disc_io *io, unsigned target_rate, unsigned max_clips,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc, bb_fw_clip_set *out);
