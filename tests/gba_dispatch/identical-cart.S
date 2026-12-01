/* After a storm of code writes (the driver's, in frame 0): in frame 1 an
 * IWRAM routine changes one word of its own code and then stores the same
 * value over it 16 times; in frame 2 it changes it once. Frame 1 has one code
 * change, so frame 2's change takes the plain flush path. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "BBID"
 .space 16
boot:
 ldr r0,=0x03000000
 ldr r1,=routine
 ldr r2,=routine_end
1: ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne 1b
 mov r9,#0                 @ frame
 ldr r6,=0x03000000
 ldr r7,=0x04000006        @ VCOUNT
frame:
2: ldrh r2,[r7]            @ wait for the next frame: line 160, then out of it
 cmp r2,#160
 bne 2b
3: ldrh r2,[r7]
 cmp r2,#160
 beq 3b
 add r9,r9,#1
 cmp r9,#4
 bhs frame                 @ later frames: no code writes
 subs r0,r9,#1             @ 1: change + 16 identical stores, 2: change
 beq frame                 @ the storm's frame: nothing
 mov lr,pc
 bx r6
 b frame
.ltorg
.align 2
routine:
 ldr r2,slot
 eor r2,r2,#1              @ add r3,r3,#0 <-> add r3,r3,#1
 str r2,slot               @ a code change
 cmp r0,#1
 bne 4f
 .rept 16
 str r2,slot               @ the same value again: no change
 .endr
4:
slot:
 add r3,r3,#0
 bx lr
routine_end:
