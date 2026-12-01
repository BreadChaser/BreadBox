/* Self-modifying code cases for RAM range invalidation. Each case writes its
 * 16-bit results into Mode 3 VRAM; the host suite compares them with mGBA. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b boot
    .space 0xa8
    .ascii "BBRV"
    .space 16

boot:
    /* Set Mode 3 (BG2 16-bit bitmap) so VRAM writes are directly readable. */
    ldr r0, =0x04000000
    ldr r1, =0x0403
    strh r1, [r0]

    /* Clear first 64 bytes of VRAM to 0. */
    mov r0, #0x06000000
    mov r1, #0
    mov r2, #16
1:  str r1, [r0], #4
    subs r2, r2, #1
    bne 1b

    /* Copy initial routines into IWRAM and EWRAM. */
    bl install_routines

    /* Frame 0: warm up all routines once so every block & direct caller is cached. */
    bl call_all_routines

    /* Wait for VBlank (end of frame 0). */
    bl wait_vblank

    /* Frame 1: run all self-contained SMC tests (Cases 0..9). */
    bl test_case0_off_by_one_strb
    bl test_case1_unaligned_strh_str
    bl test_case2_straddle_thumb
    bl test_case3_ewram_mirrors_and_chain
    bl test_case4_self_modify
    bl test_case5_iwram_end_and_wrap
    bl test_case6_immediate_dma
    bl test_case7_hblank_vblank_dma
    bl test_case8_bios_copy_decompress
    bl test_case9_stm_nonfinal_dma

    /* Main loop for Cases 10 (savestate/rewind) & 11 (cheats). */
main_loop:
    /* Check KEYINPUT bit 0 (A button = active low) for Case 10 patch trigger. */
    ldr r0, =0x04000130
    ldrh r1, [r0]
    tst r1, #1
    bne 1f
    ldr r2, =0x03000900
    ldr r3, =0xe3a00065     /* mov r0, #101 */
    str r3, [r2]
1:
    /* Call Case 10 routine (0x03000900) -> VRAM[20] */
    ldr r2, =0x03000900
    mov lr, pc
    bx r2
    ldr r3, =0x06000028
    strh r0, [r3]

    /* Call Case 11 routine (0x03000a00) -> VRAM[21] */
    ldr r2, =0x03000a00
    mov lr, pc
    bx r2
    ldr r3, =0x0600002a
    strh r0, [r3]

    bl wait_vblank
    b main_loop

wait_vblank:
    ldr r0, =0x04000006     /* VCOUNT */
1:  ldrh r1, [r0]
    cmp r1, #160
    blo 1b
2:  ldrh r1, [r0]
    cmp r1, #160
    bhs 2b
    bx lr

copy_words:
    /* r0=dst, r1=src, r2=word_count */
1:  ldr r3, [r1], #4
    str r3, [r0], #4
    subs r2, r2, #1
    bne 1b
    bx lr

install_routines:
    push {r4, lr}
    /* Case 0: Block A (0x03000200..0x207) and adjacent Block B (0x03000208..0x20f),
     * plus direct ARM callers at 0x03000180 -> A and 0x03000184 -> B. */
    ldr r0, =0x03000200
    ldr r1, =tpl_case0_a
    mov r2, #4
    bl copy_words

    ldr r0, =0x03000180
    ldr r1, =tpl_case0_callers
    mov r2, #2
    bl copy_words

    /* Case 1: 0x03000300 */
    ldr r0, =0x03000300
    ldr r1, =tpl_case1
    mov r2, #2
    bl copy_words

    /* Case 2: Thumb blocks T1 (0x03000400..0x405) and T2 (0x03000406..0x409) */
    ldr r0, =0x03000400
    ldr r1, =tpl_case2_thumb
    mov r2, #3
    bl copy_words

    /* Case 3: EWRAM ARM (0x02000200), EWRAM Thumb (0x02000300), EWRAM caller (0x02000100) */
    ldr r0, =0x02000200
    ldr r1, =tpl_case3_arm
    mov r2, #2
    bl copy_words

    ldr r0, =0x02000300
    ldr r1, =tpl_case3_thumb
    mov r2, #2
    bl copy_words

    ldr r0, =0x02000100
    ldr r1, =tpl_case3_caller
    mov r2, #1
    bl copy_words

    /* Case 4a (0x03000500), 4b (0x03000540), 4c (0x03000580) */
    ldr r0, =0x03000500
    ldr r1, =tpl_case4a
    mov r2, #8
    bl copy_words

    ldr r0, =0x03000540
    ldr r1, =tpl_case4b
    mov r2, #12
    bl copy_words

    ldr r0, =0x03000580
    ldr r1, =tpl_case4c
    mov r2, #10
    bl copy_words

    /* Case 5: IWRAM end (0x03007FF8) and wrap dst (0x03000000) */
    ldr r0, =0x03007ff8
    ldr r1, =tpl_case5_end
    mov r2, #2
    bl copy_words

    ldr r0, =0x03000000
    ldr r1, =tpl_case5_wrap_dst
    mov r2, #2
    bl copy_words

    /* Case 6: DMA immediate targets 0x03000600 and 0x02000600 */
    ldr r0, =0x03000600
    ldr r1, =tpl_case6_iwram
    mov r2, #2
    bl copy_words

    ldr r0, =0x02000600
    ldr r1, =tpl_case6_ewram
    mov r2, #2
    bl copy_words

    /* Case 7: HBlank/VBlank DMA targets 0x03000640 and 0x02000640, plus IWRAM spinner at 0x03000680 */
    ldr r0, =0x03000640
    ldr r1, =tpl_case7_iwram
    mov r2, #2
    bl copy_words

    ldr r0, =0x02000640
    ldr r1, =tpl_case7_ewram
    mov r2, #2
    bl copy_words

    ldr r0, =0x03000680
    ldr r1, =tpl_case7_wait
    mov r2, #6
    bl copy_words

    /* Case 8: BIOS targets 0x03000700 (CpuSet), 0x03000740 (CpuFastSet), 0x03000780 (LZ77) */
    ldr r0, =0x03000700
    ldr r1, =tpl_case8_init
    mov r2, #2
    bl copy_words

    ldr r0, =0x03000740
    ldr r1, =tpl_case8_init
    mov r2, #8
    bl copy_words

    ldr r0, =0x03000780
    ldr r1, =tpl_case8_init
    mov r2, #2
    bl copy_words

    /* Case 9: STM non-final DMA target 0x03000800 */
    ldr r0, =0x03000800
    ldr r1, =tpl_case9_init
    mov r2, #2
    bl copy_words

    /* Case 10 (savestate): 0x03000900, Case 11 (cheats): 0x03000a00 */
    ldr r0, =0x03000900
    ldr r1, =tpl_case10_init
    mov r2, #2
    bl copy_words

    ldr r0, =0x03000a00
    ldr r1, =tpl_case11_init
    mov r2, #2
    bl copy_words

    pop {r4, pc}

call_all_routines:
    push {r4, lr}
    ldr r2, =0x03000180
    mov lr, pc
    bx r2
    ldr r2, =0x03000184
    mov lr, pc
    bx r2
    ldr r2, =0x03000300
    mov lr, pc
    bx r2
    ldr r2, =0x03000401
    mov lr, pc
    bx r2
    ldr r2, =0x03000407
    mov lr, pc
    bx r2
    ldr r2, =0x02000100
    mov lr, pc
    bx r2
    ldr r2, =0x02000301
    mov lr, pc
    bx r2
    ldr r2, =0x03007ff8
    mov lr, pc
    bx r2
    ldr r2, =0x03000600
    mov lr, pc
    bx r2
    ldr r2, =0x02000600
    mov lr, pc
    bx r2
    ldr r2, =0x03000640
    mov lr, pc
    bx r2
    ldr r2, =0x02000640
    mov lr, pc
    bx r2
    ldr r2, =0x03000700
    mov lr, pc
    bx r2
    ldr r2, =0x03000740
    mov lr, pc
    bx r2
    ldr r2, =0x03000780
    mov lr, pc
    bx r2
    ldr r2, =0x03000800
    mov lr, pc
    bx r2
    ldr r2, =0x03000900
    mov lr, pc
    bx r2
    ldr r2, =0x03000a00
    mov lr, pc
    bx r2
    pop {r4, pc}

/* Case 0: Off-by-one STRB to byte 0 of A, first byte of B, and last byte (byte 7) of A. */
test_case0_off_by_one_strb:
    push {r4, r5, lr}
    ldr r2, =0x03000200
    mov r3, #11
    strb r3, [r2]
    ldr r2, =0x03000180
    mov lr, pc
    bx r2
    mov r4, r0              /* expect 11 */

    ldr r2, =0x03000208
    mov r3, #22
    strb r3, [r2]
    ldr r2, =0x03000184
    mov lr, pc
    bx r2
    add r4, r4, r0, lsl #6  /* expect 11 + (22 << 6) = 0x058b */

    /* Patch VERY LAST byte of A (0x03000207): 0xe1 -> 0x01 (bx lr -> bxeq lr). */
    ldr r2, =0x03000207
    mov r3, #0x01
    strb r3, [r2]
    mov r0, #0
    cmp r0, #1              /* Z = 0 -> bxeq lr NOT taken -> falls through to B (returns 22) */
    ldr r2, =0x03000180
    mov lr, pc
    bx r2
    ldr r3, =0x06000000
    strh r4, [r3, #0]       /* VRAM[0] = 0x058b */
    strh r0, [r3, #2]       /* VRAM[1] = 22 */
    pop {r4, r5, pc}

/* Case 1: Unaligned STRH (addr|1) and unaligned STR (addr|3). */
test_case1_unaligned_strh_str:
    push {r4, lr}
    ldr r2, =0x03000301
    mov r3, #19
    strh r3, [r2]
    ldr r2, =0x03000300
    mov lr, pc
    bx r2
    mov r4, r0              /* expect 19 */

    ldr r2, =0x03000303
    ldr r3, =0xe3a0001d     /* mov r0, #29 */
    str r3, [r2]
    ldr r2, =0x03000300
    mov lr, pc
    bx r2
    ldr r3, =0x06000004
    strh r4, [r3, #0]       /* VRAM[2] = 19 */
    strh r0, [r3, #2]       /* VRAM[3] = 29 */
    pop {r4, pc}

/* Case 2: 32-bit STR straddling Thumb block boundary [0x400..0x406) and [0x406..0x40a). */
test_case2_straddle_thumb:
    push {r4, r5, lr}
    ldr r2, =0x03000404
    ldr r3, =0x20164770     /* low: bx lr (unchanged); high: movs r0, #22 */
    str r3, [r2]
    ldr r2, =0x03000401
    mov lr, pc
    bx r2
    mov r4, r0              /* expect 5 */
    ldr r2, =0x03000407
    mov lr, pc
    bx r2
    mov r5, r0              /* expect 22 */

    ldr r2, =0x03000404
    ldr r3, =0x2021300a     /* low: adds r0, #10; high: movs r0, #33 */
    str r3, [r2]
    ldr r2, =0x03000401
    mov lr, pc
    bx r2
    ldr r3, =0x06000008
    strh r4, [r3, #0]       /* VRAM[4] = 5 */
    strh r5, [r3, #2]       /* VRAM[5] = 22 */
    strh r0, [r3, #4]       /* VRAM[6] = 33 */
    pop {r4, r5, pc}

/* Case 3: EWRAM ARM & Thumb via mirrors + 3x chained re-invalidation through direct caller. */
test_case3_ewram_mirrors_and_chain:
    push {r4, r5, lr}
    ldr r2, =0x02040200
    mov r3, #31
    strb r3, [r2]
    ldr r2, =0x02000100
    mov lr, pc
    bx r2
    mov r4, r0

    ldr r2, =0x02080200
    mov r3, #32
    strb r3, [r2]
    ldr r2, =0x02000100
    mov lr, pc
    bx r2
    add r4, r4, r0

    ldr r2, =0x020c0200
    mov r3, #33
    strb r3, [r2]
    ldr r2, =0x02000100
    mov lr, pc
    bx r2
    add r4, r4, r0          /* 31+32+33 = 96 */

    ldr r2, =0x02080300
    ldr r3, =0x4770202a     /* movs r0, #42; bx lr */
    str r3, [r2]
    ldr r2, =0x02000301
    mov lr, pc
    bx r2
    ldr r3, =0x0600000e
    strh r4, [r3, #0]       /* VRAM[7] = 96 */
    strh r0, [r3, #2]       /* VRAM[8] = 42 */
    pop {r4, r5, pc}

/* Case 4: Self-modifying blocks (STR, STMIA with trailing untagged word, Thumb PUSH {r0, lr}). */
test_case4_self_modify:
    push {r4, r5, lr}
    ldr r2, =0x03000500
    mov lr, pc
    bx r2
    mov r4, r0              /* expect 41 */

    ldr r2, =0x03000540
    mov lr, pc
    bx r2
    mov r5, r0              /* expect 42 */

    ldr r2, =0x03000581
    mov lr, pc
    bx r2                   /* expect 43 */

    ldr r3, =0x06000012
    strh r4, [r3, #0]       /* VRAM[9]  = 41 */
    strh r5, [r3, #2]       /* VRAM[10] = 42 */
    strh r0, [r3, #4]       /* VRAM[11] = 43 */
    pop {r4, r5, pc}

/* Case 5: IWRAM end (0x03007FF8) mirror patch + wrap across 0x03007FFC -> 0x03008000. */
test_case5_iwram_end_and_wrap:
    push {r4, lr}
    ldr r2, =0x0300fff8
    mov r3, #56
    strb r3, [r2]
    ldr r2, =0x03007ff8
    mov lr, pc
    bx r2
    mov r4, r0              /* expect 56 */

    ldr r2, =0x03007ffc
    ldr r3, =0xe1a00000     /* nop */
    str r3, [r2]
    ldr r2, =0x03007ffc
    mov lr, pc
    bx r2                   /* warm up wrapped block -> 57 */

    ldr r2, =0x03000000
    mov r3, #58
    strb r3, [r2]
    ldr r2, =0x03007ffc
    mov lr, pc
    bx r2                   /* expect 58 */

    ldr r3, =0x06000018
    strh r4, [r3, #0]       /* VRAM[12] = 56 */
    strh r0, [r3, #2]       /* VRAM[13] = 58 */
    pop {r4, pc}

/* Case 6: Immediate DMA3 overwriting tagged IWRAM (32-bit) and EWRAM (16-bit). */
test_case6_immediate_dma:
    push {r4, lr}
    /* Re-warm both targets right before DMA so they are live in cache. */
    ldr r2, =0x03000600
    mov lr, pc
    bx r2
    ldr r2, =0x02000600
    mov lr, pc
    bx r2
    ldr r3, =0x040000d4
    ldr r0, =tpl_case6_iwram_new
    str r0, [r3, #0]
    ldr r0, =0x03000600
    str r0, [r3, #4]
    ldr r0, =0x84000002
    str r0, [r3, #8]
    ldr r2, =0x03000600
    mov lr, pc
    bx r2
    mov r4, r0              /* expect 62 */

    /* Re-warm EWRAM target after first DMA flushed RAM */
    ldr r2, =0x02000600
    mov lr, pc
    bx r2
    ldr r0, =tpl_case6_ewram_new
    str r0, [r3, #0]
    ldr r0, =0x02000600
    str r0, [r3, #4]
    ldr r0, =0x80000004
    str r0, [r3, #8]
    ldr r2, =0x02000600
    mov lr, pc
    bx r2                   /* expect 63 */

    ldr r3, =0x0600001c
    strh r4, [r3, #0]       /* VRAM[14] = 62 */
    strh r0, [r3, #2]       /* VRAM[15] = 63 */
    pop {r4, pc}

/* Case 7: HBlank DMA to IWRAM & VBlank DMA to EWRAM while spinning in IWRAM. */
test_case7_hblank_vblank_dma:
    push {r4, lr}
    ldr r2, =0x03000640
    mov lr, pc
    bx r2
    ldr r0, =0x04000006
1:  ldrh r1, [r0]
    cmp r1, #150
    bhs 1b

    ldr r3, =0x040000d4
    ldr r0, =tpl_case7_iwram_new
    str r0, [r3, #0]
    ldr r0, =0x03000640
    str r0, [r3, #4]
    ldr r0, =0xa4000002     /* enable | HBlank | 32-bit | count=2 */
    str r0, [r3, #8]
    ldr r2, =0x03000680
    mov lr, pc
    bx r2
    ldr r2, =0x03000640
    mov lr, pc
    bx r2
    mov r4, r0              /* expect 71 */

    ldr r2, =0x02000640
    mov lr, pc
    bx r2
    ldr r3, =0x040000d4
    ldr r0, =tpl_case7_ewram_new
    str r0, [r3, #0]
    ldr r0, =0x02000640
    str r0, [r3, #4]
    ldr r0, =0x94000002     /* enable | VBlank | 32-bit | count=2 */
    str r0, [r3, #8]
    ldr r2, =0x03000680
    mov lr, pc
    bx r2
    ldr r2, =0x02000640
    mov lr, pc
    bx r2                   /* expect 73 */

    ldr r3, =0x06000020
    strh r4, [r3, #0]       /* VRAM[16] = 71 */
    strh r0, [r3, #2]       /* VRAM[17] = 73 */
    pop {r4, pc}

/* Case 8: BIOS CpuSet (SWI 0x0B), CpuFastSet (SWI 0x0C), LZ77UnCompWram (SWI 0x11). */
test_case8_bios_copy_decompress:
    push {r4, r5, lr}
    ldr r2, =0x03000700
    mov lr, pc
    bx r2
    ldr r2, =0x03000740
    mov lr, pc
    bx r2
    ldr r2, =0x03000780
    mov lr, pc
    bx r2

    ldr r0, =tpl_case8_cpuset
    ldr r1, =0x03000700
    mov r2, #4
    swi 0x0b0000
    ldr r2, =0x03000700
    mov lr, pc
    bx r2
    mov r4, r0              /* expect 81 */

    ldr r0, =tpl_case8_cpufast
    ldr r1, =0x03000740
    mov r2, #8
    swi 0x0c0000
    ldr r2, =0x03000740
    mov lr, pc
    bx r2
    add r4, r4, r0, lsl #8  /* expect (82<<8)|81 = 0x5251 */

    ldr r0, =tpl_case8_lz77
    ldr r1, =0x03000780
    swi 0x110000
    ldr r2, =0x03000780
    mov lr, pc
    bx r2                   /* expect 83 */

    ldr r3, =0x06000024
    strh r4, [r3, #0]       /* VRAM[18] = 0x5251 */
    strh r0, [r3, #2]       /* VRAM[19] = 83 */
    pop {r4, r5, pc}

/* Case 9: STM whose NON-FINAL word writes DMA3CNT_L+H (immediate DMA to tagged IWRAM). */
test_case9_stm_nonfinal_dma:
    push {r4, lr}
    /* Re-warm 0x03000800 right before STM so it is GUARANTEED live in cache & arm_iwram_dispatch! */
    ldr r2, =0x03000800
    mov lr, pc
    bx r2
    ldr r3, =0x040000d4
    ldr r0, =tpl_case9_new
    str r0, [r3, #0]
    ldr r0, =0x03000800
    str r0, [r3, #4]
    add r3, r3, #8          /* 0x040000dc */
    ldr r0, =0x84000002
    mov r1, #0
    stmia r3, {r0, r1}      /* r0 goes through ext_io_store_u32_safe! */
    ldr r2, =0x03000800
    mov lr, pc
    bx r2                   /* expect 91 */
    ldr r3, =0x0600002c
    strh r0, [r3, #0]       /* VRAM[22] = 91 */
    pop {r4, pc}

.ltorg

/* ---------- Routine Templates ---------- */
.align 2
tpl_case0_a:
    mov r0, #1
    bx lr
tpl_case0_b:
    mov r0, #2
    bx lr

tpl_case0_callers:
    .word 0xea00001e        /* 0x03000180 -> b 0x03000200 */
    .word 0xea00001f        /* 0x03000184 -> b 0x03000208 */

tpl_case1:
    mov r0, #3
    bx lr

tpl_case2_thumb:
    .hword 0x2004           /* 0x400: movs r0, #4 */
    .hword 0x3001           /* 0x402: adds r0, #1 */
    .hword 0x4770           /* 0x404: bx lr */
    .hword 0x2006           /* 0x406: movs r0, #6 */
    .hword 0x4770           /* 0x408: bx lr */
    .hword 0x46c0

tpl_case3_arm:
    mov r0, #30
    bx lr
tpl_case3_thumb:
    .hword 0x201e           /* movs r0, #30 */
    .hword 0x4770           /* bx lr */
    .hword 0, 0
tpl_case3_caller:
    .word 0xea00003e        /* 0x02000100 -> b 0x02000200 */

/* Case 4a at 0x03000500 (8 words): STR self-modify */
tpl_case4a:
    ldr r1, [pc, #20]       /* 0x500: loads 0x51c */
    add r2, pc, #8          /* 0x504: r2 = 0x514 */
    str r1, [r2]            /* 0x508: overwrites 0x514 */
    nop                     /* 0x50c */
    nop                     /* 0x510 */
    mov r0, #1              /* 0x514 -> mov r0, #41 */
    bx lr                   /* 0x518 */
    .word 0xe3a00029        /* 0x51c: mov r0, #41 */

/* Case 4b at 0x03000540 (12 words): STMIA self-modify (word 0 tagged self, word 1 untagged) */
tpl_case4b:
    ldr r0, [pc, #32]       /* 0x540: loads 0x568 */
    ldr r1, [pc, #32]       /* 0x544: loads 0x56c */
    add r2, pc, #8          /* 0x548: r2 = 0x558 */
    stmia r2, {r0, r1}      /* 0x54c: word0 -> 0x558 (self), word1 -> 0x55c (untagged) */
    nop                     /* 0x550 */
    nop                     /* 0x554 */
    bx lr                   /* 0x558 -> mov r0, #42 */
    .word 0                 /* 0x55c -> bx lr */
    .word 0                 /* 0x560 */
    .word 0                 /* 0x564 */
    .word 0xe3a0002a        /* 0x568: mov r0, #42 */
    .word 0xe12fff1e        /* 0x56c: bx lr */

/* Case 4c at 0x03000580 (10 words): Thumb PUSH {r0, lr} self-modify */
tpl_case4c:
    .hword 0x466a           /* 0x580: mov r2, sp */
    .hword 0x4673           /* 0x582: mov r3, lr */
    .hword 0x4805           /* 0x584: ldr r0, [pc, #20] -> 0x59c */
    .hword 0x4906           /* 0x586: ldr r1, [pc, #24] -> 0x5a0 */
    .hword 0x468d           /* 0x588: mov sp, r1 */
    .hword 0x4686           /* 0x58a: mov lr, r0 */
    .hword 0xb501           /* 0x58c: push {r0, lr} -> 0x594 (self), 0x598 (untagged) */
    .hword 0x4695           /* 0x58e: mov sp, r2 */
    .hword 0x46c0           /* 0x590: nop */
    .hword 0x46c0           /* 0x592: nop */
    .hword 0x2001           /* 0x594: movs r0, #1 -> movs r0, #43 */
    .hword 0x4718           /* 0x596: bx r3 */
    .word 0                 /* 0x598 */
    .word 0x4718202b        /* 0x59c: movs r0, #43; bx r3 */
    .word 0x0300059c        /* 0x5a0: sp target */
    .word 0                 /* 0x5a4 */

tpl_case5_end:
    mov r0, #55
    bx lr
tpl_case5_wrap_dst:
    mov r0, #57
    bx lr

tpl_case6_iwram:
    mov r0, #60
    bx lr
tpl_case6_ewram:
    mov r0, #61
    bx lr
tpl_case6_iwram_new:
    mov r0, #62
    bx lr
tpl_case6_ewram_new:
    mov r0, #63
    bx lr

tpl_case7_iwram:
    mov r0, #70
    bx lr
tpl_case7_ewram:
    mov r0, #72
    bx lr
tpl_case7_iwram_new:
    mov r0, #71
    bx lr
tpl_case7_ewram_new:
    mov r0, #73
    bx lr

/* IWRAM spinner at 0x03000680: waits until DMA3CNT_H bit 15 clears */
tpl_case7_wait:
    ldr r0, [pc, #12]       /* 0x680: 0x040000de */
1:  ldrh r1, [r0]           /* 0x684 */
    tst r1, #0x8000         /* 0x688 */
    bne 1b                  /* 0x68c */
    bx lr                   /* 0x690 */
    .word 0x040000de        /* 0x694 */

tpl_case8_init:
    mov r0, #80
    bx lr
    .space 24
tpl_case8_cpuset:
    mov r0, #81
    bx lr
tpl_case8_cpufast:
    mov r0, #82
    bx lr
    .space 24
tpl_case8_lz77:
    .word 0x00000810        /* LZ77 header: 8 uncompressed bytes */
    .byte 0x00              /* 8 literal bytes follow */
    .byte 0x53, 0x00, 0xa0, 0xe3   /* mov r0, #83 */
    .byte 0x1e, 0xff, 0x2f, 0xe1   /* bx lr */
    .align 2

tpl_case9_init:
    mov r0, #90
    bx lr
tpl_case9_new:
    mov r0, #91
    bx lr

tpl_case10_init:
    mov r0, #100
    bx lr

tpl_case11_init:
    mov r0, #110
    bx lr
