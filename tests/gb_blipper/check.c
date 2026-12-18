/* Game Boy resampler: the delta-buffer push equals scanning each channel's samples. GPL-2.0-or-later. */
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "blipper.h"
#include "blipper_filter_bank.h"

/* The reference: the per-channel scan of finished samples the core used before
 * the sound unit's deltas were handed over directly. */
static void push_channel(blipper_t *blip, const blipper_sample_t *data, unsigned samples,
                         unsigned stride, blipper_sample_t *last)
{
 unsigned skip = 0;
 for(unsigned s = 0; s < samples; s++, data += stride) {
  blipper_sample_t value = *data;
  if(value != *last) {
   blipper_push_delta(blip, (blipper_long_sample_t)value - (blipper_long_sample_t)*last, skip + 1);
   skip = 0;
   *last = value;
  } else
   skip++;
 }
 blipper_push_delta(blip, 0, skip);   /* a zero delta only advances the clock by the trailing repeats */
}

static uint32_t seed = 12345;
static uint32_t rnd(void) { seed = seed * 1664525u + 1013904223u; return seed >> 8; }

/* The sound unit's buffer: per-frame deltas of one packed word, summed as
 * sample = (sum += delta) ^ 0x8000. Returns the same stream as stereo samples. */
static void deltas_to_samples(const uint32_t *deltas, unsigned frames, uint32_t *sum, blipper_sample_t *out)
{
 for(unsigned i = 0; i < frames; i++) {
  *sum += deltas[i];
  uint32_t word = *sum ^ 0x8000;
  out[2 * i] = (blipper_sample_t)(word & 0xFFFF);
  out[2 * i + 1] = (blipper_sample_t)(word >> 16);
 }
}

static void check_phase_difference(void)
{
 for(unsigned tap = 0; tap < BLIPPER_FILTER_BANK_TAPS; ++tap) {
  int low = INT16_MAX, high = INT16_MIN;
  for(unsigned phase = 0; phase < BLIPPER_FILTER_BANK_PHASES; ++phase) {
   int coefficient = blipper_filter_bank[phase * BLIPPER_FILTER_BANK_TAPS + tap];
   if(coefficient < low) low = coefficient;
   if(coefficient > high) high = coefficient;
  }
  assert(high - low <= INT16_MAX);
 }
}

int main(void)
{
 check_phase_difference();
 enum { MAX = 40000, TAPS = 32, BUF = 4096 };
 static uint32_t deltas[MAX];
 static blipper_sample_t samples[2 * MAX], read_a[2 * BUF], read_b[2 * BUF];
 /* Lengths around the four-frame unroll and the ones the core uses. */
 static const unsigned lengths[] = {0, 1, 2, 3, 4, 5, 8, 9, 31, 2064, 4128, 35112};
 unsigned pushes = 0;
 for(unsigned style = 0; style < 6; style++)
  for(unsigned start = 0; start < 3; start++)   /* the blippers start in step with the sum, or not */
   for(unsigned trial = 0; trial < 24; trial++) {
    blipper_t *a_l = blipper_new(TAPS, 0.85, 6.5, 64, BUF, blipper_filter_bank),
              *a_r = blipper_new(TAPS, 0.85, 6.5, 64, BUF, blipper_filter_bank);
    blipper_t *b_l = blipper_new(TAPS, 0.85, 6.5, 64, BUF, NULL), *b_r = blipper_new(TAPS, 0.85, 6.5, 64, BUF, NULL);
    assert(a_l && a_r && b_l && b_r);
    uint32_t sum_a = start == 0 ? 0x8000 : 0x8000 + 0x00030005u * start, sum_b = sum_a;
    blipper_sample_t last_l = 0, last_r = 0;
    /* Several consecutive pushes: the carried state (last sample, phase, sum) must agree. */
    for(unsigned push = 0; push < 3; push++) {
     if(push == 2 && trial % 2 == 0) {
      blipper_reset(a_l); blipper_reset(a_r); blipper_reset(b_l); blipper_reset(b_r);
      last_l = last_r = 0;
     }
     unsigned frames = lengths[(trial + push + style) % (sizeof(lengths) / sizeof(*lengths))];
     uint32_t packed = sum_a;
     for(unsigned i = 0; i < frames; i++) {
      unsigned roll = rnd() % 100;
      if(style == 5) {
       /* Closely spaced opposite impulses in each phase, with both narrow and wide deltas. */
       unsigned interval = trial % 8 + 1;
       uint32_t amplitude = start == 0 ? 1300 : 32760;
       uint32_t sample = (i / interval) % 2 ? amplitude : (uint16_t)-amplitude;
       uint32_t next = ((sample << 16) | sample) ^ 0x8000;
       deltas[i] = next - packed;
       packed = next;
      } else if(style == 4 && roll < 40) {
       uint32_t sample = rnd() & 0xFFFF;
       uint32_t next = ((sample << 16) | sample) ^ 0x8000;
       deltas[i] = next - packed;
       packed = next;
      } else
       deltas[i] = style == 0 ? (roll < 40 ? rnd() : 0) :                                             /* noisy */
                  style == 1 ? (roll < 3 ? (rnd() & 0x00ff00ffu) - 0x00800080u : 0) :                 /* tones */
                  style == 2 ? (roll == 0 ? rnd() : 0) : 0;                                           /* rare, silence */
     }
     deltas_to_samples(deltas, frames, &sum_a, samples);
     push_channel(a_l, samples, frames, 2, &last_l);
     push_channel(a_r, samples + 1, frames, 2, &last_r);
     blipper_push_stereo_deltas(b_l, b_r, deltas, frames, &sum_b);
     assert(sum_a == sum_b);
     assert(blipper_read_avail(a_l) == blipper_read_avail(b_l) && blipper_read_avail(a_r) == blipper_read_avail(b_r));
     unsigned avail = blipper_read_avail(a_l);
     if(avail > BUF / 2)
      avail = BUF / 2;
     if(frames && avail) {
      blipper_read(a_l, read_a, avail, 2);
      blipper_read(a_r, read_a + 1, avail, 2);
      blipper_read_stereo(b_l, b_r, read_b, avail);
      assert(!memcmp(read_a, read_b, (size_t)avail * 2 * sizeof(*read_a)));
     }
     pushes++;
    }
    blipper_free(a_l); blipper_free(a_r); blipper_free(b_l); blipper_free(b_r);
   }
 printf("Game Boy resampler: delta-buffer push identical to the per-channel sample scan in %u pushes PASS\n", pushes);
 return 0;
}
