.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
 b boot
 .space 0xa8
 .ascii "ADUE"
 .space 16

boot:
 ldr r0,=0x02000000
 ldr r1,=guest_begin
 ldr r2,=guest_end
copy:
 ldr r3,[r1],#4
 str r3,[r0],#4
 cmp r1,r2
 bne copy

 mov r0,#0x04000000
 ldr r1,=0x0403         @ Mode 3, BG2 enabled
 strh r1,[r0]
 mov r1,#0x80
 strh r1,[r0,#0x84]     @ Enable the sound unit
 ldr r1,=0x1177
 strh r1,[r0,#0x80]     @ Route square channel 1 to both speakers
 ldr r1,=0xf080
 strh r1,[r0,#0x62]     @ Hold volume 15, 50% duty
 ldr r1,=0x8700
 strh r1,[r0,#0x64]     @ Start a tone
 mov r4,#0
 mov r5,#0x06000000
 ldr r6,=0x04000130
 mov r7,#0x04000000
 mov r8,#0x03000000
 ldr r11,ram_end
draw:
 mov r9,#0x02000000
call:
 mov lr,pc
 bx r9
 add r9,r9,#32
 cmp r9,r11
 bne call
 ldrh r0,[r6]
 add r4,r4,r0
 strh r4,[r5]
visible:
 ldrh r0,[r7,#6]
 cmp r0,#160
 bhs visible
vblank:
 ldrh r0,[r7,#6]
 cmp r0,#160
 blo vblank
 b draw
 .ltorg
ram_end:
 .word 0x02000000 + guest_end - guest_begin

@ The host suite chooses a working set that overflows one or both caches.
@ Loads and stores exercise the RAM stubs without modifying translated code.
guest_begin:
 .rept GUEST_BLOCKS
 ldr r1,[r8]
 add r4,r4,r1,ror #9
 str r4,[r8]
 ldr r2,[r8]
 eor r4,r4,r2,ror #19
 add r4,r4,#1
 nop
 bx lr
 .endr
guest_end:
