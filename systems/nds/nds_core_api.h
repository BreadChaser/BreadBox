/* What the app and the loadable Nintendo DS image agree on (docs/dev/loadable-core.md). GPL-2.0-or-later.
 *
 * The image (romfs:/cores/nds.bin) holds the whole engine: processors, machine, recompiler, renderers that need no
 * GPU, sound, saves and rewind. It has the 21 entries every image has (include/breadbox/core_blob.h); only
 * retro_get_memory_data / retro_get_memory_size say anything: asked for BB_NDS_API_ID they give the table of the
 * engine functions the app calls (nds_api.def, one pointer each, in that order) and its size. The app checks that
 * every pointer lies in the image's code before it calls one. */
#ifndef BB_NDS_CORE_API_H
#define BB_NDS_CORE_API_H
#include <stddef.h>

#define BB_NDS_API_ID 0x3153444eu   /* "NDS1" */

enum {
#define NDS_API(name) BB_NDS_API_SLOT_##name,
#include "nds_api.def"
#undef NDS_API
	BB_NDS_API_COUNT
};

#endif
