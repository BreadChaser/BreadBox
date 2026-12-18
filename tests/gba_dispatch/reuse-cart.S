.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "TEST"
 .space 16

boot:
 ldr r0,=0x03001000
 ldr r1,=ram_code
 ldr r2,=ram_end
copy:
 ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne copy

 ldr r0,=0x02000000
 ldr r1,=burst_code
 ldr r2,=burst_end
copy_burst:
 ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne copy_burst

 mov r0,#0x04000000
 ldr r1,=0x0403
 strh r1,[r0]
 mov r1,#0x80
 strh r1,[r0,#0x84]
 ldr r1,=0x1177
 strh r1,[r0,#0x80]
 ldr r1,=0xf080
 strh r1,[r0,#0x62]
 ldr r1,=0x8700
 strh r1,[r0,#0x64]
 mov r4,#0
 mov r5,#0x06000000
 ldr r6,=0x03001000
 ldr r7,=thumb_offset
 add r7,r6,r7
 orr r8,r7,#1
 ldr r9,=0xe2844001     @ add r4,r4,#1
 ldr r10,=0x3401       @ adds r4,#1
 ldr r11,=0x04000130
 mov r12,#0
loop:
 ldrh r0,[r11]
 tst r0,#0x200         @ L executes a RAM working set larger than the cache.
 bleq burst
 tst r0,#2             @ Test presses B when rewriting should stop.
 beq draw
 eor r9,r9,#3
 str r9,[r6]
 eor r10,r10,#3
 strh r10,[r7]
 mov r1,#48            @ Quiet gap: ends the interpreted write burst, so
quiet:                 @ the calls below run (reused) translated code.
 subs r1,r1,#1
 bne quiet
 mov lr,pc
 bx r6
 mov lr,pc
 bx r8
draw:
 add r12,r12,#1
 eor r0,r4,r12
 strh r0,[r5]
 b loop

burst:
 stmdb sp!,{r0-r3,r9,r10,lr}
 mov r9,#0x02000000
 ldr r10,=burst_ram_end
burst_call:
 mov lr,pc
 bx r9
 add r9,r9,#32
 cmp r9,r10
 bne burst_call
 ldmia sp!,{r0-r3,r9,r10,lr}
 bx lr
.ltorg

.align 2
ram_code:
 add r4,r4,#1
 tst r4,#2
 bne arm_exit
 bx lr
arm_exit:
 add r4,r4,#1
 bx lr
.thumb
thumb_code:
 adds r4,#1
 bx lr
.align 2
ram_end:
.equ thumb_offset, thumb_code - ram_code

.arm
burst_code:
 .rept 7680
 ldr r0,[r6,#64]
 add r4,r4,r0,ror #9
 str r4,[r6,#64]
 ldr r1,[r6,#64]
 eor r4,r4,r1,ror #19
 add r4,r4,#1
 nop
 bx lr
 .endr
burst_end:

.equ burst_ram_end, 0x02000000 + burst_end - burst_code
