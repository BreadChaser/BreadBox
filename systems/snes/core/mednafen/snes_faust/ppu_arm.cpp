/* Compact ARMv6K scanline PPU inner loops for Old 3DS L1I budget. GPL-2.0-or-later. */
#include <stdint.h>

#if defined(__arm__) && !defined(__thumb__)

struct bb_snes_bg_params {
    uint32_t *target;
    const uint16_t *vram;
    const uint16_t *cgram;
    const uint16_t *sprite_tile_tab;
    void *tile4_cache;
    uint32_t prio_or;
    uint32_t tmbase;
    uint32_t chrbase;
    uint32_t tmoffs;
    uint32_t tm_w_mask;
    uint32_t tile_y_offs;
    uint32_t tile_num_offs;
    uint32_t pal_extra;
    uint32_t count;
    uint32_t flags; /* bit0=size16, bit1=hires */
};

extern "C" {
unsigned bb_snes_fetch_sprite_scan_arm(const uint8_t *oam, unsigned start_idx,
                                       unsigned line_y, unsigned max_h, uint8_t *out_indices);
void bb_snes_draw_bg2_line_arm(const bb_snes_bg_params *p);
void bb_snes_draw_bg4_line_arm(const bb_snes_bg_params *p);
void bb_snes_draw_tile8_row_arm(uint32_t *subtarg, int subtarg_inc_bytes,
                                const uint16_t *vchr, const uint16_t *cgr, uint32_t eff_prio_or);
void bb_snes_draw_mode7_arm(uint32_t *dst, const uint16_t *vram, const uint16_t *cgram,
                            const uint32_t *params);
void bb_snes_win_mask_arm(uint32_t *dst, unsigned count, uint32_t mask);
void bb_snes_mix_main_only_arm(uint32_t *dst_main, const uint32_t *const *layers,
                               unsigned nl, uint32_t main_back);
void bb_snes_mix_main_sub_arm(uint32_t *dst_main, uint32_t *dst_sub,
                              const uint32_t *const *layers, unsigned nl,
                              uint32_t main_back, uint32_t sub_back);
void bb_snes_mix_hires_arm(uint32_t *dst_main, uint32_t *dst_sub,
                           const uint32_t *const *layers, unsigned nl,
                           uint32_t main_back, uint32_t sub_back);
void bb_snes_mix_nocm_rgb565_arm(uint16_t *dst, const uint32_t *main_buf, const uint32_t *lut);
void bb_snes_mix_hires_nocm_rgb565_arm(uint16_t *dst, const uint32_t *main_buf,
                                       const uint32_t *sub_buf, const uint32_t *lut);
void bb_snes_mix_cm_rgb565_arm(uint16_t *dst, const uint32_t *main_buf, const uint32_t *sub_buf,
                               const uint32_t *lut, unsigned cmath_mode);
}

asm(
".syntax unified\n"
".arch armv6k\n"
".arm\n"
".text\n"

".align 5\n"
/* unsigned bb_snes_fetch_sprite_scan_arm(const uint8 *oam, unsigned start_idx, unsigned line_y, unsigned max_h, uint8 *out_indices) */
".global bb_snes_fetch_sprite_scan_arm\n"
".type bb_snes_fetch_sprite_scan_arm, %function\n"
"bb_snes_fetch_sprite_scan_arm:\n"
"    push {r4-r9}\n"
"    ldr  r4, [sp, #24]\n"   /* out_indices */
"    mov  r5, r4\n"          /* write ptr */
"    mov  r6, r1\n"          /* idx = start_idx (0..127) */
"    rsb  r7, r6, #128\n"    /* first_count = 128 - start_idx */
"    add  r0, r0, r6, lsl #2\n"
"    add  r0, r0, #1\n"      /* point at oa[1] */
"    mov  r8, r6\n"          /* second_count = start_idx */
"    mov  r9, #0\n"          /* pass = 0 */
".Lfs_loop:\n"
"    cmp  r7, #0\n"
"    beq  .Lfs_next\n"
".Lfs_inner:\n"
"    ldrb r12, [r0], #4\n"
"    sub  r12, r2, r12\n"
"    and  r12, r12, #0xFF\n"
"    cmp  r12, r3\n"
"    strblo r6, [r5], #1\n"
"    add  r6, r6, #1\n"
"    subs r7, r7, #1\n"
"    bne  .Lfs_inner\n"
".Lfs_next:\n"
"    cmp  r9, #0\n"
"    bne  .Lfs_done\n"
"    cmp  r8, #0\n"
"    beq  .Lfs_done\n"
"    mov  r9, #1\n"
"    sub  r0, r0, #512\n"    /* wrap back to oam[1] */
"    mov  r6, #0\n"
"    mov  r7, r8\n"
"    b    .Lfs_loop\n"
".Lfs_done:\n"
"    sub  r0, r5, r4\n"
"    pop  {r4-r9}\n"
"    bx   lr\n"
".size bb_snes_fetch_sprite_scan_arm, .-bb_snes_fetch_sprite_scan_arm\n"

".align 5\n"
/* void bb_snes_draw_bg2_line_arm(const bb_snes_bg_params *p)
 * Frame layout (sub sp, sp, #24):
 *   [sp,#0]  = tmoffs
 *   [sp,#4]  = tile_num_offs
 *   [sp,#8]  = count
 *   [sp,#12] = flags (bit0=size16, bit1=hires)
 *   [sp,#16] = prio_or
 *   [sp,#20] = tm_w_mask
 * Live regs across tiles:
 *   r0 = target (uint32*)
 *   r1 = vram (uint16*)
 *   r2 = cgram (uint16*)
 *   r3 = tmbase
 *   r4 = chrbase
 *   r5 = tile_y_offs
 *   r6 = pal_extra
 *   r7..r12, lr = scratch per tile
 */
".global bb_snes_draw_bg2_line_arm\n"
".type bb_snes_draw_bg2_line_arm, %function\n"
"bb_snes_draw_bg2_line_arm:\n"
"    push {r4-r11, lr}\n"
"    sub  sp, sp, #40\n"
"    mov  r12, r0\n"
"    ldmia r12, {r0, r1, r2}\n"         /* target, vram, cgram */
"    ldr  r3, [r12, #24]\n"            /* tmbase */
"    ldr  r4, [r12, #28]\n"            /* chrbase */
"    ldr  r5, [r12, #40]\n"            /* tile_y_offs */
"    ldr  r6, [r12, #48]\n"            /* pal_extra */
"    ldr  r7, [r12, #32]\n"            /* tmoffs */
"    ldr  r8, [r12, #44]\n"            /* tile_num_offs */
"    ldr  r9, [r12, #52]\n"            /* count */
"    ldr  r10, [r12, #56]\n"           /* flags */
"    ldr  r11, [r12, #20]\n"           /* prio_or */
"    ldr  lr, [r12, #36]\n"            /* tm_w_mask */
"    stmia sp, {r7, r8, r9, r10, r11, lr}\n"
".Lbg2_tile:\n"
"    ldr  r7, [sp, #0]\n"              /* tmoffs */
"    add  r8, r3, r7\n"
"    lsl  r8, r8, #17\n"
"    lsr  r8, r8, #17\n"
"    add  r8, r1, r8, lsl #1\n"
"    ldrh r8, [r8]\n"                 /* nte */
"    ldr  r9, [sp, #16]\n"             /* prio_or */
"    tst  r8, #0x2000\n"
"    lsrne r9, r9, #16\n"
"    lsl  r9, r9, #16\n"
"    lsr  r9, r9, #16\n"               /* eff_prio_or */
"    mov  r10, #0\n"
"    tst  r8, #0x8000\n"
"    movne r10, #7\n"                  /* v_flip_xor */
"    ldr  r11, [sp, #12]\n"            /* flags */
"    tst  r11, #3\n"
"    beq  .Lbg2_no_big\n"
"    ldr  r12, [sp, #4]\n"             /* tile_num_offs */
"    tst  r8, #0x4000\n"
"    eorne r12, r12, #1\n"
"    tst  r11, #1\n"
"    beq  .Lbg2_big_add\n"
"    tst  r10, #4\n"
"    eorne r12, r12, #0x10\n"
".Lbg2_big_add:\n"
"    add  r12, r8, r12\n"
"    b    .Lbg2_tnum\n"
".Lbg2_no_big:\n"
"    mov  r12, r8\n"
".Lbg2_tnum:\n"
"    lsl  r12, r12, #22\n"
"    lsr  r12, r12, #22\n"             /* tile_num = & 0x3FF */
"    eor  r10, r10, r5\n"              /* tile_y_offs ^ v_flip_xor */
"    add  r10, r10, r4\n"              /* + chrbase */
"    add  r10, r10, r12, lsl #3\n"     /* + tile_num * 8 */
"    lsl  r10, r10, #17\n"
"    lsr  r10, r10, #17\n"
"    add  r10, r1, r10, lsl #1\n"
"    ldrh r10, [r10]\n"               /* bp */
"    cmp  r10, #0\n"
"    beq  .Lbg2_zero\n"
"    and  r12, r8, #0x1C00\n"
"    lsr  r12, r12, #8\n"              /* pal_base << 2 */
"    add  r12, r12, r6\n"              /* + pal_extra */
"    add  r12, r2, r12, lsl #1\n"      /* cgr */
"    tst  r8, #0x4000\n"               /* h_flip */
"    addeq r7, r0, #28\n"
"    mvneq r11, #3\n"                  /* -4 */
"    movne r7, r0\n"
"    movne r11, #4\n"
"    /* Build pal4[0..3] at [sp,#24..#36] */\n"
"    mov  r14, #0\n"
"    str  r14, [sp, #24]\n"
"    ldrh r14, [r12, #2]\n"
"    orr  r14, r9, r14, lsl #16\n"
"    str  r14, [sp, #28]\n"
"    ldrh r14, [r12, #4]\n"
"    orr  r14, r9, r14, lsl #16\n"
"    str  r14, [sp, #32]\n"
"    ldrh r14, [r12, #6]\n"
"    orr  r14, r9, r14, lsl #16\n"
"    str  r14, [sp, #36]\n"
"    add  r12, sp, #24\n"
"    /* Emit 8 pixels from bp (r10), pal4 (r12), subtarg (r7), inc (r11) */\n"
"    .rept 7\n"
"    and   r8, r10, #1\n"
"    tst   r10, #0x100\n"
"    orrne r8, r8, #2\n"
"    ldr   r14, [r12, r8, lsl #2]\n"
"    str   r14, [r7], r11\n"
"    lsr   r10, r10, #1\n"
"    .endr\n"
"    and   r8, r10, #1\n"
"    tst   r10, #0x100\n"
"    orrne r8, r8, #2\n"
"    ldr   r14, [r12, r8, lsl #2]\n"
"    str   r14, [r7]\n"
"    b    .Lbg2_adv\n"
".Lbg2_zero:\n"
"    mov  r8, #0\n"
"    mov  r9, #0\n"
"    mov  r10, #0\n"
"    mov  r11, #0\n"
"    stmia r0, {r8-r11}\n"
"    add  r12, r0, #16\n"
"    stmia r12, {r8-r11}\n"
".Lbg2_adv:\n"
"    add  r0, r0, #32\n"
"    ldmia sp, {r7, r8, r9, r10}\n"      /* tmoffs, tile_num_offs, count, flags */
"    tst  r10, #3\n"
"    beq  .Lbg2_step\n"
"    tst  r8, #1\n"
"    eor  r8, r8, #1\n"
"    str  r8, [sp, #4]\n"
"    beq  .Lbg2_dec\n"
".Lbg2_step:\n"
"    add  r7, r7, #1\n"
"    tst  r7, #0x1F\n"
"    bne  .Lbg2_savetm\n"
"    sub  r7, r7, #0x20\n"
"    ldr  r12, [sp, #20]\n"            /* tm_w_mask */
"    eor  r7, r7, r12\n"
".Lbg2_savetm:\n"
"    str  r7, [sp, #0]\n"
".Lbg2_dec:\n"
"    subs r9, r9, #1\n"
"    str  r9, [sp, #8]\n"
"    bne  .Lbg2_tile\n"
"    add  sp, sp, #40\n"
"    pop  {r4-r11, pc}\n"
".size bb_snes_draw_bg2_line_arm, .-bb_snes_draw_bg2_line_arm\n"

".align 5\n"
/* void bb_snes_draw_bg4_line_arm(const bb_snes_bg_params *p)
 * Frame layout (sub sp, sp, #32):
 *   [sp,#0]  = tmoffs
 *   [sp,#4]  = tile_num_offs
 *   [sp,#8]  = count
 *   [sp,#12] = flags (bit0=size16, bit1=hires)
 *   [sp,#16] = prio_or
 *   [sp,#20] = tm_w_mask
 *   [sp,#24] = sprite_tile_tab
 *   [sp,#28] = tile_y_offs
 * Live regs across tiles:
 *   r0 = target (uint32*)
 *   r1 = vram (uint16*)
 *   r2 = cgram (uint16*)
 *   r3 = tmbase
 *   r4 = chrbase
 *   r5 = tile4_cache
 *   r6 = pal_extra
 */
".global bb_snes_draw_bg4_line_arm\n"
".type bb_snes_draw_bg4_line_arm, %function\n"
"bb_snes_draw_bg4_line_arm:\n"
"    push {r4-r11, lr}\n"
"    sub  sp, sp, #32\n"
"    mov  r12, r0\n"
"    ldmia r12, {r0, r1, r2}\n"         /* target, vram, cgram */
"    ldr  r3, [r12, #24]\n"            /* tmbase */
"    ldr  r4, [r12, #28]\n"            /* chrbase */
"    ldr  r5, [r12, #16]\n"            /* tile4_cache */
"    ldr  r6, [r12, #48]\n"            /* pal_extra */
"    ldr  r7, [r12, #32]\n"            /* tmoffs */
"    ldr  r8, [r12, #44]\n"            /* tile_num_offs */
"    ldr  r9, [r12, #52]\n"            /* count */
"    ldr  r10, [r12, #56]\n"           /* flags */
"    ldr  r11, [r12, #20]\n"           /* prio_or */
"    ldr  lr, [r12, #36]\n"            /* tm_w_mask */
"    stmia sp, {r7, r8, r9, r10, r11, lr}\n"
"    ldr  r7, [r12, #12]\n"            /* sprite_tile_tab */
"    ldr  r8, [r12, #40]\n"            /* tile_y_offs */
"    str  r7, [sp, #24]\n"
"    str  r8, [sp, #28]\n"
".Lbg4_tile:\n"
"    ldr  r7, [sp, #0]\n"              /* tmoffs */
"    add  r8, r3, r7\n"
"    lsl  r8, r8, #17\n"
"    lsr  r8, r8, #17\n"
"    add  r8, r1, r8, lsl #1\n"
"    ldrh r8, [r8]\n"                 /* nte */
"    ldr  r9, [sp, #16]\n"             /* prio_or */
"    tst  r8, #0x2000\n"
"    lsrne r9, r9, #16\n"
"    lsl  r9, r9, #16\n"
"    lsr  r9, r9, #16\n"               /* eff_prio_or */
"    mov  r10, #0\n"
"    tst  r8, #0x8000\n"
"    movne r10, #7\n"                  /* v_flip_xor */
"    ldr  r11, [sp, #12]\n"            /* flags */
"    tst  r11, #3\n"
"    beq  .Lbg4_no_big\n"
"    ldr  r12, [sp, #4]\n"             /* tile_num_offs */
"    tst  r8, #0x4000\n"
"    eorne r12, r12, #1\n"
"    tst  r11, #1\n"
"    beq  .Lbg4_big_add\n"
"    tst  r10, #4\n"
"    eorne r12, r12, #0x10\n"
".Lbg4_big_add:\n"
"    add  r12, r8, r12\n"
"    b    .Lbg4_tnum\n"
".Lbg4_no_big:\n"
"    mov  r12, r8\n"
".Lbg4_tnum:\n"
"    lsl  r12, r12, #22\n"
"    lsr  r12, r12, #22\n"             /* tile_num = & 0x3FF */
"    ldr  r7, [sp, #28]\n"             /* tile_y_offs */
"    eor  r10, r10, r7\n"              /* tile_y_offs ^ v_flip_xor */
"    add  r10, r10, r4\n"              /* + chrbase */
"    add  r10, r10, r12, lsl #4\n"     /* + tile_num * 16 */
"    lsl  r10, r10, #17\n"
"    lsr  r10, r10, #17\n"         /* vchr_idx */
"    add  r12, r1, r10, lsl #1\n"      /* vchr ptr */
"    ldrh r7, [r12, #0]\n"             /* bpa */
"    ldrh r12, [r12, #16]\n"           /* bpb */
"    orrs r12, r7, r12, lsl #16\n"     /* planes */
"    beq  .Lbg4_zero\n"
"    /* tile4_cache lookup: slot = vchr_idx & 511 */\n"
"    lsl  r10, r10, #23\n"
"    lsr  r10, r10, #23\n"
"    add  r10, r5, r10, lsl #3\n"      /* &tile4_cache[slot] */
"    ldmia r10, {r7, r11}\n"           /* cached planes, hm */
"    cmp  r7, r12\n"
"    beq  .Lbg4_have_hm\n"
"    /* Cache miss: decode 4bpp planes (r12) -> hm (r11) using SpriteTileTab */\n"
"    push {r0, r3, r4, r5, r6, r8, r9, r10}\n"
"    ldr  r0, [sp, #56]\n"             /* sprite_tile_tab (24 + 32) */
"    and  r3, r12, #0xF;       add r3, r0, r3, lsl #1; ldrh r11, [r3]\n"
"    lsr  r3, r12, #4;  and r3, r3, #0xF; add r3, r0, r3, lsl #1; ldrh r3, [r3]; orr r11, r11, r3, lsl #16\n"
"    lsr  r3, r12, #8;  and r3, r3, #0xF; add r3, r0, r3, lsl #1; ldrh r3, [r3]; add r11, r11, r3, lsl #1\n"
"    lsr  r3, r12, #12; and r3, r3, #0xF; add r3, r0, r3, lsl #1; ldrh r3, [r3]; add r11, r11, r3, lsl #17\n"
"    lsr  r3, r12, #16; and r3, r3, #0xF; add r3, r0, r3, lsl #1; ldrh r3, [r3]; add r11, r11, r3, lsl #2\n"
"    lsr  r3, r12, #20; and r3, r3, #0xF; add r3, r0, r3, lsl #1; ldrh r3, [r3]; add r11, r11, r3, lsl #18\n"
"    lsr  r3, r12, #24; and r3, r3, #0xF; add r3, r0, r3, lsl #1; ldrh r3, [r3]; add r11, r11, r3, lsl #3\n"
"    lsr  r3, r12, #28;                   add r3, r0, r3, lsl #1; ldrh r3, [r3]; add r11, r11, r3, lsl #19\n"
"    pop  {r0, r3, r4, r5, r6, r8, r9, r10}\n"
"    str  r12, [r10, #0]\n"            /* store planes */
"    str  r11, [r10, #4]\n"            /* store hm */
".Lbg4_have_hm:\n"
"    and  r12, r8, #0x1C00\n"
"    lsr  r12, r12, #6\n"              /* pal_base << 4 */
"    add  r12, r12, r6\n"              /* + pal_extra */
"    add  r12, r2, r12, lsl #1\n"      /* cgr */
"    tst  r8, #0x4000\n"               /* h_flip */
"    addeq r7, r0, #28\n"
"    mvneq r10, #3\n"                  /* -4 */
"    movne r7, r0\n"
"    movne r10, #4\n"
"    /* Emit 8 pixels from hm (r11), cgr (r12), prio (r9), subtarg (r7), inc (r10) */\n"
"    .rept 7\n"
"    ands  r8, r11, #0xF\n"
"    addne r14, r12, r8, lsl #1\n"
"    ldrhne r14, [r14]\n"
"    orrne r14, r9, r14, lsl #16\n"
"    moveq r14, #0\n"
"    str   r14, [r7], r10\n"
"    lsr   r11, r11, #4\n"
"    .endr\n"
"    ands  r8, r11, #0xF\n"
"    addne r14, r12, r8, lsl #1\n"
"    ldrhne r14, [r14]\n"
"    orrne r14, r9, r14, lsl #16\n"
"    moveq r14, #0\n"
"    str   r14, [r7]\n"
"    b    .Lbg4_adv\n"
".Lbg4_zero:\n"
"    mov  r8, #0\n"
"    mov  r9, #0\n"
"    mov  r10, #0\n"
"    mov  r11, #0\n"
"    stmia r0, {r8-r11}\n"
"    add  r12, r0, #16\n"
"    stmia r12, {r8-r11}\n"
".Lbg4_adv:\n"
"    add  r0, r0, #32\n"
"    ldmia sp, {r7, r8, r9, r10}\n"      /* tmoffs, tile_num_offs, count, flags */
"    tst  r10, #3\n"
"    beq  .Lbg4_step\n"
"    tst  r8, #1\n"
"    eor  r8, r8, #1\n"
"    str  r8, [sp, #4]\n"
"    beq  .Lbg4_dec\n"
".Lbg4_step:\n"
"    add  r7, r7, #1\n"
"    tst  r7, #0x1F\n"
"    bne  .Lbg4_savetm\n"
"    sub  r7, r7, #0x20\n"
"    ldr  r12, [sp, #20]\n"            /* tm_w_mask */
"    eor  r7, r7, r12\n"
".Lbg4_savetm:\n"
"    str  r7, [sp, #0]\n"
".Lbg4_dec:\n"
"    subs r9, r9, #1\n"
"    str  r9, [sp, #8]\n"
"    bne  .Lbg4_tile\n"
"    add  sp, sp, #32\n"
"    pop  {r4-r11, pc}\n"
".size bb_snes_draw_bg4_line_arm, .-bb_snes_draw_bg4_line_arm\n"

".align 5\n"
/* void bb_snes_draw_tile8_row_arm(uint32 *subtarg, int inc_bytes, const uint16 *vchr, const uint16 *cgr, uint32 prio) */
".global bb_snes_draw_tile8_row_arm\n"
".type bb_snes_draw_tile8_row_arm, %function\n"
"bb_snes_draw_tile8_row_arm:\n"
"    push {r4-r10, lr}\n"
"    ldr  r4, [sp, #32]\n"   /* prio */
"    ldrh r5, [r2, #0]\n"
"    ldrh r6, [r2, #16]\n"
"    orr  r5, r5, r6, lsl #16\n"   /* p0123 */
"    ldrh r6, [r2, #32]\n"
"    ldrh r7, [r2, #48]\n"
"    orr  r6, r6, r7, lsl #16\n"   /* p4567 */
"    ldr  r12, =0x01010101\n"
"    mov  lr, #8\n"
"1:\n"
"    and  r7, r5, r12\n"
"    and  r8, r6, r12\n"
"    orr  r7, r7, r7, lsr #7\n"
"    orr  r8, r8, r8, lsr #7\n"
"    orr  r7, r7, r7, lsr #14\n"
"    orr  r8, r8, r8, lsr #14\n"
"    and  r7, r7, #0xF\n"
"    and  r8, r8, #0xF\n"
"    orrs r7, r7, r8, lsl #4\n"
"    addne r9, r3, r7, lsl #1\n"
"    ldrhne r9, [r9]\n"
"    orrne r9, r4, r9, lsl #16\n"
"    moveq r9, #0\n"
"    str  r9, [r0], r1\n"
"    lsr  r5, r5, #1\n"
"    lsr  r6, r6, #1\n"
"    subs lr, lr, #1\n"
"    bne  1b\n"
"    pop  {r4-r10, pc}\n"
".size bb_snes_draw_tile8_row_arm, .-bb_snes_draw_tile8_row_arm\n"

".align 5\n"
/* void bb_snes_draw_mode7_arm(uint32 *dst, const uint16 *vram, const uint16 *cgram, const uint32 *params)
 * params: [0]=x, [1]=y, [2]=xinc, [3]=yinc, [4]=prio_or, [5]=flags (bit0=size, bit1=empty_fill) */
".global bb_snes_draw_mode7_arm\n"
".type bb_snes_draw_mode7_arm, %function\n"
"bb_snes_draw_mode7_arm:\n"
"    push {r4-r11, lr}\n"
"    ldmia r3, {r4, r5, r6, r7, r12, lr}\n"
"    tst  lr, #1\n"
"    bne  .Lm7_clip\n"
"    mov  lr, #256\n"
"1:\n"
"    mov  r8, r4, lsr #8\n"
"    mov  r9, r5, lsr #8\n"
"    mov  r10, r8, lsr #3\n"
"    and  r10, r10, #0x7F\n"
"    and  r11, r9, #0x3F8\n"
"    orr  r10, r10, r11, lsl #4\n"
"    ldrb r10, [r1, r10, lsl #1]\n"
"    and  r8, r8, #7\n"
"    and  r9, r9, #7\n"
"    orr  r8, r8, r9, lsl #3\n"
"    orr  r8, r8, r10, lsl #6\n"
"    add  r8, r1, r8, lsl #1\n"
"    ldrb r8, [r8, #1]\n"
"    cmp  r8, #0\n"
"    addne r9, r2, r8, lsl #1\n"
"    ldrhne r9, [r9]\n"
"    orrne r9, r12, r9, lsl #16\n"
"    moveq r9, #0\n"
"    str  r9, [r0], #4\n"
"    add  r4, r4, r6\n"
"    add  r5, r5, r7\n"
"    subs lr, lr, #1\n"
"    bne  1b\n"
"    pop  {r4-r11, pc}\n"
".Lm7_clip:\n"
"    orr  r3, lr, #0x10000\n"
"    bic  r3, r3, #0xFF00\n"
"    orr  r3, r3, #256 << 8\n"
"2:\n"
"    mov  r8, r4, lsr #8\n"
"    mov  r9, r5, lsr #8\n"
"    orr  r10, r8, r9\n"
"    movs r10, r10, lsr #10\n"
"    beq  3f\n"
"    tst  r3, #2\n"
"    moveq r8, #0\n"
"    beq  4f\n"
"    and  r8, r8, #7\n"
"    and  r9, r9, #7\n"
"    orr  r8, r8, r9, lsl #3\n"
"    add  r8, r1, r8, lsl #1\n"
"    ldrb r8, [r8, #1]\n"
"    b    4f\n"
"3:\n"
"    mov  r10, r8, lsr #3\n"
"    and  r11, r9, #0x3F8\n"
"    orr  r10, r10, r11, lsl #4\n"
"    ldrb r10, [r1, r10, lsl #1]\n"
"    and  r8, r8, #7\n"
"    and  r9, r9, #7\n"
"    orr  r8, r8, r9, lsl #3\n"
"    orr  r8, r8, r10, lsl #6\n"
"    add  r8, r1, r8, lsl #1\n"
"    ldrb r8, [r8, #1]\n"
"4:\n"
"    cmp  r8, #0\n"
"    addne r9, r2, r8, lsl #1\n"
"    ldrhne r9, [r9]\n"
"    orrne r9, r12, r9, lsl #16\n"
"    moveq r9, #0\n"
"    str  r9, [r0], #4\n"
"    add  r4, r4, r6\n"
"    add  r5, r5, r7\n"
"    subs r3, r3, #0x100\n"
"    cmp  r3, #0x100\n"
"    bhs  2b\n"
"    pop  {r4-r11, pc}\n"
".size bb_snes_draw_mode7_arm, .-bb_snes_draw_mode7_arm\n"

".align 5\n"
/* void bb_snes_win_mask_arm(uint32 *dst, unsigned count, uint32 mask) */
".global bb_snes_win_mask_arm\n"
".type bb_snes_win_mask_arm, %function\n"
"bb_snes_win_mask_arm:\n"
"    cmp  r1, #0\n"
"    bxeq lr\n"
"    push {r4-r7}\n"
"    cmp  r2, #0\n"
"    beq  .Lwm_zero\n"
"    subs r1, r1, #4\n"
"    blt  .Lwm_tail\n"
".Lwm_loop4:\n"
"    ldmia r0, {r4-r7}\n"
"    and  r4, r4, r2\n"
"    and  r5, r5, r2\n"
"    and  r6, r6, r2\n"
"    and  r7, r7, r2\n"
"    stmia r0!, {r4-r7}\n"
"    subs r1, r1, #4\n"
"    bge  .Lwm_loop4\n"
".Lwm_tail:\n"
"    adds r1, r1, #4\n"
"    beq  .Lwm_done\n"
"1:\n"
"    ldr  r4, [r0]\n"
"    and  r4, r4, r2\n"
"    str  r4, [r0], #4\n"
"    subs r1, r1, #1\n"
"    bne  1b\n"
".Lwm_done:\n"
"    pop  {r4-r7}\n"
"    bx   lr\n"
".Lwm_zero:\n"
"    mov  r4, #0\n"
"    mov  r5, #0\n"
"    mov  r6, #0\n"
"    mov  r7, #0\n"
"    subs r1, r1, #4\n"
"    blt  .Lwm_ztail\n"
".Lwm_zloop4:\n"
"    stmia r0!, {r4-r7}\n"
"    subs r1, r1, #4\n"
"    bge  .Lwm_zloop4\n"
".Lwm_ztail:\n"
"    adds r1, r1, #4\n"
"    beq  .Lwm_done\n"
"2:\n"
"    str  r4, [r0], #4\n"
"    subs r1, r1, #1\n"
"    bne  2b\n"
"    pop  {r4-r7}\n"
"    bx   lr\n"
".size bb_snes_win_mask_arm, .-bb_snes_win_mask_arm\n"

".align 5\n"
/* void bb_snes_mix_main_only_arm(uint32 *dst_main, const uint32 *const *layers, unsigned nl, uint32 main_back) */
".global bb_snes_mix_main_only_arm\n"
".type bb_snes_mix_main_only_arm, %function\n"
"bb_snes_mix_main_only_arm:\n"
"    push {r4-r10, lr}\n"
"    mov  r12, r1\n"
"    mov  r1, r3\n"            /* main_back */
"    cmp  r2, #2\n"
"    blt  .Lm1\n"
"    beq  .Lm2\n"
"    cmp  r2, #4\n"
"    blt  .Lm3\n"
"    beq  .Lm4\n"
"    /* nl == 5 */\n"
"    ldmia r12, {r4, r5, r6, r7, r8}\n"
"    mov  r2, #256\n"
"1:\n"
"    ldr  r9, [r4], #4; tst r9, #0xF0; moveq r9, r1\n"
"    ldr  r10, [r5], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    ldr  r10, [r6], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    ldr  r10, [r7], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    ldr  r10, [r8], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    str  r9, [r0], #4\n"
"    subs r2, r2, #1\n"
"    bne  1b\n"
"    pop  {r4-r10, pc}\n"
".Lm4:\n"
"    ldmia r12, {r4, r5, r6, r7}\n"
"    mov  r2, #128\n"
"2:\n"
"    .rept 2\n"
"    ldr  r9, [r4], #4; tst r9, #0xF0; moveq r9, r1\n"
"    ldr  r10, [r5], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    ldr  r10, [r6], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    ldr  r10, [r7], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    str  r9, [r0], #4\n"
"    .endr\n"
"    subs r2, r2, #1\n"
"    bne  2b\n"
"    pop  {r4-r10, pc}\n"
".Lm3:\n"
"    ldmia r12, {r4, r5, r6}\n"
"    mov  r2, #128\n"
"3:\n"
"    .rept 2\n"
"    ldr  r9, [r4], #4; tst r9, #0xF0; moveq r9, r1\n"
"    ldr  r10, [r5], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    ldr  r10, [r6], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    str  r9, [r0], #4\n"
"    .endr\n"
"    subs r2, r2, #1\n"
"    bne  3b\n"
"    pop  {r4-r10, pc}\n"
".Lm2:\n"
"    ldmia r12, {r4, r5}\n"
"    mov  r2, #128\n"
"4:\n"
"    .rept 2\n"
"    ldr  r9, [r4], #4; tst r9, #0xF0; moveq r9, r1\n"
"    ldr  r10, [r5], #4; lsl lr, r10, #24; cmp lr, r9, lsl #24; movhi r9, r10\n"
"    str  r9, [r0], #4\n"
"    .endr\n"
"    subs r2, r2, #1\n"
"    bne  4b\n"
"    pop  {r4-r10, pc}\n"
".Lm1:\n"
"    ldr  r4, [r12]\n"
"    mov  r2, #128\n"
"5:\n"
"    .rept 2\n"
"    ldr  r9, [r4], #4; tst r9, #0xF0; moveq r9, r1\n"
"    str  r9, [r0], #4\n"
"    .endr\n"
"    subs r2, r2, #1\n"
"    bne  5b\n"
"    pop  {r4-r10, pc}\n"
".size bb_snes_mix_main_only_arm, .-bb_snes_mix_main_only_arm\n"

".align 5\n"
/* void bb_snes_mix_main_sub_arm(uint32 *dst_main, uint32 *dst_sub, const uint32 *const *layers, unsigned nl, uint32 main_back, uint32 sub_back) */
".global bb_snes_mix_main_sub_arm\n"
".type bb_snes_mix_main_sub_arm, %function\n"
"bb_snes_mix_main_sub_arm:\n"
"    push {r4-r11, lr}\n"
"    mov  r12, r2\n"
"    ldr  r2, [sp, #36]\n"   /* main_back */
"    cmp  r3, #2\n"
"    blt  .Lms1\n"
"    beq  .Lms2\n"
"    cmp  r3, #4\n"
"    blt  .Lms3\n"
"    beq  .Lms4\n"
"    /* nl == 5 */\n"
"    ldmia r12, {r4, r5, r6, r7, r8}\n"
"    ldr  r3, [sp, #40]\n"   /* sub_back */
"    add  r12, r0, #1024\n"
"    sub  sp, sp, #8\n"
"    str  r12, [sp]\n"      /* 9 pushed regs (36 B) + 8 B = 44 B (4-byte aligned, leaf) */
"1:\n"
"    ldr  r9, [r4], #4; mov r10, r9; tst r9, #0xF0; moveq r9, r2; tst r10, #0xF000; moveq r10, r3\n"
"    ldr  r11, [r5], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    ldr  r11, [r6], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    ldr  r11, [r7], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    ldr  r11, [r8], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    str  r9, [r0], #4\n"
"    str  r10, [r1], #4\n"
"    ldr  r12, [sp]\n"
"    cmp  r0, r12\n"
"    bne  1b\n"
"    add  sp, sp, #8\n"
"    pop  {r4-r11, pc}\n"
".Lms4:\n"
"    ldmia r12, {r4, r5, r6, r7}\n"
"    ldr  r3, [sp, #40]\n"
"    mov  r8, #256\n"
"2:\n"
"    ldr  r9, [r4], #4; mov r10, r9; tst r9, #0xF0; moveq r9, r2; tst r10, #0xF000; moveq r10, r3\n"
"    ldr  r11, [r5], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    ldr  r11, [r6], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    ldr  r11, [r7], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    str  r9, [r0], #4\n"
"    str  r10, [r1], #4\n"
"    subs r8, r8, #1\n"
"    bne  2b\n"
"    pop  {r4-r11, pc}\n"
".Lms3:\n"
"    ldmia r12, {r4, r5, r6}\n"
"    ldr  r3, [sp, #40]\n"
"    mov  r8, #256\n"
"3:\n"
"    ldr  r9, [r4], #4; mov r10, r9; tst r9, #0xF0; moveq r9, r2; tst r10, #0xF000; moveq r10, r3\n"
"    ldr  r11, [r5], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    ldr  r11, [r6], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    str  r9, [r0], #4\n"
"    str  r10, [r1], #4\n"
"    subs r8, r8, #1\n"
"    bne  3b\n"
"    pop  {r4-r11, pc}\n"
".Lms2:\n"
"    ldmia r12, {r4, r5}\n"
"    ldr  r3, [sp, #40]\n"
"    mov  r8, #256\n"
"4:\n"
"    ldr  r9, [r4], #4; mov r10, r9; tst r9, #0xF0; moveq r9, r2; tst r10, #0xF000; moveq r10, r3\n"
"    ldr  r11, [r5], #4; lsl lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11; lsl lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
"    str  r9, [r0], #4\n"
"    str  r10, [r1], #4\n"
"    subs r8, r8, #1\n"
"    bne  4b\n"
"    pop  {r4-r11, pc}\n"
".Lms1:\n"
"    ldr  r4, [r12]\n"
"    ldr  r3, [sp, #40]\n"
"    mov  r8, #256\n"
"5:\n"
"    ldr  r9, [r4], #4; mov r10, r9; tst r9, #0xF0; moveq r9, r2; tst r10, #0xF000; moveq r10, r3\n"
"    str  r9, [r0], #4\n"
"    str  r10, [r1], #4\n"
"    subs r8, r8, #1\n"
"    bne  5b\n"
"    pop  {r4-r11, pc}\n"
".size bb_snes_mix_main_sub_arm, .-bb_snes_mix_main_sub_arm\n"

".align 5\n"
/* void bb_snes_mix_hires_arm(uint32 *dst_main, uint32 *dst_sub, const uint32 *const *layers, unsigned nl, uint32 main_back, uint32 sub_back)
 * layers[0] = objbuf+8 (stride 4) OR NULL if no obj
 * layers[1] = bghr[0]+8 (stride 8, [0]=sub, [1]=main) OR NULL
 * layers[2] = bghr[1]+8 (stride 8, [0]=sub, [1]=main) OR NULL
 */
".global bb_snes_mix_hires_arm\n"
".type bb_snes_mix_hires_arm, %function\n"
"bb_snes_mix_hires_arm:\n"
"    push {r4-r11, lr}\n"
"    ldmia r2, {r4, r5, r6}\n"     /* obj, bg0hr, bg1hr */
"    ldr  r2, [sp, #36]\n"        /* main_back */
"    ldr  r3, [sp, #40]\n"        /* sub_back */
"    mov  r8, #256\n"
".Lmh_loop:\n"
"    mov  r9, r2\n"               /* main = main_back */
"    mov  r10, r3\n"              /* sub = sub_back */
"    cmp  r4, #0\n"
"    beq  .Lmh_bg0\n"
"    ldr  r11, [r4], #4\n"
"    lsl  lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11\n"
"    lsl  lr, r11, #16; cmp lr, r10, lsl #16; movhi r10, r11\n"
".Lmh_bg0:\n"
"    cmp  r5, #0\n"
"    beq  .Lmh_bg1\n"
"    ldr  r7, [r5, #0]\n"         /* sub pixel (even) */
"    ldr  r11, [r5, #4]\n"        /* main pixel (odd) */
"    add  r5, r5, #8\n"
"    lsl  lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11\n"
"    lsl  lr, r7, #16; cmp lr, r10, lsl #16; movhi r10, r7\n"
".Lmh_bg1:\n"
"    cmp  r6, #0\n"
"    beq  .Lmh_store\n"
"    ldr  r7, [r6, #0]\n"         /* sub pixel (even) */
"    ldr  r11, [r6, #4]\n"        /* main pixel (odd) */
"    add  r6, r6, #8\n"
"    lsl  lr, r11, #24; cmp lr, r9, lsl #24; movhi r9, r11\n"
"    lsl  lr, r7, #16; cmp lr, r10, lsl #16; movhi r10, r7\n"
".Lmh_store:\n"
"    str  r9, [r0], #4\n"
"    str  r10, [r1], #4\n"
"    subs r8, r8, #1\n"
"    bne  .Lmh_loop\n"
"    pop  {r4-r11, pc}\n"
".size bb_snes_mix_hires_arm, .-bb_snes_mix_hires_arm\n"

".align 5\n"
/* void bb_snes_mix_nocm_rgb565_arm(uint16 *dst, const uint32 *main_buf, const uint32 *lut) */
".global bb_snes_mix_nocm_rgb565_arm\n"
".type bb_snes_mix_nocm_rgb565_arm, %function\n"
"bb_snes_mix_nocm_rgb565_arm:\n"
"    push {r4-r7}\n"
"    add  r3, r2, #1024\n"
"    mov  r12, #128\n"
"1:\n"
"    ldr  r4, [r1], #4\n"
"    uxtb r5, r4, ror #16\n"
"    lsr  r6, r4, #24\n"
"    and  r6, r6, #0x7F\n"
"    ldr  r5, [r2, r5, lsl #2]\n"
"    ldr  r6, [r3, r6, lsl #2]\n"
"    orr  r7, r5, r6\n"
"    ldr  r4, [r1], #4\n"
"    uxtb r5, r4, ror #16\n"
"    lsr  r6, r4, #24\n"
"    and  r6, r6, #0x7F\n"
"    ldr  r5, [r2, r5, lsl #2]\n"
"    ldr  r6, [r3, r6, lsl #2]\n"
"    orr  r5, r5, r6\n"
"    orr  r7, r7, r5, lsl #16\n"
"    str  r7, [r0], #4\n"
"    subs r12, r12, #1\n"
"    bne  1b\n"
"    pop  {r4-r7}\n"
"    bx   lr\n"
".size bb_snes_mix_nocm_rgb565_arm, .-bb_snes_mix_nocm_rgb565_arm\n"

".align 5\n"
/* void bb_snes_mix_hires_nocm_rgb565_arm(uint16 *dst, const uint32 *main_buf, const uint32 *sub_buf, const uint32 *lut) */
".global bb_snes_mix_hires_nocm_rgb565_arm\n"
".type bb_snes_mix_hires_nocm_rgb565_arm, %function\n"
"bb_snes_mix_hires_nocm_rgb565_arm:\n"
"    push {r4-r9, lr}\n"
"    add  r12, r3, #1024\n"
"    mov  lr, #256\n"
"1:\n"
"    ldr  r4, [r1], #4\n"    /* main */
"    ldr  r5, [r2], #4\n"    /* sub */
"    tst  r4, #2\n"
"    lsrne r6, r5, #16\n"
"    moveq r6, #0\n"
"    uxtb r7, r6\n"
"    lsr  r8, r6, #8\n"
"    and  r8, r8, #0x7F\n"
"    ldr  r7, [r3, r7, lsl #2]\n"
"    ldr  r8, [r12, r8, lsl #2]\n"
"    orr  r9, r7, r8\n"
"    uxtb r7, r4, ror #16\n"
"    lsr  r8, r4, #24\n"
"    and  r8, r8, #0x7F\n"
"    ldr  r7, [r3, r7, lsl #2]\n"
"    ldr  r8, [r12, r8, lsl #2]\n"
"    orr  r7, r7, r8\n"
"    orr  r9, r9, r7, lsl #16\n"
"    str  r9, [r0], #4\n"
"    subs lr, lr, #1\n"
"    bne  1b\n"
"    pop  {r4-r9, pc}\n"
".size bb_snes_mix_hires_nocm_rgb565_arm, .-bb_snes_mix_hires_nocm_rgb565_arm\n"

".align 5\n"
/* void bb_snes_mix_cm_rgb565_arm(uint16 *dst, const uint32 *main_buf, const uint32 *sub_buf, const uint32 *lut, unsigned cmath_mode) */
".global bb_snes_mix_cm_rgb565_arm\n"
".type bb_snes_mix_cm_rgb565_arm, %function\n"
"bb_snes_mix_cm_rgb565_arm:\n"
"    push {r4-r11, lr}\n"
"    ldr  r12, [sp, #36]\n"   /* cmath_mode: bit0=half, bit1=sub */
"    ldr  r10, =0x0421\n"
"    ldr  r11, =0x8420\n"
"    mov  lr, #256\n"
"    tst  r12, #2\n"
"    bne  .Lcm_sub_enter\n"
"    tst  r12, #1\n"
"    add  r12, r3, #1024\n"
"    bne  .Lcm_add_half_loop\n"
".Lcm_add_full_loop:\n"
"    ldr  r4, [r1], #4\n"
"    ldr  r5, [r2], #4\n"
"    lsr  r6, r4, #16\n"
"    tst  r4, #1\n"
"    beq  1f\n"
"    lsr  r7, r5, #16\n"
"    add  r8, r6, r7\n"
"    eor  r9, r6, r7\n"
"    and  r9, r9, r10\n"
"    sub  r9, r8, r9\n"
"    and  r9, r9, r11\n"
"    sub  r6, r8, r9\n"
"    sub  r9, r9, r9, lsr #5\n"
"    orr  r6, r6, r9\n"
"1:\n"
"    uxtb r7, r6\n"
"    lsr  r8, r6, #8\n"
"    and  r8, r8, #0x7F\n"
"    ldr  r7, [r3, r7, lsl #2]\n"
"    ldr  r8, [r12, r8, lsl #2]\n"
"    orr  r7, r7, r8\n"
"    strh r7, [r0], #2\n"
"    subs lr, lr, #1\n"
"    bne  .Lcm_add_full_loop\n"
"    pop  {r4-r11, pc}\n"
".Lcm_add_half_loop:\n"
"    ldr  r4, [r1], #4\n"
"    ldr  r5, [r2], #4\n"
"    lsr  r6, r4, #16\n"
"    tst  r4, #1\n"
"    beq  3f\n"
"    lsr  r7, r5, #16\n"
"    and  r8, r4, r5\n"
"    tst  r8, #2\n"
"    beq  2f\n"
"    eor  r8, r6, r7\n"
"    and  r8, r8, r10\n"
"    add  r6, r6, r7\n"
"    sub  r6, r6, r8\n"
"    lsr  r6, r6, #1\n"
"    b    3f\n"
"2:\n"
"    add  r8, r6, r7\n"
"    eor  r9, r6, r7\n"
"    and  r9, r9, r10\n"
"    sub  r9, r8, r9\n"
"    and  r9, r9, r11\n"
"    sub  r6, r8, r9\n"
"    sub  r9, r9, r9, lsr #5\n"
"    orr  r6, r6, r9\n"
"3:\n"
"    uxtb r7, r6\n"
"    lsr  r8, r6, #8\n"
"    and  r8, r8, #0x7F\n"
"    ldr  r7, [r3, r7, lsl #2]\n"
"    ldr  r8, [r12, r8, lsl #2]\n"
"    orr  r7, r7, r8\n"
"    strh r7, [r0], #2\n"
"    subs lr, lr, #1\n"
"    bne  .Lcm_add_half_loop\n"
"    pop  {r4-r11, pc}\n"
".Lcm_sub_enter:\n"
"    tst  r12, #1\n"
"    add  r12, r3, #1024\n"
"    bne  .Lcm_sub_half_loop\n"
".Lcm_sub_full_loop:\n"
"    ldr  r4, [r1], #4\n"
"    ldr  r5, [r2], #4\n"
"    lsr  r6, r4, #16\n"
"    tst  r4, #1\n"
"    beq  4f\n"
"    lsr  r7, r5, #16\n"
"    sub  r8, r6, r7\n"
"    add  r8, r8, r11\n"
"    eor  r9, r6, r7\n"
"    and  r9, r9, r11\n"
"    sub  r9, r8, r9\n"
"    and  r9, r9, r11\n"
"    sub  r6, r8, r9\n"
"    sub  r9, r9, r9, lsr #5\n"
"    and  r6, r6, r9\n"
"4:\n"
"    uxtb r7, r6\n"
"    lsr  r8, r6, #8\n"
"    and  r8, r8, #0x7F\n"
"    ldr  r7, [r3, r7, lsl #2]\n"
"    ldr  r8, [r12, r8, lsl #2]\n"
"    orr  r7, r7, r8\n"
"    strh r7, [r0], #2\n"
"    subs lr, lr, #1\n"
"    bne  .Lcm_sub_full_loop\n"
"    pop  {r4-r11, pc}\n"
".Lcm_sub_half_loop:\n"
"    ldr  r4, [r1], #4\n"
"    ldr  r5, [r2], #4\n"
"    lsr  r6, r4, #16\n"
"    tst  r4, #1\n"
"    beq  5f\n"
"    lsr  r7, r5, #16\n"
"    sub  r8, r6, r7\n"
"    add  r8, r8, r11\n"
"    eor  r9, r6, r7\n"
"    and  r9, r9, r11\n"
"    sub  r9, r8, r9\n"
"    and  r9, r9, r11\n"
"    sub  r6, r8, r9\n"
"    sub  r9, r9, r9, lsr #5\n"
"    and  r6, r6, r9\n"
"    and  r8, r4, r5\n"
"    tst  r8, #2\n"
"    bicne r6, r6, r10\n"
"    lsrne r6, r6, #1\n"
"5:\n"
"    uxtb r7, r6\n"
"    lsr  r8, r6, #8\n"
"    and  r8, r8, #0x7F\n"
"    ldr  r7, [r3, r7, lsl #2]\n"
"    ldr  r8, [r12, r8, lsl #2]\n"
"    orr  r7, r7, r8\n"
"    strh r7, [r0], #2\n"
"    subs lr, lr, #1\n"
"    bne  .Lcm_sub_half_loop\n"
"    pop  {r4-r11, pc}\n"
".size bb_snes_mix_cm_rgb565_arm, .-bb_snes_mix_cm_rgb565_arm\n"
".ltorg\n"
);

#endif
