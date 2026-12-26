#ifndef DFSOUND_VOICE_PHASE_H
#define DFSOUND_VOICE_PHASE_H

/* The history prefix is part of the buffer, not of the 28-sample phase.
 * Advance once per output and cross the block boundary after sampling. */
static inline __attribute__((always_inline)) int voice_phase(int *dst,
 int (*decode)(void *, int, sample_buf *), void *ctx, int ch, int count,
 sample_buf *sb, int step, int *fraction, int *position, int linear)
{
 unsigned phase = ((unsigned)*position << 16) + (*fraction & 65535);
 int end = count;
 for (int i = 0; i < count; i++) {
  const short *p = sb->buf + 4 + (phase >> 16);
  if (linear) {
   int f = phase & 65535;
   dst[i] = (p[-2] * (65536 - f) + p[-1] * f) >> 16;
  }
  else
   dst[i] = *p;
  phase += step;
  if (__builtin_expect(phase >= (28u << 16), 0)) {
   phase -= 28u << 16;
   if (decode(ctx, ch, sb) && i < end)
    end = i;
  }
 }
 *fraction = phase & 65535;
 *position = phase >> 16;
 return end;
}
#endif
