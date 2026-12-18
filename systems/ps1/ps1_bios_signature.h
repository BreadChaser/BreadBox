/* GPL-2.0-or-later. File markers used by the PlayStation firmware loaders. */
#ifndef PSX_BIOS_SIGNATURE_H
#define PSX_BIOS_SIGNATURE_H

#include <string.h>

#define PSX_BIOS_BYTES (512 * 1024)
#define PSX_BIOS_REGION_OFFSET 0x7ff51

#define PSX_BIOS_BAD_HEADER(data) \
   (memcmp((data) + 1, "\x00\x08\x3c\x3f", 4) && \
    strncmp((const char *)(data) + 0x12c, "PS compatible", sizeof("PS compatible") - 1))
#define PSX_BIOS_IS_EU(region) (!memcmp(region, " E", 2))
#define PSX_BIOS_IS_JP(region, crc) \
   (!memcmp(region, " J", 2) || (crc) == 0x18D0F7D8 || (crc) == 0x3B601FC8 || (crc) == 0x3539DEF6)

#endif
