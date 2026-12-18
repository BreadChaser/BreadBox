#pragma once

#include "bb_forwarder_arg.h"
#include "bb_system.h"

struct bb_system;

#define BB_FORWARDER_DISCS 8
#define BB_FORWARDER_DISC_ID_SIZE 17

typedef bool (*bb_forwarder_read_sector)(void *, uint32_t, uint8_t[2048]);

// The reader supplies 2048-byte user sectors from the image's data track.
bool bb_forwarder_ps1_disc(bb_forwarder_read_sector, void *, uint32_t track_sectors,
	uint8_t out[BB_FORWARDER_DISC_ID_SIZE]);
bool bb_forwarder_ps1_group(uint8_t disc_ids[][BB_FORWARDER_DISC_ID_SIZE], unsigned count,
	uint8_t out[32]);
// A shortcut start's search passes its poll into long content checks: it draws
// the wait card and answers true on Cancel. NULL everywhere else (status, install).
typedef struct {
	bool (*poll)(void *);
	void *ctx;
} bb_forwarder_poll;
#define BB_FORWARDER_POLLED(p) ((p) && (p)->poll((p)->ctx))

typedef bool (*bb_forwarder_system_identity)(int, const char *, uint8_t[32], const bb_forwarder_poll *);

bool bb_forwarder_identity(const struct bb_system *, int row, const bb_catalog_item *,
	uint8_t out[32], bb_forwarder_system_identity, const bb_forwarder_poll *);
bool bb_forwarder_identity_ps1(int, const char *, uint8_t[32], const bb_forwarder_poll *);
bool bb_forwarder_identity_adapter(const bb_system_t *, int row, const char *path,
	uint8_t out[32], bool *handled, bb_forwarder_system_identity, const bb_forwarder_poll *);
// A cartridge system's content id read with the poll (false handled: none; use system->identify).
bool bb_forwarder_cart_adapter(const bb_system_t *, const char *path, bb_content_id *,
	const bb_forwarder_poll *, bool *handled);
