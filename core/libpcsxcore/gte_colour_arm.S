/*
 * Flagless GTE ops for the recompiler (gte.c's gteOPS table when FLAGLESS on
 * ARMv6), leaving every GTE register exactly as the C versions do:
 *
 * gteDPCT_sf1lm0_nf_arm: DPCT with sf=1, lm=0. For each RGB FIFO entry v, per
 *   colour byte C and far colour FC: IR = sat16(FC - (C << 4)) (the 64-bit
 *   (FC << 12) - (C << 16) is 4096 times that, truncated to 32 bits as the C
 *   code does), MAC = (IR0 * IR + (C << 16)) >> 12 (fits 32 bits), the entry's
 *   colour = sat8(MAC >> 4) and its code = RGBC's code. Then IR1-3 =
 *   sat16(MAC1-3) and FLAG = 0.
 * gteAVSZ4_nf_arm: MAC0 = ZSF4 * (SZ0 + SZ1 + SZ2 + SZ3) (low 32 bits), OTZ =
 *   the low 32 bits of that 64-bit product >> 12, clamped to 0..0xffff,
 *   FLAG = 0.
 *
 * In a gap-packed section (tools/build/menu-layout.py places it in existing
 * linker padding after the core), so nothing pinned moves.
 */

#include "arm_features.h"

#ifdef HAVE_ARMV6

.syntax unified
.section .bb_hot.text.gte, "ax", %progbits  @ pinned hot slot (gte_dpcs_arm.S)
.align 2

@ r0 = CP2 (d, c), r1 = opcode; standard calling convention.
FUNCTION(gteDPCT_sf1lm0_nf_arm):
    push     {r4-r7, lr}
    ldrsh    r12, [r0, #4*8]          @ IR0
    ldrb     r7, [r0, #4*6+3]         @ CODE of RGBC
    add      r1, r0, #4*20            @ RGB0, RGB1, RGB2
    mov      lr, #3
1:
.irp k, 0, 1, 2
    ldrb     r2, [r1, #\k]
    ldr      r3, [r0, #4*(32+21+\k)]  @ RFC, GFC, BFC
    sub      r3, r3, r2, lsl #4
    ssat     r3, #16, r3
    mul      r3, r12, r3
    add      r3, r3, r2, lsl #16
    asr      r3, r3, #12
    str      r3, [r0, #4*(25+\k)]     @ MAC1-3
    usat     r2, #8, r3, asr #4
    strb     r2, [r1, #\k]
.endr
    strb     r7, [r1, #3]
    add      r1, r1, #4
    subs     lr, lr, #1
    bne      1b
    ldr      r1, [r0, #4*25]
    ldr      r2, [r0, #4*26]
    ldr      r3, [r0, #4*27]
    ssat     r1, #16, r1
    ssat     r2, #16, r2
    ssat     r3, #16, r3
    strh     r1, [r0, #4*9]           @ IR1-3, low halves
    strh     r2, [r0, #4*10]
    strh     r3, [r0, #4*11]
    mov      r1, #0
    str      r1, [r0, #4*(32+31)]     @ FLAG
    pop      {r4-r7, pc}
    .size    gteDPCT_sf1lm0_nf_arm, .-gteDPCT_sf1lm0_nf_arm

FUNCTION(gteAVSZ4_nf_arm):
    ldrh     r1, [r0, #4*16]          @ SZ0-3
    ldrh     r2, [r0, #4*17]
    ldrh     r3, [r0, #4*18]
    ldrh     r12, [r0, #4*19]
    add      r1, r1, r2
    add      r3, r3, r12
    add      r1, r1, r3
    ldrsh    r2, [r0, #4*(32+30)]     @ ZSF4
    smull    r3, r12, r2, r1
    str      r3, [r0, #4*24]          @ MAC0
    lsr      r3, r3, #12
    orr      r3, r3, r12, lsl #20
    usat     r3, #16, r3
    strh     r3, [r0, #4*7]           @ OTZ
    mov      r1, #0
    str      r1, [r0, #4*(32+31)]     @ FLAG
    bx       lr
    .size    gteAVSZ4_nf_arm, .-gteAVSZ4_nf_arm

@ The linker drops unreferenced sections: this keeps gte_colour_c_nf, and
@ through it the replaced C versions, linked at their pinned addresses.
    .word    gte_colour_c_nf

#endif /* HAVE_ARMV6 */

#ifdef __ELF__
.section .note.GNU-stack,"",%progbits
#endif
