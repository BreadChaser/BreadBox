/* Standalone ARM/Thumb save-bus cartridge. No external BIOS or game code. */
.syntax unified
.cpu arm7tdmi
.arm
.section .text
.global _start
_start:
 b boot
 .space 0x9c
 .ascii "SAVE BUS    "
 .ascii "BBSV01"
 .byte 0x96,0,0
 .space 7
 .byte 0,0,0,0
boot:
 mov sp,#0x03000000
 add sp,sp,#0x7f00
 mov r0,#0x04000000
 mov r1,#0x0400
 orr r1,r1,#3
 strh r1,[r0]
 mov r8,#0x0e000000
 ldrb r0,[r8]
 cmp r0,#0x5a
 moveq r9,#1
 movne r9,#0
 mov r4,#0
next_test:
 /* Four-byte cells; low two test bits select the addressed bus lane. */
 add r5,r8,#0x100
 add r5,r5,r4,lsl #2
 and r6,r4,#3
 add r0,r5,r6
 ldr r1,pattern
 cmp r9,#0
 bne verify
 /* Initialize all bytes to a sentinel using byte stores. */
 mov r2,#0xff
 strb r2,[r5]
 strb r2,[r5,#1]
 strb r2,[r5,#2]
 strb r2,[r5,#3]
 tst r4,#4
 bne word_store
 tst r4,#8
 beq arm_half
 adr lr,verify
 adr r2,thumb_half
 orr r2,r2,#1
 bx r2
arm_half:
 strh r1,[r0]
 b verify
word_store:
 tst r4,#8
 beq arm_word
 adr lr,verify
 adr r2,thumb_word
 orr r2,r2,#1
 bx r2
arm_word:
 str r1,[r0]
verify:
 /* Halfword repeats lanes 0/1; word selects lanes 0/1/2/3. */
 and r2,r6,#1
 tst r4,#4
 movne r2,r6
 mov r2,r2,lsl #3
 mov r1,r1,lsr r2
 and r1,r1,#0xff
 ldrb r2,[r0]
 cmp r1,r2
 bne fail
 mov r3,#0
neighbors:
 cmp r3,r6
 beq neighbor_next
 ldrb r2,[r5,r3]
 cmp r2,#0xff
 bne fail
neighbor_next:
 add r3,r3,#1
 cmp r3,#4
 bne neighbors
 /* Save address mirrors must return the same data. */
 add r2,r0,#0x10000
 ldrb r2,[r2]
 cmp r1,r2
 bne fail
 add r4,r4,#1
 cmp r4,#16
 bne next_test
 mov r0,#0x5a
 strb r0,[r8]
 /* Green = write pass, blue = persisted reopen pass; red = failure. */
 cmp r9,#0
 moveq r0,#0x03e0
 movne r0,#0x7c00
 b paint
fail:
 mov r0,#0x001f
paint:
 mov r1,#0x06000000
 ldr r2,pixels
fill:
 strh r0,[r1],#2
 subs r2,r2,#1
 bne fill
 /* EWRAM status is readable by native recorder/diagnostics if available. */
 mov r1,#0x02000000
 str r0,[r1]
stop:
 b stop
pattern: .word 0xaabbccdd
pixels: .word 38400
.thumb
.thumb_func
thumb_half:
 strh r1,[r0]
 bx lr
.thumb_func
thumb_word:
 str r1,[r0]
 bx lr
.align 2
.ascii "SRAM_V113"
