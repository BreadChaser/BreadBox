/*
 * gteDPCS_part_shift (gte.c, sf=1) in ARMv6: the same MAC1-3 and FLAG.
 * The recompiler still calls MACtoIR/MACtoRGB after it.
 *
 * Per channel, with C the colour byte and FC the far colour:
 *  - The C code subtracts (C << 16) << 20 from FC << 32 in 64 bits. The low
 *    word is 0 - 0, so the high word and its N/V flags are those of
 *    FC - (C << 4) in 32 bits; V sets the MAC overflow flag (bit 30/29/28
 *    when negative, 27/26/25 when positive).
 *  - The part's IR is that high word clamped to -0x8000..0x7fff (ssat 16),
 *    with flag 24/23/22 when it clamps.
 *  - MAC = (IR0 * IR + (C << 16)) >> 12: |IR0 * IR| <= 2^30 and C << 16 is
 *    below 2^24, so the 64-bit sum of the C code never leaves 32 bits.
 *  - FLAG is stored as those bits (no bit 31 summary), like runColor2part.
 *
 * Linked after the cold code (core-first.ld, .bb_gte_dpcs.text) so the
 * pinned GTE code keeps its addresses.
 */

#include "arm_features.h"

#ifdef HAVE_ARMV6

.syntax unified
.section .bb_gte_dpcs.text, "ax", %progbits
.align 2

@ one channel: colour byte at \cofs, far colour at \fofs, MAC out at \mofs
.macro dpcs_channel cofs fofs mofs vflag bflag
    ldrb     r1, [r0, #\cofs]
    ldr      r4, [r0, #\fofs]
    mov      r3, #\vflag
    subs     r4, r4, r1, lsl #4
    movpl    r3, r3, lsr #3
    orrvs    lr, lr, r3
    ssat     r5, #16, r4
    cmp      r5, r4
    orrne    lr, lr, #\bflag
    mul      r5, r12, r5
    add      r5, r5, r1, lsl #16
    asr      r5, r5, #12
    str      r5, [r0, #\mofs]
.endm

FUNCTION(gteDPCS_part_shift_arm):    @ r0=CP2 (d,c)
    push     {r4, r5, lr}
    ldrsh    r12, [r0, #4*8]          @ IR0
    mov      lr, #0
    dpcs_channel 4*6+0, 4*(32+21), 4*25, (1<<30), (1<<24)
    dpcs_channel 4*6+1, 4*(32+22), 4*26, (1<<29), (1<<23)
    dpcs_channel 4*6+2, 4*(32+23), 4*27, (1<<28), (1<<22)
    str      lr, [r0, #4*(32+31)]     @ FLAG
    pop      {r4, r5, pc}
    .size    gteDPCS_part_shift_arm, .-gteDPCS_part_shift_arm

@ The C version is no longer called, but it stays linked at its pinned
@ address: the linker drops unreferenced sections, which would move every
@ core function after it (Old 3DS layout).
    .word    gteDPCS_part_shift

@ Flagless MVMVA with the colour matrix (mx=2, cv 0/1/3; the recompiler
@ keeps mx=3 and cv=2 on gteMVMVA_generic_nf). Leaves the registers exactly
@ as gteMVMVA_generic_nf does: MAC1-3 from the same gte_arm.S matrix parts
@ the recompiler uses for mx=0/1 (their overflow fallback runs the C
@ generic handler), IR1-3 low halfwords only, FLAG 0.
@ r0=CP2 (d,c), r1=opcode; standard calling convention. r3 is pushed only
@ to keep the stack 8-byte aligned: the parts' overflow fallback calls C.
FUNCTION(gteMVMVA_color_nf_arm):
    push     {r3-r11, lr}
    mov      r11, r1                  @ the parts keep r11
    and      r2, r1, #3<<15           @ v
    cmp      r2, #3<<15
    beq      1f
    add      r2, r0, r2, lsr #12      @ &VXYZ(v) = cp2 + v*8
    ldrd     r4, r5, [r2]
    b        2f
1:  ldrh     r4, [r0, #4*9]           @ v=3: IR1, IR2, IR3 low halves
    ldrh     r6, [r0, #4*10]
    ldrh     r5, [r0, #4*11]
    orr      r4, r4, r6, lsl #16
2:  add      r6, r0, #4*(32+16)       @ &MX11 of the colour matrix
    and      r2, r1, #3<<13           @ cv
    cmp      r2, #3<<13
    beq      3f
    add      r7, r0, #4*(32+5)        @ &CV1(cv) = cp2 + (32 + cv*8 + 5)*4
    add      r7, r7, r2, lsr #8
    tst      r11, #1<<19
    beq      4f
    bl       gteMVMVA_part_sf1_arm
    b        5f
4:  bl       gteMVMVA_part_sf0_arm
    b        5f
3:  tst      r11, #1<<19
    beq      6f
    bl       gteMVMVA_part_sf1cv3_arm
    b        5f
6:  bl       gteMVMVA_part_sf0cv3_arm
5:  add      r12, r0, #4*25
    ldmia    r12, {r1-r3}             @ MAC1-3
    tst      r11, #1<<10              @ lm
    bne      7f
    ssat     r1, #16, r1
    ssat     r2, #16, r2
    ssat     r3, #16, r3
    b        8f
7:  usat     r1, #15, r1
    usat     r2, #15, r2
    usat     r3, #15, r3
8:  strh     r1, [r0, #4*9]
    strh     r2, [r0, #4*10]
    strh     r3, [r0, #4*11]
    mov      r1, #0
    str      r1, [r0, #4*(32+31)]     @ FLAG
    pop      {r3-r11, pc}
    .size    gteMVMVA_color_nf_arm, .-gteMVMVA_color_nf_arm

@ Hot code in a pinned slot of its own (.bb_hot.text.gte: systems/gba/core-text.ld places it at the address it
@ was measured at, tools/layout/data-pins.json "hot" pins every routine), so no packing change can move it.
.section .bb_hot.text.gte, "ax", %progbits
.align 2
@ The gte_arm.S MVMVA parts with r10 kept. The recompiler's rotation/light
@ matrix route used to save r10 (its cycle count, which the parts use as
@ scratch) before the GTE stall check and restore it after, dropping the
@ stall. It now leaves r10 out of the saved registers and calls these.
@ Same register convention as the parts; 8 bytes pushed keep the stack
@ alignment for their C fallback.
.macro keepcc part
FUNCTION(\part\()_keepcc_arm):
    push     {r10, lr}
    bl       \part\()_arm
    pop      {r10, pc}
    .size    \part\()_keepcc_arm, .-\part\()_keepcc_arm
.endm
    keepcc   gteMVMVA_part_sf1
    keepcc   gteMVMVA_part_sf0
    keepcc   gteMVMVA_part_sf1cv3
    keepcc   gteMVMVA_part_sf0cv3

#endif /* HAVE_ARMV6 */

#ifdef __ELF__
.section .note.GNU-stack,"",%progbits
#endif
