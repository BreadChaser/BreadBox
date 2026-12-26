/* The Game Boy Advance core accepts the one standard filename. */
#include <string.h>
#include <strings.h>
#include "bb_bios.h"
#include "bb_bios_name.h"
#include "gba_paths.h"
#include "gba_state_bios.h"
#include "cold_code.h"
#ifdef __3DS__
BB_MENU_OBJECT;
#endif

unsigned bb_gba_bios_image_size(const char *name, uint32_t size)
{
	/* name is the path under the BIOS folder: the core's own file name there, or any name in its gba/ folder */
	const bool own_folder = !strncmp(name, BB_BIOS_GBA_DIR, sizeof(BB_BIOS_GBA_DIR) - 1);
	return size == GBA_BIOS_SIZE && (own_folder || !strcasecmp(name, BBP_GBA_BIOS_NAME)) ? GBA_BIOS_SIZE : 0;
}
bool bb_gba_bios_retail(uint32_t crc) { return crc == GBA_RETAIL_CRC; }
bool bb_bios_classify_gba(const uint8_t *head, size_t head_len, uint32_t crc, bb_bios_entry *out)
{
	if (!head_len || !gba_bios_header(head)) return false;
	out->crc = crc;
	out->region = 0;
	if (bb_gba_bios_retail(crc)) strcpy(out->name, "Game Boy Advance BIOS");
	/* a file the core cannot read by itself is told apart by its path ("gba/custom.bin") */
	else if (strcasecmp(out->file, BBP_GBA_BIOS_NAME)) bb_bios_fit_name(out->file, 0, out->name);
	else strcpy(out->name, "Other GBA BIOS");
	return true;
}
