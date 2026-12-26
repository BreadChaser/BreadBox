#ifndef GPULIB_CHAIN_COPY_H
#define GPULIB_CHAIN_COPY_H
#include <stdint.h>
#include <string.h>

/* A DMA packet is word aligned, and the private batch cannot alias RAM.
 * Constant lengths let the ARM compiler use multiple-register transfers.
 * Never read padding from the next packet or write past the batch. */
static inline void chain_copy(uint32_t *dst, const uint32_t *src, unsigned words)
{
 if (__builtin_expect(words >= 16, 0)) {
  memcpy(dst, src, words * sizeof(*src));
  return;
 }
 if (words & 8) { memcpy(dst, src, 32); dst += 8; src += 8; }
 if (words & 4) { memcpy(dst, src, 16); dst += 4; src += 4; }
 if (words & 2) { memcpy(dst, src, 8); dst += 2; src += 2; }
 if (words & 1) *dst = *src;
}
#endif
