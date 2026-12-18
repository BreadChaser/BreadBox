/* An IWRAM loop that is almost only code changes: two stores per iteration
 * rewrite one instruction of the loop itself (alternating values), for K
 * iterations in ARM, then K in Thumb, then nothing (--defsym ARM_ONLY=1 or
 * THUMB_ONLY=1: one of them). The stores run in burst
 * mode across several frames, so frames end right after a store; every one of
 * the changes must be counted in some frame (4K less the first store of each
 * loop, which writes the bytes already there). Between the loops a quiet
 * stretch ends the burst, so the Thumb loop is translated before it runs (a
 * store into code never translated is no code change). */
.syntax unified
.cpu arm7tdmi
.equ K, 300000
.text
.arm
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "BBFE"
 .space 16
boot:
 ldr r0,=0x03000000
 ldr r1,=routines
 ldr r2,=routines_end
1: ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne 1b
 ldr r6,=0x03000000
.ifndef THUMB_ONLY
 mov lr,pc
 bx r6                     @ ARM loop (at 0x03000000)
.endif
 mov r0,#200               @ a quiet stretch: the burst ends, so the Thumb
4: subs r0,r0,#1           @ loop is translated (its stores are code
 bne 4b                    @ changes) before it runs
 ldr r6,=0x03000001
 add r6,r6,#(thumb_loop - routines)
 ldr r7,=0x03000000
 add r7,r7,#(thumb_slot - routines)   @ the Thumb loop's slot (in IWRAM)
.ifndef ARM_ONLY
 mov lr,pc
 bx r6                     @ Thumb loop
.endif
 ldr r0,=0x0E000000
 mov r1,#0x5a
 strb r1,[r0]              @ done marker
2: b 2b
.ltorg
.align 2
routines:
 ldr r2,=0xe2866000        @ add r6,r6,#0
 ldr r3,=0xe2866001        @ add r6,r6,#1
 ldr r4,=K
arm_loop:
 str r2,arm_slot
 str r3,arm_slot
 subs r4,r4,#1
arm_slot:
 add r6,r6,#0
 bne arm_loop
 bx lr
.ltorg
.thumb
.align 2
thumb_loop:
 ldr r2,=0x46c0            @ mov r8,r8
 ldr r3,=0x46c9            @ mov r9,r9
 ldr r4,=K
3:
 strh r2,[r7]
 strh r3,[r7]
 subs r4,#1
thumb_slot:
 mov r8,r8
 bne 3b
 bx lr
.align 2
.ltorg
routines_end:
