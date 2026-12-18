#pragma once

#include "bb_forwarder_media.h"

enum {
	FW_QR_MAX_TEXT = 512,
	FW_QR_MAX_HOST = 128,
};

// Validate an image URL (http:// or https://), reject whitespace/control/credentials/bad host,
// and extract the host name for player consent before downloading.
bool fw_qr_validate_url(const char *raw, char url_out[FW_QR_MAX_TEXT], char host_out[FW_QR_MAX_HOST]);

// Decode a QR code (versions 1..10, ECC L/M/Q/H, byte/alphanumeric/numeric modes)
// from a top-down RGB565 camera frame.
bool fw_qr_decode_rgb565(const uint16_t *frame, unsigned w, unsigned h,
	bb_fw_alloc_fn alloc, bb_fw_dealloc_fn dealloc,
	char out[FW_QR_MAX_TEXT]);
