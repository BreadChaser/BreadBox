/* GPL-2.0-or-later. Measure 128 accesses to one address, then halt.
 * The same instruction sequence runs against IWRAM and the save bus. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b boot
    .space 0xb2 - 4
    .byte 0x96
    .space 0xc0 - 0xb3
boot:
    mov r3, #0x02000000
    ldm r3, {r0, r1}             @ Address and test operation supplied by the host
    mov r2, #128
    mov r4, #0xa7
    cmp r1, #0
    beq read_byte
    cmp r1, #1
    beq write_byte
signed_byte:
    ldrsb r4, [r0]
    subs r2, r2, #1
    bne signed_byte
    b finish
read_byte:
    ldrb r4, [r0]
    subs r2, r2, #1
    bne read_byte
    b finish
write_byte:
    strb r4, [r0]
    subs r2, r2, #1
    bne write_byte
finish:
    str r4, [r3, #8]
    ldr r0, =0x04000301
    strb r2, [r0]
1:  b 1b
.ltorg
    .asciz "SRAM_V"
