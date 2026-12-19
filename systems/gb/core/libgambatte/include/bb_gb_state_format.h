/* The Game Boy state payload sizes shared by Gambatte and BreadBox. GPL-2.0-or-later. */
#ifndef BB_GB_STATE_FORMAT_H
#define BB_GB_STATE_FORMAT_H

/* The fourth tail word in version 2 holds the rebased LCD blit time plus one
 * and the blank-frame flag. Zero is the version 1 reconstruction path. */
#define BB_GB_STATE_LCD_BLANK 0x80000000u
#define BB_GB_STATE_LCD_TIME  0x0003ffffu

enum {
   BB_GB_STATE_AUDIO_FIELDS_BYTES = 13 * (8 + 3 + 4),
   BB_GB_STATE_BLIP_TAPS = 32,
   BB_GB_STATE_BLIP_BYTES = 4 * (3 + BB_GB_STATE_BLIP_TAPS),
   BB_GB_STATE_TAIL_HEADER_BYTES = 32,
   BB_GB_STATE_TAIL_BYTES = BB_GB_STATE_TAIL_HEADER_BYTES + 2 * BB_GB_STATE_BLIP_BYTES,
   BB_GB_STATE_GROWTH = BB_GB_STATE_AUDIO_FIELDS_BYTES + BB_GB_STATE_TAIL_BYTES
};

#endif
