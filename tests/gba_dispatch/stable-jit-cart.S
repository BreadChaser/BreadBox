/* Identical writes to translated IWRAM from an HBlank interrupt. */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start
_start:
    b boot
    .org 0xa0
    .ascii "SMC IRQ TEST"
    .ascii "SIRQ00"
    .byte 0x96
    .org 0xc0
    .ascii "SRAM_V113"
    .align 2

boot:
    ldr r0, =0x03000000
    ldr r1, =iwram_code
    ldr r2, =iwram_end
1:  ldr r3, [r1], #4
    str r3, [r0], #4
    cmp r1, r2
    bne 1b
    ldr r1, =0x03000000
    bx r1
    .ltorg

iwram_code:
    msr cpsr_c, #0x9f
    ldr sp, =0x03007e00
    ldr r0, =0x04000000
    mov r1, #0x80
    strh r1, [r0]                      @ forced blank
    adr r1, irq
    ldr r2, =0x03007ffc
    str r1, [r2]
    ldr r8, =0x03007600                 @ count, result, phase, VCOUNT hash
    mov r1, #0
    str r1, [r8]
    str r1, [r8,#4]
    str r1, [r8,#8]
    str r1, [r8,#12]
    add r9, r0, #0x200
.ifdef MULTI_IRQ
    str r1, [r8,#32]                    @ captured edge count
.endif
wait_started:
    ldrh r1, [r0,#6]
    cmp r1, #0
    beq wait_started
wait_line_zero:
    ldrh r1, [r0,#6]
    cmp r1, #0
    bne wait_line_zero
.ifdef MULTI_IRQ
    mov r1, #0x37                       @ VBlank, HBlank, VCOUNT, Timer 1 and Timer 2
.else
    mov r1, #2
.endif
    strh r1, [r9]
.ifdef MULTI_IRQ
    ldr r1, =0x4038                     @ line 64 comparison and all LCD IRQs
.else
    mov r1, #0x10
.endif
    strh r1, [r0,#4]
.ifdef MULTI_IRQ
    add r2, r0, #0x100
    mov r1, #0x80                       @ Timer 0 runs at one tick per guest cycle
    strh r1, [r2,#2]
    ldr r1, =0x00c0f000                 @ Timer 1 IRQ every 4096 cycles
    str r1, [r2,#4]
    ldr r1, =0x00c4fffd                 @ Timer 2 IRQ on every third Timer 1 overflow
    str r1, [r2,#8]
.endif
    mov r1, #1
    strh r1, [r9,#8]
    msr cpsr_c, #0x1f
    ldr r7, =16000
wait:
    ldr r1, [r8]
    cmp r1, r7
    blo wait
    msr cpsr_c, #0x9f
    ldr r0, =0x0e000000
    mov r1, #0
2:  ldrb r2, [r8,r1]
    strb r2, [r0,r1]
    add r1, r1, #1
    cmp r1, #16
    bne 2b
    mov r2, #0x5a
    strb r2, [r0,#16]
.ifdef MULTI_IRQ
    mov r1, #32
    ldr r3, =548                        @ counter and 64 four-halfword edges
3:  ldrb r2, [r8,r1]
    strb r2, [r0,r1]
    add r1, r1, #1
    cmp r1, r3
    blo 3b
.endif
done:
    b done

irq:
    push {r0-r6,lr}
    ldr r0, =0x04000000
    ldrh r1, [r0,#4]
    ldrh r2, [r0,#6]
.ifdef MULTI_IRQ
    add r3, r0, #0x200
    ldrh r3, [r3,#2]
    ldr r4, =0x03007600
    ldr r5, [r4,#32]
    cmp r5, #64
    bhs 4f
    add r6, r4, #36
    add r6, r6, r5, lsl #3
    strh r3, [r6]                      @ IF at entry
    strh r2, [r6,#2]                   @ VCOUNT
    strh r1, [r6,#4]                   @ DISPSTAT
    add r4, r0, #0x100
    ldrh r4, [r4]                      @ cycle timestamp modulo 65536
    strh r4, [r6,#6]
    ldr r4, =0x03007600
    add r5, r5, #1
    str r5, [r4,#32]
4:  tst r3, #2
    beq ack_irq
    push {r0-r3}
    bl divide
    cmp r0, #4
    bne done                           @ invalid division never writes the completion byte
    pop {r0-r3}
.endif
    cmp r2, #160
    bhs ack_irq                       @ compare the visible scanline sequence
    ldr r4, =0x03007600
    ldr r5, [r4,#8]
    tst r1, #2
    addeq r5, r5, #1
    str r5, [r4,#8]
    ldr r5, [r4,#12]
    add r5, r5, r5, lsl #5
    add r5, r5, r2
    str r5, [r4,#12]
    adr r1, callee
.ifdef MULTI_IRQ
    /* Consecutive lines keep the same instruction. Every 16 lines flip to
       the other variant and exercise callers linked directly to this block. */
    ldr r2, [r4]
    tst r2, #16
    ldreq r2, =0xe2866001
    ldrne r2, =0xe2866003
    str r2, [r1]
.else
    ldr r2, [r1]
    str r2, [r1]                       @ byte-identical ARM instruction
.endif
    ldr r6, [r4,#4]
.ifdef MULTI_IRQ
    bl callee
.else
    mov lr, pc
    bx r1
.endif
    str r6, [r4,#4]
    ldr r1, [r4]
    add r1, r1, #1
    str r1, [r4]
ack_irq:
.ifdef MULTI_IRQ
    mov r1, #0x37
.else
    mov r1, #2
.endif
    add r0, r0, #0x200
    strh r1, [r0,#2]
    pop {r0-r6,lr}
    bx lr

callee:
    add r6, r6, #1
    bx lr
.ifdef MULTI_IRQ
divide:
    mov r0, #14
    mov r1, #3
    swi 0x60000                        @ native division call depends on its placement
    bx lr
.endif
    .ltorg
iwram_end:
