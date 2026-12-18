/* This app's identity for its loadable cores. GPL-2.0-or-later.
 * Written into the linked app by tools/build/core-loadable.py stamp (a digest of the app's loaded bytes with these
 * bytes zero) and into each core image linked against it; the loader runs only an image that names it. A file of its
 * own so no reader in the same unit can fold the zeros written here. */
#include <stdint.h>
#include "cold_code.h"
#include "core_blob.h"

BB_MENU_OBJECT;

__attribute__((used)) const uint8_t bb_core_app_id[BB_CORE_BLOB_ID_BYTES] = {0};
