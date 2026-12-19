/* The Game Boy Advance core accepts the one standard filename. */
#include <string.h>
#include <strings.h>
#include "bb_bios.h"
#include "gba_paths.h"
#include "gba_state_bios.h"
#include "cold_code.h"
#ifdef __3DS__
BB_MENU_OBJECT;
#endif

unsigned bb_gba_bios_image_size(const char *name, uint32_t size)
{
	return size == GBA_BIOS_SIZE && !strcasecmp(name, BBP_GBA_BIOS_NAME) ? GBA_BIOS_SIZE : 0;
}
bool bb_bios_classify_gba(const uint8_t *head, size_t head_len, uint32_t crc, bb_bios_entry *out)
{
	if (!head_len || !gba_bios_header(head)) return false;
	out->crc = crc;
	out->region = 0;
	strcpy(out->name, crc == GBA_RETAIL_CRC ? "Game Boy Advance BIOS" : "Other GBA BIOS");
	return true;
}
