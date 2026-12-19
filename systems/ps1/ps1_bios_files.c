/* BIOS catalogue adapters for the boot-loaded resident module. */
#include "bb_bios.h"
#include "cold_code.h"

#ifdef BB_USE_RESIDENT_MODULE
#include "resident_module.h"
BB_MENU_OBJECT;

bool bb_bios_classify_ps1(const uint8_t *head, size_t head_len, const uint8_t *tail, size_t tail_len, uint32_t crc, bb_bios_entry *out)
{
 const bb_resident_exports *exports = bb_resident_exports_get();
 return exports ? exports->ps1_bios_files->classify(head, head_len, tail, tail_len, crc, out) : false;
}

unsigned bb_ps1_bios_image_size(const char *name, uint32_t size)
{
 const bb_resident_exports *exports = bb_resident_exports_get();
 return exports ? exports->ps1_bios_files->image_size(name, size) : 0;
}

int bb_ps1_bios_preference(const char *name)
{
 const bb_resident_exports *exports = bb_resident_exports_get();
 return exports ? exports->ps1_bios_files->preference(name) : 100;
}

#else
#include "../../modules/resident/ps1_bios_files.c"
#endif
