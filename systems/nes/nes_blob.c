/* QuickNES's loadable image. GPL-2.0-or-later. */
#include "nes_blob.h"
#include "../../build/systems/nes/loadable.h"

#if BB_DEV_REMOTE && defined(BB_NES_EMULATOR_TEST)
#include "fixed_loader.h"
#define BB_LOADER_EMULATOR_TEST bb_fixed_loader_in_emulator
#endif

#include "ui_words.h"
#define BB_LOADER_ID "nes"
#define BB_LOADER_BYTES BB_NES_LOADABLE_BYTES
#define BB_LOADER_BLOB bb_nes_blob
#define BB_LOADER_LOAD bb_nes_blob_load
#define BB_LOADER_UNLOAD bb_nes_blob_unload
#define BB_LOADER_REASON(status) UI_NES_NOT_LOADED
#include "../common/core_blob_load.inc"

BB_MENU_TEXT_STRINGS;
