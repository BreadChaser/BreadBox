/*
 * Host/ARMv6K GPU-picture PPU emit prototype + PICA200 fixed-pipeline reference
 * rasteriser (Step G0, compiled under -DBB_PICA_REF_RASTER for host verification).
 * GPL-2.0-or-later.
 */
#include "snes.h"
#include "ppu.h"
#include "input.h"
#include "cart.h"
#include "pica_ref.h"

#include <mednafen/mempatcher.h>
#include <mednafen/hash/sha256.h>
#include <stdio.h>
#include <string.h>

extern "C" {

enum {
    BB_FB_NONE       = 0,
    BB_FB_OPT        = 1, /* Modes 2, 4, 6 offset-per-tile */
    BB_FB_M7_EXTBG   = 2, /* Mode 7 EXTBG per-pixel priority bit 7 */
    BB_FB_HIRES_512  = 3, /* Modes 5/6 512px hires output */
    BB_FB_HIRES_CM   = 4, /* Pseudo-hires + color math */
    BB_FB_MID_CGRAM  = 5  /* Mid-frame active-display CGRAM write */
};

struct bb_snes_gpu_stats {
    uint64_t frames_drawn;
    uint64_t frames_skipped;
    uint64_t bands;
    uint64_t resolve_strips;
    uint64_t bg_quads;
    uint64_t spr_quads;
    uint64_t quads_dropped;
    uint64_t m7_strips;
    uint64_t verts;
    uint64_t draw_calls;
    uint64_t tile_uploads;
    uint64_t tile_upload_bytes;
    uint64_t cgram_lut_rebuilds;
    uint64_t sw_fallback_lines;
    uint64_t oam_rebuilds;
};

static struct bb_snes_gpu_stats g_gpu_stats;
static uint8_t g_last_fb_mask[240];

void bb_snes_gpu_proto_reset_stats(void)
{
    memset(&g_gpu_stats, 0, sizeof(g_gpu_stats));
}

__attribute__((visibility("default")))
void bb_snes_gpu_get_fb_mask(uint8_t out_mask[240])
{
    memcpy(out_mask, g_last_fb_mask, 240);
}

void bb_snes_gpu_proto_report(void)
{
    double d = g_gpu_stats.frames_drawn ? (double)g_gpu_stats.frames_drawn : 1.0;
    printf("gpu_stats drawn=%llu skipped=%llu bands=%.2f rstrips=%.1f bg_quads=%.1f spr_quads=%.1f "
           "dropped=%.1f m7_strips=%.1f verts=%.1f draw_calls=%.2f tile_uploads=%.1f tile_kb=%.2f "
           "lut_rebuilds=%.2f sw_fb_lines=%.1f oam_rebuilds=%.2f\n",
           (unsigned long long)g_gpu_stats.frames_drawn,
           (unsigned long long)g_gpu_stats.frames_skipped,
           g_gpu_stats.bands / d,
           g_gpu_stats.resolve_strips / d,
           g_gpu_stats.bg_quads / d,
           g_gpu_stats.spr_quads / d,
           g_gpu_stats.quads_dropped / d,
           g_gpu_stats.m7_strips / d,
           g_gpu_stats.verts / d,
           g_gpu_stats.draw_calls / d,
           g_gpu_stats.tile_uploads / d,
           g_gpu_stats.tile_upload_bytes / (1024.0 * d),
           g_gpu_stats.cgram_lut_rebuilds / d,
           g_gpu_stats.sw_fallback_lines / d,
           g_gpu_stats.oam_rebuilds / d);
}

} /* extern "C" */

namespace MDFN_IEN_SNES_FAUST
{

namespace PPU_ST
{

struct GpuQuad {
    int16 x0, y0, x1, y1;
    uint16 u0, v0, u1, v1;
    uint16 attr;
    uint16 tile;
};

struct BandState {
    bool active;
    uint16 y0, y1;
    uint8 INIDisp, BGMode, Mosaic, OBSEL, ScreenMode;
    uint8 BGSC[4], BGNBA[2];
    uint16 BGHOFS[4], BGVOFS[4];
    uint8 MSEnable, SSEnable;
    uint8 WMSettings[3], WMMainEnable, WMSubEnable;
    uint16 WMLogic;
    uint8 WindowPos[2][2];
    uint8 CGWSEL, CGADSUB;
    uint16 FixedColor;
    bool mid_cgram_write;
};

struct PPU_S
{
    uint32 lastts;

    uint32 LineStartTS;
    uint32 HLatch;
    uint32 VLatch;
    uint32 HLatchReadShift;
    uint32 VLatchReadShift;

    uint32 InHDMA;
    uint16 HTime;
    uint16 VTime;
    bool IRQThing;

    uint8 NMITIMEEN;

    uint8 HVBJOY;
    uint8 NMIFlag;
    uint8 IRQFlag;
    uint8 JPReadCounter;

    bool PAL;
    bool FrameBeginVBlank;
    bool VBlank;
    bool InterlaceOnSample;
    uint32 LinePhase;
    uint32 LineCounter;
    uint32 LinesPerFrame;
    uint32 LineTarget;
    uint32 scanline;

    uint8 BusLatch[2];
    uint8 Status[2];

    uint8 ScreenMode;
    uint8 INIDisp;
    uint8 BGMode;
    uint8 Mosaic;
    uint8 MosaicYOffset;

    uint8 BGSC[4];
    uint8 BGNBA[2];

    uint8 BGOFSPrev;
    uint16 BGHOFS[4];
    uint16 BGVOFS[4];

    uint16 VRAM_Addr;
    uint16 VRAM_ReadBuffer;
    bool VMAIN_IncMode;
    unsigned VMAIN_AddrInc;
    unsigned VMAIN_AddrTransMaskA;
    unsigned VMAIN_AddrTransShiftB;
    unsigned VMAIN_AddrTransMaskC;

    uint8 M7Prev;
    uint8 M7SEL;
    int16 M7Matrix[4];
    int16 M7Center[2];
    int16 M7HOFS;
    int16 M7VOFS;

    bool CGRAM_Toggle;
    uint8 CGRAM_Buffer;
    uint8 CGRAM_Addr;
    uint16 CGRAM[256];

    uint8 MSEnable;
    uint8 SSEnable;

    uint8 WMSettings[3];
    uint8 WMMainEnable;
    uint8 WMSubEnable;
    uint16 WMLogic;
    uint8 WindowPos[2][2];
    unsigned WindowPieces[5];

    uint8 CGWSEL;
    uint8 CGADSUB;
    uint16 FixedColor;

    uint8 OBSEL;
    uint8 OAMADDL;
    uint8 OAMADDH;
    uint8 OAM_Buffer;
    uint32 OAM_Addr;
    uint8 OAM[512];
    uint8 OAMHI[32];

    uint16 VRAM[32768];

    uint8 Sprite_WHTab[8][2][2];
    uint8 inctab[4];
    uint32 ttab[4][3];

    bool SkipFrame;
    EmulateSpecStruct* es;
    unsigned HFilter;
    unsigned SLDRY, SLDRH;

    /* GPU emit prototype state */
    bool geom_dirty;
    bool resolve_dirty;
    bool oam_dirty;
    bool mid_cgram_dirty;
    bool mid_vram_dirty;
    bool mid_oam_dirty;
    uint8 cached_obsel_size;
    uint16 cgram_bank_dirty; /* 16 bits = 16 banks of 16 CGRAM entries */
    uint32 lut_rgb[16][3][16]; /* 16-entry reference lookup for pica_ref */
    uint32 lut_hw_256[16][3][256]; /* Real 256-entry x 3-ch PICA200 lighting LUT (matches index_gpu.c:69-79) */

    /* 64 KiB VRAM = 4096 16-byte (8-word) 2bpp blocks -> 128 uint32 dirty bits */
    uint32 vram_dirty_8w[128];
    /* Pre-bucketed OAM active sprite bitmask per scanline */
    uint32 oam_line_mask[240][4];
    int16 oam_x[128];
    uint8 oam_y[128];
    uint8 oam_w[128];
    uint8 oam_h[128];
    uint8 oam_tiles_w[128];
    uint8 oam_attr[128];
    uint8 oam_tile[128];
    uint8 oam_line_overflow[240];

    BandState cur_band;
    GpuQuad quad_buf[32768];
    unsigned quad_count;
    uint8 swizzle_scratch[64];
};

static PPU_S PPU;

#define GLBVAR(x) static auto& x = PPU.x;
 GLBVAR(lastts)
 GLBVAR(LineStartTS)
 GLBVAR(HLatch)
 GLBVAR(VLatch)
 GLBVAR(HLatchReadShift)
 GLBVAR(VLatchReadShift)
 GLBVAR(InHDMA)
 GLBVAR(IRQThing)
 GLBVAR(HTime)
 GLBVAR(VTime)
 GLBVAR(NMITIMEEN)
 GLBVAR(HVBJOY)
 GLBVAR(NMIFlag)
 GLBVAR(IRQFlag)
 GLBVAR(JPReadCounter)
 GLBVAR(PAL)
 GLBVAR(FrameBeginVBlank)
 GLBVAR(VBlank)
 GLBVAR(InterlaceOnSample)
 GLBVAR(LinePhase)
 GLBVAR(LineCounter)
 GLBVAR(LinesPerFrame)
 GLBVAR(LineTarget)
 GLBVAR(scanline)
 GLBVAR(BusLatch)
 GLBVAR(Status)
 GLBVAR(ScreenMode)
 GLBVAR(INIDisp)
 GLBVAR(BGMode)
 GLBVAR(Mosaic)
 GLBVAR(MosaicYOffset)
 GLBVAR(BGSC)
 GLBVAR(BGNBA)
 GLBVAR(BGOFSPrev)
 GLBVAR(BGHOFS)
 GLBVAR(BGVOFS)
 GLBVAR(VRAM_Addr)
 GLBVAR(VRAM_ReadBuffer)
 GLBVAR(VMAIN_IncMode)
 GLBVAR(VMAIN_AddrInc)
 GLBVAR(VMAIN_AddrTransMaskA)
 GLBVAR(VMAIN_AddrTransShiftB)
 GLBVAR(VMAIN_AddrTransMaskC)
 GLBVAR(M7Prev)
 GLBVAR(M7SEL)
 GLBVAR(M7Matrix)
 GLBVAR(M7Center)
 GLBVAR(M7HOFS)
 GLBVAR(M7VOFS)
 GLBVAR(CGRAM_Toggle)
 GLBVAR(CGRAM_Buffer)
 GLBVAR(CGRAM_Addr)
 GLBVAR(CGRAM)
 GLBVAR(MSEnable)
 GLBVAR(SSEnable)
 GLBVAR(WMSettings)
 GLBVAR(WMMainEnable)
 GLBVAR(WMSubEnable)
 GLBVAR(WMLogic)
 GLBVAR(WindowPos)
 GLBVAR(WindowPieces)
 GLBVAR(CGWSEL)
 GLBVAR(CGADSUB)
 GLBVAR(FixedColor)
 GLBVAR(OBSEL)
 GLBVAR(OAMADDL)
 GLBVAR(OAMADDH)
 GLBVAR(OAM_Buffer)
 GLBVAR(OAM_Addr)
 GLBVAR(OAM)
 GLBVAR(OAMHI)
 GLBVAR(VRAM)
 GLBVAR(SkipFrame)
 GLBVAR(es)
 GLBVAR(HFilter)
 GLBVAR(SLDRY)
 GLBVAR(SLDRH)
#undef GLBVAR

static const uint8 kMorton8[64] = {
     0,  1,  4,  5, 16, 17, 20, 21,
     2,  3,  6,  7, 18, 19, 22, 23,
     8,  9, 12, 13, 24, 25, 28, 29,
    10, 11, 14, 15, 26, 27, 30, 31,
    32, 33, 36, 37, 48, 49, 52, 53,
    34, 35, 38, 39, 50, 51, 54, 55,
    40, 41, 44, 45, 56, 57, 60, 61,
    42, 43, 46, 47, 58, 59, 62, 63
};

static const uint8 kModeBpp[8][4] = {
    { 2, 2, 2, 2 },
    { 4, 4, 2, 0 },
    { 4, 4, 0, 0 },
    { 8, 4, 0, 0 },
    { 8, 2, 0, 0 },
    { 4, 2, 0, 0 },
    { 4, 0, 0, 0 },
    { 8, 0, 0, 0 },
};

/* Rebuild PICA200 256-entry x 3-channel Q0.12 lighting LUTs (GPU_LUT_RR/RG/RB)
 * for dirty 16-entry CGRAM banks, matching systems/gba/index_gpu.c:69-79. */
static NO_INLINE void bb_snes_gpu_rebuild_luts(void)
{
    uint16 dirty = PPU.cgram_bank_dirty;
    if (!dirty)
        return;
    PPU.cgram_bank_dirty = 0;

    while (dirty) {
        unsigned bank = (unsigned)__builtin_ctz(dirty);
        dirty &= (uint16)(dirty - 1u);
        const uint16* pal = &CGRAM[bank << 4];
        for (unsigned i = 0; i < 16; i++) {
            uint8 r8, g8, b8;
            snes_bgr555_to_rgba8(pal[i], &r8, &g8, &b8);
            PPU.lut_rgb[bank][0][i] = pica_lut_encode(r8);
            PPU.lut_rgb[bank][1][i] = pica_lut_encode(g8);
            PPU.lut_rgb[bank][2][i] = pica_lut_encode(b8);
        }
        /* Real PICA200 256-entry lighting LUT expansion (256 inputs x 3 channels) */
        for (unsigned j = 0; j < 256; j++) {
            unsigned idx = (j * 15u + 128u) >> 8;
            unsigned slot = (j + 128u) & 255u;
            PPU.lut_hw_256[bank][0][slot] = PPU.lut_rgb[bank][0][idx];
            PPU.lut_hw_256[bank][1][slot] = PPU.lut_rgb[bank][1][idx];
            PPU.lut_hw_256[bank][2][slot] = PPU.lut_rgb[bank][2][idx];
        }
        g_gpu_stats.cgram_lut_rebuilds++;
    }
}

/* Rebuild Y-bucketed OAM index once per OAM/OBSEL modification. */
static NO_INLINE void bb_snes_gpu_rebuild_oam(void)
{
    const uint8 (*whtab)[2] = PPU.Sprite_WHTab[(OBSEL >> 5) & 0x7];
    memset(PPU.oam_line_mask, 0, sizeof(PPU.oam_line_mask));
    PPU.cached_obsel_size = (OBSEL >> 5) & 0x7;
    PPU.oam_dirty = false;
    g_gpu_stats.oam_rebuilds++;

    for (unsigned s = 0; s < 128; s++) {
        const uint8* oa = &OAM[s << 2];
        const uint8 hob = OAMHI[s >> 2] >> ((s & 0x3) << 1);
        const bool sizebit = (hob & 0x2) != 0;
        const int32 x = sign_x_to_s32(9, oa[0] | ((hob & 1) << 8));
        const uint8 y = oa[1];
        const uint8 w = whtab[sizebit][0];
        const uint8 h = whtab[sizebit][1];

        PPU.oam_x[s] = (int16)x;
        PPU.oam_y[s] = y;
        PPU.oam_w[s] = w;
        PPU.oam_h[s] = h;
        PPU.oam_tile[s] = oa[2];
        PPU.oam_attr[s] = oa[3];

        if (w <= sign_x_to_s32(9, -x)) {
            PPU.oam_tiles_w[s] = 0;
            continue;
        }
        uint8 tw = 0;
        if (x == -256) {
            tw = w >> 3;
        } else {
            for (int ht = 0; ht < (int)w; ht += 8) {
                int sx = x + ht;
                if (sx > -8 && sx < 256)
                    tw++;
            }
        }
        PPU.oam_tiles_w[s] = tw;

        unsigned word = s >> 5;
        uint32 bit = 1u << (s & 31);
        for (unsigned dy = 0; dy < h; dy++) {
            uint8 ly = (uint8)(y + dy);
            if (ly < 240)
                PPU.oam_line_mask[ly][word] |= bit;
        }
    }
}

/* Exact CPU sprite-flag evaluation ($213E Range Over 0x40 & Time Over 0x80). */
static NO_INLINE void bb_snes_gpu_eval_oam_flags(signed line_y)
{
    if (INIDisp & 0x80)
        return;

    if (MDFN_UNLIKELY(line_y < 0 || line_y >= 240))
        return;

    if (MDFN_UNLIKELY(PPU.oam_dirty || PPU.cached_obsel_size != ((OBSEL >> 5) & 0x7)))
        bb_snes_gpu_rebuild_oam();

    uint8 sprite_count = 0;
    uint8 tile_count = 0;

    if (MDFN_LIKELY(!(OAMADDH & 0x80))) {
        const uint32* masks = PPU.oam_line_mask[line_y];
        uint8 active_idx[32];
        for (unsigned w = 0; w < 4; w++) {
            uint32 m = masks[w];
            while (m) {
                unsigned bit = (unsigned)__builtin_ctz(m);
                m &= m - 1;
                unsigned s = (w << 5) | bit;
                if (sprite_count == 32) {
                    Status[0] |= 0x40;
                    PPU.oam_line_overflow[line_y] = 1;
                    goto eval_tiles;
                }
                active_idx[sprite_count++] = (uint8)s;
            }
        }
    eval_tiles:
        for (int i = (int)sprite_count - 1; i >= 0; i--) {
            uint8 tw = PPU.oam_tiles_w[active_idx[i]];
            if ((unsigned)tile_count + tw > 34) {
                Status[0] |= 0x80;
                PPU.oam_line_overflow[line_y] = 1;
                break;
            }
            tile_count += tw;
        }
        return;
    }

    unsigned start = (OAM_Addr >> 2) & 0x7F;
    if ((OAM_Addr & 0x3) == 0x3)
        start = (start + (unsigned)line_y) & 0x7F;

    uint8 active_idx[32];
    const uint32* masks = PPU.oam_line_mask[line_y];
    if ((masks[0] | masks[1] | masks[2] | masks[3]) == 0)
        return;

    for (unsigned i = 0, s = start; i < 128; i++, s = (s + 1) & 0x7F) {
        if (!(masks[s >> 5] & (1u << (s & 31))))
            continue;
        if (sprite_count == 32) {
            Status[0] |= 0x40;
            PPU.oam_line_overflow[line_y] = 1;
            break;
        }
        active_idx[sprite_count++] = (uint8)s;
    }
    for (int i = (int)sprite_count - 1; i >= 0; i--) {
        uint8 tw = PPU.oam_tiles_w[active_idx[i]];
        if ((unsigned)tile_count + tw > 34) {
            Status[0] |= 0x80;
            PPU.oam_line_overflow[line_y] = 1;
            break;
        }
        tile_count += tw;
    }
}

static INLINE void FetchSpriteData(signed line_y)
{
    bb_snes_gpu_eval_oam_flags(line_y);
}

/* Decode & Morton-swizzle one dirty 8x8 SNES planar tile into PICA200 L4/L8 */
static NO_INLINE void bb_snes_gpu_upload_tile(uint32 vram_word_addr, unsigned bpp)
{
    uint8* dst = PPU.swizzle_scratch;
    if (bpp == 4) {
        const uint16* p01 = &VRAM[vram_word_addr & 0x7FF0];
        const uint16* p23 = &VRAM[(vram_word_addr + 8) & 0x7FF0];
        for (unsigned y = 0; y < 8; y++) {
            uint16 w01 = p01[y];
            uint16 w23 = p23[y];
            uint8 b0 = w01 & 0xFF, b1 = w01 >> 8;
            uint8 b2 = w23 & 0xFF, b3 = w23 >> 8;
            const uint8* mort = &kMorton8[y << 3];
            for (unsigned x = 0; x < 8; x += 2) {
                unsigned s0 = 7 - x, s1 = 6 - x;
                uint8 px0 = ((b0 >> s0) & 1) | (((b1 >> s0) & 1) << 1) |
                            (((b2 >> s0) & 1) << 2) | (((b3 >> s0) & 1) << 3);
                uint8 px1 = ((b0 >> s1) & 1) | (((b1 >> s1) & 1) << 1) |
                            (((b2 >> s1) & 1) << 2) | (((b3 >> s1) & 1) << 3);
                dst[mort[x] >> 1] = px0 | (px1 << 4);
            }
        }
        g_gpu_stats.tile_uploads++;
        g_gpu_stats.tile_upload_bytes += 32;
    } else if (bpp == 2) {
        const uint16* p01 = &VRAM[vram_word_addr & 0x7FF8];
        for (unsigned y = 0; y < 8; y++) {
            uint16 w01 = p01[y];
            uint8 b0 = w01 & 0xFF, b1 = w01 >> 8;
            const uint8* mort = &kMorton8[y << 3];
            for (unsigned x = 0; x < 8; x += 2) {
                unsigned s0 = 7 - x, s1 = 6 - x;
                uint8 px0 = ((b0 >> s0) & 1) | (((b1 >> s0) & 1) << 1);
                uint8 px1 = ((b0 >> s1) & 1) | (((b1 >> s1) & 1) << 1);
                dst[mort[x] >> 1] = px0 | (px1 << 4);
            }
        }
        g_gpu_stats.tile_uploads++;
        g_gpu_stats.tile_upload_bytes += 32;
    } else {
        const uint16* p01 = &VRAM[vram_word_addr & 0x7FE0];
        const uint16* p23 = &VRAM[(vram_word_addr + 8) & 0x7FE0];
        const uint16* p45 = &VRAM[(vram_word_addr + 16) & 0x7FE0];
        const uint16* p67 = &VRAM[(vram_word_addr + 24) & 0x7FE0];
        for (unsigned y = 0; y < 8; y++) {
            uint16 w01 = p01[y], w23 = p23[y], w45 = p45[y], w67 = p67[y];
            const uint8* mort = &kMorton8[y << 3];
            for (unsigned x = 0; x < 8; x++) {
                unsigned sh = 7 - x;
                uint8 px = (((w01 >> sh) & 1)) | (((w01 >> (sh + 8)) & 1) << 1) |
                           (((w23 >> sh) & 1) << 2) | (((w23 >> (sh + 8)) & 1) << 3) |
                           (((w45 >> sh) & 1) << 4) | (((w45 >> (sh + 8)) & 1) << 5) |
                           (((w67 >> sh) & 1) << 6) | (((w67 >> (sh + 8)) & 1) << 7);
                dst[mort[x]] = px;
            }
        }
        g_gpu_stats.tile_uploads++;
        g_gpu_stats.tile_upload_bytes += 64;
    }
}

static INLINE void check_dirty_tile(uint32 vram_word_addr, unsigned bpp)
{
    unsigned blk = (vram_word_addr >> 3) & 0xFFF;
    unsigned nblk = bpp >> 1;
    uint32 dirty = 0;
    for (unsigned i = 0; i < nblk; i++) {
        unsigned b = (blk + i) & 0xFFF;
        dirty |= (PPU.vram_dirty_8w[b >> 5] >> (b & 31)) & 1u;
    }
    if (MDFN_UNLIKELY(dirty)) {
        for (unsigned i = 0; i < nblk; i++) {
            unsigned b = (blk + i) & 0xFFF;
            PPU.vram_dirty_8w[b >> 5] &= ~(1u << (b & 31));
        }
        bb_snes_gpu_upload_tile(vram_word_addr, bpp);
    }
}

static INLINE uint8 classify_line_fallback(unsigned mode, bool mid_cgram)
{
    if (mid_cgram)
        return BB_FB_MID_CGRAM;
    if (mode == 2 || mode == 4 || mode == 6)
        return BB_FB_OPT;
    if (mode == 7 && (ScreenMode & 0x40))
        return BB_FB_M7_EXTBG;
    if (mode == 5)
        return BB_FB_HIRES_512;
    if ((ScreenMode & 0x08) && (CGADSUB & 0x3F))
        return BB_FB_HIRES_CM;
    return BB_FB_NONE;
}

#ifdef BB_PICA_REF_RASTER
/*
 * Exact PICA200 fixed-pipeline reference rasteriser for one scanline (y = 1..224).
 * Uses ONLY the PICA200 operations documented in pica_ref.h:
 *   - Main RGBA8 target + Sub RGBA8 target + D24S8 depth/stencil
 *   - Nearest-neighbour L4/L8 fetch + bump-map lighting LUT (lut_rgb)
 *   - Window scissor/stencil, color-math TEV/blend resolve, brightness TEV modulate,
 *     and index_gpu.c:236-246 RGBA8 -> RGB565 conversion.
 */
static void pica_ref_raster_line(uint32 l)
{
    if (!es || !es->surface || l == 0 || l > 224)
        return;

    uint16* dst = es->surface->pix<uint16>() + (l - 1) * es->surface->pitchinpix;
    const unsigned mode = BGMode & 0x7;
    const uint8 fb = classify_line_fallback(mode, PPU.mid_cgram_dirty);
    g_last_fb_mask[l - 1] = fb;

    if (INIDisp & 0x80) {
        memset(dst, 0, 256 * sizeof(uint16));
        return;
    }

    /* Ensure lighting LUTs are up to date for this line */
    bb_snes_gpu_rebuild_luts();

    /* Main & Sub RGBA8 render targets (1 scanline slice of 256x256 RGBA8 + D24S8) */
    uint8 main_r[256], main_g[256], main_b[256], main_a[256];
    uint8 sub_r[256],  sub_g[256],  sub_b[256],  sub_a[256];
    uint16 main_z[256], sub_z[256];

    /* Pass 1 clear: Main backdrop = CGRAM[0] via lighting LUT */
    uint8 bd_r = pica_lut_eval(PPU.lut_rgb[0][0][0]);
    uint8 bd_g = pica_lut_eval(PPU.lut_rgb[0][1][0]);
    uint8 bd_b = pica_lut_eval(PPU.lut_rgb[0][2][0]);
    uint8 bd_cm = (CGADSUB & 0x20) ? 255 : 0;

    /* Pass 2 clear: Sub backdrop = FixedColor, alpha=0 (marks sub-backdrop!) */
    uint8 fc_r, fc_g, fc_b;
    snes_bgr555_to_rgba8(FixedColor, &fc_r, &fc_g, &fc_b);

    for (unsigned x = 0; x < 256; x++) {
        main_r[x] = bd_r; main_g[x] = bd_g; main_b[x] = bd_b; main_a[x] = bd_cm; main_z[x] = 0;
        sub_r[x]  = fc_r; sub_g[x]  = fc_g; sub_b[x]  = fc_b; sub_a[x]  = 0;     sub_z[x]  = 0;
    }

    const uint8 w1l = WindowPos[0][0], w1r = WindowPos[0][1];
    const uint8 w2l = WindowPos[1][0], w2r = WindowPos[1][1];
    const bool bg3_hi = (mode == 1) && ((BGMode & 0x08) != 0);
    const unsigned mosaic_sz = ((Mosaic >> 4) & 0x0F) + 1u;
    const unsigned y = l; /* SNES BG scanline y = 1..224 */

    auto draw_layer_to = [&](int is_sub, uint8* tr, uint8* tg, uint8* tb, uint8* ta, uint16* tz) {
        const uint8 en_mask = is_sub ? SSEnable : MSEnable;
        const uint8 wm_en   = is_sub ? WMSubEnable : WMMainEnable;

        if (mode == 7) {
            if (!(en_mask & 1))
                return;
            const uint8 wsel = WMSettings[0] & 0x0F;
            const uint8 wlog = WMLogic & 0x03;
            const bool use_win = (wm_en & 1) != 0;
            const uint8 cm_a = is_sub ? 255 : ((CGADSUB & 1) ? 255 : 0);
            const uint16 z = pica_bg_depth(7, 0, 0, false);

            /* Mode 7 affine strip matching SNES M7Matrix/M7Center/M7HOFS/M7VOFS */
            auto clip10 = [](int32 v) -> int32 { return (v & 0x2000) ? (v | ~0x3FF) : (v & 0x3FF); };
            int32 sy = (M7SEL & 2) ? (255 - (int32)y) : (int32)y;
            if ((Mosaic & 1) && mosaic_sz > 1)
                sy = (int32)(y - MosaicYOffset);
            int32 org_x = ((int32)M7Center[0] << 8) + (M7Matrix[0] * clip10(M7HOFS - M7Center[0]) & ~63)
                        + (M7Matrix[1] * clip10(M7VOFS - M7Center[1]) & ~63) + (M7Matrix[1] * sy & ~63);
            int32 org_y = ((int32)M7Center[1] << 8) + (M7Matrix[2] * clip10(M7HOFS - M7Center[0]) & ~63)
                        + (M7Matrix[3] * clip10(M7VOFS - M7Center[1]) & ~63) + (M7Matrix[3] * sy & ~63);

            for (unsigned x = 0; x < 256; x++) {
                if (use_win && pica_eval_window(x, wsel, wlog, w1l, w1r, w2l, w2r))
                    continue;
                int32 sx = (M7SEL & 1) ? (255 - (int32)x) : (int32)x;
                int32 vx = (org_x + M7Matrix[0] * sx) >> 8;
                int32 vy = (org_y + M7Matrix[2] * sx) >> 8;
                uint8 px = 0;
                if ((vx | vy) & ~1023) {
                    if ((M7SEL & 0xC0) == 0x80) {
                        px = 0; /* transparent outside */
                    } else if ((M7SEL & 0xC0) == 0xC0) {
                        /* repeat tile 0 */
                        px = (uint8)(VRAM[(((vy & 7) << 3) + (vx & 7)) & 0x7FFF] >> 8);
                    } else {
                        vx &= 1023; vy &= 1023;
                        unsigned tile = VRAM[((vy >> 3) << 7) + (vx >> 3)] & 0xFF;
                        px = (uint8)(VRAM[(tile << 6) + ((vy & 7) << 3) + (vx & 7)] >> 8);
                    }
                } else {
                    unsigned tile = VRAM[((vy >> 3) << 7) + (vx >> 3)] & 0xFF;
                    px = (uint8)(VRAM[(tile << 6) + ((vy & 7) << 3) + (vx & 7)] >> 8);
                }
                if (!px) continue; /* GPU_ALPHA_TEST > 0 */
                if (z <= tz[x]) continue;
                tz[x] = z;
                if (CGWSEL & 1) {
                    /* Direct color 8bpp: BBGGGRRR */
                    unsigned r5 = (px & 7) << 2;
                    unsigned g5 = ((px >> 3) & 7) << 2;
                    unsigned b5 = ((px >> 6) & 3) << 3;
                    unsigned g6 = (g5 << 1) | (g5 >> 4);
                    tr[x] = (uint8)(r5 << 3); tg[x] = (uint8)(g6 << 2); tb[x] = (uint8)(b5 << 3);
                } else {
                    unsigned bank = px >> 4, ci = px & 15;
                    tr[x] = pica_lut_eval(PPU.lut_rgb[bank][0][ci]);
                    tg[x] = pica_lut_eval(PPU.lut_rgb[bank][1][ci]);
                    tb[x] = pica_lut_eval(PPU.lut_rgb[bank][2][ci]);
                }
                ta[x] = cm_a;
            }
        } else {
            /* Modes 0-6 BGs */
            for (unsigned bg = 0; bg < 4; bg++) {
                const unsigned bpp = kModeBpp[mode][bg];
                if (!bpp || !(en_mask & (1u << bg)))
                    continue;
                const bool big_tile = ((BGMode >> (4 + bg)) & 1u) != 0;
                const unsigned tw_shift = big_tile ? 4 : 3;
                const unsigned th_shift = big_tile ? 4 : 3;
                const unsigned map_base = ((unsigned)(BGSC[bg] & 0xFC)) << 8;
                const unsigned sc_size = BGSC[bg] & 0x03;
                const unsigned chr_base = ((unsigned)((BGNBA[bg >> 1] >> ((bg & 1) << 2)) & 0x0F)) << 12;
                const unsigned tile_words = bpp << 2;
                const unsigned hofs = BGHOFS[bg] & 0x3FF;
                const unsigned vofs = BGVOFS[bg] & 0x3FF;

                const uint8 wsel = (WMSettings[bg >> 1] >> ((bg & 1) << 2)) & 0x0F;
                const uint8 wlog = (WMLogic >> (bg << 1)) & 0x03;
                const bool use_win = (wm_en & (1u << bg)) != 0;
                const uint8 cm_a = is_sub ? 255 : ((CGADSUB & (1u << bg)) ? 255 : 0);

                const bool do_mos = ((Mosaic & (1u << bg)) != 0) && mosaic_sz > 1;
                const unsigned eff_y = do_mos ? (y - MosaicYOffset) : y;
                const unsigned fy = (eff_y + vofs) & 0x3FF;
                const unsigned ty = fy >> th_shift;
                const unsigned row_in_sc = ty & 31;
                const unsigned sc_y_off = ((sc_size & 2) && (ty & 32)) ? ((sc_size & 1) ? 2048 : 1024) : 0;

                for (unsigned x = 0; x < 256; x++) {
                    if (use_win && pica_eval_window(x, wsel, wlog, w1l, w1r, w2l, w2r))
                        continue;
                    unsigned eff_x = do_mos ? (x - (x % mosaic_sz)) : x;
                    unsigned fx = (eff_x + hofs) & 0x3FF;
                    unsigned tx = fx >> tw_shift;
                    unsigned col_in_sc = tx & 31;
                    unsigned sc_x_off = ((sc_size & 1) && (tx & 32)) ? 1024 : 0;
                    uint16 te = VRAM[(map_base + sc_y_off + sc_x_off + (row_in_sc << 5) + col_in_sc) & 0x7FFF];

                    unsigned tile_num = te & 0x3FF;
                    unsigned pal = (te >> 10) & 7;
                    unsigned prio = (te >> 13) & 1;
                    bool hflip = (te & 0x4000) != 0;
                    bool vflip = (te & 0x8000) != 0;

                    unsigned px_in = fx & ((1u << tw_shift) - 1u);
                    unsigned py_in = fy & ((1u << th_shift) - 1u);
                    if (hflip) px_in ^= (1u << tw_shift) - 1u;
                    if (vflip) py_in ^= (1u << th_shift) - 1u;

                    if (big_tile) {
                        if (px_in >= 8) tile_num = (tile_num + 1) & 0x3FF;
                        if (py_in >= 8) tile_num = (tile_num + 16) & 0x3FF;
                    }
                    uint32 chr_addr = (chr_base + tile_num * tile_words) & 0x7FFF;
                    uint8 idx = pica_fetch_tile_px(VRAM, chr_addr, bpp, px_in & 7, py_in & 7);
                    if (!idx) continue; /* GPU_ALPHA_TEST > 0 */

                    uint16 z = pica_bg_depth(mode, bg, prio, bg3_hi);
                    if (z <= tz[x]) continue; /* GPU_GREATER depth test */
                    tz[x] = z;

                    if (bpp == 8 && (CGWSEL & 1)) {
                        /* Direct color 8bpp: BBGGGRRR + 3-bit pal (b,g,r) */
                        unsigned r5 = ((idx & 7) << 2) | ((pal & 1) << 1);
                        unsigned g5 = (((idx >> 3) & 7) << 2) | (pal & 2);
                        unsigned b5 = (((idx >> 6) & 3) << 3) | ((pal & 4) << 0);
                        unsigned g6 = (g5 << 1) | (g5 >> 4);
                        tr[x] = (uint8)(r5 << 3); tg[x] = (uint8)(g6 << 2); tb[x] = (uint8)(b5 << 3);
                    } else {
                        unsigned cidx;
                        if (bpp == 2)
                            cidx = ((mode == 0) ? (bg << 5) : 0) + (pal << 2) + idx;
                        else if (bpp == 4)
                            cidx = (pal << 4) + idx;
                        else
                            cidx = idx;
                        unsigned bank = cidx >> 4, ci = cidx & 15;
                        tr[x] = pica_lut_eval(PPU.lut_rgb[bank][0][ci]);
                        tg[x] = pica_lut_eval(PPU.lut_rgb[bank][1][ci]);
                        tb[x] = pica_lut_eval(PPU.lut_rgb[bank][2][ci]);
                    }
                    ta[x] = cm_a;
                }
            }
        }

        /* Sprites (OAM) — respects exact 32-sprite / 34-tile hardware limits */
        if (en_mask & 0x10) {
            const uint8 wsel = WMSettings[2] & 0x0F;
            const uint8 wlog = (WMLogic >> 8) & 0x03;
            const bool use_win = (wm_en & 0x10) != 0;
            const unsigned chr_base0 = ((unsigned)(OBSEL & 0x7)) << 13;
            const unsigned chr_base1 = (chr_base0 + (((unsigned)(OBSEL & 0x18) + 0x8) << 9)) & 0x7000;
            const signed line_y = (signed)(l - 1);

            unsigned start = 0;
            if (OAMADDH & 0x80) {
                start = (OAM_Addr >> 2) & 0x7F;
                if ((OAM_Addr & 0x3) == 0x3)
                    start = (start + (unsigned)line_y) & 0x7F;
            }
            const uint32* masks = PPU.oam_line_mask[line_y];
            uint8 active_s[32];
            unsigned scnt = 0;
            for (unsigned i = 0, s = start; i < 128 && scnt < 32; i++, s = (s + 1) & 0x7F) {
                if (masks[s >> 5] & (1u << (s & 31)))
                    active_s[scnt++] = (uint8)s;
            }
            /* Walk sprites in reverse for 34-tile limit, exactly as SNES hardware */
            unsigned tcnt = 0;
            for (int si = (int)scnt - 1; si >= 0 && tcnt < 34; si--) {
                unsigned s = active_s[si];
                int sx0 = PPU.oam_x[s];
                unsigned w = PPU.oam_w[s], h = PPU.oam_h[s];
                uint8 attr = PPU.oam_attr[s];
                unsigned sprio = (attr >> 4) & 3;
                unsigned spal = (attr >> 1) & 7;
                bool hflip = (attr & 0x40) != 0;
                bool vflip = (attr & 0x80) != 0;
                unsigned base = (attr & 1) ? chr_base1 : chr_base0;
                uint8 y_off = (uint8)((unsigned)line_y - PPU.oam_y[s]);
                if (vflip) y_off ^= (uint8)((h - 1) & ~w);
                unsigned ty_tile = y_off >> 3;
                uint8 cm_a = is_sub ? 255 : (((CGADSUB & 0x10) && spal >= 4) ? 255 : 0);
                uint16 z = pica_spr_depth(mode, sprio, (unsigned)si);

                for (unsigned ht = 0; ht < w && tcnt < 34; ht += 8) {
                    int tx0 = sx0 + (int)ht;
                    if (sx0 != -256 && (tx0 <= -8 || tx0 >= 256))
                        continue;
                    tcnt++;
                    if (sx0 == -256) continue;
                    unsigned x_tile_src = hflip ? ((w - 8) - ht) : ht;
                    unsigned tnum = ((PPU.oam_tile[s] + (x_tile_src >> 3)) & 0x0F) |
                                    (((PPU.oam_tile[s] + (ty_tile << 4)) & 0xF0));
                    uint32 chr_addr = (base + (tnum << 4)) & 0x7FFF;
                    for (unsigned dx = 0; dx < 8; dx++) {
                        int px = tx0 + (int)dx;
                        if (px < 0 || px >= 256) continue;
                        if (use_win && pica_eval_window((unsigned)px, wsel, wlog, w1l, w1r, w2l, w2r))
                            continue;
                        unsigned src_x = hflip ? (7 - dx) : dx;
                        uint8 idx = pica_fetch_tile_px(VRAM, chr_addr, 4, src_x, y_off & 7);
                        if (!idx) continue;
                        if (z <= tz[px]) continue;
                        tz[px] = z;
                        unsigned bank = 8 + spal;
                        tr[px] = pica_lut_eval(PPU.lut_rgb[bank][0][idx]);
                        tg[px] = pica_lut_eval(PPU.lut_rgb[bank][1][idx]);
                        tb[px] = pica_lut_eval(PPU.lut_rgb[bank][2][idx]);
                        ta[px] = cm_a;
                    }
                }
            }
        }
    };

    /* Pass 1: Render Main screen */
    draw_layer_to(0, main_r, main_g, main_b, main_a, main_z);

    /* Pass 2: Render Sub screen when color math uses subscreen or pseudo-hires */
    const bool need_sub = ((CGADSUB & 0x3F) && (CGWSEL & 0x02)) || ((ScreenMode & 0x08) != 0);
    if (need_sub)
        draw_layer_to(1, sub_r, sub_g, sub_b, sub_a, sub_z);

    /* Pass 3: Resolve pass (Color Window clip/prevent + Color Math + Brightness + RGB565) */
    const uint8 cwsel = (WMSettings[2] >> 4) & 0x0F;
    const uint8 cwlog = (WMLogic >> 10) & 0x03;
    const unsigned clip_mode = (CGWSEL >> 6) & 3;
    const unsigned prev_mode = (CGWSEL >> 4) & 3;
    const bool is_sub_op = (CGADSUB & 0x80) != 0;
    const bool is_half   = (CGADSUB & 0x40) != 0;
    const bool use_sub_layers = (CGWSEL & 0x02) != 0;
    const unsigned bright = INIDisp & 0x0F;
    const uint8 bright_k = (uint8)((bright * 255u + 7u) / 15u);

    for (unsigned x = 0; x < 256; x++) {
        int cw = pica_eval_window(x, cwsel, cwlog, w1l, w1r, w2l, w2r);
        bool clip = (clip_mode == 3) || (clip_mode == 1 && !cw) || (clip_mode == 2 && cw);
        bool prev = (prev_mode == 3) || (prev_mode == 1 && !cw) || (prev_mode == 2 && cw);

        uint8 r = clip ? 0 : main_r[x];
        uint8 g = clip ? 0 : main_g[x];
        uint8 b = clip ? 0 : main_b[x];

        if ((ScreenMode & 0x08) && !(CGADSUB & 0x3F)) {
            /* Pseudo-hires without color math: PICA200 50/50 blend of Main & Sub */
            r = pica_unorm_half_add(r, sub_r[x]);
            g = pica_unorm_half_add(g, sub_g[x]);
            b = pica_unorm_half_add(b, sub_b[x]);
        } else if (!prev && main_a[x]) {
            bool half_now = is_half && !clip && (!use_sub_layers || sub_a[x] != 0);
            uint8 sr = sub_r[x], sg = sub_g[x], sb = sub_b[x];
            if (is_sub_op) {
                if (half_now) {
                    r = pica_unorm_half_sub(r, sr);
                    g = pica_unorm_half_sub(g, sg);
                    b = pica_unorm_half_sub(b, sb);
                } else {
                    r = (r > sr) ? (uint8)(r - sr) : 0;
                    g = (g > sg) ? (uint8)(g - sg) : 0;
                    b = (b > sb) ? (uint8)(b - sb) : 0;
                }
            } else {
                if (half_now) {
                    r = pica_unorm_half_add(r, sr);
                    g = pica_unorm_half_add(g, sg);
                    b = pica_unorm_half_add(b, sb);
                } else {
                    unsigned tr = (unsigned)r + sr, tg = (unsigned)g + sg, tb = (unsigned)b + sb;
                    r = (uint8)(tr > 255 ? 255 : tr);
                    g = (uint8)(tg > 255 ? 255 : tg);
                    b = (uint8)(tb > 255 ? 255 : tb);
                }
            }
        }

        /* Master brightness via PICA200 TEV GPU_MODULATE */
        if (bright < 15) {
            r = pica_unorm_mul(r, bright_k);
            g = pica_unorm_mul(g, bright_k);
            b = pica_unorm_mul(b, bright_k);
        }

        dst[x] = pica_rgba8_to_rgb565(r, g, b);
    }
}
#endif

static NO_INLINE void bb_snes_gpu_emit_band(const BandState* b)
{
    if (!b->active || (b->INIDisp & 0x80))
        return;

    const unsigned mode = b->BGMode & 0x7;
    const unsigned lines = (unsigned)(b->y1 - b->y0 + 1);
    const uint8 active_mask = b->MSEnable | b->SSEnable;

    g_gpu_stats.bands++;

    /* Rebuild any dirty CGRAM palette lighting LUTs */
    bb_snes_gpu_rebuild_luts();

    uint8 fb = classify_line_fallback(mode, b->mid_cgram_write);
    if (fb != BB_FB_NONE)
        g_gpu_stats.sw_fallback_lines += lines;

    if (mode == 7) {
        for (unsigned y = b->y0; y <= b->y1; y++) {
            if (PPU.quad_count < 32768) {
                GpuQuad* q = &PPU.quad_buf[PPU.quad_count++];
                q->x0 = 0; q->y0 = (int16)y;
                q->x1 = 256; q->y1 = (int16)(y + 1);
                q->u0 = (uint16)M7HOFS; q->v0 = (uint16)M7VOFS;
                q->u1 = (uint16)M7Matrix[0]; q->v1 = (uint16)M7Matrix[2];
                q->attr = (uint16)(0x7000 | (M7SEL & 0xFF));
                q->tile = 0;
            } else {
                g_gpu_stats.quads_dropped++;
            }
        }
        g_gpu_stats.m7_strips += lines;
        g_gpu_stats.verts += lines * 4;
        g_gpu_stats.draw_calls += 1;
    } else {
        for (unsigned bg = 0; bg < 4; bg++) {
            const unsigned bpp = kModeBpp[mode][bg];
            if (!bpp || !(active_mask & (1u << bg)))
                continue;

            const bool big_tile = ((b->BGMode >> (4 + bg)) & 1u) != 0;
            const unsigned tw_shift = (big_tile || mode == 5 || mode == 6) ? 4 : 3;
            const unsigned th_shift = big_tile ? 4 : 3;
            const unsigned tw = 1u << tw_shift;
            const unsigned th = 1u << th_shift;

            const unsigned map_base = ((unsigned)(b->BGSC[bg] & 0xFC)) << 8;
            const unsigned sc_size = b->BGSC[bg] & 0x03;
            const unsigned chr_base = ((unsigned)((b->BGNBA[bg >> 1] >> ((bg & 1) << 2)) & 0x0F)) << 12;
            const unsigned tile_words = bpp << 2;

            const unsigned hofs = b->BGHOFS[bg] & 0x3FF;
            const unsigned vofs = b->BGVOFS[bg] & 0x3FF;

            const unsigned first_ty = (b->y0 + vofs) >> th_shift;
            const unsigned last_ty = (b->y1 + vofs) >> th_shift;
            const unsigned first_tx = hofs >> tw_shift;
            const unsigned num_cols = (256u >> tw_shift) + ((hofs & (tw - 1)) ? 1u : 0u);

            unsigned emitted = 0;
            uint8 seen_prio = 0;

            for (unsigned ty = first_ty; ty <= last_ty; ty++) {
                int16 py0 = (int16)((ty << th_shift) - vofs);
                int16 py1 = (int16)(py0 + (int16)th);
                if (py0 < (int16)b->y0) py0 = (int16)b->y0;
                if (py1 > (int16)(b->y1 + 1)) py1 = (int16)(b->y1 + 1);

                unsigned row_in_sc = ty & 31;
                unsigned sc_y_off = ((sc_size & 2) && (ty & 32)) ? ((sc_size & 1) ? 2048 : 1024) : 0;

                for (unsigned c = 0; c < num_cols; c++) {
                    unsigned tx = first_tx + c;
                    unsigned col_in_sc = tx & 31;
                    unsigned sc_x_off = ((sc_size & 1) && (tx & 32)) ? 1024 : 0;
                    uint16 te = VRAM[(map_base + sc_y_off + sc_x_off + (row_in_sc << 5) + col_in_sc) & 0x7FFF];

                    unsigned tile_num = te & 0x3FF;
                    uint32 chr_addr = (chr_base + tile_num * tile_words) & 0x7FFF;
                    check_dirty_tile(chr_addr, bpp);
                    if (big_tile) {
                        check_dirty_tile((chr_addr + tile_words) & 0x7FFF, bpp);
                        check_dirty_tile((chr_addr + 16 * tile_words) & 0x7FFF, bpp);
                        check_dirty_tile((chr_addr + 17 * tile_words) & 0x7FFF, bpp);
                    }

                    seen_prio |= (uint8)(1u << ((te >> 13) & 1u));

                    if (PPU.quad_count < 32768) {
                        GpuQuad* q = &PPU.quad_buf[PPU.quad_count++];
                        int16 px0 = (int16)((tx << tw_shift) - hofs);
                        q->x0 = px0;
                        q->y0 = py0;
                        q->x1 = (int16)(px0 + (int16)tw);
                        q->y1 = py1;
                        q->u0 = (uint16)((tile_num & 31) << 3);
                        q->v0 = (uint16)((tile_num >> 5) << 3);
                        q->u1 = (uint16)(q->u0 + tw);
                        q->v1 = (uint16)(q->v0 + th);
                        q->attr = (uint16)((te & 0xFC00) | (bg << 8));
                        q->tile = (uint16)tile_num;
                    } else {
                        g_gpu_stats.quads_dropped++;
                    }
                    emitted++;
                }
            }

            g_gpu_stats.bg_quads += emitted;
            g_gpu_stats.verts += emitted * 4;
            g_gpu_stats.draw_calls += (seen_prio == 3) ? 2 : (emitted ? 1 : 0);
        }
    }

    if (active_mask & 0x10) {
        const unsigned chr_base0 = ((unsigned)(b->OBSEL & 0x7)) << 13;
        const unsigned chr_base1 = (chr_base0 + (((unsigned)(b->OBSEL & 0x18) + 0x8) << 9)) & 0x7000;
        unsigned spr_emitted = 0;

        for (unsigned s = 0; s < 128; s++) {
            if (PPU.oam_tiles_w[s] == 0)
                continue;
            int sy0 = PPU.oam_y[s];
            int sy1 = sy0 + PPU.oam_h[s];
            if (sy1 <= (int)b->y0 || sy0 > (int)b->y1)
                continue;

            uint8 attr = PPU.oam_attr[s];
            unsigned base = (attr & 1) ? chr_base1 : chr_base0;
            unsigned tnum = PPU.oam_tile[s];
            check_dirty_tile((base + (tnum << 4)) & 0x7FFF, 4);

            if (PPU.quad_count < 32768) {
                GpuQuad* q = &PPU.quad_buf[PPU.quad_count++];
                q->x0 = PPU.oam_x[s];
                q->y0 = (int16)(sy0 < (int)b->y0 ? b->y0 : sy0);
                q->x1 = (int16)(PPU.oam_x[s] + PPU.oam_w[s]);
                q->y1 = (int16)(sy1 > (int)(b->y1 + 1) ? (b->y1 + 1) : sy1);
                q->u0 = (uint16)((tnum & 15) << 3);
                q->v0 = (uint16)((tnum >> 4) << 3);
                q->u1 = (uint16)(q->u0 + PPU.oam_w[s]);
                q->v1 = (uint16)(q->v0 + PPU.oam_h[s]);
                q->attr = (uint16)(0x4000 | attr);
                q->tile = (uint16)tnum;
            } else {
                g_gpu_stats.quads_dropped++;
            }
            spr_emitted++;
        }
        g_gpu_stats.spr_quads += spr_emitted;
        g_gpu_stats.verts += spr_emitted * 4;
        if (spr_emitted)
            g_gpu_stats.draw_calls += 1;
    }

    if ((b->CGADSUB & 0x3F) && (b->SSEnable || !(b->CGWSEL & 0x02)))
        g_gpu_stats.draw_calls += 1;
    if (b->WMMainEnable || b->WMSubEnable)
        g_gpu_stats.draw_calls += 1;
}

static INLINE void snapshot_band(BandState* dst, uint32 y)
{
    dst->active = true;
    dst->y0 = (uint16)y;
    dst->y1 = (uint16)y;
    dst->INIDisp = INIDisp;
    dst->BGMode = BGMode;
    dst->Mosaic = Mosaic;
    dst->OBSEL = OBSEL;
    dst->ScreenMode = ScreenMode;
    for (unsigned i = 0; i < 4; i++) {
        dst->BGSC[i] = BGSC[i];
        dst->BGHOFS[i] = BGHOFS[i];
        dst->BGVOFS[i] = BGVOFS[i];
    }
    dst->BGNBA[0] = BGNBA[0];
    dst->BGNBA[1] = BGNBA[1];
    dst->MSEnable = MSEnable;
    dst->SSEnable = SSEnable;
    dst->WMSettings[0] = WMSettings[0];
    dst->WMSettings[1] = WMSettings[1];
    dst->WMSettings[2] = WMSettings[2];
    dst->WMMainEnable = WMMainEnable;
    dst->WMSubEnable = WMSubEnable;
    dst->WMLogic = WMLogic;
    dst->WindowPos[0][0] = WindowPos[0][0];
    dst->WindowPos[0][1] = WindowPos[0][1];
    dst->WindowPos[1][0] = WindowPos[1][0];
    dst->WindowPos[1][1] = WindowPos[1][1];
    dst->CGWSEL = CGWSEL;
    dst->CGADSUB = CGADSUB;
    dst->FixedColor = FixedColor;
    dst->mid_cgram_write = PPU.mid_cgram_dirty;
}

static NO_INLINE void bb_snes_gpu_render_line(uint32 l)
{
#ifdef BB_PICA_REF_RASTER
    pica_ref_raster_line(l);
#endif
    if (INIDisp & 0x80) {
        if (PPU.cur_band.active) {
            bb_snes_gpu_emit_band(&PPU.cur_band);
            PPU.cur_band.active = false;
        }
        PPU.geom_dirty = false;
        PPU.resolve_dirty = false;
        if (++MosaicYOffset >= (((Mosaic >> 4) & 0xF) + 1u))
            MosaicYOffset = 0;
        return;
    }

    const unsigned mode = BGMode & 0x7;
    /* Decouple resolve-only HDMA (FixedColor / CGADSUB / CGWSEL / INIDisp brightness)
     * from geometry bands so per-line colour-math/brightness HDMA emits 1 resolve strip
     * instead of re-emitting all BG tile quads. */
    const bool force_geom_break = (mode == 7) || (mode == 2) || (mode == 4) || (mode == 6) ||
                                  PPU.geom_dirty || PPU.mid_cgram_dirty || PPU.mid_vram_dirty ||
                                  PPU.mid_oam_dirty || !PPU.cur_band.active;

    if (!force_geom_break) {
        PPU.cur_band.y1 = (uint16)l;
        if (PPU.resolve_dirty) {
            /* Emit 1 screen-width resolve strip quad (4 verts, 1 draw call) */
            g_gpu_stats.resolve_strips++;
            g_gpu_stats.verts += 4;
            g_gpu_stats.draw_calls += 1;
            PPU.resolve_dirty = false;
        }
        if (++MosaicYOffset >= (((Mosaic >> 4) & 0xF) + 1u))
            MosaicYOffset = 0;
        return;
    }

    if (PPU.cur_band.active)
        bb_snes_gpu_emit_band(&PPU.cur_band);

    snapshot_band(&PPU.cur_band, l);
    PPU.geom_dirty = false;
    PPU.resolve_dirty = false;
    PPU.mid_cgram_dirty = false;
    PPU.mid_vram_dirty = false;
    PPU.mid_oam_dirty = false;
    if (++MosaicYOffset >= (((Mosaic >> 4) & 0xF) + 1u))
        MosaicYOffset = 0;
}

static NO_INLINE void bb_snes_gpu_finish_frame(bool skip)
{
    if (skip) {
        g_gpu_stats.frames_skipped++;
        PPU.cur_band.active = false;
        return;
    }

    if (PPU.cur_band.active) {
        bb_snes_gpu_emit_band(&PPU.cur_band);
        PPU.cur_band.active = false;
    }
    bb_snes_gpu_rebuild_luts();
    g_gpu_stats.frames_drawn++;
}

namespace PPU_MTRENDER
{
 static INLINE void MTIF_Read(unsigned A) { (void)A; }

 static INLINE void MTIF_Write(unsigned A, unsigned V)
 {
     (void)V;
     const unsigned r = A & 0x3F;
     if (r == 0x18 || r == 0x19) {
         unsigned blk = (VRAM_Addr >> 3) & 0xFFF;
         PPU.vram_dirty_8w[blk >> 5] |= (1u << (blk & 31));
         if (scanline > 0 && scanline < 225)
             PPU.mid_vram_dirty = true;
     } else if (r == 0x22) {
         unsigned bank = (CGRAM_Addr >> 4) & 0x0F;
         PPU.cgram_bank_dirty |= (uint16)(1u << bank);
         if (scanline > 0 && scanline < 225)
             PPU.mid_cgram_dirty = true;
     } else if (r == 0x04) {
         PPU.oam_dirty = true;
         if (scanline > 0 && scanline < 225)
             PPU.mid_oam_dirty = true;
     } else if (r == 0x01) {
         PPU.oam_dirty = true;
         PPU.geom_dirty = true;
     } else if (r == 0x00 || r == 0x30 || r == 0x31 || r == 0x32) {
         /* INIDisp brightness, CGWSEL, CGADSUB, COLDATA -> resolve-only strip */
         PPU.resolve_dirty = true;
         if (r == 0x00 && ((V ^ INIDisp) & 0x80))
             PPU.geom_dirty = true;
     } else if (r != 0x02 && r != 0x03 && r != 0x15 && r != 0x16 && r != 0x17 && r != 0x21) {
         PPU.geom_dirty = true;
     }
 }

 static INLINE void MTIF_StartFrame(EmulateSpecStruct* espec, const unsigned hfilter)
 {
     (void)hfilter;
     PPU.es = espec;
     PPU.quad_count = 0;
     PPU.cur_band.active = false;
     MosaicYOffset = 0;
     PPU.geom_dirty = true;
     PPU.resolve_dirty = false;
     PPU.mid_cgram_dirty = false;
     PPU.mid_vram_dirty = false;
     PPU.mid_oam_dirty = false;
     memset(PPU.oam_line_overflow, 0, sizeof(PPU.oam_line_overflow));
     memset(g_last_fb_mask, 0, sizeof(g_last_fb_mask));
     if (espec) {
         espec->DisplayRect.x = 0;
         espec->DisplayRect.y = 0;
         espec->DisplayRect.w = 256;
         espec->DisplayRect.h = 224;
         if (espec->LineWidths) {
             for (int i = 0; i < 240; i++)
                 espec->LineWidths[i] = 256;
         }
     }
 }

 static INLINE void MTIF_EnterVBlank(bool pal, bool skip)
 {
     (void)pal;
     bb_snes_gpu_finish_frame(skip);
 }

 static INLINE void MTIF_ResetLineTarget(bool pal, bool ilaceon, bool field)
 {
     (void)pal; (void)ilaceon; (void)field;
 }

 static INLINE void MTIF_RenderLine(uint32 l)
 {
     bb_snes_gpu_render_line(l);
 }

 static INLINE void MTIF_FetchSpriteData(signed line_y) { (void)line_y; }

 static INLINE void MTIF_Init(const uint64 affinity)
 {
     (void)affinity;
     static const uint8 Sprite_WHTab_Init[8][2][2] = {
         { {  8,  8 }, { 16, 16 } },
         { {  8,  8 }, { 32, 32 } },
         { {  8,  8 }, { 64, 64 } },
         { { 16, 16 }, { 32, 32 } },
         { { 16, 16 }, { 64, 64 } },
         { { 32, 32 }, { 64, 64 } },
         { { 16, 32 }, { 32, 64 } },
         { { 16, 32 }, { 32, 32 } },
     };
     memcpy(PPU.Sprite_WHTab, Sprite_WHTab_Init, sizeof(PPU.Sprite_WHTab));
     static const uint8 inctab_init[4] = { 1, 32, 128, 128 };
     static const uint32 ttab_init[4][3] = {
         { 0x7FFF, 0, 0 },
         { 0x7F00, 5, 0x0F8 },
         { 0x7E00, 6, 0x1F8 },
         { 0x7C00, 7, 0x3F8 },
     };
     memcpy(PPU.inctab, inctab_init, sizeof(PPU.inctab));
     memcpy(PPU.ttab, ttab_init, sizeof(PPU.ttab));
 }

 static INLINE void MTIF_Kill(void) {}
}

#undef MDFN_SNES_FAUST_SKETCHYPPUOPT
#include "ppu_common.inc"

void PPU_Reset(bool powering_up)
{
    memset(PPU.vram_dirty_8w, 0xFF, sizeof(PPU.vram_dirty_8w));
    PPU.geom_dirty = true;
    PPU.resolve_dirty = false;
    PPU.oam_dirty = true;
    PPU.cgram_bank_dirty = 0xFFFF;
    PPU.cur_band.active = false;
    Common_Reset(powering_up);
}

void PPU_StateAction(StateMem* sm, const unsigned load, const bool data_only)
{
    Common_StateAction(sm, load, data_only);
    if (load) {
        memset(PPU.vram_dirty_8w, 0xFF, sizeof(PPU.vram_dirty_8w));
        PPU.geom_dirty = true;
        PPU.oam_dirty = true;
        PPU.cgram_bank_dirty = 0xFFFF;
    }
}

void PPU_PokeVRAM(uint32 addr, uint16 val)
{
    VRAM[addr & 0x7FFF] = val;
    unsigned blk = (addr >> 3) & 0xFFF;
    PPU.vram_dirty_8w[blk >> 5] |= (1u << (blk & 31));
}

void PPU_PokeCGRAM(uint32 addr, uint16 val)
{
    CGRAM[addr & 0xFF] = val;
    PPU.cgram_bank_dirty |= (uint16)(1u << ((addr >> 4) & 0x0F));
}

void PPU_PokeOAM(uint32 addr, uint8 val)
{
    OAM[addr & 0x1FF] = val;
    PPU.oam_dirty = true;
}

void PPU_PokeOAMHI(uint32 addr, uint8 val)
{
    OAMHI[addr & 0x1F] = val;
    PPU.oam_dirty = true;
}

void PPU_SetRegister(const unsigned id, const uint32 value)
{
    switch (id) {
        case PPU_GSREG_HTIME: HTime = value & 0x1FF; break;
        case PPU_GSREG_VTIME: VTime = value & 0x1FF; break;
        case PPU_GSREG_CGADSUB: CGADSUB = value & 0xFF; PPU.resolve_dirty = true; break;
        case PPU_GSREG_BG1HOFS: BGHOFS[0] = value & 0x3FF; PPU.geom_dirty = true; break;
        case PPU_GSREG_BG1VOFS: BGVOFS[0] = value & 0x3FF; PPU.geom_dirty = true; break;
        case PPU_GSREG_BG2HOFS: BGHOFS[1] = value & 0x3FF; PPU.geom_dirty = true; break;
        case PPU_GSREG_BG2VOFS: BGVOFS[1] = value & 0x3FF; PPU.geom_dirty = true; break;
        case PPU_GSREG_BG3HOFS: BGHOFS[2] = value & 0x3FF; PPU.geom_dirty = true; break;
        case PPU_GSREG_BG3VOFS: BGVOFS[2] = value & 0x3FF; PPU.geom_dirty = true; break;
        case PPU_GSREG_BG4HOFS: BGHOFS[3] = value & 0x3FF; PPU.geom_dirty = true; break;
        case PPU_GSREG_BG4VOFS: BGVOFS[3] = value & 0x3FF; PPU.geom_dirty = true; break;
    }
}

} /* namespace PPU_ST */

} /* namespace MDFN_IEN_SNES_FAUST */
