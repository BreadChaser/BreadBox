/* Nintendo DS cartridge header checks. GPL-2.0-or-later.
 * Layout from the public GBATEK description of the cartridge header. */
#include <string.h>
#include "nds_header.h"
#if defined(__3DS__) && !defined(NDS_ENGINE_IMAGE)   /* the app's copy goes to the layout's gaps (docs/dev/loadable-core.md); the image's is plain */
#include "cold_code.h"
BB_MENU_OBJECT;
#endif

static uint32_t le32(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }
static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | p[1] << 8); }

uint16_t bb_nds_crc16(const uint8_t *data, size_t len)
{
	uint16_t crc = 0xFFFF;
	for (size_t i = 0; i < len; i++) {
		crc ^= data[i];
		for (int bit = 0; bit < 8; bit++)
			crc = (crc & 1) ? (uint16_t)((crc >> 1) ^ 0xA001) : (uint16_t)(crc >> 1);
	}
	return crc;
}

int bb_nds_header_parse(const uint8_t *head, size_t head_len, uint64_t file_size, bb_nds_header *out)
{
	if (!head || head_len < BB_NDS_HEADER_SIZE || file_size < BB_NDS_HEADER_SIZE)
		return 0;
	if (bb_nds_crc16(head, 0x15E) != le16(head + 0x15E))
		return 0;
	uint32_t arm9_offset = le32(head + 0x20), arm9_size = le32(head + 0x2C);
	uint32_t arm7_offset = le32(head + 0x30), arm7_size = le32(head + 0x3C);
	if (arm9_offset < BB_NDS_HEADER_SIZE || !arm9_size || arm7_offset < BB_NDS_HEADER_SIZE || !arm7_size)
		return 0;
	if ((uint64_t)arm9_offset + arm9_size > file_size || (uint64_t)arm7_offset + arm7_size > file_size)
		return 0;
	if (head[0x14] > 15)   /* capacity: 128 KiB << n (the largest cartridges are 512 MiB, n = 12) */
		return 0;
	if (file_size > ((uint64_t)131072 << head[0x14]) + BB_NDS_HEADER_SIZE)
		return 0;
	if (out) {
		memset(out, 0, sizeof(*out));
		memcpy(out->game_code, head + 0x0C, 4);
		out->unit_code = head[0x12];
		out->arm9_size = arm9_size;
		out->arm7_size = arm7_size;
		out->header_crc = le16(head + 0x15E);
	}
	return 1;
}
