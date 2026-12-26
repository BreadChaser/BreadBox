/*
 * PICA200 Fixed-Pipeline Reference Rasteriser for SNES PPU Study (Step G0).
 * GPL-2.0-or-later.
 *
 * Models ONLY operations available on the 3DS PICA200 fixed pipeline:
 *   1. Nearest-neighbour texture fetch from Morton-swizzled L4/L8 tile atlas.
 *      Source: 3dbrew GPU/Internal_Registers (TEXUNIT0_TYPE = L4/L8, NEAREST).
 *   2. Palette lookup via PICA200 bump-map + lighting LUT (GPU_LUT_RR/RG/RB),
 *      Q0.12 base + 7-unit interior bias, delta=0.
 *      Source: BreadBox hardware-verified systems/gba/palette_lut.h & index_gpu.c:62-84,211
 *      (0..254 exact on New 3DS hardware; 255 clamps to 254, identical after RGB565).
 *   3. 24-bit Depth (GPU_GREATER) + 8-bit Stencil (GPU_STENCIL_TEST) + Scissor
 *      + Alpha Test (GPU_GREATER 0 on L4/L8 index before depth/stencil write).
 *      Source: 3dbrew GPU/Internal_Registers (DEPTHBUFFER/STENCIL/SCISSOR/ALPHATEST).
 *   4. Render-to-texture for Main & Sub screens (2x 256x256 RGBA8 + D24S8 = 768 KiB
 *      <= 1.17 MiB Old 3DS free VRAM).
 *   5. Resolve pass via 6-stage TEV combiners & 8-bit UNORM Alpha Blend:
 *      - Full Add / Full Sub: TEV GPU_ADD / GPU_SUBTRACT (clamped [0..255]).
 *      - Half Add / Half Sub: 8-bit UNORM blend with constant factor 128/255:
 *        (m * 128 + s * 128 + 127) / 255 and max(0, (m * 128 - s * 128) / 255).
 *        ASSUMPTION: exact PICA200 8-bit UNORM blend rounding (to be verified on White
 *        New 3DS with a 1-pattern test per CONSOLE-REQUEST.md).
 *      - Master Brightness ($2100 bits 0..3): TEV GPU_MODULATE by constant
 *        k = (bright * 255 + 7) / 15 -> (c * k + 127) / 255.
 *        ASSUMPTION: exact PICA200 TEV multiply rounding (verified on White).
 *   6. Final RGBA8 -> RGB565 conversion via BreadBox's hardware-verified
 *      index_gpu.c:236-246 trick (AND 0xFFF8FCF8, ADD 0x00030203, GX_DisplayTransfer),
 *      which yields exact bit-shifted RGB565: (r8>>3)<<11 | (g8>>2)<<5 | (b8>>3).
 */
#pragma once

#include <stdint.h>
#include <string.h>

/* BreadBox hardware-verified PICA200 LUT encoding (systems/gba/palette_lut.h) */
static inline unsigned pica_lut_encode(unsigned v)
{
    if (!v) return 0;
    unsigned e = (v * 4096u + 254u) / 255u + 7u;
    return e > 4095u ? 4095u : e;
}

static inline uint8_t pica_lut_eval(unsigned lut_word)
{
    /* Q0.12 LUT output quantised to 8-bit UNORM fragment colour */
    unsigned v = (lut_word * 255u) >> 12;
    return (uint8_t)(v > 255u ? 255u : v);
}

/* Convert SNES BGR555 (0..31 per channel) to 8-bit UNORM matching Supafaust RGB565 */
static inline void snes_bgr555_to_rgba8(uint16_t c, uint8_t *r, uint8_t *g, uint8_t *b)
{
    unsigned r5 = c & 0x1Fu;
    unsigned g5 = (c >> 5) & 0x1Fu;
    unsigned b5 = (c >> 10) & 0x1Fu;
    unsigned g6 = (g5 << 1) | (g5 >> 4);
    *r = (uint8_t)(r5 << 3);
    *g = (uint8_t)(g6 << 2);
    *b = (uint8_t)(b5 << 3);
}

/* Proven index_gpu.c:236-246 RGBA8 -> RGB565 exact bit-shift conversion */
static inline uint16_t pica_rgba8_to_rgb565(uint8_t r, uint8_t g, uint8_t b)
{
    return (uint16_t)(((unsigned)(r >> 3) << 11) | ((unsigned)(g >> 2) << 5) | (unsigned)(b >> 3));
}

/* Exact 8-bit UNORM TEV modulate (ASSUMPTION: round-half-up /255; verify on White) */
static inline uint8_t pica_unorm_mul(uint8_t a, uint8_t b)
{
    return (uint8_t)(((unsigned)a * (unsigned)b + 127u) / 255u);
}

/* Exact 8-bit UNORM blend half-add / half-sub with factor 128/255 (ASSUMPTION: verify on White) */
static inline uint8_t pica_unorm_half_add(uint8_t m, uint8_t s)
{
    unsigned v = ((unsigned)m * 128u + (unsigned)s * 128u + 127u) / 255u;
    return (uint8_t)(v > 255u ? 255u : v);
}

static inline uint8_t pica_unorm_half_sub(uint8_t m, uint8_t s)
{
    int v = ((int)m * 128 - (int)s * 128) / 255;
    return (uint8_t)(v < 0 ? 0 : (v > 255 ? 255 : v));
}

/* Evaluate SNES hardware window mask (0 = outside, 1 = inside/masked) for a layer or color window */
static inline int pica_eval_window(unsigned x, uint8_t wsel, uint8_t logic,
                                   uint8_t w1l, uint8_t w1r, uint8_t w2l, uint8_t w2r)
{
    int en1 = (wsel & 0x02) != 0;
    int en2 = (wsel & 0x08) != 0;
    if (!en1 && !en2)
        return 0;
    int in1 = (x >= w1l && x <= w1r) ^ ((wsel & 0x01) != 0);
    int in2 = (x >= w2l && x <= w2r) ^ ((wsel & 0x04) != 0);
    if (en1 && !en2) return in1;
    if (!en1 && en2) return in2;
    switch (logic & 3u) {
        case 0: return in1 | in2;        /* OR */
        case 1: return in1 & in2;        /* AND */
        case 2: return in1 ^ in2;        /* XOR */
        default: return !(in1 ^ in2);    /* XNOR */
    }
}

/* SNES priority rank table (higher Z wins under PICA200 GPU_GREATER depth test).
 * Matches SNES hardware priority order per BG mode (0..7) + Mode 1 BG3-high bit. */
static inline uint16_t pica_bg_depth(unsigned mode, unsigned bg, unsigned prio, bool bg3_hi)
{
    switch (mode) {
        case 0: {
            /* BG3p0(1), BG2p0(2), S0(3), BG3p1(4), BG2p1(5), S1(6), BG1p0(7), BG0p0(8), S2(9), BG1p1(10), BG0p1(11), S3(12) */
            static const uint16_t t[4][2] = {{8,11},{7,10},{2,5},{1,4}};
            return t[bg][prio] * 256u;
        }
        case 1: {
            /* BG2p0(1), S0(2), BG2p1(3 or 11 if bg3_hi), S1(4), BG1p0(5), BG0p0(6), S2(7), BG1p1(8), BG0p1(9), S3(10) */
            if (bg == 2) return (prio ? (bg3_hi ? 11u : 3u) : 1u) * 256u;
            static const uint16_t t[2][2] = {{6,9},{5,8}};
            return t[bg][prio] * 256u;
        }
        case 2: case 3: case 4: case 5: {
            /* BG1p0(1), S0(2), BG0p0(3), S1(4), BG1p1(5), S2(6), BG0p1(7), S3(8) */
            static const uint16_t t[2][2] = {{3,7},{1,5}};
            return t[bg][prio] * 256u;
        }
        case 6: {
            /* S0(2), BG0p0(3), S1(4), S2(6), BG0p1(7), S3(8) */
            return (prio ? 7u : 3u) * 256u;
        }
        default: /* Mode 7 */
            return 3u * 256u;
    }
}

static inline uint16_t pica_spr_depth(unsigned mode, unsigned sprio, unsigned oam_order)
{
    uint16_t base;
    switch (mode) {
        case 0: { static const uint16_t s[4] = {3, 6, 9, 12}; base = s[sprio]; break; }
        case 1: { static const uint16_t s[4] = {2, 4, 7, 10}; base = s[sprio]; break; }
        default: { static const uint16_t s[4] = {2, 4, 6, 8}; base = s[sprio]; break; }
    }
    /* Earlier OAM index (lower oam_order 0..127) wins over later sprites -> higher Z */
    return (uint16_t)(base * 256u + (255u - (oam_order & 127u)));
}

/* Decode 1 pixel from SNES planar VRAM tile (exact L4/L8 Morton fetch equivalent) */
static inline uint8_t pica_fetch_tile_px(const uint16_t *vram, uint32_t tile_word_addr,
                                         unsigned bpp, unsigned px, unsigned py)
{
    unsigned sh = 7u - (px & 7u);
    uint16_t w01 = vram[(tile_word_addr + (py & 7u)) & 0x7FFFu];
    uint8_t idx = (uint8_t)(((w01 >> sh) & 1u) | (((w01 >> (sh + 8u)) & 1u) << 1));
    if (bpp >= 4) {
        uint16_t w23 = vram[(tile_word_addr + 8u + (py & 7u)) & 0x7FFFu];
        idx |= (uint8_t)((((w23 >> sh) & 1u) << 2) | (((w23 >> (sh + 8u)) & 1u) << 3));
    }
    if (bpp == 8) {
        uint16_t w45 = vram[(tile_word_addr + 16u + (py & 7u)) & 0x7FFFu];
        uint16_t w67 = vram[(tile_word_addr + 24u + (py & 7u)) & 0x7FFFu];
        idx |= (uint8_t)((((w45 >> sh) & 1u) << 4) | (((w45 >> (sh + 8u)) & 1u) << 5) |
                         (((w67 >> sh) & 1u) << 6) | (((w67 >> (sh + 8u)) & 1u) << 7));
    }
    return idx;
}
