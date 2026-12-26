/* Runtime loader for the Nintendo DS image. GPL-2.0-or-later. */
#include <3ds.h>
#include "ui_words.h"
#include "nds_blob.h"
#include "../../build/systems/nds/loadable.h"

/* Test packages for the headless emulator only (BB_NDS_EMULATOR_TEST=1, never in a release): it has no system access, so
 * the arena has no execute rights there, and the image is loaded all the same. */
bool bb_nds_emulator_test(void)
{
#ifdef BB_NDS_EMULATOR_TEST
	s64 emulator = 0;
	return R_SUCCEEDED(svcGetSystemInfo(&emulator, 0x20000, 0)) && emulator >= 2;
#else
	return false;
#endif
}

#define BB_LOADER_ID "nds"
#define BB_LOADER_BYTES BB_NDS_LOADABLE_BYTES
#define BB_LOADER_BLOB bb_nds_blob
#define BB_LOADER_EMULATOR_TEST bb_nds_emulator_test
#define BB_LOADER_LOAD load_image
#define BB_LOADER_UNLOAD unload_image
#define BB_LOADER_REASON(status) ((status) == BB_BLOB_EXEC ? UI_DS_NEEDS_LUMA : UI_DS_CORE_NOT_LOADED)
#include "../common/core_blob_load.inc"

bool bb_nds_blob_load(char *error, size_t cap)
{
	if (!load_image(error, cap))
		return false;
	if (!bb_nds_api_attach(bb_nds_blob)) {
		bb_nds_blob_unload();
		snprintf(error, cap, "%s", UI_DS_CORE_NOT_LOADED);
		return false;
	}
	return true;
}

void bb_nds_blob_unload(void)
{
	bb_nds_api_detach();
	unload_image();
}
