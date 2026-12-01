/* A failure while the outermost lookup links a batch of nested blocks. Each
 * group is 32 direct branches to the next group; linking the chain queues
 * them faster than they are taken off, so the exit list (128) grows while
 * group 5 is translated (the driver fails that growth once). Groups 1-4 were
 * already translated in the same batch, most of their branches not yet
 * linked. The flags make every branch taken: the loop runs through the first
 * branch of each group, the one linked last. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "BBNE"
 .space 16
boot:
 mov r0,#0x04000000
 ldr r1,=0x0403
 strh r1,[r0]
 mov r7,#0
 b loop
.ltorg
.align 2
loop:
 mov r0,#0
 cmp r0,#1                 @ Z clear: every bne below is taken
 b group1
.macro group this, next
.align 2
\this:
.rept 32
 bne \next
.endr
 b \this
.endm
 group group1, group2
 group group2, group3
 group group3, group4
 group group4, group5
 group group5, group6
.align 2
group6:
 add r7,r7,#1
 mov r5,#0x06000000
 and r6,r7,#0xff
 add r5,r5,r6,lsl #1
 strh r7,[r5]              @ the picture shows the loop count
 b loop
