#ifndef BB_STATE_DISK_H
#define BB_STATE_DISK_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>
#define BB_STATE_OWNER_BYTES 32
#define BB_STATE_MAX_BYTES (33u * 1024u * 1024u)

typedef struct {
 char magic[8];
 uint32_t version, bytes, identity, content_bytes, crc;
} bb_state_header;

static inline size_t bb_state_trailer_bytes(uint32_t version)
{
 return version == 2u ? BB_STATE_OWNER_BYTES : 0u;
}

static inline bool bb_state_magic_known(const char magic[8])
{
 return !memcmp(magic, "BBSTATE1", 8) || !memcmp(magic, "BBGBAST1", 8);
}

/* Shared production state geometry validator (used by bb_save, bb_continue_read, and bb_move).
 * When magic is NULL, accepts any known cartridge state magic ("BBSTATE1" or "BBGBAST1").
 * When expected_version is 0, accepts v1 (no trailer) or v2 (32-byte owner trailer). */
static inline bool bb_state_header_layout_ok(const bb_state_header *h, uint64_t file_size,
 const char *magic, uint32_t expected_version)
{
 if (!h || file_size < sizeof(*h) || file_size > 0xFFFFFFFFu) return false;
 if (magic ? memcmp(h->magic, magic, 8) != 0 : !bb_state_magic_known(h->magic)) return false;
 if (expected_version ? (h->version != expected_version) : (h->version != 1u && h->version != 2u)) return false;
 if (!h->bytes || h->bytes > BB_STATE_MAX_BYTES) return false;
 return (uint32_t)sizeof(*h) + h->bytes + (uint32_t)bb_state_trailer_bytes(h->version) == (uint32_t)file_size;
}

/* Read the timestamp companion if it belongs to this payload CRC. */
uint32_t bb_state_read_stamp(const char *path, uint32_t crc);

/* The Continue timestamp keeps the previous generation alongside the current
 * one. Each is usable only for the matching state checksum. */
typedef struct { uint32_t crc, saved, timer; } bb_point_stamp;
typedef bb_point_stamp (*bb_stamp_reader)(const char *,bool);
bb_point_stamp history_backup_stamp(const char *bak,bb_stamp_reader read_stamp);
bb_point_stamp bb_point_time(const char *path, bool previous);
bb_point_stamp bb_point_backup_time(const char *path);
typedef struct { bb_point_stamp current, previous; uint32_t check; } point_times;

/* V2 keeps the v1 payload and its CRC, then appends the full cartridge digest.
 * Pictures and timestamps still refer to the same payload CRC. */
#endif
