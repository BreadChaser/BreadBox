/* The Slots.ini wire format (little-endian), shared by the slot store (save_slots overlay) and the read-only peek of
 * the resident folder code (bbp_slot_peek). Include after bb_slot_store.h; bbg_hash_mem may be a macro. */
#pragma once
#include "bb_slot_store.h"
#include <string.h>

#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS
enum { RECORD_BYTES = 12 + BB_SLOT_NAME_BYTES, HEADER_BYTES = 8 + 8 + 1 + BBG_STRONG_MAX,
	WIRE_BYTES = HEADER_BYTES + BBP_PLAYTHROUGH_COUNT * RECORD_BYTES + 4 + 4, WIRE_ACTIVE = WIRE_BYTES - 8 };
/* A record: generation, 4 reserved bytes (0), seconds, name. After the records: the Active slot, then the checksum. */

static inline uint32_t get32(const unsigned char *p)
{
	return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}


static inline bool valid_name(const char *name)
{
	for (unsigned i = 0; i < BB_SLOT_NAME_BYTES; i++) {
		unsigned char c = name[i];
		if (!c) return true;
		if (c < 32 || c == 127) return false;
	}
	return false;
}

/* The resident peek and the launch share one decoder. Standalone host and overlay builds
 * may link either reader by itself. */
#ifdef BB_RESIDENT_MODULE_BUILD
bool bb_slot_decode_body(const unsigned char *wire, size_t len, bb_slot_manifest *m);
#else
#define bb_slot_decode_body decode_body
#endif

/* Everything but the owner: magic, checksum and records. */
static inline bool decode_body(const unsigned char *wire, size_t len, bb_slot_manifest *m)
{
	if (len != WIRE_BYTES || memcmp(wire, "BBSLOTS3", 8)) return false;
	uint32_t crc;
	uint64_t fnv;
	bbg_hash_mem(wire, WIRE_BYTES - 4, &crc, &fnv);
	if (crc != get32(wire + WIRE_BYTES - 4)) return false;
	m->revision = get32(wire + 8);
	m->last_generation = get32(wire + 12);
	m->active = get32(wire + WIRE_ACTIVE);
	if (m->active > BBP_PLAYTHROUGH_COUNT) return false;
	if (!m->revision || !m->last_generation) return false;
	for (unsigned i = 0; i < BBP_PLAYTHROUGH_COUNT; i++) {
		const unsigned char *p = wire + HEADER_BYTES + i * RECORD_BYTES;
		bb_slot_record *r = &m->slot[i];
		r->generation = get32(p);
		r->seconds = get32(p + 8);
		memcpy(r->name, p + 12, sizeof r->name);
		if (!valid_name(r->name) || r->generation > m->last_generation || get32(p + 4)) return false;
		if (!r->generation && (r->seconds || r->name[0])) return false;
		for (unsigned j = 0; j < i; j++)
			if (r->generation && r->generation == m->slot[j].generation) return false;
	}
	return true;
}
#endif
