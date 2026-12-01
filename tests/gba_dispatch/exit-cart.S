/* Main loop in RAM: an IWRAM block and an EWRAM block that branch to each
 * other (external exits), drawing a counter, so frames end in RAM code. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "BBXF"
 .space 16
boot:
 mov r0,#0x04000000
 ldr r1,=0x0403
 strh r1,[r0]
 ldr r0,=0x03000000
 ldr r1,=iwram_begin
 ldr r2,=iwram_end
1: ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne 1b
 ldr r0,=0x02000000
 ldr r1,=ewram_begin
 ldr r2,=ewram_end
1: ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne 1b
 mov r4,#0
 mov r5,#0x06000000
 ldr r6,=0x03000000
 bx r6
.ltorg
.align 2
/* At 0x03000000; the last word branches to 0x02000000. At 0x03000040 a
 * leaf the test translates first, so the failing block is not at offset 0. */
iwram_begin:
 add r4,r4,#1
 strh r4,[r5]
 add r5,r5,#2
 tst r5,#0x10000
 bicne r5,r5,#0x10000
 .word 0xEA000000 | (((0x02000000 - (0x03000000 + 20 + 8)) >> 2) & 0xFFFFFF)
 .space 0x40 - 24
leaf:
 bx lr
iwram_end:
/* At 0x02000000; the last word branches back to 0x03000000. */
ewram_begin:
 eor r7,r4,r4,lsl #3
 strh r7,[r5,#2]
 add r5,r5,#4
 tst r5,#0x10000
 bicne r5,r5,#0x10000
 .word 0xEA000000 | (((0x03000000 - (0x02000000 + 20 + 8)) >> 2) & 0xFFFFFF)
ewram_end:
