/* Exhaustive differential test for gba-core/sound.c render_gbc_sound():
 * verifies bit-for-bit equality against BOTH:
 *   1. orig_render_gbc_sound() — frozen verbatim copy of the pre-change
 *      macro-expanded render_gbc_sound() in ref_gbc_sound.inc, and
 *   2. an independent sample-by-sample hardware-semantics oracle
 * across all 4 PSG channels, sweep, envelope, length expiry, wave 32/64 +
 * bank updates, 7/15-bit noise wraparound, panning, ring-buffer wraparound,
 * fractional tick carry, and sound_on=0/1. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef uint8_t u8;
typedef int8_t s8;
typedef uint16_t u16;
typedef int16_t s16;
typedef uint32_t u32;
typedef int32_t s32;
typedef uint64_t u64;
typedef int64_t s64;
typedef u32 fixed16_16;
typedef u32 fixed8_24;

#define INLINE inline
#define fp16_16_to_u32(v) ((v) >> 16)
#define fp16_16_fractional_part(v) ((v) & 0xFFFFu)
#define u32_to_fp16_16(v) ((v) << 16)
#define fp8_24_fractional_part(v) ((v) & 0xFFFFFFu)
#define fixed_div(a, b, bits) (((a) << (bits)) / (b))
#define REG_SOUNDCNT_X 0x42
#define COMMON_H

static u16 io_registers[512];
#define read_ioreg(r) (io_registers[(r)])
#define write_ioreg(r, v) (io_registers[(r)] = (u16)(v))

static u32 cpu_ticks;
static u32 gbc_update_count;
static u32 gbc_sound_wave_update;
typedef struct { u32 direct_sound_channel; } dma_t;
static dma_t dma[4];
static void dma_transfer(int ch, int *ret) { (void)ch; (void)ret; }
#define BSON_TYPE_INT32 1
#define BSON_TYPE_BIN 2
static const u8 *bson_find_key(const u8 *a, const char *b) { (void)a; (void)b; return NULL; }
static bool bson_contains_key(const u8 *a, const char *b, int c) { (void)a; (void)b; (void)c; return false; }
static bool bson_read_int32(const u8 *a, const char *b, u32 *c) { (void)a; (void)b; (void)c; return false; }
static bool bson_read_bytes(const u8 *a, const char *b, void *c, size_t d) { (void)a; (void)b; (void)c; (void)d; return false; }
#define bson_start_document(d, n, p) ((void)(d), (void)(n), (p) = (d))
#define bson_finish_document(d, p) ((void)(d), (void)(p))
#define bson_write_int32(d, n, v) ((void)(d), (void)(n), (void)(v))
#define bson_write_bytes(d, n, v, s) ((void)(d), (void)(n), (void)(v), (void)(s))

#include "../../gba-core/sound.h"
#define BB_GBA_RELAYOUT_TEST 1
#include "../../gba-core/sound.c"
#include "ref_gbc_sound.inc"

typedef struct {
  gbc_sound_struct ch[4];
  u16 io[512];
  s8 wave[64];
  s32 buf[BUFFER_SIZE];
  u32 sound_frequency, sound_freq_bits, sound_on;
  u32 gbc_sound_buffer_index, gbc_sound_last_cpu_ticks, gbc_sound_partial_ticks;
  u32 gbc_sound_master_volume_left, gbc_sound_master_volume_right, gbc_sound_master_volume;
  u32 gbc_sound_wave_update, gbc_update_count, cpu_ticks;
} SoundState;

/* Independent sample-by-sample reference oracle */
static void oracle_channel(SoundState *s, int ch, u32 buffer_ticks) {
  gbc_sound_struct *gs = &s->ch[ch];
  u32 bi = s->gbc_sound_buffer_index;
  u32 sidx = gs->sample_index;
  u32 fstep = gs->frequency_step;
  u32 tcnt = gs->tick_counter;
  u32 env = gs->envelope_volume;
  u32 ml = gbc_sound_channel_volume_table[s->gbc_sound_master_volume_left] *
           gbc_sound_master_volume_table[s->gbc_sound_master_volume];
  u32 mr = gbc_sound_channel_volume_table[s->gbc_sound_master_volume_right] *
           gbc_sound_master_volume_table[s->gbc_sound_master_volume];
  s32 vl = (s32)(((ch == 2) ? gs->wave_volume : gbc_sound_envelope_volume_table[env]) * ml);
  s32 vr = (s32)(((ch == 2) ? gs->wave_volume : gbc_sound_envelope_volume_table[env]) * mr);

  if (gs->status < 1 || gs->status > 3)
    return;

  for (u32 i = 0; i < buffer_ticks; i++) {
    s32 cur;
    if (ch < 2) {
      cur = square_pattern_duty[gs->sample_table_idx][(sidx >> 16) % 8];
    } else if (ch == 2) {
      const s8 *wp = s->wave + ((gs->wave_type == 0 && gs->wave_bank == 1) ? 32 : 0);
      u32 wlen = gs->wave_type == 0 ? 32u : 64u;
      cur = wp[(sidx >> 16) % wlen];
    } else {
      const u32 *nt = gs->noise_type == 1 ? noise_table7 : noise_table15;
      u32 idx = sidx >> 16;
      cur = ((s32)(nt[idx >> 5] << (idx & 0x1F)) >> 31) ^ 0x07;
    }

    if (gs->status & GBC_SOUND_RIGHT)
      s->buf[bi + 1] += (cur * vr + (1 << 17)) >> 18;
    if (gs->status & GBC_SOUND_LEFT)
      s->buf[bi]     += (cur * vl + (1 << 17)) >> 18;

    sidx += fstep;
    if (ch == 3) {
      u32 wrap = (gs->noise_type == 1 ? 126u : 32767u) << 16;
      if (sidx >= wrap)
        sidx -= wrap;
    }
    bi = (bi + 2) % BUFFER_SIZE;

    tcnt += gbc_sound_tick_step;
    if (tcnt > 0xFFFFu) {
      if (gs->length_status) {
        gs->length_ticks -= 1;
        if (gs->length_ticks == 0) {
          gs->active_flag = 0;
          break;
        }
      }
      if (ch != 2 && gs->envelope_status) {
        u32 et = gs->envelope_ticks - 1;
        env = gs->envelope_volume;
        if (et == 0) {
          if (gs->envelope_direction) {
            if (env != 15) env = gs->envelope_volume + 1;
          } else {
            if (env != 0) env = gs->envelope_volume - 1;
          }
          vl = (s32)(gbc_sound_envelope_volume_table[env] * ml);
          vr = (s32)(gbc_sound_envelope_volume_table[env] * mr);
          gs->envelope_volume = env;
          gs->envelope_ticks = gs->envelope_initial_ticks;
        } else {
          gs->envelope_ticks = et;
        }
      }
      if (ch == 0 && gs->sweep_status) {
        u32 st = gs->sweep_ticks - 1;
        if (st == 0) {
          u32 rate = gs->rate;
          rate = gs->sweep_direction ? (rate - (rate >> gs->sweep_shift))
                                     : (rate + (rate >> gs->sweep_shift));
          if (rate > 2047) {
            gs->active_flag = 0;
            break;
          }
          fstep = (1u << (36 - s->sound_freq_bits)) / (2048 - rate);
          gs->frequency_step = fstep;
          gs->rate = rate;
          st = gs->sweep_initial_ticks;
        }
        gs->sweep_ticks = st;
      }
      tcnt &= 0xFFFFu;
    }
  }
  gs->sample_index = sidx;
  gs->tick_counter = tcnt;
}

static void oracle_render(SoundState *s) {
  u16 sound_status = s->io[REG_SOUNDCNT_X] & 0xFFF0;
  u32 tick_delta = s->cpu_ticks - s->gbc_sound_last_cpu_ticks;
  u32 bt = (u32)((((u64)tick_delta * s->sound_frequency) << 16) / GBC_BASE_RATE_INT);
  if (!tick_delta) return;

  s->gbc_update_count++;
  s->gbc_sound_partial_ticks += bt & 0xFFFFu;
  bt >>= 16;
  if (s->gbc_sound_partial_ticks > 0xFFFFu) {
    bt += 1;
    s->gbc_sound_partial_ticks &= 0xFFFFu;
  }

  if (s->sound_on == 1) {
    if (s->ch[0].active_flag) { sound_status |= 1; oracle_channel(s, 0, bt); }
    if (s->ch[1].active_flag) { sound_status |= 2; oracle_channel(s, 1, bt); }
    if (s->gbc_sound_wave_update) {
      unsigned bank = (s->ch[2].wave_bank == 1) ? 1 : 0;
      const u8 *wram = ((const u8 *)s->io) + 0x90;
      s8 *wb = s->wave + bank * 32;
      for (int i = 0; i < 16; i++) {
        wb[i * 2]     = (s8)(((wram[i] >> 4) & 0xF) - 8);
        wb[i * 2 + 1] = (s8)((wram[i] & 0xF) - 8);
      }
      s->gbc_sound_wave_update = 0;
    }
    if (s->ch[2].active_flag && s->ch[2].master_enable) {
      sound_status |= 4;
      oracle_channel(s, 2, bt);
    }
    if (s->ch[3].active_flag) { sound_status |= 8; oracle_channel(s, 3, bt); }
  }
  s->io[REG_SOUNDCNT_X] = sound_status;
  s->gbc_sound_last_cpu_ticks = s->cpu_ticks;
  s->gbc_sound_buffer_index = (s->gbc_sound_buffer_index + bt * 2) % BUFFER_SIZE;
}

static SoundState st_in, st_oracle, st_orig, st_new;
static u32 rng = 0x5EED1234u;
static u32 rnd(void) { rng = rng * 1664525u + 1013904223u; return rng; }

static void load_globals(const SoundState *src) {
  memcpy(gbc_sound_channel, src->ch, sizeof(src->ch));
  memcpy(io_registers, src->io, sizeof(src->io));
  memcpy(wave_samples, src->wave, sizeof(src->wave));
  memcpy(sound_buffer, src->buf, sizeof(src->buf));
  sound_frequency = src->sound_frequency;
  sound_freq_bits = src->sound_freq_bits;
  sound_on = src->sound_on;
  gbc_sound_buffer_index = src->gbc_sound_buffer_index;
  gbc_sound_last_cpu_ticks = src->gbc_sound_last_cpu_ticks;
  gbc_sound_partial_ticks = src->gbc_sound_partial_ticks;
  gbc_sound_master_volume_left = src->gbc_sound_master_volume_left;
  gbc_sound_master_volume_right = src->gbc_sound_master_volume_right;
  gbc_sound_master_volume = src->gbc_sound_master_volume;
  gbc_sound_wave_update = src->gbc_sound_wave_update;
  gbc_update_count = src->gbc_update_count;
  cpu_ticks = src->cpu_ticks;
}

static void save_globals(SoundState *dst) {
  memcpy(dst->ch, gbc_sound_channel, sizeof(dst->ch));
  memcpy(dst->io, io_registers, sizeof(dst->io));
  memcpy(dst->wave, wave_samples, sizeof(dst->wave));
  memcpy(dst->buf, sound_buffer, sizeof(dst->buf));
  dst->sound_frequency = sound_frequency;
  dst->sound_freq_bits = sound_freq_bits;
  dst->sound_on = sound_on;
  dst->gbc_sound_buffer_index = gbc_sound_buffer_index;
  dst->gbc_sound_last_cpu_ticks = gbc_sound_last_cpu_ticks;
  dst->gbc_sound_partial_ticks = gbc_sound_partial_ticks;
  dst->gbc_sound_master_volume_left = gbc_sound_master_volume_left;
  dst->gbc_sound_master_volume_right = gbc_sound_master_volume_right;
  dst->gbc_sound_master_volume = gbc_sound_master_volume;
  dst->gbc_sound_wave_update = gbc_sound_wave_update;
  dst->gbc_update_count = gbc_update_count;
  dst->cpu_ticks = cpu_ticks;
}

static void verify_state(unsigned id) {
  st_oracle = st_in;
  oracle_render(&st_oracle);

  load_globals(&st_in);
  orig_render_gbc_sound();
  save_globals(&st_orig);

  load_globals(&st_in);
  render_gbc_sound();
  save_globals(&st_new);

  if (memcmp(&st_orig, &st_new, sizeof(SoundState)) != 0) {
    fprintf(stderr, "FAIL gba_sound mismatch vs frozen original on case %u\n", id);
    exit(1);
  }
  if (memcmp(&st_oracle, &st_new, sizeof(SoundState)) != 0) {
    fprintf(stderr, "FAIL gba_sound mismatch vs sample oracle on case %u\n", id);
    exit(1);
  }
}

int main(void) {
  init_sound();
  static const u32 freqs[2][2] = { {32768u, 15u}, {65536u, 16u} };
  static const u32 wave_vols[5] = { 0u, 4096u, 8192u, 12288u, 16384u };

  for (unsigned it = 0; it < 5000; it++) {
    memset(&st_in, 0, sizeof(st_in));
    unsigned fi = it & 1;
    st_in.sound_frequency = freqs[fi][0];
    st_in.sound_freq_bits = freqs[fi][1];
    st_in.sound_on = (it % 19 == 0) ? 0 : 1;
    st_in.gbc_sound_master_volume = rnd() & 3u;
    st_in.gbc_sound_master_volume_left = rnd() & 7u;
    st_in.gbc_sound_master_volume_right = (it % 3 == 0) ? st_in.gbc_sound_master_volume_left : (rnd() & 7u);
    st_in.gbc_sound_buffer_index = ((it & 3) == 0) ? (BUFFER_SIZE - 2 * ((rnd() & 63u) + 1u)) : ((rnd() & 0x7FFFu) << 1);
    st_in.gbc_sound_last_cpu_ticks = rnd() & 0xFFFFFu;
    u32 delta = (it % 23 == 0) ? 0u : (it % 17 == 0) ? (rnd() & 31u) : ((rnd() % 120000u) + 1u);
    st_in.cpu_ticks = st_in.gbc_sound_last_cpu_ticks + delta;
    st_in.gbc_sound_partial_ticks = rnd() & 0xFFFFu;
    st_in.gbc_sound_wave_update = (rnd() & 3u) == 0;
    st_in.io[REG_SOUNDCNT_X] = (u16)rnd();
    for (int i = 0; i < 16; i++) ((u8 *)st_in.io)[0x90 + i] = (u8)rnd();
    for (int i = 0; i < 64; i++) st_in.wave[i] = (s8)((rnd() & 15) - 8);
    for (unsigned k = 0; k < 256; k++) {
      u32 idx = (st_in.gbc_sound_buffer_index + k) & BUFFER_SIZE_MASK;
      st_in.buf[idx] = (s32)(rnd() % 20001u) - 10000;
    }
    for (int c = 0; c < 4; c++) {
      gbc_sound_struct *gs = &st_in.ch[c];
      gs->active_flag = (rnd() & 3u) != 0;
      gs->master_enable = (rnd() & 3u) != 0;
      gs->status = rnd() & 3u;
      gs->rate = rnd() & 2047u;
      gs->frequency_step = (rnd() & 0x3FFFFu) + 1u;
      gs->sample_index = rnd();
      switch (rnd() & 7u) {
        case 0: gs->tick_counter = 0xFFFFu; break;
        case 1: gs->tick_counter = 0xFF00u; break;
        case 2: gs->tick_counter = 0xFEFFu; break;
        case 3: gs->tick_counter = 0x10000u; break;
        case 4: gs->tick_counter = 0x0000u; break;
        default: gs->tick_counter = rnd() & 0xFFFFu; break;
      }
      gs->sample_table_idx = rnd() & 3u;
      gs->envelope_volume = rnd() & 15u;
      gs->envelope_direction = rnd() & 1u;
      gs->envelope_status = rnd() & 1u;
      gs->envelope_initial_ticks = (rnd() & 7u) + 1u;
      gs->envelope_ticks = (rnd() & 7u) + 1u;
      gs->sweep_status = rnd() & 1u;
      gs->sweep_direction = rnd() & 1u;
      gs->sweep_shift = rnd() & 7u;
      gs->sweep_initial_ticks = (rnd() & 7u) + 1u;
      gs->sweep_ticks = (rnd() & 7u) + 1u;
      gs->length_status = rnd() & 1u;
      gs->length_ticks = (rnd() & 7u) + 1u;
      gs->wave_type = rnd() & 1u;
      gs->wave_bank = rnd() & 1u;
      gs->wave_volume = wave_vols[rnd() % 5u];
      gs->noise_type = rnd() & 1u;
      if (c == 3) {
        u32 lim = (gs->noise_type ? 126u : 32767u) << 16;
        gs->sample_index %= lim;
        gs->frequency_step %= lim;
      }
    }
    verify_state(it);
  }
  puts("PASS gba_sound: 5000 cases vs frozen original render_gbc_sound and sample oracle (all 4 PSG channels, sweep, envelope, length, wave 32/64, 7/15 noise, wraparound)");
  return 0;
}
