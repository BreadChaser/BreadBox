#pragma once

#include "banner_layout.h"
#include "bb_forwarder_platform.h"

#define BB_FW_STRIP_BYTES (BB_BANNER_SPINE_WIDTH * BB_BANNER_SPINE_HEIGHT * sizeof(uint16_t))

bool bb_forwarder_logo(uint16_t *strip, const char *system, const spine_logo_pixels *logo);
bool bb_forwarder_title(uint16_t *strip, const char *system, const char *title,
			const bb_forwarder_platform *io);
