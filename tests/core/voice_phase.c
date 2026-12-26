#include "../../core/plugins/dfsound/adpcm_nibble.h"
#include <assert.h>
#include <stdint.h>
#include <string.h>
typedef struct { short buf[32]; } sample_buf;
#include "../../core/plugins/dfsound/voice_phase.h"

static int refill(void *ctx, int ch, sample_buf *sb)
{
 unsigned *seed = ctx;
 memmove(sb->buf, sb->buf+28, 4*sizeof(short));
 for (int i = 4; i < 32; i++)
  sb->buf[i] = (short)((*seed = 1664525u * *seed + 1013904223u) >> 16);
 return (*seed >> 29) == (unsigned)ch;
}

int main(void)
{
 for (unsigned byte = 0; byte < 256; byte++)
  for (unsigned shift = 0; shift < 16; shift++)
   for (int high = 0; high <= 1; high++) {
    int nibble = (byte >> (4 * high)) & 15;
    if (nibble >= 8) nibble -= 16;
    assert(adpcm_nibble(byte, high, shift) == (nibble * 4096 >> shift));
   }
 for (unsigned n = 0; n < 10000; n++) {
  unsigned a = n;
  sample_buf x = {{0}};
  refill(&a, 0, &x);
  refill(&a, 0, &x);
  unsigned b = a;
  sample_buf y = x;
  int p = n % 28, q = p, f = n * 40503 & 65535, g = f;
  int step = (n * 11309 & 16383) << 4, count = n % 257;
  int out[256], end = count;
  int got = voice_phase(out, refill, &b, 3, count, &y, step, &g, &q, n & 1);
  for (int i = 0; i < count; i++) {
   int value = n & 1 ? (x.buf[p+2]*(65536-f)+x.buf[p+3]*f)>>16 : x.buf[p+4];
   assert(out[i] == value);
   f += step;
   if (f < 65536) continue;
   p += f >> 16;
   f &= 65535;
   if (p >= 28) {
    p -= 28;
    if (refill(&a, 3, &x) && i < end) end = i;
   }
  }
  assert(got == end && a == b && p == q && f == g && !memcmp(&x, &y, sizeof x));
 }
}
