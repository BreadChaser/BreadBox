/* Nintendo DS cartridge header checks (no SDK, no I/O). GPL-2.0-or-later. */
#ifndef BB_NDS_HEADER_H
#define BB_NDS_HEADER_H
#include <stddef.h>
#include <stdint.h>

#define BB_NDS_HEADER_SIZE 0x200u   /* the header sits in the first 512 bytes of the file */

typedef struct {
	char game_code[5];          /* 4 characters of the header's game code, then 0 */
	uint8_t unit_code;          /* 0 DS, 2 DS and DSi, 3 DSi only */
	uint32_t arm9_size, arm7_size;
	uint16_t header_crc;        /* the header's own CRC-16 field */
} bb_nds_header;

/* CRC-16 (reflected 0xA001, start 0xFFFF) as the header's checksum field uses it. */
uint16_t bb_nds_crc16(const uint8_t *data, size_t len);

/* 1 when the first BB_NDS_HEADER_SIZE bytes (head, head_len) and the file size describe a plausible DS cartridge:
 * the header checksum matches, both processors' code lies inside the file, and the file is no larger than the
 * capacity field says. 0 otherwise. Never reads outside head[0..head_len). */
int bb_nds_header_parse(const uint8_t *head, size_t head_len, uint64_t file_size, bb_nds_header *out);

#endif
