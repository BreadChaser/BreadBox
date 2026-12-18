/* Both callers branch directly to the same IWRAM routine. Patch the routine
 * through an IWRAM mirror, leaving its first instruction untouched. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "BBXR"
 .space 16
boot:
 ldr r0,=0x03000000
 ldr r1,=iwram_code
 ldr r2,=iwram_end
1: ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne 1b
 ldr r0,=0x02000000
 ldr r1,=ewram_code
 ldr r3,[r1]
 str r3,[r0]
 ldr r3,=0x04000000
 ldr r0,=0x0403
 strh r0,[r3]
 mov r4,#0x06000000
 ldr r5,=0x04000130
 ldr r6,=0x03008104
 mov r7,#0
 mov r8,#0x03000000
 mov r9,#0x02000000

loop:
 ldrh r0,[r5]
 tst r0,#1
 beq patch_byte
 tst r0,#2
 beq patch_stm
 tst r0,#4
 beq patch_halfword
 tst r0,#8
 beq patch_push
draw:
 mov lr,pc
 bx r8
 strh r0,[r4]
 mov lr,pc
 bx r9
 strh r0,[r4,#2]
 b loop

patch_byte:
 cmp r7,#0
 moveq r0,#31
 strbeq r0,[r6]
 mov r7,#1
 b draw

patch_halfword:
 cmp r7,#0
 moveq r0,#31
 strheq r0,[r6]
 mov r7,#1
 b draw

patch_stm:
 cmp r7,#0
 ldreq r0,=0xe3a0001f  @ mov r0,#31
 ldreq r1,=0xe12fff1e  @ bx lr (same value)
 moveq r2,#0
 stmiaeq r6,{r0-r2}    @ the final word is data beyond the routine
 mov r7,#1
 b draw
patch_push:
 cmp r7,#0
 bne draw
 mov r7,#1
 mov r2,sp
 ldr sp,=0x0300810c
 ldr r0,=0xe3a0001f  @ mov r0,#31
 ldr lr,=0xe1a0f00e  @ mov pc,lr
 ldr r1,=thumb_writer+1
 bx r1
.thumb
thumb_writer:
 push {r0,lr}
 mov sp,r2
 ldr r1,=draw
 bx r1
.arm
.align 2
.ltorg

iwram_code:
 .word 0xea000000 | (((0x03000100 - 0x03000008) >> 2) & 0xffffff)
 .space 0x100 - 4
 nop
 mov r0,#1
 bx lr
 .word 0xffffffff
iwram_end:

ewram_code:
 .word 0xea000000 | (((0x03000100 - 0x02000008) >> 2) & 0xffffff)
