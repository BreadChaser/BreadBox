/* GPL-2.0-or-later. Counts frames in EWRAM 0x02000000 (--defsym MODE=n), so that a state saved at
 * a frame's end finds the CPU where games leave it:
 *  0: waits for every VBlank through the BIOS (SWI 0x05, as most games idle): halted inside the BIOS
 *  1: Halt (SWI 0x02) until the VBlank interrupt: halted inside the BIOS, nothing pushed
 *  2: a long VBlank interrupt handler (busy until scanline 100) and an idle main loop: inside the game's handler, the
 *     BIOS's IRQ return address live
 *  3: a slow BIOS call (SWI 0x0B of the test's retail-layout BIOS, busy until scanline 100): inside a BIOS routine
 *  4: VBlankIntrWait with 0x138 on the game stack and in the game's LR
 *  5: Thumb IntrWait with 0x170 on the game stack
 *  6, 7: as in 2, but the IRQ interrupted Halt, with the handler in IRQ mode (6) or System mode (7) */
.ifndef MODE
.set MODE, 0
.endif
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b boot
    .space 0xb2 - 4
    .byte 0x96                   @ standard header byte (else the core uses its built-in BIOS)
    .space 0xc0 - 0xb3
boot:
    ldr sp, =0x03007F00
    adr r0, irq
    ldr r1, =0x03007FFC
    str r0, [r1]
    ldr r0, =0x04000004
    mov r1, #0x08                @ VBlank IRQ
    strh r1, [r0]
    ldr r0, =0x04000200
    mov r1, #1
    strh r1, [r0]                @ IE: VBlank
    ldr r0, =0x04000208
    strh r1, [r0]                @ IME
    ldr r4, =0x02000000
    mov r5, #0
.if MODE == 2
    mov r3, #0x138
    mov r0, r3
    mov r1, r3
    mov r2, r3
    mov r12, r3
.elseif MODE == 4
    mov r6, #0x138
    mov lr, r6                  @ game data, including when the dispatcher saves LR
    push {r6}
.elseif MODE == 5
    ldr r6, =0x170
    push {r6}
    adr r0, thumb_loop + 1
    bx r0
.endif
loop:
.if MODE == 2
    cmp r0, r3
    cmpeq r1, r3
    cmpeq r2, r3
    cmpeq r12, r3
    cmpeq r3, #0x138             @ outer IRQ's saved game registers also carry ordinary 0x138 values
    bne failed
    b loop
.else
.if MODE == 0 || MODE == 4
    swi 0x050000                 @ VBlankIntrWait
.elseif MODE == 1 || MODE == 6 || MODE == 7
    swi 0x020000                 @ Halt
.else
    swi 0x0B0000                 @ the slow call
.endif
.if MODE == 4
    ldr r7, [sp]
    cmp r7, r6
    cmpeq lr, r6
    bne failed
.endif
.if MODE != 6 && MODE != 7
    add r5, r5, #1
    str r5, [r4]
.endif
    b loop
.endif
failed:
    mov r0, #0
    str r0, [r4]
    b failed
irq:
.if MODE == 7
    msr cpsr_c, #0x9f             @ System-mode leaf handler leaves LR_irq banked
.endif
    ldr r0, =0x04000202
    ldrh r1, [r0]
    strh r1, [r0]
    ldr r0, =0x03007FF8          @ the BIOS's interrupt flags
    ldrh r2, [r0]
    orr r2, r2, r1
    strh r2, [r0]
.if MODE == 2 || MODE == 6 || MODE == 7
    ldr r0, =0x04000006
1:  ldrh r1, [r0]                @ busy until scanline 100: every frame ends in here
    cmp r1, #100
    bne 1b
    ldr r0, =0x02000000
    ldr r1, [r0]
    add r1, r1, #1
    str r1, [r0]
.endif
.if MODE == 7
    msr cpsr_c, #0x92
.endif
    bx lr
.if MODE == 5
    .thumb
    .balign 4
thumb_loop:
    movs r0, #0                   @ IntrWait without throwing away an already-pending VBlank
    movs r1, #1
    swi 4
    ldr r7, [sp]
    cmp r7, r6
    bne thumb_failed
    adds r5, r5, #1
    str r5, [r4]
    b thumb_loop
thumb_failed:
    movs r0, #0
    str r0, [r4]
    b thumb_failed
.endif
.ltorg
