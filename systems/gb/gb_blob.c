/* The Game Boy core's loadable image. GPL-2.0-or-later. */
#include "gb_blob.h"
#include "../../build/systems/gb/loadable.h"

#if BB_DEV_REMOTE && defined(BB_GB_EMULATOR_TEST)
#include "fixed_loader.h"
#define BB_LOADER_EMULATOR_TEST bb_fixed_loader_in_emulator
#endif

/* The notice of a refused image (main.c shows the first line as its title). */
static const char *why(bb_blob_status st)
{
 switch(st) {
 case BB_BLOB_OPEN: return "Could not start the game\nThe Game Boy part of BreadBox is missing. Reinstall BreadBox.";
 case BB_BLOB_EXEC: return "Could not start the game\nGame Boy games need Luma3DS (not available in an emulator).";
 case BB_BLOB_SIZE: case BB_BLOB_SHORT: case BB_BLOB_CRC: case BB_BLOB_CHANGED: return "Could not start the game\nThe Game Boy part of BreadBox could not be read. Reinstall BreadBox.";
 default: return "Could not start the game\nThe Game Boy part of BreadBox is from another version. Reinstall BreadBox.";
 }
}

#define BB_LOADER_ID "gb"
#define BB_LOADER_BYTES BB_GB_LOADABLE_BYTES
#define BB_LOADER_BLOB bb_gb_blob
#define BB_LOADER_LOAD bb_gb_blob_load
#define BB_LOADER_UNLOAD bb_gb_blob_unload
#define BB_LOADER_REASON(status) why(status)
#include "../common/core_blob_load.inc"

BB_MENU_TEXT_STRINGS;
