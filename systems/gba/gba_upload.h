/* RGB565 rows -> PICA 8x8 Morton tiles. GPL-2.0-or-later.
 * Copy horizontal pixel pairs: their two Morton addresses are adjacent.
 * memcpy keeps unaligned source rows and strict aliasing well-defined. */
#ifndef BB_GBA_UPLOAD_H
#define BB_GBA_UPLOAD_H
#include <stdint.h>
#include <string.h>
static inline void gba_upload_tiles(uint16_t *out, const void *pixels, size_t pitch)
{
    for(unsigned y=0;y<160;y++) {
        const unsigned char *in=(const unsigned char *)pixels+y*pitch;
        unsigned row=((y&1)<<1)|((y&2)<<2)|((y&4)<<3);
        uint16_t *tile=out+(y>>3)*32*64+row;
        for(unsigned x=0;x<240;x+=8,tile+=64,in+=16) {
            memcpy(tile,   in,   4);
            memcpy(tile+4, in+4, 4);
            memcpy(tile+16,in+8, 4);
            memcpy(tile+20,in+12,4);
        }
    }
}
/* Tile order keeps each destination cache line live until all eight rows
 * have been written, rather than revisiting it across the whole image. */
static inline void gba_upload_tiles_local(uint16_t *out,const void *pixels,size_t pitch)
{
    for(unsigned ty=0;ty<20;ty++)for(unsigned tx=0;tx<30;tx++) {
        uint16_t *tile=out+(ty*32+tx)*64;
        const unsigned char *src=(const unsigned char *)pixels+ty*8*pitch+tx*16;
        for(unsigned y=0;y<8;y++) {
            unsigned row=((y&1)<<1)|((y&2)<<2)|((y&4)<<3);
            const unsigned char *in=src+y*pitch;
            memcpy(tile+row, in,4);memcpy(tile+row+4,in+4,4);
            memcpy(tile+row+16,in+8,4);memcpy(tile+row+20,in+12,4);
        }
    }
}

/* Two source rows fill contiguous 2x2 blocks in a Morton tile. */
static inline void gba_upload_quad(uint16_t *out,const unsigned char *top,const unsigned char *bottom)
{
    memcpy(out,top,4);
    memcpy(out+2,bottom,4);
}

static inline void gba_upload_tile_row(uint16_t *tile,const unsigned char *top,
                                      const unsigned char *bottom)
{
#if defined(__3DS__) && defined(__arm__)
    /* The caller has checked word alignment. Interleave the two rows in
     * r4-r11 and use r12 for the second STM address. */
    unsigned count=30;
    __asm__ volatile(
        "1:\n"
        "ldmia %[top]!, {r4,r6,r8,r10}\n"
        "ldmia %[bottom]!, {r5,r7,r9,r11}\n"
        "stmia %[tile], {r4-r7}\n"
        "add r12, %[tile], #32\n"
        "stmia r12, {r8-r11}\n"
        "add %[tile], %[tile], #128\n"
        "subs %[count], %[count], #1\n"
        "bne 1b\n"
        : [top] "+&r" (top), [bottom] "+&r" (bottom), [tile] "+&r" (tile),
          [count] "+&r" (count)
        :
        : "r4", "r5", "r6", "r7", "r8", "r9", "r10", "r11", "r12", "cc", "memory");
#else
    for(unsigned x=0;x<240;x+=8,tile+=64,top+=16,bottom+=16) {
        gba_upload_quad(tile,top,bottom);
        gba_upload_quad(tile+4,top+4,bottom+4);
        gba_upload_quad(tile+16,top+8,bottom+8);
        gba_upload_quad(tile+20,top+12,bottom+12);
    }
#endif
}

static inline void gba_upload_tiles_paired(uint16_t *out,const void *pixels,size_t pitch)
{
    if(((uintptr_t)pixels | (uintptr_t)out | pitch)&3) {
        gba_upload_tiles_local(out,pixels,pitch);
        return;
    }
    for(unsigned y=0;y<160;y+=2) {
        const unsigned char *top=(const unsigned char *)pixels+y*pitch;
        const unsigned char *bottom=top+pitch;
        unsigned row=((y&2)<<2)|((y&4)<<3);
        uint16_t *tile=out+(y>>3)*32*64+row;
        gba_upload_tile_row(tile,top,bottom);
    }
}

#endif
