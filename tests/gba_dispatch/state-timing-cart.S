/* GPL-2.0-or-later. Wait states after a state load (state-timing.py).
 * Stage 1: WAITCNT = 0x4317 (once), stage word 1, two VBlanks (the driver saves here).
 * Stage 2: times a BIOS CpuSet of 1,024 words from cartridge WS0 to IWRAM with timer 0
 *          (prescaler 1) and stores the count; WAITCNT is not written again.
 * Stage 3: WAITCNT = 0x0000.
 * Stage 4: the same CpuSet timed at 0x0000.
 * Results in EWRAM: +0 stage, +4 stage-2 count, +8 WAITCNT read in stage 2, +12 stage-4 count. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b boot
    .space 0xbc

.equ REG_DISPSTAT, 0x04000004
.equ REG_TM0, 0x04000100
.equ REG_IE, 0x04000200
.equ REG_WAITCNT, 0x04000204
.equ REG_IME, 0x04000208
.equ OUT, 0x02000000

boot:
    ldr sp, =0x03007F00
    adr r0, irq
    ldr r1, =0x03007FFC
    str r0, [r1]
    ldr r0, =REG_DISPSTAT
    mov r1, #0x08
    strh r1, [r0]
    ldr r0, =REG_IE
    mov r1, #1
    strh r1, [r0]
    ldr r0, =REG_IME
    strh r1, [r0]
    ldr r10, =OUT

    ldr r0, =REG_WAITCNT
    ldr r1, =0x4317
    strh r1, [r0]
    mov r0, #1
    str r0, [r10]
    swi 0x050000
    swi 0x050000

    bl measure
    str r0, [r10, #4]
    ldr r1, =REG_WAITCNT
    ldrh r1, [r1]
    str r1, [r10, #8]
    mov r0, #2
    str r0, [r10]
    swi 0x050000
    swi 0x050000

    ldr r0, =REG_WAITCNT
    mov r1, #0
    strh r1, [r0]
    mov r0, #3
    str r0, [r10]
    swi 0x050000
    swi 0x050000

    bl measure
    str r0, [r10, #12]
    mov r0, #4
    str r0, [r10]
idle:
    swi 0x050000
    b idle

measure:
    push {r4-r7, lr}
    ldr r6, =REG_TM0
    mov r7, #0
    str r7, [r6]
    ldr r7, =0x00800000        @ reload 0, enabled, prescaler 1
    ldr r0, =source
    ldr r1, =0x03002000
    ldr r2, =0x04000400        @ 1,024 words, 32-bit copy
    str r7, [r6]
    swi 0x0B0000
    mov r7, #0
    strh r7, [r6, #2]
    ldrh r0, [r6]
    pop {r4-r7, pc}

irq:
    ldr r0, =0x04000202
    ldrh r1, [r0]
    strh r1, [r0]
    ldr r0, =0x03007FF8
    ldrh r2, [r0]
    orr r2, r2, r1
    strh r2, [r0]
    bx lr
.ltorg

.balign 4
source:
    .rept 1024
    .word 0x5A5AA5A5
    .endr
