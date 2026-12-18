#pragma once

#include "bb_forwarder_media.h"

// Parse a BreadBox snapshot thumbnail (.thm): supports both BBTHUMB1 (shared save service)
// and P3TH (PS1 savestates.c). Resizes to fit inside max_dim x max_dim RGB565.
bool fw_snapshot_decode(const uint8_t *data, size_t size, unsigned max_dim,
	bb_fw_alloc_fn alloc, uint16_t **out_pixels, unsigned *out_w, unsigned *out_h);
