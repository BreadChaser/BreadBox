/* A sound-mixer-like routine in IWRAM rewrites four instruction slots of its
 * own loop body whenever the requested variant changes, then runs the body.
 * The checksum in SRAM depends only on what executed, not on timing. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "BBBU"
 .space 16
boot:
 ldr r0,=0x03000000
 ldr r1,=mix_begin
 ldr r2,=mix_end
1: ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne 1b
 mov r4,#0                 @ checksum
 mov r5,#0                 @ iteration
 ldr r6,=0x03000000
 ldr r7,=templates
2: mov r2,r5,lsl #3
 add r2,r2,r5
 and r2,r2,#3              @ variant (9*i) % 4: changes most calls
 ldr r2,[r7,r2,lsl #2]
 mov r0,r5
 mov lr,pc
 bx r6
 add r4,r4,r0
 eor r4,r4,r4,ror #7
 add r5,r5,#1
 cmp r5,#1200
 bne 2b
 mov r8,#0x0e000000        @ checksum, then a done marker
 mov r0,r4
 mov r1,#4
3: strb r0,[r8],#1
 mov r0,r0,lsr #8
 subs r1,r1,#1
 bne 3b
 mov r0,#0x5a
 strb r0,[r8]
4: b 4b
.ltorg
.align 2
templates:
 add r0,r0,r1
 eor r0,r0,r1,lsl #1
 sub r0,r0,r1,lsr #2
 orr r0,r0,r1,ror #3
.align 2
/* At 0x03000000: r0 seed, r2 template. */
mix_begin:
 ldr r3,last
 cmp r2,r3
 beq 5f
 str r2,last
 str r2,slot0
 str r2,slot1
 str r2,slot2
 str r2,slot3
5: ldr r1,=0x1357
 mov r3,#8
6:
slot0: add r0,r0,r1
 add r1,r1,r1,lsl #3
slot1: add r0,r0,r1
 add r1,r1,#0x99
slot2: add r0,r0,r1
 eor r1,r1,r0
slot3: add r0,r0,r1
 subs r3,r3,#1
 bne 6b
 bx lr
last: .word 0
.ltorg
mix_end:
 .align 2
 .ascii "SRAM_V113"
