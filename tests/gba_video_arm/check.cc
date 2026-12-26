/* Exhaustive differential test: compares production ARMv6K gba-core/video.cc +
 * gba_video_arm.S bit-for-bit against the REAL C++ gba-core/video.cc
 * (compiled with -DGBA_VIDEO_C_REF).
 * Covers:
 *   - All 6 GBA video modes (0, 1, 2, 3, 4, 5)
 *   - Text BG 4bpp & 8bpp: all 4 map sizes (256/512 x 256/512), H/V scroll 0..511,
 *     hflip/vflip, partial left/right tiles, charblock wrap, transparent/opaque tiles
 *   - Windows: WIN0, WIN1, WINOUT, WINOBJ (normal & inverted X/Y, effect bit 0x20)
 *   - Blending: alpha non-saturating & saturating, brighten, darken, ST-OBJ forced
 *     blend, OBJ-over-OBJ non-stacking, backdrop 1st/2nd target, cpu_blend=0/1
 *   - Mosaic: BG & OBJ horizontal/vertical mosaic (verifies fallback stays exact)
 *   - Affine & Bitmap modes (Modes 1-5)
 *   - Sprite edge cases: 4bpp/8bpp, hflip/vflip, 1D/2D mapping, all 12 shapes/sizes,
 *     negative delta_x left clipping, VRAM 0x7FFF wraparound, priorities 0..3, PIXCOPY
 *   - Stereo 3D DUALCOLOR path (positive & negative disparity)
 *   - PROT_NONE guard pages bracketing scanline output buffers!
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>
#include "harness.h"

/* GBA I/O register indices (halfword offsets matching video.cc) */
enum {
  R_DISPCNT  = 0x00,
  R_VCOUNT   = 0x03,
  R_BG0CNT   = 0x04,
  R_BG1CNT   = 0x05,
  R_BG2CNT   = 0x06,
  R_BG3CNT   = 0x07,
  R_BG0HOFS  = 0x08,
  R_BG0VOFS  = 0x09,
  R_BG1HOFS  = 0x0A,
  R_BG1VOFS  = 0x0B,
  R_BG2HOFS  = 0x0C,
  R_BG2VOFS  = 0x0D,
  R_BG3HOFS  = 0x0E,
  R_BG3VOFS  = 0x0F,
  R_BG2PA    = 0x10,
  R_BG2PB    = 0x11,
  R_BG2PC    = 0x12,
  R_BG2PD    = 0x13,
  R_BG3PA    = 0x18,
  R_BG3PB    = 0x19,
  R_BG3PC    = 0x1A,
  R_BG3PD    = 0x1B,
  R_WIN0H    = 0x20,
  R_WIN1H    = 0x21,
  R_WIN0V    = 0x22,
  R_WIN1V    = 0x23,
  R_WININ    = 0x24,
  R_WINOUT   = 0x25,
  R_MOSAIC   = 0x26,
  R_BLDCNT   = 0x28,
  R_BLDALPHA = 0x29,
  R_BLDY     = 0x2A,
};

static uint32_t rng = 0xC0FFEE11u;
static uint32_t rnd(void) {
  rng = rng * 1664525u + 1013904223u;
  return rng;
}

static GbaVideoCase vc;
/* OBJ windows use the row after the current row as scratch, including row 159. */
static const unsigned visible_pixels = 240 * 160;
static uint16_t ref_left[visible_pixels + 240], ref_right[visible_pixels + 240];
static uint16_t arm_left[visible_pixels + 240], arm_right[visible_pixels + 240];

static void seed_vram_pal(unsigned sparse_pct) {
  for (unsigned i = 0; i < 512; i++)
    vc.pal[i] = (uint16_t)(rnd() & 0xFFFFu);
  /* Populate VRAM with mix of all-zero tiles, sparse tiles, and dense tiles */
  for (unsigned i = 0; i < sizeof(vc.vram_data); i += 4) {
    uint32_t r = rnd();
    uint32_t w;
    if ((r & 1023u) < sparse_pct * 10u) {
      w = 0;
    } else if ((r & 3u) == 0) {
      /* Sparse nibbles/bytes */
      w = rnd() & rnd() & 0xFFFFFFFFu;
    } else {
      w = rnd();
    }
    memcpy(vc.vram_data + i, &w, 4);
  }
  /* Populate map blocks cleanly with varied tiles, hflip, vflip, subpalettes */
  for (unsigned blk = 0; blk < 32; blk++) {
    uint16_t *map = (uint16_t *)(vc.vram_data + blk * 2048);
    if (blk < 20) continue; /* keep low blocks as tile data */
    for (unsigned t = 0; t < 1024; t++) {
      uint16_t tile = (uint16_t)((rnd() & 0x00FFu) | ((rnd() & 0x3u) << 10) | ((rnd() & 0xFu) << 12));
      map[t] = tile;
    }
  }
}

static void populate_sprites(unsigned count, int allow_st, int allow_winobj, int allow_mosaic) {
  for (unsigned i = 0; i < 128; i++) {
    vc.oam[i * 4 + 0] = 0x0200; /* disabled */
    vc.oam[i * 4 + 1] = 0;
    vc.oam[i * 4 + 2] = 0;
    vc.oam[i * 4 + 3] = 0x0100; /* affine identity if used */
  }
  for (unsigned i = 0; i < count && i < 128; i++) {
    unsigned shape = rnd() % 3u; /* 0, 1, 2 (3 prohibited) */
    unsigned size = rnd() & 3u;
    unsigned is8bpp = rnd() & 1u;
    unsigned mode = 0;
    unsigned r = rnd() & 7u;
    if (allow_st && r == 1) mode = 1;       /* semi-transparent */
    else if (allow_winobj && r == 2) mode = 2; /* OBJ window */
    unsigned mosaic = (allow_mosaic && (rnd() & 7u) == 0) ? 1u : 0u;
    unsigned y = rnd() % 256u;
    /* Include negative X (-63..-1) and right-edge clipping (200..255) */
    int x = (int)(rnd() % 320u) - 64;
    unsigned hflip = rnd() & 1u;
    unsigned vflip = rnd() & 1u;
    unsigned prio = rnd() & 3u;
    unsigned pal = rnd() & 15u;
    /* Force tile >= 512 on half of sprites so bitmap modes draw them too */
    unsigned tile = (rnd() & 0x1FFu) | ((rnd() & 1u) ? 0x200u : 0u);

    vc.oam[i * 4 + 0] = (uint16_t)((y & 0xFFu) | (mode << 10) | (mosaic << 12) | (is8bpp << 13) | (shape << 14));
    vc.oam[i * 4 + 1] = (uint16_t)(((unsigned)x & 0x1FFu) | (hflip << 12) | (vflip << 13) | (size << 14));
    vc.oam[i * 4 + 2] = (uint16_t)(tile | (prio << 10) | (pal << 12));
  }
}

static void compare_rows(const char *tag, unsigned cid, unsigned r0, unsigned r1, int check_right) {
  memset(ref_left, 0x5A, sizeof(ref_left));
  memset(arm_left, 0x5A, sizeof(arm_left));
  if (check_right) {
    memset(ref_right, 0xA5, sizeof(ref_right));
    memset(arm_right, 0xA5, sizeof(arm_right));
  }
  ref_render_frame(&vc, ref_left, check_right ? ref_right : NULL, r0, r1);
  arm_render_frame(&vc, arm_left, check_right ? arm_right : NULL, r0, r1);

  if (memcmp(ref_left, arm_left, visible_pixels * sizeof(uint16_t)) != 0) {
    for (unsigned y = 0; y < 160; y++) {
      for (unsigned x = 0; x < 240; x++) {
        uint16_t a = ref_left[y * 240 + x], b = arm_left[y * 240 + x];
        if (a != b) {
          fprintf(stderr, "FAIL [%s case %u] LEFT mismatch at (%u,%u): ref=%04x arm=%04x DISPCNT=%04x BLDCNT=%04x BLDALPHA=%04x BLDY=%04x BGCNT=%04x,%04x,%04x,%04x HOFS=%u,%u,%u,%u MOS=%04x\n",
                  tag, cid, x, y, a, b, vc.io[R_DISPCNT], vc.io[R_BLDCNT],
                  vc.io[R_BLDALPHA], vc.io[R_BLDY],
                  vc.io[R_BG0CNT], vc.io[R_BG1CNT], vc.io[R_BG2CNT], vc.io[R_BG3CNT],
                  vc.io[R_BG0HOFS], vc.io[R_BG1HOFS], vc.io[R_BG2HOFS], vc.io[R_BG3HOFS],
                  vc.io[R_MOSAIC]);
          exit(1);
        }
      }
    }
  }
  if (check_right && memcmp(ref_right, arm_right, visible_pixels * sizeof(uint16_t)) != 0) {
    for (unsigned y = 0; y < 160; y++) {
      for (unsigned x = 0; x < 240; x++) {
        uint16_t a = ref_right[y * 240 + x], b = arm_right[y * 240 + x];
        if (a != b) {
          fprintf(stderr, "FAIL [%s case %u] RIGHT mismatch at (%u,%u): ref=%04x arm=%04x\n",
                  tag, cid, x, y, a, b);
          exit(1);
        }
      }
    }
  }
}

/* Guarded-buffer test: place 240-pixel scanline right against a PROT_NONE page
 * on the right (and then on the left) to catch any 1-byte OOB access. */
static void test_guarded_buffers(void) {
  long ps = sysconf(_SC_PAGESIZE);
  assert(ps > 0);
  size_t pagesz = (size_t)ps;
  uint8_t *mem = (uint8_t *)mmap(NULL, 3 * pagesz, PROT_READ | PROT_WRITE,
                                 MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  assert(mem != MAP_FAILED);
  assert(mprotect(mem, pagesz, PROT_NONE) == 0);
  assert(mprotect(mem + 2 * pagesz, pagesz, PROT_NONE) == 0);

  uint16_t *mid_lo = (uint16_t *)(mem + pagesz);                      /* left-guarded at byte 0 */
  uint16_t *mid_hi = (uint16_t *)(mem + 2 * pagesz - 240 * 2);        /* right-guarded at pixel 240 */
  uint16_t ref_buf[240];

  seed_vram_pal(25);
  populate_sprites(32, 1, 0, 0);

  static const unsigned spans[][2] = {
    {0, 240}, {0, 1}, {239, 240}, {1, 239}, {3, 19}, {7, 8}, {8, 9},
    {15, 240}, {0, 7}, {1, 7}, {5, 13}, {111, 111}, {0, 239}, {1, 240}
  };
  for (unsigned s = 0; s < sizeof(spans) / sizeof(spans[0]); s++) {
    unsigned start = spans[s][0], end = spans[s][1];
    for (unsigned eff = 0; eff < 4; eff++) {
      for (unsigned is8 = 0; is8 < 2; is8++) {
        memset(vc.io, 0, sizeof(vc.io));
        vc.io[R_DISPCNT] = (uint16_t)(0 | (0x1Fu << 8) | ((s & 1) ? 0x40 : 0));
        vc.io[R_VCOUNT] = (uint16_t)((s * 7 + eff * 13) % 160);
        for (int b = 0; b < 4; b++) {
          vc.io[R_BG0CNT + b] = (uint16_t)(
            (b & 3) | ((b & 1) << 2) | (is8 << 7) | ((20 + b * 2) << 8) | (((s + b) & 3) << 14));
          vc.io[R_BG0HOFS + b * 2] = (uint16_t)((s * 37 + b * 19) & 511);
          vc.io[R_BG0VOFS + b * 2] = (uint16_t)((s * 53 + b * 23) & 511);
        }
        vc.io[R_BLDCNT] = (uint16_t)((eff << 6) | 0x3F3Fu);
        vc.io[R_BLDALPHA] = (uint16_t)(eff == 1 ? 0x0C0Au : 0x0709u);
        vc.io[R_BLDY] = 9;
        vc.cpu_blend = 1;
        vc.lim = 1;
        vc.stereo_strength = 0;

        memset(ref_buf, 0xCC, sizeof(ref_buf));
        ref_render_single_row(&vc, ref_buf, start, end, 0x3F);

        /* Left-guarded check */
        memset(mid_lo, 0xCC, 240 * 2);
        arm_render_single_row(&vc, mid_lo, start, end, 0x3F);
        assert(memcmp(ref_buf, mid_lo, 240 * 2) == 0);

        /* Right-guarded check */
        memset(mid_hi, 0xCC, 240 * 2);
        arm_render_single_row(&vc, mid_hi, start, end, 0x3F);
        assert(memcmp(ref_buf, mid_hi, 240 * 2) == 0);
      }
    }
  }
  munmap(mem, 3 * pagesz);
}

static unsigned test_vertical_bg_mosaic(void) {
  const unsigned frames = 200;
  const unsigned rows_per_frame = 20;
  for (unsigned frame = 0; frame < frames; frame++) {
    seed_vram_pal(15 + frame % 40);
    populate_sprites(48, 0, 1, 0);
    /* Keep an opaque OBJ-window pixel on the last visible row. */
    vc.oam[0] = 152 | (2 << 10);
    vc.oam[1] = 120;
    vc.oam[2] = 0;
    vc.vram_data[0x10000 + 7 * 4] = 0x11;
    memset(vc.io, 0, sizeof(vc.io));
    vc.io[R_DISPCNT] = 0x9F40; /* Mode 0, BG0-3, 1D OBJ and OBJ window. */
    vc.io[R_WINOUT] = 0x3B3F;
    vc.io[R_MOSAIC] = (uint16_t)((1 + (rnd() >> 16) % 15) << 4);
    vc.io[R_BLDCNT] = (uint16_t)(((frame % 4) << 6) | 0x3F3F);
    vc.io[R_BLDALPHA] = 0x0A08;
    vc.io[R_BLDY] = 9;
    for (unsigned b = 0; b < 4; b++) {
      unsigned bpp = (rnd() >> 16) & 1u;
      unsigned size = (rnd() >> 16) & 3u;
      vc.io[R_BG0CNT + b] = (uint16_t)(b | 0x40 | (bpp << 7) |
                                      ((20 + b * 2) << 8) | (size << 14));
      vc.io[R_BG0HOFS + b * 2] = (uint16_t)((rnd() >> 16) & 511u);
      vc.io[R_BG0VOFS + b * 2] = (uint16_t)((rnd() >> 16) & 511u);
    }
    vc.cpu_blend = 1;
    vc.lim = 1;
    vc.stereo_strength = 0;
    for (unsigned row = 0; row < rows_per_frame; row++) {
      uint16_t ref_span[240 * 2], arm_span[240 * 2];
      unsigned start = (rnd() >> 16) % 240;
      unsigned end = start + 1 + (rnd() >> 16) % (240 - start);
      unsigned flags = (rnd() >> 16) & 0x3F;
      vc.io[R_VCOUNT] = (uint16_t)((rnd() >> 16) % 160);
      memset(ref_span, 0xCC, sizeof(ref_span));
      memset(arm_span, 0xCC, sizeof(arm_span));
      ref_render_single_row(&vc, ref_span, start, end, flags);
      arm_render_single_row(&vc, arm_span, start, end, flags);
      if (memcmp(ref_span, arm_span, 240 * sizeof(uint16_t)) != 0) {
        fprintf(stderr, "FAIL [vertical BG mosaic frame %u row %u] y=%u span=%u..%u flags=%02x MOS=%04x\n",
                frame, row, vc.io[R_VCOUNT], start, end, flags, vc.io[R_MOSAIC]);
        exit(1);
      }
    }
    compare_rows("vertical BG mosaic", frame, 0, 160, 0);
  }
  return frames * (rows_per_frame + 1);
}

static void test_stereo(void) {
  seed_vram_pal(25);
  populate_sprites(24, 0, 0, 0);
  memset(vc.io, 0, sizeof(vc.io));
  vc.io[R_DISPCNT] = 0x1F00; /* Mode 0, BG0-3 + OBJ, no windows or blend. */
  for (unsigned b = 0; b < 4; b++) {
    vc.io[R_BG0CNT + b] = (uint16_t)(b | ((b & 1) << 7) | ((20 + b * 2) << 8) | (b << 14));
    vc.io[R_BG0HOFS + b * 2] = (uint16_t)(b * 73 + 5);
    vc.io[R_BG0VOFS + b * 2] = (uint16_t)(b * 41 + 3);
  }
  vc.cpu_blend = 1;
  vc.lim = 1;
  vc.stereo_strength = 256;
  for (unsigned frame = 0; frame < 150; frame++) {
    /* Warm up the depth estimator, then also exercise a 4bpp base layer. */
    if (frame == 100)
      vc.io[R_BG3CNT] &= ~0x80u;
    compare_rows("stereo-dual", frame, 0, 160, 1);
  }
}

int main(void) {
  unsigned total_cases = 0;

  /* 1. Guarded-buffer boundary & alignment tests */
  test_guarded_buffers();

  /* 2. Mode 0-2 exhaustive randomized differential suite:
   *    all BG sizes/bpp/scroll/flip, windows (WIN0/1/OUT/OBJ, inverted),
   *    blending (NONE/BLEND/BRIGHT/DARK, saturating & non-saturating, cpu_blend=0/1),
   *    mosaic on/off, sprites 4bpp/8bpp 1D/2D hflip/vflip/ST/WINOBJ. */
  for (unsigned it = 0; it < 200; it++) {
    seed_vram_pal(20 + (it % 40));
    unsigned mode = (it < 120) ? 0u : (it < 165) ? 1u : 2u;
    unsigned allow_winobj = ((it & 3) == 3);
    unsigned allow_st = ((it & 1) == 0);
    unsigned allow_mosaic = ((it % 7) == 0);
    populate_sprites(16 + (it % 48), allow_st, allow_winobj, allow_mosaic);

    memset(vc.io, 0, sizeof(vc.io));
    unsigned win_bits = (it % 8) << 13;
    unsigned obj1d = (it & 1) ? 0x40u : 0u;
    unsigned layers_on = (0x1Fu & (rnd() | 0x11u)) << 8;
    vc.io[R_DISPCNT] = (uint16_t)(mode | obj1d | layers_on | win_bits);

    for (int b = 0; b < 4; b++) {
      unsigned prio = rnd() & 3u;
      unsigned tile_blk = rnd() & 3u;
      unsigned mos = (allow_mosaic && (rnd() & 1)) ? 0x40u : 0u;
      unsigned bpp8 = (rnd() & 1) ? 0x80u : 0u;
      unsigned map_blk = 20u + (rnd() % 11u);
      unsigned map_sz = rnd() & 3u;
      unsigned wrap = (rnd() & 1) ? 0x2000u : 0u;
      vc.io[R_BG0CNT + b] = (uint16_t)(prio | (tile_blk << 2) | mos | bpp8 | (map_blk << 8) | wrap | (map_sz << 14));
      vc.io[R_BG0HOFS + b * 2] = (uint16_t)(rnd() & 511u);
      vc.io[R_BG0VOFS + b * 2] = (uint16_t)(rnd() & 511u);
    }

    /* Affine params for modes 1/2 */
    vc.io[R_BG2PA] = (uint16_t)(int16_t)((rnd() % 512) - 256);
    vc.io[R_BG2PB] = (uint16_t)(int16_t)((rnd() % 512) - 256);
    vc.io[R_BG2PC] = (it & 1) ? 0 : (uint16_t)(int16_t)((rnd() % 256) - 128);
    vc.io[R_BG2PD] = (uint16_t)(int16_t)((rnd() % 512) - 256);
    vc.io[R_BG3PA] = (uint16_t)(int16_t)(256 + (rnd() % 128));
    vc.io[R_BG3PB] = 0;
    vc.io[R_BG3PC] = (it & 2) ? 0 : 64;
    vc.io[R_BG3PD] = 256;
    vc.affine_x[0] = (int32_t)(rnd() & 0xFFFFu) - 0x4000;
    vc.affine_y[0] = (int32_t)(rnd() & 0xFFFFu) - 0x4000;
    vc.affine_x[1] = (int32_t)(rnd() & 0xFFFFu) - 0x4000;
    vc.affine_y[1] = (int32_t)(rnd() & 0xFFFFu) - 0x4000;

    /* Windows (include inverted left > right and top > bottom!) */
    vc.io[R_WIN0H] = (uint16_t)(((rnd() % 241) << 8) | (rnd() % 241));
    vc.io[R_WIN1H] = (uint16_t)(((rnd() % 241) << 8) | (rnd() % 241));
    vc.io[R_WIN0V] = (uint16_t)(((rnd() % 161) << 8) | (rnd() % 161));
    vc.io[R_WIN1V] = (uint16_t)(((rnd() % 161) << 8) | (rnd() % 161));
    vc.io[R_WININ] = (uint16_t)(rnd() & 0x3F3Fu);
    vc.io[R_WINOUT] = (uint16_t)(rnd() & 0x3F3Fu);
    vc.io[R_MOSAIC] = allow_mosaic ? (uint16_t)(rnd() & 0xFFFFu) : 0;

    /* Blending & brightness: test all 4 effects, saturation & non-saturation, cpu_blend=0/1 */
    unsigned eff = it % 4u;
    vc.io[R_BLDCNT] = (uint16_t)((rnd() & 0x3F3Fu) | (eff << 6));
    unsigned eva = (it % 5 == 0) ? (12 + (rnd() & 7)) : (rnd() % 20);
    unsigned evb = (it % 5 == 0) ? (12 + (rnd() & 7)) : (rnd() % 20);
    vc.io[R_BLDALPHA] = (uint16_t)(eva | (evb << 8));
    vc.io[R_BLDY] = (uint16_t)(rnd() % 22);

    vc.cpu_blend = (it % 13 == 0) ? 0 : 1;
    vc.lim = (it & 1);
    vc.stereo_strength = 0;

    /* Render 16 representative scanlines per case (covers full frame geometry) */
    unsigned r0 = (it * 7) % 144;
    compare_rows("modes0-2", it, r0, r0 + 16, 0);
    total_cases++;
  }

  /* 3. Bitmap modes (Modes 3, 4, 5) with sprites, windows, blending, mosaic */
  for (unsigned it = 0; it < 48; it++) {
    seed_vram_pal(15);
    populate_sprites(24, 1, (it & 1), (it % 5 == 0));
    unsigned mode = 3u + (it % 3u);
    memset(vc.io, 0, sizeof(vc.io));
    vc.io[R_DISPCNT] = (uint16_t)(mode | ((it & 1) << 4) | 0x1400u | ((it & 3) << 13));
    vc.io[R_BG2CNT] = (uint16_t)((it & 3) | ((it % 5 == 0) ? 0x40 : 0));
    vc.io[R_BG2PA] = (it % 3 == 0) ? 256 : (uint16_t)(128 + (rnd() & 255));
    vc.io[R_BG2PC] = (it % 3 == 2) ? 64 : 0;
    vc.io[R_BG2PD] = 256;
    vc.affine_x[0] = (it % 4 == 0) ? -2560 : 0;
    vc.affine_y[0] = 0;
    vc.io[R_WIN0H] = 0x10E0;
    vc.io[R_WIN0V] = 0x00A0;
    vc.io[R_WININ] = 0x3F3F;
    vc.io[R_WINOUT] = 0x1F3F;
    vc.io[R_MOSAIC] = (it % 5 == 0) ? 0x2222 : 0;
    vc.io[R_BLDCNT] = (uint16_t)((rnd() & 0x3F3Fu) | ((it % 4) << 6));
    vc.io[R_BLDALPHA] = 0x0A08;
    vc.io[R_BLDY] = 7;
    vc.cpu_blend = 1;
    vc.lim = 1;
    vc.stereo_strength = 0;
    compare_rows("modes3-5", it, 0, 16, 0);
    total_cases++;
  }

  test_stereo();
  total_cases += 150;
#ifdef BB_GBA_RELAYOUT_TEST
  unsigned text_calls = text_kernel_calls();
#endif
  total_cases += test_vertical_bg_mosaic();
#ifdef BB_GBA_RELAYOUT_TEST
  if (text_kernel_calls() == text_calls) {
    fprintf(stderr, "FAIL vertical BG mosaic never called an ARM text kernel\n");
    return 1;
  }
  if (!check_kernel_coverage())
    return 1;
#endif

  printf("PASS gba_video_arm: %u differential scenes + guarded-buffer tests, 0 mismatches vs real C++ video.cc\n",
         total_cases);
  return 0;
}
