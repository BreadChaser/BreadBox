#pragma once

#include "bb_forwarder_media.h"

// Decode a baseline DCT JPEG image from memory, downscaling streaming MCU rows
// to fit inside max_dim x max_dim as top-down RGB565. Strict 4096x4096 & 4 MiB cap.
bool fw_jpeg_decode_rgb565(const uint8_t *data, size_t size, unsigned max_dim,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc,
	uint16_t **out_pixels, unsigned *out_w, unsigned *out_h);

// Fit/resample top-down RGB565 pixels into a 48x48 RGB565 Home Menu icon.
bool fw_rgb565_to_icon(const uint16_t *src, unsigned sw, unsigned sh,
	uint16_t dst[BB_FORWARDER_ICON_PIXELS], bool crop);

// Convert packed R<<24|G<<16|B<<8|A (covers_png_decode format) into RGB565.
void fw_rgba_u32_to_rgb565(const uint32_t *src, uint16_t *dst, unsigned count);
