/* GPL-2.0-or-later. A stand-in "BIOS file" (gba_bios.bin) for the test: different code from the built-in BIOS,
 * whose VBlankIntrWait halts inside BIOS code in System mode, like the console's. Every SWI is VBlankIntrWait. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b reset                      @ 0x00: first byte 0x18 is what the core checks
    b reset
    b swi                        @ 0x08
    b reset
    b reset
    b reset
    b irq                        @ 0x18
    b reset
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
    push {r0-r2, lr}
    ldr r2, =0x03007FF8
    mov r1, #0
    strh r1, [r2]                @ clear the VBlank flag
    msr cpsr_c, #0x1F            @ System mode, interrupts on
1:  mov r0, #0x04000000
    strb r1, [r0, #0x301]        @ HALTCNT: halt until an interrupt
    ldrh r0, [r2]
    tst r0, #1
    beq 1b
    msr cpsr_c, #0x93            @ back to Supervisor, interrupts off
    pop {r0-r2, lr}
    movs pc, lr
.ltorg
.ifdef VARIANT
.byte 1                          @ a second, different BIOS file
.endif
.balign 4
.space 0x4000 - (. - _start)
