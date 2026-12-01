#ifndef BB_STATE_DISK_H
#define BB_STATE_DISK_H

#include <stdint.h>
#define BB_STATE_OWNER_BYTES 32

typedef struct {
 char magic[8];
 uint32_t version, bytes, identity, content_bytes, crc;
} bb_state_header;

/* V2 keeps the v1 payload and its CRC, then appends the full cartridge digest.
 * Pictures and timestamps still refer to the same payload CRC. */
#endif
