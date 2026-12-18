/* Immediate DMA range invalidation test cartridge (ARM7TDMI).
 * Frame 0: warm up IWRAM and EWRAM blocks without triggering DMA SMC.
 * Frame 1: exercise DMA32 inc (IWRAM), DMA16 dec (IWRAM), DMA32 fixed (IWRAM),
 *          DMA16 inc (EWRAM), and caller-self-overwriting DMA32 (IWRAM), plus
 *          verify an unrelated IWRAM block survives without a full RAM flush.
 * Frame 2: exercise mirror-wrapping DMA32 across 0x03007ffc -> 0x03000000,
 *          which must fall back to a full RAM flush. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b boot
    .space 0xa8
    .ascii "BBDR"
    .space 16

boot:
    ldr sp, =0x03007f00

    /* Copy initial blocks into IWRAM and EWRAM. */
    ldr r0, =0x03000000
    ldr r1, =tpl_wrap_init
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    ldr r0, =0x03000100
    ldr r1, =tpl_survivor
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    ldr r0, =0x03000300
    ldr r1, =tpl_target_init
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    ldr r0, =0x02000300
    ldr r1, =tpl_ewram_init
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    ldr r0, =0x03000400
    ldr r1, =tpl_self_dma
    ldr r2, =tpl_self_dma_end
1:
    ldr r3, [r1], #4
    str r3, [r0], #4
    cmp r1, r2
    blo 1b

    /* Edge-span blocks:
     * - 0x03000500 (3 words): inc high-edge (r2) and last-word-only patch.
     * - 0x03000600 (1-word branch): dec low-edge (r1) over single word.
     * - 0x03000700 (1-word branch): fixed-dest (r3) over single word.
     * - 0x02000500 & 0x03000800: two-bank chained DMA (r4) in Frame 2. */
    ldr r0, =0x03000500
    ldr r1, =tpl_inc_edge_init
    ldmia r1, {r2, r3, r12}
    stmia r0, {r2, r3, r12}
    ldr r0, =0x03000540
    ldr r1, =tpl_inc_tail_plus8
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    ldr r0, =0x030005fc
    mov r2, #0
    str r2, [r0]
    str r2, [r0, #8]
    str r2, [r0, #12]
    ldr r0, =0x03000600
    ldr r1, =tpl_branch_to_40
    ldr r2, [r1]
    str r2, [r0]
    ldr r0, =0x03000640
    ldr r1, =tpl_dec_tail_a
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}
    ldr r0, =0x03000650
    ldr r1, =tpl_dec_tail_b
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    ldr r0, =0x030006fc
    mov r2, #0
    str r2, [r0]
    str r2, [r0, #8]
    ldr r0, =0x03000700
    ldr r1, =tpl_branch_to_40
    ldr r2, [r1]
    str r2, [r0]
    ldr r0, =0x03000740
    ldr r1, =tpl_fix_tail_a
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}
    ldr r0, =0x03000750
    ldr r1, =tpl_fix_tail_b
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    ldr r0, =0x02000500
    ldr r1, =tpl_multi_ew_init
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    ldr r0, =0x03000800
    ldr r1, =tpl_multi_iw_init
    ldmia r1, {r2, r3}
    stmia r0, {r2, r3}

    /* Frame 0 warmup: translate and tag every RAM block. */
    ldr r2, =0x03000000
    mov lr, pc
    bx r2
    ldr r2, =0x03000100
    mov lr, pc
    bx r2
    ldr r2, =0x03000300
    mov lr, pc
    bx r2
    ldr r2, =0x02000300
    mov lr, pc
    bx r2
    mov r0, #0
    ldr r2, =0x03000400
    mov lr, pc
    bx r2
    ldr r2, =0x03000500
    mov lr, pc
    bx r2
    ldr r2, =0x03000600
    mov lr, pc
    bx r2
    ldr r2, =0x03000700
    mov lr, pc
    bx r2
    ldr r2, =0x02000500
    mov lr, pc
    bx r2
    ldr r2, =0x03000800
    mov lr, pc
    bx r2

    bl wait_vblank

    /* Frame 1: five non-wrapping DMA SMC cases (must not full-flush RAM). */
    ldr r4, =0x06000000
    ldr r5, =0x040000d4

    /* Case 0: DMA32 incrementing to IWRAM 0x03000300 -> 21. */
    ldr r0, =tpl_dma32_inc
    str r0, [r5, #0]
    ldr r0, =0x03000300
    str r0, [r5, #4]
    ldr r0, =0x84000002
    str r0, [r5, #8]
    ldr r2, =0x03000300
    mov lr, pc
    bx r2
    strh r0, [r4, #0]

    /* Case 1: DMA16 decrementing to IWRAM 0x03000306..0x03000300 -> 32. */
    ldr r0, =tpl_dma16_dec
    str r0, [r5, #0]
    ldr r0, =0x03000306
    str r0, [r5, #4]
    ldr r0, =0x80200004
    str r0, [r5, #8]
    ldr r2, =0x03000300
    mov lr, pc
    bx r2
    strh r0, [r4, #2]

    /* Case 2: DMA32 fixed to IWRAM 0x03000300 (1 word) -> 43. */
    ldr r0, =tpl_dma32_fixed
    str r0, [r5, #0]
    ldr r0, =0x03000300
    str r0, [r5, #4]
    ldr r0, =0x84400001
    str r0, [r5, #8]
    ldr r2, =0x03000300
    mov lr, pc
    bx r2
    strh r0, [r4, #4]

    /* Case 3: DMA16 incrementing to EWRAM 0x02000300 -> 54. */
    ldr r0, =tpl_ewram_new
    str r0, [r5, #0]
    ldr r0, =0x02000300
    str r0, [r5, #4]
    ldr r0, =0x80000004
    str r0, [r5, #8]
    ldr r2, =0x02000300
    mov lr, pc
    bx r2
    strh r0, [r4, #6]

    /* Case 4: Caller-self-overwriting DMA32 in IWRAM 0x03000400 -> 65. */
    ldr r0, =tpl_self_new
    ldr r1, =0x03000400
    add r1, r1, #(tpl_self_slot - tpl_self_dma)
    ldr r2, =0x03000400
    mov lr, pc
    bx r2
    strh r0, [r4, #8]

    /* Unrelated survivor block in IWRAM 0x03000100 -> 111. */
    ldr r2, =0x03000100
    mov lr, pc
    bx r2
    strh r0, [r4, #10]

    /* Case 6 (r2 high edge): 3-word inc DMA32 to 0x030004f8..0x03000500 so ONLY
     * its final written word hits block [0x500, 0x50c) -> 82. */
    ldr r0, =tpl_inc_edge_hi
    str r0, [r5, #0]
    ldr r0, =0x030004f8
    str r0, [r5, #4]
    ldr r0, =0x84000003
    str r0, [r5, #8]
    ldr r2, =0x03000500
    mov lr, pc
    bx r2
    strh r0, [r4, #14]

    /* Case 7 (last word of block): 1-word inc DMA32 to 0x03000508 -> 90. */
    ldr r0, =tpl_branch_to_40_from_08
    str r0, [r5, #0]
    ldr r0, =0x03000508
    str r0, [r5, #4]
    ldr r0, =0x84000001
    str r0, [r5, #8]
    ldr r2, =0x03000500
    mov lr, pc
    bx r2
    strh r0, [r4, #16]

    /* Case 8 (r1 dec low edge): 3-word dec DMA32 from 0x03000608..0x03000600 so ONLY
     * its lowest written word hits the 1-word block [0x600, 0x604) -> 94. */
    ldr r0, =tpl_dec_edge_lo
    str r0, [r5, #0]
    ldr r0, =0x03000608
    str r0, [r5, #4]
    ldr r0, =0x84200003
    str r0, [r5, #8]
    ldr r2, =0x03000600
    mov lr, pc
    bx r2
    strh r0, [r4, #18]

    /* Case 9 (r3 fixed-dest shift): 1-word fixed DMA32 to 1-word block [0x700, 0x704) -> 105. */
    ldr r0, =tpl_branch_to_50
    str r0, [r5, #0]
    ldr r0, =0x03000700
    str r0, [r5, #4]
    ldr r0, =0x84400001
    str r0, [r5, #8]
    ldr r2, =0x03000700
    mov lr, pc
    bx r2
    strh r0, [r4, #20]

    bl wait_vblank

    /* Frame 2: Case 5 — mirror-wrapping DMA32 across 0x03007ffc -> 0x03000000 -> 77. */
    ldr r0, =tpl_wrap_new
    str r0, [r5, #0]
    ldr r0, =0x03007ffc
    str r0, [r5, #4]
    ldr r0, =0x84000002
    str r0, [r5, #8]
    ldr r2, =0x03000000
    mov lr, pc
    bx r2
    strh r0, [r4, #12]

    /* Frame 2: Cases 10 & 11 (r4 two banks before one flush) — re-warm both RAM
     * blocks after Case 5's full flush, then DMA3 writes DMA1+DMA2 control blocks
     * at 0x040000bc, triggering DMA1->EWRAM and DMA2->IWRAM in one epilogue so
     * smc_dma_flush must fall back to a full RAM flush -> 121, 132. */
    ldr r2, =0x02000500
    mov lr, pc
    bx r2
    ldr r2, =0x03000800
    mov lr, pc
    bx r2
    ldr r0, =tpl_multi_bank_io
    str r0, [r5, #0]
    ldr r0, =0x040000bc
    str r0, [r5, #4]
    ldr r0, =0x84000006
    str r0, [r5, #8]
    ldr r2, =0x02000500
    mov lr, pc
    bx r2
    strh r0, [r4, #22]
    ldr r2, =0x03000800
    mov lr, pc
    bx r2
    strh r0, [r4, #24]

done:
    bl wait_vblank
    b done

wait_vblank:
    ldr r12, =0x04000006
1:
    ldrh r0, [r12]
    cmp r0, #160
    bne 1b
2:
    ldrh r0, [r12]
    cmp r0, #0
    bne 2b
    bx lr

.ltorg
.align 2
tpl_wrap_init:
    mov r0, #10
    bx lr

tpl_wrap_new:
    nop
    mov r0, #77

tpl_survivor:
    mov r0, #111
    bx lr

tpl_target_init:
    mov r0, #1
    bx lr

tpl_dma32_inc:
    mov r0, #21
    bx lr

tpl_dma16_dec:
    /* Written in reverse halfword order to 0x03000306, 04, 02, 00:
     * produces 0xe3a00020 (mov r0, #32) at +0 and 0xe12fff1e (bx lr) at +4. */
    .hword 0xe12f, 0xff1e, 0xe3a0, 0x0020

tpl_dma32_fixed:
    mov r0, #43

tpl_ewram_init:
    mov r0, #2
    bx lr

tpl_ewram_new:
    mov r0, #54
    bx lr

tpl_self_new:
    mov r0, #65

.align 2
tpl_self_dma:
    cmp r0, #0
    beq tpl_self_slot
    ldr r3, =0x040000d4
    str r0, [r3, #0]
    str r1, [r3, #4]
    ldr r2, =0x84000001
    str r2, [r3, #8]
tpl_self_slot:
    mov r0, #9
    bx lr
.ltorg
tpl_self_dma_end:

.align 2
tpl_inc_edge_init:
    mov r0, #80
    add r0, r0, #1
    bx lr

tpl_inc_tail_plus8:
    add r0, r0, #8
    bx lr

tpl_inc_edge_hi:
    .word 0, 0
    mov r0, #81

tpl_branch_to_40_from_08:
    /* b +0x38 from 0x03000508 -> 0x03000540: (0x38 - 8) / 4 = 12 = 0x0c */
    .word 0xea00000c

tpl_branch_to_40:
    /* b +0x40 from base -> base+0x40: (0x40 - 8) / 4 = 14 = 0x0e */
    .word 0xea00000e

tpl_branch_to_50:
    /* b +0x50 from base -> base+0x50: (0x50 - 8) / 4 = 18 = 0x12 */
    .word 0xea000012

tpl_dec_edge_lo:
    /* Written to 0x03000608, 0x03000604, 0x03000600 in order. */
    .word 0, 0, 0xea000012

tpl_dec_tail_a:
    mov r0, #90
    bx lr

tpl_dec_tail_b:
    mov r0, #94
    bx lr

tpl_fix_tail_a:
    mov r0, #100
    bx lr

tpl_fix_tail_b:
    mov r0, #105
    bx lr

tpl_multi_ew_init:
    mov r0, #120
    bx lr

tpl_multi_ew_new:
    mov r0, #121
    bx lr

tpl_multi_iw_init:
    mov r0, #130
    bx lr

tpl_multi_iw_new:
    mov r0, #132
    bx lr

tpl_multi_bank_io:
    /* DMA1: tpl_multi_ew_new -> 0x02000500 (2 words, immediate 32-bit) */
    .word tpl_multi_ew_new, 0x02000500, 0x84000002
    /* DMA2: tpl_multi_iw_new -> 0x03000800 (2 words, immediate 32-bit) */
    .word tpl_multi_iw_new, 0x03000800, 0x84000002
