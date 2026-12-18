#pragma once

#include "bb_forwarder_arg.h"

#define BB_FORWARDER_TITLE_FIRST UINT64_C(0x000400000FF40000)
#define BB_FORWARDER_TITLE_SLOTS 1024
#define BB_FORWARDER_ICON_WIDTH 48
#define BB_FORWARDER_ICON_PIXELS (BB_FORWARDER_ICON_WIDTH * BB_FORWARDER_ICON_WIDTH)
#define BB_FORWARDER_CIA_MAX (512u * 1024u)

typedef enum {
	BB_FORWARDER_SLOT_FREE,
	BB_FORWARDER_SLOT_OCCUPIED,    // Foreign title or another game's reservation
	BB_FORWARDER_SLOT_OWNED,       // This game's reservation, empty or verified installed
	BB_FORWARDER_SLOT_CONFLICT,    // This game's reservation contains a foreign title
} bb_forwarder_slot;

// Slots are indexed by the Unique ID minus 0x0FF400. Identity is a system-scoped
// SHA-256 digest. Returns zero for exhaustion or inconsistent ownership data.
uint64_t bb_forwarder_title_id(const uint8_t identity[BB_FORWARDER_ID_SIZE],
	const bb_forwarder_slot slots[BB_FORWARDER_TITLE_SLOTS]);

typedef enum {
	BB_FW_RGB565, BB_FW_RGBA8888, BB_FW_RGB565_COMPACT, // old point-sampled shelf insert
} bb_forwarder_picture_format;

typedef struct {
	const void *pixels; // top-down, tightly packed RGB565 or RGBA bytes
	unsigned width, height;
	bb_forwarder_picture_format format;
	bool crop; // fill with center crop, otherwise fit against the case color
} bb_forwarder_picture;

typedef enum {
	BB_FW_SOUND_DEFAULT, BB_FW_SOUND_NONE, BB_FW_SOUND_PCM16,
} bb_forwarder_sound;

typedef struct {
	const char *system;
	bb_forwarder_picture front, spine;
	const uint16_t *icon; // optional custom 48x48 RGB565 bottom icon; NULL uses front cover/fallback
	bb_forwarder_sound sound;
	const int16_t *samples; // mono PCM16; duplicated into the two CWAV channels
	unsigned frames, rate;
} bb_forwarder_banner;

typedef struct {
	uint64_t title_id;
	const char *short_title, *long_title, *publisher; // NUL-terminated UTF-8
	const uint16_t *icon;                           // Row-major RGB565, top left first
	size_t icon_pixels;
	const uint8_t *arg;
	size_t arg_size;
	const bb_forwarder_banner *banner;
	unsigned old_mib; // Old 3DS launch mode requested by the installed package (64 or 80)
	uint16_t version; // zero uses the template version
	const uint8_t *previous_content_id; // optional four-byte TMD ID on replacement
} bb_forwarder_spec;

// Replace the caller's private, writable copy of the shipped template in place.
// The CIA length is unchanged. The spec and its inputs must live outside the CIA.
// On failure the caller discards the buffer without sending it to AM.
bool bb_forwarder_pack(uint8_t *cia, size_t size, const bb_forwarder_spec *spec);
