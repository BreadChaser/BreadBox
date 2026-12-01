/* GPL-2.0-or-later. BIOS CpuSet (SWI 0x0B) cost per memory region and WAITCNT (cpuset.py).
 * Timer reads are only as fresh as the core's last scheduler event, so each case counts how many
 * calls complete in 4 frames (VBlank interrupts are exact), once with 0 units and once with 64.
 * Each WAITCNT group starts with IWRAM-only baselines of the three kinds.
 * The harness runs from IWRAM. Results: EWRAM 0x02000000 + 8 * case: calls(0 units), calls(64);
 * 0x5A5A1234 at 0x02000400 when done. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b boot
    .space 0xb2 - 4
    .byte 0x96                   @ standard header byte: without it the core uses its built-in BIOS
    .space 0xc0 - 0xb3

.equ REG_DISPCNT, 0x04000000
.equ REG_DISPSTAT, 0x04000004
.equ REG_IE, 0x04000200
.equ REG_IF, 0x04000202
.equ REG_WAITCNT, 0x04000204
.equ REG_IME, 0x04000208
.equ OUT, 0x02000000
.equ HARNESS, 0x03000200
.equ FRAMES, 0x03000100          @ VBlank count, written by the interrupt handler
.equ WINDOW, 4

boot:
    ldr sp, =0x03007F00
    ldr r0, =REG_DISPCNT
    mov r1, #0x80
    strh r1, [r0]
    ldr r0, =harness_start
    ldr r1, =HARNESS
    ldr r2, =harness_end
1:  ldr r3, [r0], #4
    str r3, [r1], #4
    cmp r0, r2
    blo 1b
    ldr r0, =HARNESS
    bx r0
.ltorg

.balign 4
harness_start:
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
    ldr r8, =OUT
    adr r9, cases
    mvn r12, #0                  @ WAITCNT last written (none yet)
next:
    ldr r4, [r9], #4             @ WAITCNT, 0xFFFFFFFF ends the table
    cmn r4, #1
    beq done
    cmp r4, r12                  @ written only when it changes, as games do (a state load must restore it)
    ldrne r0, =REG_WAITCNT
    strhne r4, [r0]
    movne r12, r4
    ldm r9!, {r4-r6}             @ source, destination, control without the count
    mov r7, #0
    bl count
    str r0, [r8], #4
    mov r7, #64
    bl count
    str r0, [r8], #4
    b next

count:                           @ r4 source, r5 destination, r6 control, r7 units -> r0 calls in WINDOW frames
    push {r4-r7, lr}
    ldr r3, =FRAMES
    ldr r1, [r3]
1:  ldr r2, [r3]                 @ start on a frame boundary
    cmp r2, r1
    beq 1b
    add r10, r2, #WINDOW
    mov r11, #0
2:  mov r0, r4
    mov r1, r5
    orr r2, r6, r7
    swi 0x0B0000
    add r11, r11, #1
    ldr r3, =FRAMES
    ldr r2, [r3]
    cmp r2, r10
    blo 2b
    mov r0, r11
    pop {r4-r7, pc}

irq:
    ldr r0, =REG_IF
    ldrh r1, [r0]
    strh r1, [r0]
    ldr r0, =FRAMES
    ldr r1, [r0]
    add r1, r1, #1
    str r1, [r0]
    bx lr

done:
    ldr r0, =0x5A5A1234
    ldr r1, =0x02000400
    str r0, [r1]
halt:
    b halt
.ltorg

.equ COPY32, 0x04000000
.equ FILL32, 0x05000000
.equ COPY16, 0x00000000
.macro case waitcnt, src, dst, control
    .word \waitcnt, \src, \dst, \control
.endm
cases:
.irp ws, 0x0000, 0x4317
    case \ws, 0x03004000, 0x03006000, COPY32     @ baselines: IWRAM only
    case \ws, 0x03004000, 0x03006000, COPY16
    case \ws, 0x03004000, 0x03006000, FILL32
    case \ws, 0x08004000, 0x03004000, COPY32     @ cartridge WS0 -> IWRAM
    case \ws, 0x0A004000, 0x03004000, COPY32     @ cartridge WS1 -> IWRAM
    case \ws, 0x0C004000, 0x03004000, COPY32     @ cartridge WS2 -> IWRAM
    case \ws, 0x08004000, 0x03004000, COPY16
    case \ws, 0x02010000, 0x03004000, COPY32     @ EWRAM -> IWRAM
    case \ws, 0x03004000, 0x02010000, COPY32     @ IWRAM -> EWRAM
    case \ws, 0x02010000, 0x06000000, COPY32     @ EWRAM -> VRAM
    case \ws, 0x02010000, 0x06000000, COPY16
    case \ws, 0x03004000, 0x05000000, COPY16     @ IWRAM -> palette
    case \ws, 0x02010000, 0x02020000, FILL32     @ EWRAM fill
    case \ws, 0x03004000, 0x06000000, FILL32     @ VRAM fill
.endr
    .word 0xFFFFFFFF
.ltorg
.balign 4
harness_end:

.org 0x4000
    .rept 256
    .word 0x5A5AA5A5
    .endr
