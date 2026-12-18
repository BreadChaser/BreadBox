/* GPL-2.0-or-later. A tiny stand-in BIOS for cpuset.py (loaded as gba_bios.bin): its CpuSet is a Thumb
 * LDMIA/STMIA (32-bit) or LDRH/STRH (16-bit) loop at a BIOS address, the code shape of the console's
 * CpuSet. Every SWI runs CpuSet (r0 source, r1 destination, r2 count | bit 24 fill | bit 26 32-bit).
 * The IRQ vector calls the handler at 0x03007FFC like the console's BIOS. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b reset                      @ 0x00: first byte 0x18 is what the core checks
    b reset                      @ 0x04
    b swi                        @ 0x08
    b reset                      @ 0x0C
    b reset                      @ 0x10
    b reset                      @ 0x14
    b irq                        @ 0x18
    b reset                      @ 0x1C
.space 0x68 - 0x20
reset:
    b reset

irq:
    push {r0-r3, r12, lr}
    mov r0, #0x04000000
    add lr, pc, #0
    ldr pc, [r0, #-4]
    pop {r0-r3, r12, lr}
    subs pc, lr, #4

swi:
    push {r3, r4, r12, lr}
    adr r12, cpuset + 1
    mov lr, pc
    bx r12
    pop {r3, r4, r12, lr}
    movs pc, lr

.thumb
.balign 2
cpuset:
    lsls r3, r2, #11
    lsrs r3, r3, #11             @ count
    beq 9f
    lsrs r4, r2, #27             @ bit 26 -> carry
    bcc 6f
    lsrs r4, r2, #25             @ bit 24 -> carry
    bcc 2f
    ldmia r0!, {r4}
1:  stmia r1!, {r4}
    subs r3, #1
    bne 1b
    bx lr
2:  ldmia r0!, {r4}
    stmia r1!, {r4}
    subs r3, #1
    bne 2b
    bx lr
6:  ldrh r4, [r0]
    lsrs r2, r2, #25
    bcc 8f
7:  strh r4, [r1]
    adds r1, #2
    subs r3, #1
    bne 7b
    bx lr
8:  ldrh r4, [r0]
    strh r4, [r1]
    adds r0, #2
    adds r1, #2
    subs r3, #1
    bne 8b
9:  bx lr

.balign 4
.space 0x4000 - (. - _start)
