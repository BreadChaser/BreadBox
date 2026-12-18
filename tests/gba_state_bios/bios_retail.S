/* GPL-2.0-or-later. A stand-in BIOS with the retail GBA BIOS's layout where a saved state can depend on it (written for
 * this test; the retail file is not redistributable): the IRQ stub at 0x128 returning to 0x138, the SWI dispatcher at
 * 0x140 (pushes {r11,r12,lr} and SPSR on the supervisor stack, {r2,lr} on the game's, its calls return to 0x170),
 * IntrWait / VBlankIntrWait halting at 0x348 with {r4,lr} pushed, Halt / Stop at 0x1b4 with nothing pushed. SWI 0x0B
 * here is a slow routine (until scanline 100 comes round again) so that a frame can end inside a BIOS routine. The check
 * under test knows this file by its CRC-32, passed as GBA_RETAIL_CRC when the test is built. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b reset                      @ 0x00
    b reset
    b swi                        @ 0x08
    b reset
    b reset
    b reset
    b irq                        @ 0x18
    b reset
.org 0x68
reset:                           @ here, so that the first byte is 0x18 (what the core checks)
    b reset

.org 0x128
irq:
    push {r0-r3, r12, lr}
    mov r0, #0x04000000
    add lr, pc, #0               @ returns to 0x138
    ldr pc, [r0, #-4]
    pop {r0-r3, r12, lr}         @ 0x138
    subs pc, lr, #4

.org 0x140
swi:
    push {r11, r12, lr}
    ldrb r12, [lr, #-2]
    adr r11, table
    ldr r12, [r11, r12, lsl #2]
    mrs r11, spsr
    stmfd sp!, {r11}
    and r11, r11, #0x80
    orr r11, r11, #0x1F
    msr cpsr_fc, r11             @ System mode, the caller's interrupt mask
    push {r2, lr}
    add lr, pc, #0               @ calls return to 0x170
    bx r12
    pop {r2, lr}                 @ 0x170
    mov r12, #0xD3
    msr cpsr_fc, r12
    ldmfd sp!, {r11}
    msr spsr_fc, r11
    pop {r11, r12, lr}
    movs pc, lr

.org 0x1a0
halt:                            @ SWI 2
    mov r2, #0
    b 1f
stop:                            @ SWI 3 (0x1a8)
    mov r2, #0x80
1:  mov r12, #0x04000000
    strb r2, [r12, #0x301]       @ halts here: PC 0x1b4
nothing:
    bx lr                        @ 0x1b4

.org 0x1c8
table:                           @ SWI 0x00-0x2A
    .word nothing, nothing, halt, stop, intrwait, vblankintrwait, nothing, nothing, nothing, nothing, nothing, slow
    .rept 0x2B - 12
    .word nothing
    .endr

.org 0x328
vblankintrwait:                  @ SWI 5
    mov r0, #1
    mov r1, #1
intrwait:                        @ SWI 4 (0x330)
    push {r4, lr}
    mov r3, #0
    mov r12, #0x04000000
    cmp r0, #0
    blne check                   @ discard: clear the wanted flags first
2:  strb r3, [r12, #0x301]       @ 0x344: halts here, PC 0x348
    bl check
    beq 2b
    pop {r4, lr}
    bx lr

/* r1 = the wanted flags; Z set when none of them arrived (the ones that did are cleared); r12 = 0x04000000 */
check:
    mov r4, #1
    mov r12, #0x04000000
    strb r3, [r12, #0x208]       @ IME off
    mvn r2, #0xFC000000          @ 0x03FFFFFF: the BIOS flags at 0x03FFFFF8 (a mirror of 0x03007FF8)
    ldrh r0, [r2, #-7]
    tst r0, r1
    bicne r0, r0, r1
    strhne r0, [r2, #-7]
    strb r4, [r12, #0x208]       @ IME on
    bx lr

slow:                            @ SWI 0x0B here: busy until scanline 100 comes round again (once a frame)
    mov r12, #0x04000000
3:  ldrh r0, [r12, #6]
    cmp r0, #100
    beq 3b
4:  ldrh r0, [r12, #6]
    cmp r0, #100
    bne 4b
    bx lr

.ltorg
.balign 4
.space 0x4000 - (. - _start)
