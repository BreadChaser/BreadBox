/* QuickNES postcard timing marker. GPL-2.0-or-later. */
#ifndef BB_NES_STATE_REGION_H
#define BB_NES_STATE_REGION_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

enum { BB_NES_REGION_KNOWN = 0x20 };

static inline bool bb_nes_timing_conflict(bool live_pal, bool saved_pal, unsigned flags)
{
 /* Older experimental builds saved PAL carts with NTSC timing and no marker. */
 return live_pal != saved_pal && (saved_pal || (flags & BB_NES_REGION_KNOWN));
}

static inline bool bb_nes_postcard_timing_conflict(bool live_pal, const void *data, size_t size)
{
 /* The writer puts the 8-byte TIME block first in the NESS group. The
  * payload begins with two timestamp bytes, then PAL and mapping flags. */
 static const uint8_t time_block[] = {'N','E','S','S',255,255,255,255,
                                      'T','I','M','E',8,0,0,0};
 const uint8_t *bytes = (const uint8_t *)data;
 size_t timing = sizeof(time_block);
 return size >= timing + 8 && !memcmp(bytes,time_block,timing) &&
        bytes[timing + 2] <= 1 && bb_nes_timing_conflict(live_pal,bytes[timing + 2],bytes[timing + 3]);
}
#endif
