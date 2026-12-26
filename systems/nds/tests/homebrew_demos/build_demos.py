#!/usr/bin/env python3
"""build_demos.py OUT_DIR: build 9 clean-room bare-metal ARM9+ARM7 DS feature demos. CC0-1.0.

Each demo is compiled from scratch with open ARM GCC (arm-none-eabi-gcc) using only GBATEK
hardware register definitions, with zero third-party assets. Together with 41 freely licensed
devkitPro/nds-examples ROMs, they form the 50-program Nintendo DS homebrew conformance suite.
"""
import os
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

COMMON_HDR = r"""
#ifndef DEMO_REGS_H
#define DEMO_REGS_H
#include <stdint.h>

#define REG8(a)  (*(volatile uint8_t *)(uintptr_t)(a))
#define REG16(a) (*(volatile uint16_t *)(uintptr_t)(a))
#define REG32(a) (*(volatile uint32_t *)(uintptr_t)(a))

#define REG_DISPCNT_A   REG32(0x04000000)
#define REG_DISPSTAT    REG16(0x04000004)
#define REG_VCOUNT      REG16(0x04000006)
#define REG_BG0CNT_A    REG16(0x04000008)
#define REG_BG1CNT_A    REG16(0x0400000A)
#define REG_BG2CNT_A    REG16(0x0400000C)
#define REG_BG3CNT_A    REG16(0x0400000E)
#define REG_BG0HOFS_A   REG16(0x04000010)
#define REG_BG0VOFS_A   REG16(0x04000012)
#define REG_BG1HOFS_A   REG16(0x04000014)
#define REG_BG1VOFS_A   REG16(0x04000016)
#define REG_BG2PA_A     REG16(0x04000020)
#define REG_BG2PB_A     REG16(0x04000022)
#define REG_BG2PC_A     REG16(0x04000024)
#define REG_BG2PD_A     REG16(0x04000026)
#define REG_BG2X_A      REG32(0x04000028)
#define REG_BG2Y_A      REG32(0x0400002C)
#define REG_BG3PA_A     REG16(0x04000030)
#define REG_BG3PB_A     REG16(0x04000032)
#define REG_BG3PC_A     REG16(0x04000034)
#define REG_BG3PD_A     REG16(0x04000036)
#define REG_BG3X_A      REG32(0x04000038)
#define REG_BG3Y_A      REG32(0x0400003C)
#define REG_WIN0H_A     REG16(0x04000040)
#define REG_WIN1H_A     REG16(0x04000042)
#define REG_WIN0V_A     REG16(0x04000044)
#define REG_WIN1V_A     REG16(0x04000046)
#define REG_WININ_A     REG16(0x04000048)
#define REG_WINOUT_A    REG16(0x0400004A)
#define REG_MOSAIC_A    REG16(0x0400004C)
#define REG_BLDCNT_A    REG16(0x04000050)
#define REG_BLDALPHA_A  REG16(0x04000052)
#define REG_BLDY_A      REG16(0x04000054)
#define REG_DISPCAPCNT  REG32(0x04000064)
#define REG_MBRIGHT_A   REG16(0x0400006C)

#define REG_DISPCNT_B   REG32(0x04001000)
#define REG_BG0CNT_B    REG16(0x04001008)
#define REG_BG1CNT_B    REG16(0x0400100A)
#define REG_BG2CNT_B    REG16(0x0400100C)
#define REG_BG2PA_B     REG16(0x04001020)
#define REG_BG2PB_B     REG16(0x04001022)
#define REG_BG2PC_B     REG16(0x04001024)
#define REG_BG2PD_B     REG16(0x04001026)
#define REG_BG2X_B      REG32(0x04001028)
#define REG_BG2Y_B      REG32(0x0400102C)
#define REG_BLDCNT_B    REG16(0x04001050)
#define REG_BLDY_B      REG16(0x04001054)
#define REG_MBRIGHT_B   REG16(0x0400106C)

#define REG_AUXSPICNT   REG16(0x040001A0)
#define REG_AUXSPIDATA  REG8(0x040001A2)
#define REG_SPICNT      REG16(0x040001C0)
#define REG_SPIDATA     REG8(0x040001C2)
#define REG_EXTKEYIN    REG16(0x04000136)
#define REG_IME         REG32(0x04000208)
#define REG_IE          REG32(0x04000210)
#define REG_IF          REG32(0x04000214)

#define REG_VRAMCNT_A   REG8(0x04000240)
#define REG_VRAMCNT_B   REG8(0x04000241)
#define REG_VRAMCNT_C   REG8(0x04000242)
#define REG_VRAMCNT_D   REG8(0x04000243)
#define REG_VRAMCNT_E   REG8(0x04000244)
#define REG_VRAMCNT_F   REG8(0x04000245)
#define REG_VRAMCNT_G   REG8(0x04000246)
#define REG_VRAMCNT_H   REG8(0x04000248)
#define REG_VRAMCNT_I   REG8(0x04000249)
#define REG_POWCNT1     REG16(0x04000304)

#define REG_SOUNDCNT    REG16(0x04000500)
#define REG_SOUNDBIAS   REG16(0x04000504)
#define REG_SNDCAP0CNT  REG8(0x04000508)
#define REG_SNDCAP0DAD  REG32(0x04000510)
#define REG_SNDCAP0LEN  REG16(0x04000514)

#define PAL_A   ((volatile uint16_t *)(uintptr_t)0x05000000)
#define PAL_O_A ((volatile uint16_t *)(uintptr_t)0x05000200)
#define PAL_B   ((volatile uint16_t *)(uintptr_t)0x05000400)
#define PAL_O_B ((volatile uint16_t *)(uintptr_t)0x05000600)
#define OAM_A   ((volatile uint16_t *)(uintptr_t)0x07000000)
#define OAM_B   ((volatile uint16_t *)(uintptr_t)0x07000400)

static inline void swi_vblank_wait(void) { __asm__ volatile("swi 0x050000" ::: "r0", "r1", "r2", "r3", "memory"); }
static inline uint16_t rgb15(unsigned r, unsigned g, unsigned b) { return (uint16_t)((r & 31u) | ((g & 31u) << 5) | ((b & 31u) << 10)); }

static inline void clear_oam(volatile uint16_t *oam) {
    for (unsigned i = 0; i < 128; i++) {
        oam[i * 4 + 0] = 0x0200u;
        oam[i * 4 + 1] = 0;
        oam[i * 4 + 2] = 0;
    }
}
#endif
"""

IDLE_ARM7 = r"""
#include "demo_regs.h"
static void arm7_irq(void) {
    uint32_t f = REG_IF;
    REG_IF = f;
    REG32(0x0380FFF8) |= f;
}
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x0380FFFC) = (uint32_t)(uintptr_t)arm7_irq;
    REG_DISPSTAT = (1u << 3);
    REG_IE = 1u;
    REG_IME = 1u;
    for (;;) swi_vblank_wait();
}
"""

DEMOS = {}

# 1. Extended 512x256 16bpp direct-color affine bitmap + 256-color bitmap on Engine B
DEMOS["demo_ext_bitmap_512"] = (
    r"""
#include "demo_regs.h"
static void irq9(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x03003FF8) |= f; }
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; REG_VRAMCNT_B = 0x89u; /* 256 KiB Main BG A+B for 512x256x16bpp! */
    REG_VRAMCNT_C = 0x84u;                        /* 128 KiB Sub BG C for 256x256x8bpp */
    volatile uint16_t *bm_a = (volatile uint16_t *)(uintptr_t)0x06000000;
    for (unsigned y = 0; y < 256; y++)
        for (unsigned x = 0; x < 512; x++)
            bm_a[y * 512 + x] = (uint16_t)(0x8000u | rgb15((x >> 4) & 31u, (y >> 3) & 31u, ((x ^ y) >> 3) & 31u));
    for (unsigned i = 0; i < 256; i++)
        PAL_B[i] = rgb15(i & 31u, (i >> 3) & 31u, (31u - (i & 31u)));
    volatile uint16_t *bm_b = (volatile uint16_t *)(uintptr_t)0x06200000;
    for (unsigned y = 0; y < 256; y++)
        for (unsigned x = 0; x < 256; x += 2) {
            uint8_t p0 = (uint8_t)((x + y) & 255u);
            uint8_t p1 = (uint8_t)((x + 1 + y) & 255u);
            bm_b[(y * 256 + x) >> 1] = (uint16_t)(p0 | (p1 << 8));
        }
    REG_DISPCNT_A = (1u << 16) | (1u << 10) | 5u; /* Mode 5, BG2 on */
    REG_BG2CNT_A = (2u << 14) | (1u << 13) | (1u << 7) | (1u << 2); /* 512x256 direct 16bpp, wrap */
    REG_DISPCNT_B = (1u << 16) | (1u << 10) | 5u;
    REG_BG2CNT_B = (1u << 14) | (1u << 13) | (1u << 7);             /* 256x256 8bpp bitmap, wrap */
    for (unsigned f = 0;; f++) {
        swi_vblank_wait();
        int16_t c = (int16_t)(256 - ((f * 3) & 63));
        int16_t s = (int16_t)((f * 5) & 127);
        REG_BG2PA_A = (uint16_t)c; REG_BG2PB_A = (uint16_t)(-s);
        REG_BG2PC_A = (uint16_t)s; REG_BG2PD_A = (uint16_t)c;
        REG_BG2X_A = (f * 2u) << 8; REG_BG2Y_A = (f * 1u) << 8;
        REG_BG2PA_B = (uint16_t)c; REG_BG2PB_B = (uint16_t)s;
        REG_BG2PC_B = (uint16_t)(-s); REG_BG2PD_B = (uint16_t)c;
        REG_BG2X_B = (f * 3u) << 8; REG_BG2Y_B = (f * 2u) << 8;
    }
}
""",
    IDLE_ARM7,
)

# 2. WIN0 + WIN1 + OBJWIN + WINOUT + Alpha Blend (Engine A) & Brightness Up/Down (Engine B)
DEMOS["demo_windows_blend"] = (
    r"""
#include "demo_regs.h"
static void irq9(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x03003FF8) |= f; }
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; REG_VRAMCNT_B = 0x82u; REG_VRAMCNT_C = 0x84u;
    clear_oam(OAM_A); clear_oam(OAM_B);
    PAL_A[0] = rgb15(2, 4, 8);
    PAL_A[1] = rgb15(31, 6, 4); PAL_A[2] = rgb15(4, 28, 6);
    PAL_A[3] = rgb15(6, 10, 31); PAL_A[4] = rgb15(31, 28, 4);
    PAL_O_A[1] = rgb15(31, 31, 31);
    PAL_B[0] = rgb15(4, 2, 6); PAL_B[1] = rgb15(28, 12, 4); PAL_B[2] = rgb15(6, 22, 28);
    volatile uint16_t *ch_a = (volatile uint16_t *)(uintptr_t)0x06000000;
    volatile uint16_t *ob_a = (volatile uint16_t *)(uintptr_t)0x06400000;
    volatile uint16_t *ch_b = (volatile uint16_t *)(uintptr_t)0x06200000;
    for (unsigned t = 1; t <= 4; t++) {
        uint16_t px = (uint16_t)(t | (t << 4) | (t << 8) | (t << 12));
        for (unsigned i = 0; i < 16; i++) { ch_a[t * 16 + i] = px; ch_b[t * 16 + i] = px; ob_a[t * 16 + i] = px; }
    }
    volatile uint16_t *m0a = (volatile uint16_t *)(uintptr_t)0x06004000;
    volatile uint16_t *m1a = (volatile uint16_t *)(uintptr_t)0x06004800;
    volatile uint16_t *m0b = (volatile uint16_t *)(uintptr_t)0x06204000;
    for (unsigned y = 0; y < 24; y++)
        for (unsigned x = 0; x < 32; x++) {
            m0a[y * 32 + x] = ((x + y) & 1u) ? 1u : 2u;
            m1a[y * 32 + x] = ((x ^ y) & 2u) ? 3u : 4u;
            m0b[y * 32 + x] = ((x + y) & 1u) ? 1u : 2u;
        }
    /* OBJWIN sprite (32x32 circle-ish mask at 112, 80) */
    OAM_A[0] = 80u | (2u << 10); /* mode 2 = OBJWIN */
    OAM_A[1] = 112u | (2u << 14); /* 32x32 */
    OAM_A[2] = 1u;
    REG_WIN0H_A = (20u << 8) | 140u; REG_WIN0V_A = (20u << 8) | 150u;
    REG_WIN1H_A = (100u << 8) | 236u; REG_WIN1V_A = (40u << 8) | 172u;
    REG_WININ_A = 0x3Fu | (0x1Bu << 8);   /* WIN0: all+blend; WIN1: BG0+BG1+OBJ no blend */
    REG_WINOUT_A = 0x01u | (0x3Fu << 8);  /* WINOUT: BG0 only; OBJWIN: all+blend */
    REG_BLDCNT_A = (1u << 0) | (1u << 6) | (1u << 9) | (1u << 13); /* BG0 alpha over BG1+BD */
    REG_BLDALPHA_A = 8u | (8u << 8);
    REG_BG0CNT_A = (8u << 8) | 0u;
    REG_BG1CNT_A = (9u << 8) | 1u;
    REG_DISPCNT_A = (1u << 16) | (1u << 15) | (1u << 14) | (1u << 13) | (1u << 12) | (1u << 9) | (1u << 8);
    REG_BG0CNT_B = (8u << 8) | 0u;
    REG_BLDCNT_B = (1u << 0) | (2u << 6); /* brightness increase */
    REG_BLDY_B = 6u;
    REG_DISPCNT_B = (1u << 16) | (1u << 8);
    for (unsigned f = 0;; f++) {
        swi_vblank_wait();
        REG_BG0HOFS_A = (uint16_t)(f & 255u);
        REG_BG1VOFS_A = (uint16_t)((f * 2u) & 255u);
        REG_BLDY_B = (uint16_t)((f >> 2) & 15u);
    }
}
""",
    IDLE_ARM7,
)

# 3. HBlank raster scroll wave + BG & OBJ mosaic
DEMOS["demo_hblank_raster_mosaic"] = (
    r"""
#include "demo_regs.h"
static volatile uint32_t g_f;
static void irq9(void) {
    uint32_t f = REG_IF;
    REG_IF = f;
    REG32(0x03003FF8) |= f;
    if (f & 1u) g_f++;
    if (f & 2u) {
        uint16_t y = REG_VCOUNT;
        if (y < 192u) REG_BG0HOFS_A = (uint16_t)((y * 3u + g_f * 2u) & 255u);
    }
}
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3) | (1u << 4); REG_IE = 3u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; REG_VRAMCNT_B = 0x82u; REG_VRAMCNT_C = 0x84u;
    clear_oam(OAM_A); clear_oam(OAM_B);
    PAL_A[0] = rgb15(1, 2, 4); PAL_A[1] = rgb15(31, 18, 2); PAL_A[2] = rgb15(4, 24, 30);
    PAL_O_A[1] = rgb15(31, 4, 26); PAL_O_A[2] = rgb15(31, 31, 8);
    PAL_B[0] = rgb15(2, 6, 2); PAL_B[1] = rgb15(10, 30, 10);
    volatile uint16_t *ca = (volatile uint16_t *)(uintptr_t)0x06000000;
    volatile uint16_t *oa = (volatile uint16_t *)(uintptr_t)0x06400000;
    volatile uint16_t *cb = (volatile uint16_t *)(uintptr_t)0x06200000;
    for (unsigned i = 0; i < 16; i++) {
        ca[16 + i] = (i & 2u) ? 0x1212u : 0x2121u;
        ca[32 + i] = 0x2222u;
        oa[16 + i] = (i & 1u) ? 0x1212u : 0x2121u;
        cb[16 + i] = (i & 2u) ? 0x1010u : 0x0101u;
    }
    volatile uint16_t *ma = (volatile uint16_t *)(uintptr_t)0x06004000;
    volatile uint16_t *mb = (volatile uint16_t *)(uintptr_t)0x06204000;
    for (unsigned y = 0; y < 24; y++)
        for (unsigned x = 0; x < 32; x++) {
            ma[y * 32 + x] = ((x + y) & 1u) ? 1u : 2u;
            mb[y * 32 + x] = ((x ^ y) & 1u) ? 1u : 0u;
        }
    /* Mosaic sprite */
    OAM_A[0] = 64u | (1u << 12); /* mosaic on */
    OAM_A[1] = 96u | (2u << 14); /* 32x32 */
    OAM_A[2] = 1u;
    REG_MOSAIC_A = (3u << 0) | (2u << 4) | (3u << 8) | (3u << 12);
    REG_BG0CNT_A = (8u << 8) | (1u << 6); /* BG mosaic on */
    REG_DISPCNT_A = (1u << 16) | (1u << 12) | (1u << 8) | (1u << 4);
    REG_BG0CNT_B = (8u << 8);
    REG_DISPCNT_B = (1u << 16) | (1u << 8);
    for (;;) swi_vblank_wait();
}
""",
    IDLE_ARM7,
)

# 4. Live DISPCAPCNT Display Capture (Source A + Source B blend into VRAM C -> displayed on Engine B)
DEMOS["demo_dispcap_feedback"] = (
    r"""
#include "demo_regs.h"
static void irq9(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x03003FF8) |= f; }
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; /* Main BG */
    REG_VRAMCNT_D = 0x80u; /* LCDC bank D = Source B pattern */
    volatile uint16_t *vd = (volatile uint16_t *)(uintptr_t)0x06860000;
    for (unsigned y = 0; y < 192; y++)
        for (unsigned x = 0; x < 256; x++)
            vd[y * 256 + x] = (uint16_t)(0x8000u | rgb15(4, (x >> 3) & 31u, (y >> 3) & 31u));
    PAL_A[0] = rgb15(2, 2, 2); PAL_A[1] = rgb15(31, 8, 4); PAL_A[2] = rgb15(31, 30, 8);
    volatile uint16_t *ca = (volatile uint16_t *)(uintptr_t)0x06000000;
    for (unsigned i = 0; i < 16; i++) { ca[16 + i] = 0x1111u; ca[32 + i] = 0x2222u; }
    volatile uint16_t *ma = (volatile uint16_t *)(uintptr_t)0x06004000;
    for (unsigned y = 0; y < 24; y++)
        for (unsigned x = 0; x < 32; x++) ma[y * 32 + x] = ((x + y) & 1u) ? 1u : 2u;
    REG_BG0CNT_A = (8u << 8);
    REG_DISPCNT_A = (1u << 16) | (1u << 8);
    REG_BG2CNT_B = (1u << 14) | (1u << 7) | (1u << 2); /* 256x256 direct 16bpp */
    REG_BG2PA_B = 256u; REG_BG2PD_B = 256u;
    REG_DISPCNT_B = (1u << 16) | (1u << 10) | 5u;
    for (unsigned f = 0;; f++) {
        swi_vblank_wait();
        REG_BG0HOFS_A = (uint16_t)(f * 2u);
        if ((f & 1u) == 0u) {
            REG_VRAMCNT_C = 0x80u; /* Map C to LCDC for capture write */
            /* Capture 256x192, Source A+B blend (8/16 + 8/16), write bank C (2), read bank D (3) */
            REG_DISPCAPCNT = (1u << 31) | (2u << 29) | (3u << 26) | (3u << 20) | (2u << 16) | (8u << 8) | 8u;
        } else {
            REG_VRAMCNT_C = 0x84u; /* Map captured bank C to Engine B BG2! */
        }
    }
}
""",
    IDLE_ARM7,
)

# 5. ARM7 SPU multi-channel synthesizer (PCM8 + PCM16 + IMA-ADPCM + PSG + Noise + Sound Capture)
DEMOS["demo_spu_synth"] = (
    r"""
#include "demo_regs.h"
static void irq9(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x03003FF8) |= f; }
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; REG_VRAMCNT_C = 0x84u;
    PAL_A[0] = rgb15(2, 2, 6); PAL_A[1] = rgb15(4, 30, 12); PAL_A[2] = rgb15(30, 26, 4);
    PAL_B[0] = rgb15(4, 2, 4); PAL_B[1] = rgb15(10, 22, 31);
    volatile uint16_t *ca = (volatile uint16_t *)(uintptr_t)0x06000000;
    volatile uint16_t *cb = (volatile uint16_t *)(uintptr_t)0x06200000;
    for (unsigned i = 0; i < 16; i++) { ca[16 + i] = 0x1111u; ca[32 + i] = 0x2222u; cb[16 + i] = 0x1111u; }
    volatile uint16_t *ma = (volatile uint16_t *)(uintptr_t)0x06004000;
    volatile uint16_t *mb = (volatile uint16_t *)(uintptr_t)0x06204000;
    for (unsigned y = 0; y < 24; y++)
        for (unsigned x = 0; x < 32; x++) {
            ma[y * 32 + x] = (x & 2u) ? 1u : 2u;
            mb[y * 32 + x] = ((x + y) & 1u) ? 1u : 0u;
        }
    REG_BG0CNT_A = (8u << 8); REG_DISPCNT_A = (1u << 16) | (1u << 8);
    REG_BG0CNT_B = (8u << 8); REG_DISPCNT_B = (1u << 16) | (1u << 8);
    for (unsigned f = 0;; f++) { swi_vblank_wait(); REG_BG0VOFS_A = (uint16_t)f; }
}
""",
    r"""
#include "demo_regs.h"
static void arm7_irq(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x0380FFF8) |= f; }
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x0380FFFC) = (uint32_t)(uintptr_t)arm7_irq;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    /* Prepare PCM8, PCM16, and IMA-ADPCM waveforms in ARM7 WRAM */
    volatile int8_t *p8 = (volatile int8_t *)(uintptr_t)0x03802000;
    volatile int16_t *p16 = (volatile int16_t *)(uintptr_t)0x03802100;
    volatile uint32_t *adp = (volatile uint32_t *)(uintptr_t)0x03802200;
    for (int i = 0; i < 64; i++) {
        p8[i] = (int8_t)((i < 32) ? 90 : -90);
        p16[i] = (int16_t)((i < 32) ? 18000 : -18000);
    }
    adp[0] = 0x00100000u; /* IMA-ADPCM header: initial sample=0, index=16 */
    for (int i = 1; i < 16; i++) adp[i] = 0x71717171u;

    REG_SOUNDBIAS = 0x0200u;
    REG_SOUNDCNT = (1u << 15) | 127u; /* Master enable, full volume */
    /* Ch0: PCM8 loop */
    REG32(0x04000404) = 0x03802000u; REG16(0x04000408) = (uint16_t)(0x10000 - 400);
    REG16(0x0400040A) = 0; REG32(0x0400040C) = 16u;
    REG32(0x04000400) = (1u << 31) | (0u << 29) | (1u << 27) | (32u << 16) | 100u;
    /* Ch1: PCM16 loop */
    REG32(0x04000414) = 0x03802100u; REG16(0x04000418) = (uint16_t)(0x10000 - 500);
    REG16(0x0400041A) = 0; REG32(0x0400041C) = 32u;
    REG32(0x04000410) = (1u << 31) | (1u << 29) | (1u << 27) | (96u << 16) | 100u;
    /* Ch2: IMA-ADPCM loop */
    REG32(0x04000424) = 0x03802200u; REG16(0x04000428) = (uint16_t)(0x10000 - 600);
    REG16(0x0400042A) = 1; REG32(0x0400042C) = 15u;
    REG32(0x04000420) = (1u << 31) | (2u << 29) | (1u << 27) | (64u << 16) | 90u;
    /* Ch8: PSG 50% duty */
    REG16(0x04000488) = (uint16_t)(0x10000 - 480);
    REG32(0x04000480) = (1u << 31) | (3u << 29) | (3u << 24) | (64u << 16) | 80u;
    /* Ch14: Noise LFSR */
    REG16(0x040004E8) = (uint16_t)(0x10000 - 300);
    REG32(0x040004E0) = (1u << 31) | (3u << 29) | (64u << 16) | 50u;
    /* Sound Capture 0 -> Main RAM 0x022F0000 */
    REG_SNDCAP0DAD = 0x022F0000u; REG_SNDCAP0LEN = 64u; REG_SNDCAP0CNT = 0x80u;
    for (;;) swi_vblank_wait();
}
""",
)

# 6. Double-size affine sprites + semi-transparent OBJ + bitmap OBJ + 1D/2D OBJ mapping
DEMOS["demo_affine_sprites"] = (
    r"""
#include "demo_regs.h"
static void irq9(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x03003FF8) |= f; }
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; REG_VRAMCNT_B = 0x82u;
    REG_VRAMCNT_C = 0x84u; REG_VRAMCNT_D = 0x84u;
    REG_VRAMCNT_I = 0x82u; /* Sub OBJ */
    clear_oam(OAM_A); clear_oam(OAM_B);
    PAL_A[0] = rgb15(3, 5, 10); PAL_O_A[1] = rgb15(31, 10, 4); PAL_O_A[2] = rgb15(4, 31, 22);
    PAL_B[0] = rgb15(6, 3, 8);  PAL_O_B[1] = rgb15(31, 28, 6);
    volatile uint16_t *oa = (volatile uint16_t *)(uintptr_t)0x06400000;
    volatile uint16_t *ob = (volatile uint16_t *)(uintptr_t)0x06600000;
    for (unsigned t = 0; t < 16; t++)
        for (unsigned i = 0; i < 16; i++) {
            oa[t * 16 + i] = ((t + i) & 1u) ? 0x1212u : 0x2121u;
            ob[t * 16 + i] = 0x1111u;
        }
    /* Direct-color 16x16 bitmap sprite at tile offset 16 (byte 0x1000 in 1D 128B boundary) */
    volatile uint16_t *bm_obj = (volatile uint16_t *)(uintptr_t)0x06401000;
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++)
            bm_obj[y * 16 + x] = (uint16_t)(0x8000u | rgb15(x * 2u, y * 2u, 28u));
    /* Sprite 0: double-size affine 32x32 (group 0) */
    OAM_A[0] = 40u | (3u << 8);             /* affine + double-size */
    OAM_A[1] = 40u | (2u << 14);            /* 32x32, param 0 */
    OAM_A[2] = 0u;
    /* Sprite 1: semi-transparent 32x32 */
    OAM_A[4] = 60u | (1u << 10);            /* mode 1 = semi-transparent */
    OAM_A[5] = 120u | (2u << 14);
    OAM_A[6] = 0u;
    /* Sprite 2: direct-color bitmap OBJ 16x16 */
    OAM_A[8] = 80u | (3u << 10);            /* mode 3 = bitmap */
    OAM_A[9] = 180u | (1u << 14);           /* 16x16 */
    OAM_A[10] = (15u << 12) | 32u;          /* alpha=15, tile=32 (32*128=0x1000) */
    /* Engine B: 2D-mapped 16x16 sprite */
    OAM_B[0] = 88u; OAM_B[1] = 120u | (1u << 14); OAM_B[2] = 0u;
    REG_BLDCNT_A = (1u << 4) | (1u << 6) | (1u << 13); REG_BLDALPHA_A = 8u | (8u << 8);
    /* 1D tile + 1D bitmap (128B stride) on A, 2D on B */
    REG_DISPCNT_A = (1u << 16) | (1u << 12) | (1u << 6) | (1u << 4);
    REG_DISPCNT_B = (1u << 16) | (1u << 12);
    for (unsigned f = 0;; f++) {
        swi_vblank_wait();
        int16_t c = (int16_t)(256 - ((f * 4) & 63));
        int16_t s = (int16_t)((f * 6) & 127);
        OAM_A[3] = (uint16_t)c; OAM_A[7] = (uint16_t)(-s);
        OAM_A[11] = (uint16_t)s; OAM_A[15] = (uint16_t)c;
    }
}
""",
    IDLE_ARM7,
)

# 7. Extended BG Palettes (VRAM E) + Mode 2 16-bit extended affine tilemap (wrap vs clamp)
DEMOS["demo_ext_palettes_16bit"] = (
    r"""
#include "demo_regs.h"
static void irq9(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x03003FF8) |= f; }
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; REG_VRAMCNT_C = 0x84u;
    /* Write extended BG palettes into VRAM E via LCDC (0x06880000), then map to Main BG ExtPal (MST=4)! */
    REG_VRAMCNT_E = 0x80u;
    volatile uint16_t *ep = (volatile uint16_t *)(uintptr_t)0x06880000;
    for (unsigned slot = 0; slot < 4; slot++)
        for (unsigned p = 0; p < 16; p++)
            for (unsigned i = 0; i < 256; i++)
                ep[slot * 4096 + p * 256 + i] = rgb15((i + p * 2u) & 31u, (slot * 8u + (i >> 3)) & 31u, (31u - (p * 2u)) & 31u);
    REG_VRAMCNT_E = 0x84u; /* Main BG ExtPal slots 0..3 */
    PAL_A[0] = rgb15(1, 1, 3); PAL_B[0] = rgb15(3, 1, 1); PAL_B[1] = rgb15(20, 30, 10);
    /* 8bpp tiles in Main BG char base 0 */
    volatile uint16_t *ca = (volatile uint16_t *)(uintptr_t)0x06000000;
    for (unsigned t = 1; t <= 8; t++)
        for (unsigned i = 0; i < 32; i++) {
            uint8_t c0 = (uint8_t)((t * 20u + i) & 255u);
            uint8_t c1 = (uint8_t)((t * 20u + i + 7u) & 255u);
            ca[t * 32 + i] = (uint16_t)(c0 | (c1 << 8));
        }
    /* Extended 16-bit affine map for BG2 (wrap=1) & BG3 (wrap=0) */
    volatile uint16_t *m2 = (volatile uint16_t *)(uintptr_t)0x06004000;
    volatile uint16_t *m3 = (volatile uint16_t *)(uintptr_t)0x06004800;
    for (unsigned y = 0; y < 16; y++)
        for (unsigned x = 0; x < 16; x++) {
            uint16_t pal = (uint16_t)((x + y) & 15u);
            m2[y * 16 + x] = (uint16_t)((1u + ((x + y) & 7u)) | (pal << 12));
            m3[y * 16 + x] = (uint16_t)((1u + ((x ^ y) & 7u)) | (((pal + 4u) & 15u) << 12));
        }
    volatile uint16_t *cb = (volatile uint16_t *)(uintptr_t)0x06200000;
    volatile uint16_t *mb = (volatile uint16_t *)(uintptr_t)0x06204000;
    for (unsigned i = 0; i < 16; i++) cb[16 + i] = 0x1111u;
    for (unsigned i = 0; i < 32 * 24; i++) mb[i] = (i & 1u) ? 1u : 0u;
    /* Mode 5: BG2 & BG3 extended 16-bit tilemaps (bit7=0, bit2=0 -> 16-bit affine map!) */
    REG_BG2CNT_A = (0u << 14) | (1u << 13) | (8u << 8) | 1u; /* 128x128 wrap=1, prio 1 */
    REG_BG3CNT_A = (0u << 14) | (0u << 13) | (9u << 8) | 0u; /* 128x128 clamp=0, prio 0 */
    REG_BG2PA_A = 200u; REG_BG2PB_A = 40u; REG_BG2PC_A = (uint16_t)-40; REG_BG2PD_A = 200u;
    REG_BG3PA_A = 256u; REG_BG3PB_A = 0u;  REG_BG3PC_A = 0u;            REG_BG3PD_A = 256u;
    REG_DISPCNT_A = (1u << 30) | (1u << 16) | (1u << 11) | (1u << 10) | 5u; /* BG ExtPal ON */
    REG_BG0CNT_B = (8u << 8);
    REG_DISPCNT_B = (1u << 16) | (1u << 8);
    for (unsigned f = 0;; f++) {
        swi_vblank_wait();
        REG_BG2X_A = (f * 2u) << 8;
        REG_BG3X_A = (uint32_t)((-32 + (int32_t)(f & 31u)) * 256);
        REG_BG3Y_A = (uint32_t)(-24 * 256);
    }
}
""",
    IDLE_ARM7,
)

# 8. Dual-CPU Shared RAM mailbox (IRQs OFF on mailbox) + ARM7 TSC2046 Touch -> Bottom Crosshair
DEMOS["demo_shared_ram_touch"] = (
    r"""
#include "demo_regs.h"
#define SHM ((volatile uint32_t *)(uintptr_t)0x023F0000)
static void irq9(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x03003FF8) |= f; }
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; REG_VRAMCNT_C = 0x84u;
    volatile uint16_t *ba = (volatile uint16_t *)(uintptr_t)0x06000000;
    volatile uint16_t *bb = (volatile uint16_t *)(uintptr_t)0x06200000;
    for (unsigned y = 0; y < 192; y++)
        for (unsigned x = 0; x < 256; x++) {
            ba[y * 256 + x] = (uint16_t)(0x8000u | rgb15(2, (x >> 3) & 31u, 10));
            bb[y * 256 + x] = (uint16_t)(0x8000u | rgb15(2, 4, (y >> 3) & 31u));
        }
    REG_BG2CNT_A = (1u << 14) | (1u << 7) | (1u << 2); REG_BG2PA_A = 256; REG_BG2PD_A = 256;
    REG_DISPCNT_A = (1u << 16) | (1u << 10) | 5u;
    REG_BG2CNT_B = (1u << 14) | (1u << 7) | (1u << 2); REG_BG2PA_B = 256; REG_BG2PD_B = 256;
    REG_DISPCNT_B = (1u << 16) | (1u << 10) | 5u;
    for (;;) {
        swi_vblank_wait();
        uint32_t t = SHM[0];
        uint32_t tx = t & 255u, ty = (t >> 8) & 255u, down = (t >> 16) & 1u;
        if (down && tx < 256u && ty < 192u) {
            for (unsigned x = 0; x < 256; x++) bb[ty * 256 + x] = (uint16_t)(0x8000u | rgb15(31, 31, 4));
            for (unsigned y = 0; y < 192; y++) bb[y * 256 + tx] = (uint16_t)(0x8000u | rgb15(31, 4, 4));
        }
    }
}
""",
    r"""
#include "demo_regs.h"
#define SHM ((volatile uint32_t *)(uintptr_t)0x023F0000)
static void arm7_irq(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x0380FFF8) |= f; }
static uint16_t tsc_read(uint8_t cmd) {
    REG_SPICNT = (1u << 15) | (1u << 11) | (2u << 8);
    REG_SPIDATA = cmd; REG_SPIDATA = 0; uint8_t hi = REG_SPIDATA;
    REG_SPICNT = (1u << 15) | (2u << 8);
    REG_SPIDATA = 0; uint8_t lo = REG_SPIDATA;
    return (uint16_t)(((hi & 0x7Fu) << 5) | (lo >> 3));
}
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x0380FFFC) = (uint32_t)(uintptr_t)arm7_irq;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    for (;;) {
        swi_vblank_wait();
        uint16_t ext = REG_EXTKEYIN;
        uint32_t down = (ext & (1u << 6)) ? 0u : 1u;
        uint32_t tx = tsc_read(0xD0) >> 4;
        uint32_t ty = tsc_read(0x90) >> 4;
        SHM[0] = (down << 16) | ((ty & 255u) << 8) | (tx & 255u);
    }
}
""",
)

# 9. Cartridge SPI backup round-trip (WREN/PW/READ) + MASTER_BRIGHT fade
DEMOS["demo_backup_eeprom_flash"] = (
    r"""
#include "demo_regs.h"
static void irq9(void) { uint32_t f = REG_IF; REG_IF = f; REG32(0x03003FF8) |= f; }
static uint8_t spi_xfer(uint8_t b, int hold) {
    REG_AUXSPICNT = (uint16_t)((1u << 15) | (1u << 13) | (hold ? (1u << 6) : 0u));
    REG_AUXSPIDATA = b;
    return REG_AUXSPIDATA;
}
__attribute__((section(".text.entry")))
void _start(void) {
    REG32(0x03003FFC) = (uint32_t)(uintptr_t)irq9;
    REG_DISPSTAT = (1u << 3); REG_IE = 1u; REG_IME = 1u;
    REG_POWCNT1 = 0x820Fu;
    REG_VRAMCNT_A = 0x81u; REG_VRAMCNT_C = 0x84u;
    /* Flash 256K default: WREN -> PW(0x000100) -> READ(0x000100) */
    spi_xfer(0x06u, 0);
    spi_xfer(0x0Au, 1); spi_xfer(0x00u, 1); spi_xfer(0x01u, 1); spi_xfer(0x00u, 1);
    spi_xfer(0x5Au, 1); spi_xfer(0xC3u, 0);
    spi_xfer(0x03u, 1); spi_xfer(0x00u, 1); spi_xfer(0x01u, 1); spi_xfer(0x00u, 1);
    uint8_t r0 = spi_xfer(0x00u, 1);
    uint8_t r1 = spi_xfer(0x00u, 0);
    int ok = (r0 == 0x5Au && r1 == 0xC3u);
    PAL_A[0] = ok ? rgb15(4, 24, 8) : rgb15(31, 2, 2);
    PAL_A[1] = rgb15(31, 31, 20);
    PAL_B[0] = ok ? rgb15(4, 12, 26) : rgb15(24, 2, 2);
    PAL_B[1] = rgb15(28, 31, 28);
    volatile uint16_t *ca = (volatile uint16_t *)(uintptr_t)0x06000000;
    volatile uint16_t *cb = (volatile uint16_t *)(uintptr_t)0x06200000;
    for (unsigned i = 0; i < 16; i++) { ca[16 + i] = 0x1010u; cb[16 + i] = 0x0101u; }
    volatile uint16_t *ma = (volatile uint16_t *)(uintptr_t)0x06004000;
    volatile uint16_t *mb = (volatile uint16_t *)(uintptr_t)0x06204000;
    for (unsigned y = 0; y < 24; y++)
        for (unsigned x = 0; x < 32; x++) {
            ma[y * 32 + x] = ((x + y) & 1u) ? 1u : 0u;
            mb[y * 32 + x] = ((x ^ y) & 1u) ? 1u : 0u;
        }
    REG_BG0CNT_A = (8u << 8); REG_DISPCNT_A = (1u << 16) | (1u << 8);
    REG_BG0CNT_B = (8u << 8); REG_DISPCNT_B = (1u << 16) | (1u << 8);
    for (unsigned f = 0;; f++) {
        swi_vblank_wait();
        REG_MBRIGHT_A = (uint16_t)((1u << 14) | ((f >> 3) & 7u));
        REG_MBRIGHT_B = (uint16_t)((2u << 14) | ((f >> 3) & 7u));
    }
}
""",
    IDLE_ARM7,
)


def crc16(data):
    crc = 0xFFFF
    for byte in data:
        crc ^= byte
        for _ in range(8):
            crc = (crc >> 1) ^ 0xA001 if crc & 1 else crc >> 1
    return crc


def find_toolchain():
    devkit = Path(os.environ.get("DEVKITARM", "/opt/devkitpro/devkitARM")) / "bin"
    candidates = [
        (os.environ.get("BB_NDS_ARM_CC"), os.environ.get("BB_NDS_ARM_OBJCOPY")),
        (str(devkit / "arm-none-eabi-gcc"), str(devkit / "arm-none-eabi-objcopy")),
        (shutil.which("arm-none-eabi-gcc"), shutil.which("arm-none-eabi-objcopy")),
        (shutil.which("arm-linux-gnueabihf-gcc"), shutil.which("arm-linux-gnueabihf-objcopy")),
    ]
    for cc, oc in candidates:
        if cc and oc and Path(cc).is_file() and Path(oc).is_file():
            return cc, oc
    sys.exit("build_demos.py: no ARM cross compiler found")


def compile_cpu(cc, objcopy, src_text, hdr_dir, arch, base_addr, tmp, name):
    src = tmp / f"{name}.c"
    src.write_text(src_text)
    ld = tmp / f"{name}.ld"
    ld.write_text(
        f"ENTRY(_start)\nSECTIONS {{\n  . = 0x{base_addr:08X};\n"
        f"  .text : {{ *(.text.entry) *(.text*) *(.rodata*) }}\n"
        f"  .data : {{ *(.data*) }}\n"
        f"  .bss  : {{ *(.bss*) *(COMMON) }}\n}}\n"
    )
    elf = tmp / f"{name}.elf"
    out = tmp / f"{name}.bin"
    subprocess.run(
        [
            cc, "-Os", "-marm", f"-march={arch}", "-mfloat-abi=soft",
            "-ffreestanding", "-nostdlib", "-fno-builtin", "-fno-pie", "-no-pie",
            "-fno-stack-protector", "-Wall", "-Wextra", "-Werror",
            f"-I{hdr_dir}", "-T", str(ld), str(src), "-o", str(elf),
        ],
        check=True,
    )
    subprocess.run([objcopy, "-O", "binary", str(elf), str(out)], check=True)
    return out.read_bytes()


def build_all(out_dir):
    out_dir = Path(out_dir)
    out_dir.mkdir(parents=True, exist_ok=True)
    cc, objcopy = find_toolchain()
    built = []
    with tempfile.TemporaryDirectory(prefix="bb-nds-demos-") as td:
        tmp = Path(td)
        (tmp / "demo_regs.h").write_text(COMMON_HDR)
        for name, (a9_src, a7_src) in DEMOS.items():
            arm9 = compile_cpu(cc, objcopy, a9_src, tmp, "armv5te", 0x02000000, tmp, f"{name}_9")
            arm7 = compile_cpu(cc, objcopy, a7_src, tmp, "armv4t", 0x02380000, tmp, f"{name}_7")
            arm9_off = 0x400
            arm7_off = (arm9_off + len(arm9) + 0x1FF) & ~0x1FF
            total_size = max(0x4000, (arm7_off + len(arm7) + 0x1FF) & ~0x1FF)
            rom = bytearray(total_size)
            title = name[:12].upper().encode("ascii")
            rom[0:len(title)] = title
            rom[0x0C:0x10] = b"BBDM"
            rom[0x10:0x12] = b"00"
            struct.pack_into("<IIII", rom, 0x20, arm9_off, 0x02000000, 0x02000000, len(arm9))
            struct.pack_into("<IIII", rom, 0x30, arm7_off, 0x02380000, 0x02380000, len(arm7))
            struct.pack_into("<I", rom, 0x80, total_size)
            struct.pack_into("<I", rom, 0x84, 0x200)
            struct.pack_into("<H", rom, 0x15C, 0xCF56)
            struct.pack_into("<H", rom, 0x15E, crc16(rom[:0x15E]))
            rom[arm9_off:arm9_off + len(arm9)] = arm9
            rom[arm7_off:arm7_off + len(arm7)] = arm7
            out_path = out_dir / f"{name}.nds"
            out_path.write_bytes(rom)
            built.append(out_path)
    return built


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit("usage: build_demos.py OUT_DIR")
    for p in build_all(sys.argv[1]):
        print(p)
