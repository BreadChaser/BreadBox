#ifndef DFSOUND_ADPCM_NIBBLE_H
#define DFSOUND_ADPCM_NIBBLE_H
#include <stdint.h>

/* The low nibble must not contribute to the high sample, even at shift 0.
 * Shift the desired sign to bit 31 before the arithmetic right shift. */
static inline int adpcm_nibble(unsigned byte, int high, unsigned shift)
{
 uint32_t aligned = high ? (byte & 0xf0u) << 24 : byte << 28;
 return (int32_t)aligned >> (16 + shift);
}
#endif
