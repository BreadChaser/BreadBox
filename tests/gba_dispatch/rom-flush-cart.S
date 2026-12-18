/* An IWRAM routine links directly to a ROM-cache bridge entry (a branch to
 * unmapped 0x01800000). Then ~1 MiB of ROM code, executed once through
 * indirect jumps, overflows the ROM cache. The routine's link must then reach
 * the live bridge entry, not discarded ROM-cache code (checked by the driver). */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "BBRF"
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
 ldr r6,=0x03000040
 mov lr,pc
 bx r6                     @ a leaf takes RAM cache offset 0 (offset 0 reads as "not translated")
 ldr r6,=0x03000000
 mov r9,#0
 mov lr,pc
 bx r6                     @ translate the routine (links the bridge), branch not taken
 mov r0,#0
 ldr r10,=chain_end
 ldr pc,=chain             @ overflow the ROM cache, once
chain_end:
 mov r5,#0x06000000
 strh r0,[r5]              @ show the chain ran
2: b 2b                    @ the test then checks the routine's link
.ltorg
.align 2
iwram_begin:
 cmp r9,#0
 bxeq lr
 .word 0xEA000000 | (((0x01800000 - (0x03000000 + 8 + 8)) >> 2) & 0xFFFFFF)
 .space 0x40 - 12
 bx lr
iwram_end:
.align 2
chain:
.rept 16384
 add r0,r0,#1
 add r1,r0,r0,lsl #1
 eor r2,r1,r0
 add r3,r2,r1
 sub r4,r3,r0
 orr r5,r4,r2
 add r0,r0,r5,lsr #31
 ldr pc,[pc,#-4]
 .word . + 4
.endr
 mov pc,r10
