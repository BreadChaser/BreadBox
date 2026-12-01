/* An IWRAM routine stores over its own (translated) first word, then
 * branches to 0x80000000, outside every mapped region. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "BBWI"
 .space 16
boot:
 ldr r0,=0x03000000
 ldr r1,=routine
 ldr r2,=routine_end
1: ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne 1b
 mov r10,#0x80000000
 ldr r2,=0xe1a00000        @ the word stored: mov r0,r0
 ldr r6,=0x03000000
 mov lr,pc
 bx r6
2: b 2b                    @ never reached
.ltorg
.align 2
routine:
 str r2,routine
 bx r10
routine_end:
