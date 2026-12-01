/* Thumb PUSH with LR over translated code: results go to Mode 3 VRAM and the
 * host suite compares them with mGBA (gba-range). */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start

_start:
    b boot
    .space 0xa8
    .ascii "BBP2"
    .space 16

boot:
    ldr r0, =0x04000000
    ldr r1, =0x0403
    strh r1, [r0]
    ldr sp, =0x03007f00

    /* Dummy block at 0x03000400 so subsequent blocks have non-zero cache offsets */
    ldr r0, =0x03000400
    ldr r1, =0xe12fff1e         /* bx lr */
    str r1, [r0]
    mov lr, pc
    bx r0

    /* tgtA at 0x03000500: movs r0, #10; bx lr -> patched via PUSH {lr} to movs r0, #17; bx lr */
    ldr r0, =0x03000500
    ldr r1, =0x4770200a
    str r1, [r0]

    /* tgtB at 0x03000604: movs r0, #20; bx lr -> patched via PUSH {r4, lr} */
    ldr r0, =0x03000604
    ldr r1, =0x47702014
    str r1, [r0]

    /* tgtD at 0x03000700: ARM mov r0, #40; bx lr -> patched via DMA3 triggered by lr of PUSH {r4, lr} */
    ldr r0, =0x03000700
    ldr r1, =0xe3a00028
    str r1, [r0]
    ldr r1, =0xe12fff1e
    str r1, [r0, #4]

    /* DMA3 source word at 0x03000740: ARM mov r0, #47 */
    ldr r0, =0x03000740
    ldr r1, =0xe3a0002f
    str r1, [r0]

    /* tgtF at 0x03000800: ARM mov r0, #60; bx lr */
    ldr r0, =0x03000800
    ldr r1, =0xe3a0003c
    str r1, [r0]
    ldr r1, =0xe12fff1e
    str r1, [r0, #4]

    /* chain_a (0x03000900: b 0x03000920) -> chain_b (0x03000920: mov r0, #50; bx lr) */
    ldr r0, =0x03000900
    ldr r1, =0xea000006
    str r1, [r0]
    ldr r0, =0x03000920
    ldr r1, =0xe3a00032
    str r1, [r0]
    ldr r1, =0xe12fff1e
    str r1, [r0, #4]

    /* self_push_fn at 0x03000a00 (Thumb):
     *   +0: 0xb500 push {lr}      (writes lr to 0x03000a08 when sp=0x03000a0c)
     *   +2: 0x469d mov sp, r3
     *   +4: 0x46c0 nop
     *   +6: 0x46c0 nop            (flushes past ARM7TDMI 4-byte Thumb prefetch!)
     *   +8: 0x201e movs r0, #30   -> overwritten by PUSH {lr} to movs r0, #37 (0x2025)
     *   +a: 0x4710 bx r2
     */
    ldr r0, =0x03000a00
    ldr r1, =0x469db500
    str r1, [r0]
    ldr r1, =0x46c046c0
    str r1, [r0, #4]
    ldr r1, =0x4710201e
    str r1, [r0, #8]

    /* Case A: warm tgtA (10), PUSH {lr} overwrites 0x03000500 -> expect 17 */
    ldr r0, =0x03000501
    mov lr, pc
    bx r0
    ldr r0, =0x03000504
    ldr r1, =0x47702011
    ldr r2, =do_push_lr + 1
    mov lr, pc
    bx r2
    ldr r0, =0x03000501
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #0]

    /* Case B: warm tgtB (20), PUSH {r4, lr} writes r4->0x03000600 (untagged), lr->0x03000604 (tagged) -> expect 27 */
    ldr r0, =0x03000605
    mov lr, pc
    bx r0
    ldr r0, =0x03000608
    ldr r1, =0x4770201b
    ldr r2, =do_push_r4_lr + 1
    mov lr, pc
    bx r2
    ldr r0, =0x03000605
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #2]

    /* Case C: warm self_push_fn (sp=0x03000b04), then run with sp=0x03000a0c -> PUSH {lr} patches +8 -> expect 37 */
    mov r3, sp
    ldr r2, =case_c_ret1
    mov lr, #0
    ldr sp, =0x03000b04
    ldr r0, =0x03000a01
    bx r0
case_c_ret1:
    mov r3, sp
    ldr r2, =case_c_ret2
    ldr lr, =0x47102025
    ldr sp, =0x03000a0c
    ldr r0, =0x03000a01
    bx r0
case_c_ret2:
    ldr r2, =0x06000000
    strh r0, [r2, #4]

    /* Case D: warm tgtD (40), PUSH {r4, lr} writes r4->DMA3DAD, lr->DMA3CNT -> expect 47 */
    ldr r0, =0x03000700
    mov lr, pc
    bx r0
    ldr r0, =0x040000D4
    ldr r1, =0x03000740
    str r1, [r0]
    ldr r0, =0x040000E0
    ldr r1, =0x84000001
    ldr r3, =0x03000700
    ldr r2, =do_push_dma + 1
    mov lr, pc
    bx r2
    ldr r0, =0x03000700
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #6]

    /* Case E: Linked chain RAM_A -> RAM_B retired 3 times -> expect 53 */
    bl call_chain_a
    ldr r1, =0xe3a00033
    ldr r2, =0x03000920
    str r1, [r2]
    bl call_chain_a
    ldr r1, =0xe3a00034
    ldr r2, =0x03000920
    str r1, [r2]
    bl call_chain_a
    ldr r1, =0xe3a00035
    ldr r2, =0x03000920
    str r1, [r2]
    bl call_chain_a
    ldr r2, =0x06000000
    strh r0, [r2, #8]

.global main_loop_hook
main_loop_hook:
    nop
    ldr r0, =0x03000800
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #10]

    ldr r2, =0x04000006
1:  ldrh r3, [r2]
    cmp r3, #160
    blo 1b
2:  ldrh r3, [r2]
    cmp r3, #160
    bhs 2b
    b main_loop_hook

call_chain_a:
    ldr r0, =0x03000900
    bx r0

.ltorg

.thumb
.align 1
do_push_lr:
    mov r3, sp
    mov r12, lr
    mov sp, r0
    mov lr, r1
    push {lr}
    mov sp, r3
    bx r12

do_push_r4_lr:
    mov r3, sp
    mov r12, lr
    mov sp, r0
    mov lr, r1
    movs r4, #0
    push {r4, lr}
    mov sp, r3
    bx r12

do_push_dma:
    mov r2, sp
    mov r12, lr
    mov sp, r0
    mov lr, r1
    adds r4, r3, #0
    push {r4, lr}
    mov sp, r2
    bx r12
