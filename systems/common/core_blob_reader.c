/* Share image validation across the loadable device cores. GPL-2.0-or-later. */
#include "cold_code.h"
#include "core_blob.h"

BB_MENU_OBJECT;

bb_blob_status bb_core_blob_read_shared(size_t (*read)(void *, void *, size_t), void *ctx, size_t file_bytes,
                                      unsigned char *image, uintptr_t base, size_t span,
                                      const uint8_t id[BB_CORE_BLOB_ID_BYTES])
{
 return bb_core_blob_read(read, ctx, file_bytes, image, base, span, id);
}
