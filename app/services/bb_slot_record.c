/* Save Slots: the read-only look at a game folder's slots (Slots.ini). Folder-module code (resident, outside the app's
 * gap-packed menu code); the app reaches it through the folder exports. */
#if defined(BB_NEW_GAME_FOLDERS) && BB_NEW_GAME_FOLDERS && !defined(BB_USE_FOLDERS_MODULE)   /* app: the module's copy */
#include "bb_gen_internal.h"
#include "bb_progress_owner.h"
#include "bb_slot_store.h"
#include "bbfs.h"
#include "safefile.h"
#include <stdio.h>
#ifdef BB_RESIDENT_MODULE_BUILD
#include "bb_folders_shim.h"
#endif
#include "bb_slot_wire.h"   /* after the shim: its hash call is the module's */

#ifdef BB_RESIDENT_MODULE_BUILD
bool bb_slot_decode_body(const unsigned char *wire, size_t len, bb_slot_manifest *m)
{
	return decode_body(wire, len, m);
}
#endif

/* Read-only, no reservation, any thread: a whole Slots.ini. False: none (the implicit Slot 1). A launch verifies its
 * slot again before anything is written: this only chooses what is shown. */
bool bbp_slot_peek(const char *folder, bb_slot_manifest *out)
{
	char path[BBG_PATH];
	unsigned char wire[WIRE_BYTES];
	return folder && snprintf(path, sizeof path, "%s/" BBP_SLOT_MANIFEST_NAME, folder) < (int)sizeof path &&
		safe_read_exact(path, wire, sizeof wire) == SAFE_NAME_PRESENT && bb_slot_decode_body(wire, sizeof wire, out);
}
#endif
