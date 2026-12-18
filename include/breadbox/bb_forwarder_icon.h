#pragma once

#include "bb_forwarder.h"
#include "spine_logo_types.h"

// Convert a 256×256 tiled CV2 texture with an active w×h rectangle.
bool bb_forwarder_cover_pixels(const uint16_t *tiled, unsigned w, unsigned h,
	uint16_t icon[BB_FORWARDER_ICON_PIXELS]);
// The shelf logo exactly as the cover worker's cover_t holds it (the resident module checks the layout),
// so the worker can hand its record over without copying. No logo: the pointer or its data is NULL.
typedef struct {
	uint8_t *data;
	uint16_t w, h;
	bool lowres;
	uint8_t light, publisher;
} bb_forwarder_logo_cover;
// The cover and shelf logo are borrowed only for this call. Either can be missing.
typedef bool (*bb_forwarder_icon_convert)(const uint16_t *, unsigned, unsigned, uint16_t *,
                                          const bb_forwarder_logo_cover *);
bool covers_forwarder_icon(int cover_id, uint16_t icon[BB_FORWARDER_ICON_PIXELS], bb_forwarder_icon_convert);
