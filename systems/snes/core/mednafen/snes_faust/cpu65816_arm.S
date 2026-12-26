/*
 * BreadBox Compact ARMv6K 65816 & SA-1 Threaded Interpreter (Step D2)
 * Target: Old 3DS ARM11 MPCore (ARMv6K, 16 KiB 4-way L1I / 16 KiB 4-way L1D)
 * Hot .text budget: <= 12 KiB (shared by main 65816 and SA-1).
 *
 * GPL-2.0-or-later.
 */

#if defined(__arm__) && !defined(__thumb__) && defined(BB_SNES_CPU_ARM) && BB_SNES_CPU_ARM

.syntax unified
.arch armv6k
.arm

/* ---- CPU65816ArmState offsets (must match cpu65816_arm_bridge.h) ---- */
.equ OFF_PC_END_DISP,       0
.equ OFF_PC_CYC,            4
.equ OFF_PC_DELTA,          8
.equ OFF_FAST_PAGE_TBL,     12
.equ OFF_IO_CYC,            16
.equ OFF_NEXT_EVENT_CACHE,  20
.equ OFF_DISPATCH_TBL,      24
.equ OFF_MDR,               28
.equ OFF_MEMSEL,            29

.equ OFF_CPUM,              32
.equ OFF_TIMESTAMP_PTR,     36
.equ OFF_NEXT_EVENT_TS_PTR, 40
.equ OFF_RUNNING_MASK_PTR,  44
.equ OFF_PIN_DELAY_PTR,     48
.equ OFF_HALTED_PTR,        52
.equ OFF_MDR_PTR,           56
.equ OFF_COMBINED_NI_PTR,   60

.equ OFF_MEMSEL_PTR,        64
.equ OFF_VECTOR_PULL_PTR,   68
.equ OFF_SLOW_READ,         72
.equ OFF_SLOW_WRITE,        76
.equ OFF_RUN_DMA,           80
.equ OFF_EVENT_HANDLER,     84

.equ OFF_REG_PC,            96
.equ OFF_REG_PBR,           98
.equ OFF_REG_DBR,           99
.equ OFF_REG_C,             100
.equ OFF_REG_X,             102
.equ OFF_REG_Y,             104
.equ OFF_REG_S,             106
.equ OFF_REG_D,             108
.equ OFF_REG_P,             110
.equ OFF_REG_E,             111

/* Halted bit flags (matching CPU_Misc / SA1CPU::CPU_Misc) */
.equ HALTED_WAI,            1
.equ HALTED_STP,            2
.equ HALTED_DMA,            4

/*
 * Fixed ARMv6K Register Map:
 *   r0..r3 : scratch / EA / bus arguments
 *   r4     : pc_ptr (host ptr in current 256B fast PC page, or raw PC if slow)
 *            INVARIANT: PC = (r4 + [r11, #OFF_PC_DELTA]) & 0xFFFF always!
 *   r5     : (E << 24) | (PBR << 16) | (DBR << 8) | P
 *   r6     : C (16-bit accumulator, zero-extended: A=r6[7:0], B=r6[15:8])
 *   r7     : X (16-bit index X, zero-extended; high byte 0 when X_FLAG=1)
 *   r8     : Y (16-bit index Y, zero-extended; high byte 0 when X_FLAG=1)
 *   r9     : (D << 16) | S (Direct Page in [31:16], Stack Pointer in [15:0])
 *   r10    : cycles_left (signed: next_event_cache - timestamp)
 *   r11    : CPU65816ArmState*
 *   r12    : active 256-entry opcode dispatch table pointer
 */

/* Helper macros */
.macro DO_IO reg=r2
    ldr   \reg, [r11, #OFF_IO_CYC]
    sub   r10, r10, \reg
.endm

.macro SET_ZN8 valreg
    bic   r5, r5, #0x82
    lsls  r1, \valreg, #24
    orrmi r5, r5, #0x80
    orreq r5, r5, #0x02
.endm

.macro SET_ZN16 valreg
    bic   r5, r5, #0x82
    lsls  r1, \valreg, #16
    orrmi r5, r5, #0x80
    orreq r5, r5, #0x02
.endm

/* ============================================================================
 * HOT SECTION (<= 12 KiB target, 32-byte aligned)
 * ============================================================================ */
.section .text.cpu65816_hot, "ax", %progbits
.balign 32
.global bb_cpu65816_arm_hot_start
.global bb_cpu65816_arm_hot
.type bb_cpu65816_arm_hot, %function
bb_cpu65816_arm_hot_start:
bb_cpu65816_arm_hot:

/* ---- Scanline EventHandler exit + outer_loop fast path (falls through to next_op!) ---- */
exit_to_events:
    /* Sync timestamp & mdr to CPUM before calling EventHandler */
    ldr   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    sub   r1, r1, r10
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    str   r1, [r2]
    ldrb  r1, [r11, #OFF_MDR]
    ldr   r2, [r11, #OFF_MDR_PTR]
    strb  r1, [r2]

    ldr   r0, [r11, #OFF_CPUM]
    ldr   r3, [r11, #OFF_EVENT_HANDLER]
    blx   r3

    /* Reload timing, mdr, memsel, dispatch table; check irq_watch */
    ldr   r1, [r11, #OFF_MDR_PTR]
    ldrb  r1, [r1]
    strb  r1, [r11, #OFF_MDR]
    ldr   r1, [r11, #OFF_NEXT_EVENT_TS_PTR]
    ldr   r1, [r1]
    str   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    ldr   r2, [r2]
    sub   r10, r1, r2
    ldr   r2, [r11, #OFF_MEMSEL_PTR]
    ldrb  r2, [r2]
    strb  r2, [r11, #OFF_MEMSEL]
    ldr   r12, [r11, #OFF_DISPATCH_TBL]
    ldr   r1, [r11, #OFF_PIN_DELAY_PTR]
    ldr   r1, [r1]
    ldr   r2, [r11, #OFF_COMBINED_NI_PTR]
    ldrb  r2, [r2]
    orrs  r1, r1, r2
    movne r2, #0
    strne r2, [r11, #OFF_PC_END_DISP]

outer_loop:
    ldr   r1, [r11, #OFF_RUNNING_MASK_PTR]
    ldr   r1, [r1]
    cmp   r1, #0
    beq   exit_cpu_run
    ldr   r1, [r11, #OFF_HALTED_PTR]
    ldrb  r0, [r1]
    cmp   r0, #0
    bne   outer_loop_halted

/* ---- Top of instruction dispatch loop (9 ARMv6K instructions!) ---- */
.balign 32
next_op:
    cmp   r10, #0
    ble   exit_to_events
    ldmia r11, {r1, r2}         /* r1 = pc_end_disp (0 if slow/irq), r2 = pc_cyc */
    cmp   r4, r1
    bhs   slow_fetch_or_irq
    ldrb  r0, [r4], #1
    sub   r10, r10, r2
    strb  r0, [r11, #OFF_MDR]
    ldr   pc, [r12, r0, lsl #2]

/* ---- Fast operand fetch helpers (preserve r3 on fast path) ---- */
fetch8:
    ldmia r11, {r1, r2}
    cmp   r4, r1
    bhs   slow_fetch8
    ldrb  r0, [r4], #1
    sub   r10, r10, r2
    strb  r0, [r11, #OFF_MDR]
    bx    lr

fetch16:
    ldmia r11, {r1, r2}
    add   r3, r4, #1
    cmp   r3, r1
    bhs   slow_fetch16
    ldrb  r0, [r4], #1
    ldrb  r3, [r4], #1
    sub   r10, r10, r2, lsl #1
    strb  r3, [r11, #OFF_MDR]
    orr   r0, r0, r3, lsl #8
    bx    lr

/* ---- Fast memory read/write helpers ---- */
/* read8: r0 = addr -> r0 = byte; clobbers r1, r2, r3 */
read8:
    mov   r1, r0, lsr #8
    uxth  r1, r1
    ldr   r3, [r11, #OFF_FAST_PAGE_TBL]
    ldr   r2, [r3, r1, lsl #2]
    ands  r3, r2, #0x0F
    beq   slow_read8
    cmp   r3, #1
    ldrbeq r3, [r11, #OFF_MEMSEL]
    bic   r2, r2, #0xFF
    and   r1, r0, #0xFF
    sub   r10, r10, r3
    ldrb  r0, [r2, r1]
    strb  r0, [r11, #OFF_MDR]
    bx    lr

/* read16: r0 = addr -> r0 = uint16 (unmasked addr+1); clobbers r1, r2, r3 */
read16:
    and   r1, r0, #0xFF
    cmp   r1, #0xFF
    beq   read16_cross
    mov   r2, r0, lsr #8
    uxth  r2, r2
    ldr   r3, [r11, #OFF_FAST_PAGE_TBL]
    ldr   r2, [r3, r2, lsl #2]
    ands  r3, r2, #0x0F
    beq   slow_read16
    cmp   r3, #1
    ldrbeq r3, [r11, #OFF_MEMSEL]
    bic   r2, r2, #0xFF
    sub   r10, r10, r3, lsl #1
    add   r2, r2, r1
    ldrb  r0, [r2]
    ldrb  r3, [r2, #1]
    strb  r3, [r11, #OFF_MDR]
    orr   r0, r0, r3, lsl #8
    bx    lr

/* write8: r0 = addr, r1 = byte; clobbers r0, r1, r2, r3 */
write8:
    mov   r2, r0, lsr #8
    uxth  r2, r2
    ldr   r3, [r11, #OFF_FAST_PAGE_TBL]
    ldr   r2, [r3, r2, lsl #2]
    strb  r1, [r11, #OFF_MDR]
    ands  r3, r2, #0xF0
    beq   slow_write8
    bic   r2, r2, #0xFF
    and   r0, r0, #0xFF
    sub   r10, r10, r3, lsr #4
    strb  r1, [r2, r0]
    bx    lr

write8_next:
    adr   lr, next_op
    b     write8

/* write16: r0 = addr, r1 = uint16 (lo at addr, hi at addr+1); clobbers r0..r3 */
write16:
    and   r2, r0, #0xFF
    cmp   r2, #0xFF
    beq   write16_cross
    mov   r3, r0, lsr #8
    uxth  r3, r3
    ldr   r2, [r11, #OFF_FAST_PAGE_TBL]
    ldr   r2, [r2, r3, lsl #2]
    ands  r3, r2, #0xF0
    beq   slow_write16
    bic   r2, r2, #0xFF
    and   r0, r0, #0xFF
    sub   r10, r10, r3, lsr #3
    add   r2, r2, r0
    strb  r1, [r2]
    lsr   r1, r1, #8
    strb  r1, [r2, #1]
    strb  r1, [r11, #OFF_MDR]
    bx    lr

write16_next:
    adr   lr, next_op
    b     write16

/* ---- Stack helpers ---- */
/* push8: r1 = byte */
push8:
    uxth  r0, r9
    sub   r2, r9, #1
    pkhbt r9, r2, r9
    b     write8

/* push16: r1 = uint16 (hi pushed first, lo second) */
push16:
    push  {r1, lr}
    uxth  r0, r9
    sub   r2, r9, #1
    pkhbt r9, r2, r9
    lsr   r1, r1, #8
    bl    write8
    pop   {r1, lr}
    uxtb  r1, r1
    b     push8

/* pull8 -> r0 = byte */
pull8:
    add   r0, r9, #1
    pkhbt r9, r0, r9
    uxth  r0, r9
    b     read8

/* pull16 -> r0 = uint16 (lo pulled first, hi second) */
pull16:
    push  {r3, lr}
    bl    pull8
    str   r0, [sp]
    bl    pull8
    ldr   r1, [sp]
    orr   r0, r1, r0, lsl #8
    pop   {r3, pc}

/* ---- Set PC helper (r0 = new 16-bit PC) ---- */
set_pc_next:
    uxth  r4, r0
    mov   r1, #0
    str   r1, [r11, #OFF_PC_DELTA]
    str   r1, [r11, #OFF_PC_END_DISP]
    b     next_op

/* ---- Addressing mode helpers (return EA in r0) ---- */
/* Leaf EAs: inline fast fetch8/fetch16 -> zero stack push/pop on hot path! */
ea_dp:
    ldmia r11, {r1, r2}
    cmp   r4, r1
    bhs   ea_dp_slow
    ldrb  r0, [r4], #1
    sub   r10, r10, r2
    strb  r0, [r11, #OFF_MDR]
ea_dp_add:
    tst   r9, #0x00FF0000
    ldrne r2, [r11, #OFF_IO_CYC]
    subne r10, r10, r2
    add   r0, r0, r9, lsr #16
    uxth  r0, r0
    bx    lr

ea_dpx:
    ldmia r11, {r1, r2}
    cmp   r4, r1
    bhs   ea_dpx_slow
    ldrb  r0, [r4], #1
    sub   r10, r10, r2
    strb  r0, [r11, #OFF_MDR]
ea_dpx_add:
    ldr   r2, [r11, #OFF_IO_CYC]
    tst   r9, #0x00FF0000
    subne r10, r10, r2
    sub   r10, r10, r2
    add   r0, r0, r9, lsr #16
    add   r0, r0, r7
    uxth  r0, r0
    bx    lr

ea_dpy:
    ldmia r11, {r1, r2}
    cmp   r4, r1
    bhs   ea_dpy_slow
    ldrb  r0, [r4], #1
    sub   r10, r10, r2
    strb  r0, [r11, #OFF_MDR]
ea_dpy_add:
    ldr   r2, [r11, #OFF_IO_CYC]
    tst   r9, #0x00FF0000
    subne r10, r10, r2
    sub   r10, r10, r2
    add   r0, r0, r9, lsr #16
    add   r0, r0, r8
    uxth  r0, r0
    bx    lr

ea_ab:
    ldmia r11, {r1, r2}
    add   r3, r4, #1
    cmp   r3, r1
    bhs   ea_ab_slow
    ldrb  r0, [r4], #1
    ldrb  r3, [r4], #1
    sub   r10, r10, r2, lsl #1
    strb  r3, [r11, #OFF_MDR]
    orr   r0, r0, r3, lsl #8
ea_ab_bank:
    and   r1, r5, #0xFF00
    orr   r0, r0, r1, lsl #8
    bx    lr

ea_abx_u:
    ldmia r11, {r1, r2}
    add   r3, r4, #1
    cmp   r3, r1
    bhs   ea_abx_u_slow
    ldrb  r0, [r4], #1
    ldrb  r3, [r4], #1
    sub   r10, r10, r2, lsl #1
    strb  r3, [r11, #OFF_MDR]
    orr   r0, r0, r3, lsl #8
ea_abx_u_add:
    and   r1, r5, #0xFF00
    orr   r0, r0, r1, lsl #8
    DO_IO r2
    add   r0, r0, r7
    bic   r0, r0, #0xFF000000
    bx    lr

ea_abx_c:
    ldmia r11, {r1, r2}
    add   r3, r4, #1
    cmp   r3, r1
    bhs   ea_abx_c_slow
    ldrb  r0, [r4], #1
    ldrb  r3, [r4], #1
    sub   r10, r10, r2, lsl #1
    strb  r3, [r11, #OFF_MDR]
    orr   r0, r0, r3, lsl #8
ea_abx_c_add:
    and   r1, r5, #0xFF00
    orr   r0, r0, r1, lsl #8
    add   r1, r0, r7
    eor   r2, r1, r0
    tst   r2, #0x100
    ldrne r2, [r11, #OFF_IO_CYC]
    subne r10, r10, r2
    bic   r0, r1, #0xFF000000
    bx    lr

ea_aby_u:
    ldmia r11, {r1, r2}
    add   r3, r4, #1
    cmp   r3, r1
    bhs   ea_aby_u_slow
    ldrb  r0, [r4], #1
    ldrb  r3, [r4], #1
    sub   r10, r10, r2, lsl #1
    strb  r3, [r11, #OFF_MDR]
    orr   r0, r0, r3, lsl #8
ea_aby_u_add:
    and   r1, r5, #0xFF00
    orr   r0, r0, r1, lsl #8
    DO_IO r2
    add   r0, r0, r8
    bic   r0, r0, #0xFF000000
    bx    lr

ea_aby_c:
    ldmia r11, {r1, r2}
    add   r3, r4, #1
    cmp   r3, r1
    bhs   ea_aby_c_slow
    ldrb  r0, [r4], #1
    ldrb  r3, [r4], #1
    sub   r10, r10, r2, lsl #1
    strb  r3, [r11, #OFF_MDR]
    orr   r0, r0, r3, lsl #8
ea_aby_c_add:
    and   r1, r5, #0xFF00
    orr   r0, r0, r1, lsl #8
    add   r1, r0, r8
    eor   r2, r1, r0
    tst   r2, #0x100
    ldrne r2, [r11, #OFF_IO_CYC]
    subne r10, r10, r2
    bic   r0, r1, #0xFF000000
    bx    lr

ea_sr:
    ldmia r11, {r1, r2}
    cmp   r4, r1
    bhs   ea_sr_slow
    ldrb  r0, [r4], #1
    sub   r10, r10, r2
    strb  r0, [r11, #OFF_MDR]
ea_sr_add:
    DO_IO r2
    add   r0, r0, r9
    uxth  r0, r0
    bx    lr

/* Multi-step EAs (8-byte aligned stack push) */
ea_abl:
    push  {r3, lr}
    bl    fetch16
    str   r0, [sp]
    bl    fetch8
    ldr   r1, [sp]
    orr   r0, r1, r0, lsl #16
    pop   {r3, pc}

ea_ablx:
    push  {r3, lr}
    bl    ea_abl
    add   r0, r0, r7
    bic   r0, r0, #0xFF000000
    pop   {r3, pc}

/* Helper: read16_wrap16_bank0 (r0 = uint16 ptr in bank 0 -> r0 = uint16 value) */
read16_bank0_wrap:
    push  {r0, r1, r2, lr}
    bl    read8
    str   r0, [sp, #4]
    ldr   r0, [sp]
    add   r0, r0, #1
    uxth  r0, r0
    bl    read8
    ldr   r1, [sp, #4]
    orr   r0, r1, r0, lsl #8
    add   sp, sp, #12
    pop   {pc}

ea_ind:
    push  {r3, lr}
    bl    ea_dp
    bl    read16_bank0_wrap
    and   r1, r5, #0xFF00
    orr   r0, r0, r1, lsl #8
    pop   {r3, pc}

ea_ix:
    push  {r3, lr}
    bl    ea_dpx
    bl    read16_bank0_wrap
    and   r1, r5, #0xFF00
    orr   r0, r0, r1, lsl #8
    pop   {r3, pc}

ea_iy_u:
    push  {r3, lr}
    bl    ea_ind
    DO_IO r2
    add   r0, r0, r8
    bic   r0, r0, #0xFF000000
    pop   {r3, pc}

ea_iy_c:
    push  {r3, lr}
    bl    ea_ind
    add   r1, r0, r8
    eor   r2, r1, r0
    tst   r2, #0x100
    ldrne r2, [r11, #OFF_IO_CYC]
    subne r10, r10, r2
    bic   r0, r1, #0xFF000000
    pop   {r3, pc}

ea_indl:
    push  {r0, r1, r2, lr}
    bl    ea_dp
    str   r0, [sp]              /* eadp */
    bl    read8
    str   r0, [sp, #4]          /* lo */
    ldr   r0, [sp]
    add   r0, r0, #1
    uxth  r0, r0
    str   r0, [sp]
    bl    read8
    ldr   r1, [sp, #4]
    orr   r1, r1, r0, lsl #8
    str   r1, [sp, #4]
    ldr   r0, [sp]
    add   r0, r0, #1
    uxth  r0, r0
    bl    read8
    ldr   r1, [sp, #4]
    orr   r0, r1, r0, lsl #16
    add   sp, sp, #12
    pop   {pc}

ea_ily:
    push  {r3, lr}
    bl    ea_indl
    add   r0, r0, r8
    bic   r0, r0, #0xFF000000
    pop   {r3, pc}

ea_sriy:
    push  {r3, lr}
    bl    ea_sr
    bl    read16_bank0_wrap
    and   r1, r5, #0xFF00
    orr   r0, r0, r1, lsl #8
    DO_IO r2
    add   r0, r0, r8
    bic   r0, r0, #0xFF000000
    pop   {r3, pc}

/* ---- Core ALU Bodies (r0 = operand) ---- */
alu_lda8:
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

alu_lda16:
    mov   r6, r0
    SET_ZN16 r6
    b     next_op

alu_ora8:
    orr   r6, r6, r0
    SET_ZN8 r6
    b     next_op

alu_ora16:
    orr   r6, r6, r0
    SET_ZN16 r6
    b     next_op

alu_and8:
    and   r0, r0, r6
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

alu_and16:
    and   r6, r6, r0
    SET_ZN16 r6
    b     next_op

alu_eor8:
    eor   r6, r6, r0
    SET_ZN8 r6
    b     next_op

alu_eor16:
    eor   r6, r6, r0
    SET_ZN16 r6
    b     next_op

alu_cmp8:
    lsl   r1, r6, #24
alu_cmp8_r1:
    subs  r1, r1, r0, lsl #24
    bic   r5, r5, #0x83
    orrmi r5, r5, #0x80
    orreq r5, r5, #0x02
    orrcs r5, r5, #0x01
    b     next_op

alu_cmp16:
    lsl   r1, r6, #16
alu_cmp16_r1:
    subs  r1, r1, r0, lsl #16
    bic   r5, r5, #0x83
    orrmi r5, r5, #0x80
    orreq r5, r5, #0x02
    orrcs r5, r5, #0x01
    b     next_op

alu_cpx8:
    lsl   r1, r7, #24
    b     alu_cmp8_r1
alu_cpx16:
    lsl   r1, r7, #16
    b     alu_cmp16_r1
alu_cpy8:
    lsl   r1, r8, #24
    b     alu_cmp8_r1
alu_cpy16:
    lsl   r1, r8, #16
    b     alu_cmp16_r1

alu_ldx8:
    mov   r7, r0
    SET_ZN8 r7
    b     next_op
alu_ldx16:
    mov   r7, r0
    SET_ZN16 r7
    b     next_op
alu_ldy8:
    mov   r8, r0
    SET_ZN8 r8
    b     next_op
alu_ldy16:
    mov   r8, r0
    SET_ZN16 r8
    b     next_op

alu_adc8:
    tst   r5, #0x08
    bne   adc8_bcd_cold
alu_adc8_bin:
    mvn   r2, #0xFF000000       /* 0x00FFFFFF */
    orr   r2, r2, r6, lsl #24   /* (A << 24) | 0x00FFFFFF */
    movs  r3, r5, lsr #1        /* ARM C = P.C */
    adcs  r1, r2, r0, lsl #24
    bic   r5, r5, #0xC3
    orrmi r5, r5, #0x80
    orrvs r5, r5, #0x40
    orrcs r5, r5, #0x01
    lsrs  r1, r1, #24
    orreq r5, r5, #0x02
    bic   r6, r6, #0xFF
    orr   r6, r6, r1
    b     next_op

alu_adc16:
    tst   r5, #0x08
    bne   adc16_bcd_cold
alu_adc16_bin:
    mvn   r2, #0
    lsr   r2, r2, #16           /* 0x0000FFFF */
    orr   r2, r2, r6, lsl #16
    movs  r3, r5, lsr #1
    adcs  r1, r2, r0, lsl #16
    bic   r5, r5, #0xC3
    orrmi r5, r5, #0x80
    orrvs r5, r5, #0x40
    orrcs r5, r5, #0x01
    lsrs  r6, r1, #16
    orreq r5, r5, #0x02
    b     next_op

alu_sbc8:
    tst   r5, #0x08
    bne   sbc8_bcd_cold
    eor   r0, r0, #0xFF
    b     alu_adc8_bin

alu_sbc16:
    tst   r5, #0x08
    bne   sbc16_bcd_cold
    mvn   r0, r0
    b     alu_adc16_bin

alu_bit8_imm:
    bic   r5, r5, #0x02
    and   r1, r6, #0xFF
    tst   r1, r0
    orreq r5, r5, #0x02
    b     next_op

alu_bit16_imm:
    bic   r5, r5, #0x02
    tst   r6, r0
    orreq r5, r5, #0x02
    b     next_op

alu_bit8:
    bic   r5, r5, #0xC2
    and   r1, r6, #0xFF
    tst   r1, r0
    orreq r5, r5, #0x02
    and   r1, r0, #0xC0
    orr   r5, r5, r1
    b     next_op

alu_bit16:
    bic   r5, r5, #0xC2
    tst   r6, r0
    orreq r5, r5, #0x02
    lsr   r1, r0, #8
    and   r1, r1, #0xC0
    orr   r5, r5, r1
    b     next_op

/* ---- RMW Bodies (r0 = EA) ---- */
/* Common 16-bit RMW epilogue: push {r0, lr} on entry to rmw_*16, branch here! */
rmw16_write_next:
    /* r0 = new val16, [sp] = ea, [sp+4] = saved lr (unused, jumping to next_op!) */
    str   r0, [sp, #4]          /* store val16 into slot 1 */
    lsr   r1, r0, #8            /* hi byte */
    ldr   r0, [sp]              /* ea */
    add   r0, r0, #1            /* ea + 1 */
    bl    write8
    pop   {r0, r1}              /* r0 = ea, r1 = val16 */
    uxtb  r1, r1                /* lo byte */
    b     write8_next

rmw_asl8:
    push  {r0, lr}
    bl    read8
    DO_IO r2
    bic   r5, r5, #0x01
    orr   r5, r5, r0, lsr #7
    lsl   r0, r0, #1
    uxtb  r0, r0
    SET_ZN8 r0
    mov   r1, r0
    pop   {r0, lr}
    b     write8_next

rmw_asl16:
    push  {r0, lr}
    bl    read16
    DO_IO r2
    bic   r5, r5, #0x01
    orr   r5, r5, r0, lsr #15
    lsl   r0, r0, #1
    uxth  r0, r0
    SET_ZN16 r0
    b     rmw16_write_next

rmw_lsr8:
    push  {r0, lr}
    bl    read8
    DO_IO r2
    bic   r5, r5, #0x01
    and   r1, r0, #1
    orr   r5, r5, r1
    lsr   r0, r0, #1
    SET_ZN8 r0
    mov   r1, r0
    pop   {r0, lr}
    b     write8_next

rmw_lsr16:
    push  {r0, lr}
    bl    read16
    DO_IO r2
    bic   r5, r5, #0x01
    and   r1, r0, #1
    orr   r5, r5, r1
    lsr   r0, r0, #1
    SET_ZN16 r0
    b     rmw16_write_next

rmw_rol8:
    push  {r0, lr}
    bl    read8
    DO_IO r2
    and   r2, r5, #1            /* old C */
    bic   r5, r5, #0x01
    orr   r5, r5, r0, lsr #7    /* new C */
    orr   r0, r2, r0, lsl #1
    uxtb  r0, r0
    SET_ZN8 r0
    mov   r1, r0
    pop   {r0, lr}
    b     write8_next

rmw_rol16:
    push  {r0, lr}
    bl    read16
    DO_IO r2
    and   r2, r5, #1
    bic   r5, r5, #0x01
    orr   r5, r5, r0, lsr #15
    orr   r0, r2, r0, lsl #1
    uxth  r0, r0
    SET_ZN16 r0
    b     rmw16_write_next

rmw_ror8:
    push  {r0, lr}
    bl    read8
    DO_IO r2
    and   r2, r5, #1            /* old C */
    bic   r5, r5, #0x01
    and   r1, r0, #1
    orr   r5, r5, r1            /* new C */
    lsr   r0, r0, #1
    orr   r0, r0, r2, lsl #7
    SET_ZN8 r0
    mov   r1, r0
    pop   {r0, lr}
    b     write8_next

rmw_ror16:
    push  {r0, lr}
    bl    read16
    DO_IO r2
    and   r2, r5, #1
    bic   r5, r5, #0x01
    and   r1, r0, #1
    orr   r5, r5, r1
    lsr   r0, r0, #1
    orr   r0, r0, r2, lsl #15
    SET_ZN16 r0
    b     rmw16_write_next

rmw_inc8:
    push  {r0, lr}
    bl    read8
    DO_IO r2
    add   r0, r0, #1
    uxtb  r0, r0
    SET_ZN8 r0
    mov   r1, r0
    pop   {r0, lr}
    b     write8_next

rmw_inc16:
    push  {r0, lr}
    bl    read16
    DO_IO r2
    add   r0, r0, #1
    uxth  r0, r0
    SET_ZN16 r0
    b     rmw16_write_next

rmw_dec8:
    push  {r0, lr}
    bl    read8
    DO_IO r2
    sub   r0, r0, #1
    uxtb  r0, r0
    SET_ZN8 r0
    mov   r1, r0
    pop   {r0, lr}
    b     write8_next

rmw_dec16:
    push  {r0, lr}
    bl    read16
    DO_IO r2
    sub   r0, r0, #1
    uxth  r0, r0
    SET_ZN16 r0
    b     rmw16_write_next

rmw_tsb8:
    push  {r0, lr}
    bl    read8
    DO_IO r2
    bic   r5, r5, #0x02
    and   r2, r6, #0xFF
    tst   r0, r2
    orreq r5, r5, #0x02
    orr   r1, r0, r2
    pop   {r0, lr}
    b     write8_next

rmw_tsb16:
    push  {r0, lr}
    bl    read16
    DO_IO r2
    bic   r5, r5, #0x02
    tst   r0, r6
    orreq r5, r5, #0x02
    orr   r0, r0, r6
    b     rmw16_write_next

rmw_trb8:
    push  {r0, lr}
    bl    read8
    DO_IO r2
    bic   r5, r5, #0x02
    and   r2, r6, #0xFF
    tst   r0, r2
    orreq r5, r5, #0x02
    bic   r1, r0, r2
    pop   {r0, lr}
    b     write8_next

rmw_trb16:
    push  {r0, lr}
    bl    read16
    DO_IO r2
    bic   r5, r5, #0x02
    tst   r0, r6
    orreq r5, r5, #0x02
    bic   r0, r0, r6
    b     rmw16_write_next

/* ---- Accumulator RMW ops ---- */
op_0A_m8:   /* ASL A (8) */
    DO_IO r2
    and   r0, r6, #0xFF
    bic   r5, r5, #0x01
    orr   r5, r5, r0, lsr #7
    lsl   r0, r0, #1
    uxtb  r0, r0
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

op_0A_m16:  /* ASL A (16) */
    DO_IO r2
    bic   r5, r5, #0x01
    orr   r5, r5, r6, lsr #15
    lsl   r6, r6, #1
    uxth  r6, r6
    SET_ZN16 r6
    b     next_op

op_4A_m8:   /* LSR A (8) */
    DO_IO r2
    and   r0, r6, #0xFF
    bic   r5, r5, #0x01
    and   r1, r0, #1
    orr   r5, r5, r1
    lsr   r0, r0, #1
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

op_4A_m16:  /* LSR A (16) */
    DO_IO r2
    bic   r5, r5, #0x01
    and   r1, r6, #1
    orr   r5, r5, r1
    lsr   r6, r6, #1
    SET_ZN16 r6
    b     next_op

op_2A_m8:   /* ROL A (8) */
    DO_IO r2
    and   r0, r6, #0xFF
    and   r2, r5, #1
    bic   r5, r5, #0x01
    orr   r5, r5, r0, lsr #7
    orr   r0, r2, r0, lsl #1
    uxtb  r0, r0
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

op_2A_m16:  /* ROL A (16) */
    DO_IO r2
    and   r2, r5, #1
    bic   r5, r5, #0x01
    orr   r5, r5, r6, lsr #15
    orr   r6, r2, r6, lsl #1
    uxth  r6, r6
    SET_ZN16 r6
    b     next_op

op_6A_m8:   /* ROR A (8) */
    DO_IO r2
    and   r0, r6, #0xFF
    and   r2, r5, #1
    bic   r5, r5, #0x01
    and   r1, r0, #1
    orr   r5, r5, r1
    lsr   r0, r0, #1
    orr   r0, r0, r2, lsl #7
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

op_6A_m16:  /* ROR A (16) */
    DO_IO r2
    and   r2, r5, #1
    bic   r5, r5, #0x01
    and   r1, r6, #1
    orr   r5, r5, r1
    lsr   r6, r6, #1
    orr   r6, r6, r2, lsl #15
    SET_ZN16 r6
    b     next_op

op_1A_m8:   /* INC A (8) */
    DO_IO r2
    add   r0, r6, #1
    uxtb  r0, r0
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

op_1A_m16:  /* INC A (16) */
    DO_IO r2
    add   r6, r6, #1
    uxth  r6, r6
    SET_ZN16 r6
    b     next_op

op_3A_m8:   /* DEC A (8) */
    DO_IO r2
    sub   r0, r6, #1
    uxtb  r0, r0
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

op_3A_m16:  /* DEC A (16) */
    DO_IO r2
    sub   r6, r6, #1
    uxth  r6, r6
    SET_ZN16 r6
    b     next_op

/* ---- Index INC/DEC ---- */
op_E8_x8:   DO_IO r2; add r7, r7, #1; uxtb r7, r7; SET_ZN8 r7; b next_op
op_E8_x16:  DO_IO r2; add r7, r7, #1; uxth r7, r7; SET_ZN16 r7; b next_op
op_C8_x8:   DO_IO r2; add r8, r8, #1; uxtb r8, r8; SET_ZN8 r8; b next_op
op_C8_x16:  DO_IO r2; add r8, r8, #1; uxth r8, r8; SET_ZN16 r8; b next_op
op_CA_x8:   DO_IO r2; sub r7, r7, #1; uxtb r7, r7; SET_ZN8 r7; b next_op
op_CA_x16:  DO_IO r2; sub r7, r7, #1; uxth r7, r7; SET_ZN16 r7; b next_op
op_88_x8:   DO_IO r2; sub r8, r8, #1; uxtb r8, r8; SET_ZN8 r8; b next_op
op_88_x16:  DO_IO r2; sub r8, r8, #1; uxth r8, r8; SET_ZN16 r8; b next_op

/* ---- Transfers & Exchange ---- */
op_AA_x8:   DO_IO r2; uxtb r7, r6; SET_ZN8 r7; b next_op
op_AA_x16:  DO_IO r2; mov  r7, r6; SET_ZN16 r7; b next_op
op_A8_x8:   DO_IO r2; uxtb r8, r6; SET_ZN8 r8; b next_op
op_A8_x16:  DO_IO r2; mov  r8, r6; SET_ZN16 r8; b next_op
op_BA_x8:   DO_IO r2; uxtb r7, r9; SET_ZN8 r7; b next_op
op_BA_x16:  DO_IO r2; uxth r7, r9; SET_ZN16 r7; b next_op
op_9B_x8:   DO_IO r2; mov  r8, r7; SET_ZN8 r8; b next_op
op_9B_x16:  DO_IO r2; mov  r8, r7; SET_ZN16 r8; b next_op
op_BB_x8:   DO_IO r2; mov  r7, r8; SET_ZN8 r7; b next_op
op_BB_x16:  DO_IO r2; mov  r7, r8; SET_ZN16 r7; b next_op
op_8A_m8:   DO_IO r2; uxtb r0, r7; bic r6, r6, #0xFF; orr r6, r6, r0; SET_ZN8 r0; b next_op
op_8A_m16:  DO_IO r2; mov  r6, r7; SET_ZN16 r6; b next_op
op_98_m8:   DO_IO r2; uxtb r0, r8; bic r6, r6, #0xFF; orr r6, r6, r0; SET_ZN8 r0; b next_op
op_98_m16:  DO_IO r2; mov  r6, r8; SET_ZN16 r6; b next_op

op_5B:      /* TCD */
    DO_IO r2
    pkhbt r9, r9, r6, lsl #16
    SET_ZN16 r6
    b     next_op

op_7B:      /* TDC */
    DO_IO r2
    lsr   r6, r9, #16
    SET_ZN16 r6
    b     next_op

op_3B:      /* TSC */
    DO_IO r2
    uxth  r6, r9
    SET_ZN16 r6
    b     next_op

op_1B:      /* TCS (checks E!) */
    DO_IO r2
    mov   r0, r6
    tst   r5, #(1 << 24)
    uxtbne r0, r0
    orrne r0, r0, #0x100
    pkhbt r9, r0, r9
    b     next_op

op_9A:      /* TXS (checks E!) */
    DO_IO r2
    mov   r0, r7
    tst   r5, #(1 << 24)
    uxtbne r0, r0
    orrne r0, r0, #0x100
    pkhbt r9, r0, r9
    b     next_op

op_EB:      /* XBA */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    rev16 r6, r6
    uxth  r6, r6
    SET_ZN8 r6
    b     next_op

/* ---- Flag ops ---- */
op_18: DO_IO r2; bic r5, r5, #0x01; b next_op  /* CLC */
op_38: DO_IO r2; orr r5, r5, #0x01; b next_op  /* SEC */
op_58: DO_IO r2; bic r5, r5, #0x04; b next_op  /* CLI */
op_78: DO_IO r2; orr r5, r5, #0x04; b next_op  /* SEI */
op_B8: DO_IO r2; bic r5, r5, #0x40; b next_op  /* CLV */
op_D8: DO_IO r2; bic r5, r5, #0x08; b next_op  /* CLD */
op_F8: DO_IO r2; orr r5, r5, #0x08; b next_op  /* SED */
op_EA: DO_IO r2; b next_op                     /* NOP */

op_C2:      /* REP */
    bl    fetch8
    DO_IO r2
    bic   r5, r5, r0
    b     select_dispatch_next

op_E2:      /* SEP */
    bl    fetch8
    DO_IO r2
    orr   r5, r5, r0
    tst   r5, #0x10
    uxtbne r7, r7
    uxtbne r8, r8
    b     select_dispatch_next

/* ---- Stack Push/Pull ops ---- */
op_48_m8:   DO_IO r2; uxtb r1, r6; bl push8;  b next_op
op_48_m16:  DO_IO r2; mov  r1, r6; bl push16; b next_op
op_DA_x8:   DO_IO r2; mov  r1, r7; bl push8;  b next_op
op_DA_x16:  DO_IO r2; mov  r1, r7; bl push16; b next_op
op_5A_x8:   DO_IO r2; mov  r1, r8; bl push8;  b next_op
op_5A_x16:  DO_IO r2; mov  r1, r8; bl push16; b next_op
op_08:      DO_IO r2; uxtb r1, r5; bl push8;  b next_op            /* PHP */
op_8B:      DO_IO r2; uxtb r1, r5, ror #8;  bl push8; b next_op    /* PHB */
op_4B:      DO_IO r2; uxtb r1, r5, ror #16; bl push8; b next_op    /* PHK */
op_0B:      DO_IO r2; lsr  r1, r9, #16;     bl push16; b next_op   /* PHD */

op_F4:      /* PEA */
    bl    fetch16
    mov   r1, r0
    bl    push16
    b     next_op

op_D4:      /* PEI */
    bl    ea_ind
    uxth  r1, r0
    bl    push16
    b     next_op

op_62:      /* PER */
    bl    fetch16
    DO_IO r2
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    add   r1, r1, r0
    uxth  r1, r1
    bl    push16
    b     next_op

op_68_m8:   /* PLA (8) */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull8
    b     alu_lda8

op_68_m16:  /* PLA (16) */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull16
    b     alu_lda16

op_FA_x8:   /* PLX (8) */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull8
    b     alu_ldx8

op_FA_x16:  /* PLX (16) */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull16
    b     alu_ldx16

op_7A_x8:   /* PLY (8) */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull8
    b     alu_ldy8

op_7A_x16:  /* PLY (16) */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull16
    b     alu_ldy16

op_AB:      /* PLB */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull8
    bic   r5, r5, #0xFF00
    orr   r5, r5, r0, lsl #8
    SET_ZN8 r0
    b     next_op

op_2B:      /* PLD */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull16
    pkhbt r9, r9, r0, lsl #16
    SET_ZN16 r0
    b     next_op

op_28:      /* PLP */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull8
    bic   r5, r5, #0xFF
    orr   r5, r5, r0
    tst   r5, #0x10
    uxtbne r7, r7
    uxtbne r8, r8
    b     select_dispatch_next

/* ---- Branches (zero-bl fast path with inline ldrsb + intra-page fast check!) ---- */
branch_not_taken:
    ldmia r11, {r1, r2}
    cmp   r4, r1
    bhs   branch_not_taken_slow
    ldrb  r0, [r4], #1
    sub   r10, r10, r2
    strb  r0, [r11, #OFF_MDR]
    b     next_op

branch_taken:
    ldmia r11, {r1, r2}
    cmp   r4, r1
    bhs   branch_taken_slow
    ldrsb r0, [r4], #1
    strb  r0, [r11, #OFF_MDR]
    ldr   r3, [r11, #OFF_IO_CYC]
    add   r2, r2, r3
    sub   r10, r10, r2
    add   r3, r4, r0
    sub   r1, r1, #1
    eor   r1, r1, r3
    lsrs  r1, r1, #8
    moveq r4, r3
    beq   next_op
    ldr   r2, [r11, #OFF_PC_DELTA]
    add   r0, r3, r2
    b     set_pc_next

.macro BXX_OP code, mask, cond_taken
op_\code:
    tst   r5, #\mask
    b\cond_taken branch_taken
    b     branch_not_taken
.endm

BXX_OP 10, 0x80, eq   /* BPL */
BXX_OP 30, 0x80, ne   /* BMI */
BXX_OP 50, 0x40, eq   /* BVC */
BXX_OP 70, 0x40, ne   /* BVS */
BXX_OP 90, 0x01, eq   /* BCC */
BXX_OP B0, 0x01, ne   /* BCS */
BXX_OP D0, 0x02, eq   /* BNE */
BXX_OP F0, 0x02, ne   /* BEQ */

op_80:      /* BRA */
    b     branch_taken

op_82:      /* BRL */
    bl    fetch16
    DO_IO r2
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    add   r0, r0, r1
    b     set_pc_next

/* ---- Jumps, Calls, Returns ---- */
op_4C:      /* JMP a */
    bl    fetch16
    b     set_pc_next

op_6C:      /* JMP (a) */
    bl    fetch16
    bl    read16
    b     set_pc_next

op_7C:      /* JMP (a,x) — PBR bank, wrap within bank! */
    bl    fetch16
    DO_IO r2
    add   r0, r0, r7
    uxth  r0, r0
    b     jmp_pbr_ind

op_5C:      /* JML al */
    bl    fetch16
    push  {r0, lr}
    bl    fetch8
    bic   r5, r5, #0x00FF0000
    orr   r5, r5, r0, lsl #16
    pop   {r0, lr}
    b     set_pc_next

op_DC:      /* JML [a] — bank 0, unmasked +1/+2 */
    bl    fetch16
    push  {r0, r1}
    bl    read16
    str   r0, [sp, #4]          /* new PC */
    ldr   r0, [sp]
    add   r0, r0, #2
    bic   r0, r0, #0xFF000000
    bl    read8
    bic   r5, r5, #0x00FF0000
    orr   r5, r5, r0, lsl #16
    ldr   r0, [sp, #4]          /* r0 = new PC */
    add   sp, sp, #8
    b     set_pc_next

op_20:      /* JSR a */
    bl    fetch16
    push  {r0, lr}
    DO_IO r2
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    sub   r1, r1, #1
    uxth  r1, r1
    bl    push16
    pop   {r0, lr}
    b     set_pc_next

op_22:      /* JSL al */
    bl    fetch16
    push  {r0, r1}              /* [sp] = npc */
    uxtb  r1, r5, ror #16       /* PBR */
    bl    push8
    DO_IO r2
    bl    fetch8                /* new PBR */
    bic   r5, r5, #0x00FF0000
    orr   r5, r5, r0, lsl #16
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    sub   r1, r1, #1
    uxth  r1, r1
    bl    push16
    pop   {r0, r1}              /* r0 = npc */
    b     set_pc_next

op_FC:      /* JSR (a,x) — exact bus order: fetch lo, push PC, fetch hi, IO, read (PBR:ea) */
    bl    fetch8
    push  {r0, r1}              /* [sp] = ea_lo */
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    uxth  r1, r1
    bl    push16
    bl    fetch8
    ldr   r1, [sp]
    orr   r0, r1, r0, lsl #8
    add   sp, sp, #8
    DO_IO r2
    add   r0, r0, r7
    uxth  r0, r0
jmp_pbr_ind:
    /* r0 = 16-bit ea within PBR bank */
    push  {r0, r1}
    and   r1, r5, #0x00FF0000
    orr   r0, r0, r1
    bl    read8
    str   r0, [sp, #4]          /* target lo */
    ldr   r0, [sp]
    add   r0, r0, #1
    uxth  r0, r0
    and   r1, r5, #0x00FF0000
    orr   r0, r0, r1
    bl    read8
    ldr   r1, [sp, #4]
    orr   r0, r1, r0, lsl #8
    add   sp, sp, #8
    b     set_pc_next

op_60:      /* RTS */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull16
    DO_IO r2
    add   r0, r0, #1
    b     set_pc_next

op_6B:      /* RTL */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull16
    add   r0, r0, #1
    push  {r0, r1}
    bl    pull8
    bic   r5, r5, #0x00FF0000
    orr   r5, r5, r0, lsl #16
    pop   {r0, r1}
    b     set_pc_next

op_40:      /* RTI */
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    bl    pull8
    bic   r5, r5, #0xFF
    orr   r5, r5, r0
    bl    pull16
    push  {r0, r1}
    bl    pull8
    bic   r5, r5, #0x00FF0000
    orr   r5, r5, r0, lsl #16
    tst   r5, #0x10
    uxtbne r7, r7
    uxtbne r8, r8
    bl    sample_irq
    bl    select_dispatch_tbl
    pop   {r0, r1}
    b     set_pc_next

/* ---- Immediate ops ---- */
.macro IMM8_OP name, target
op_\name\()_8:  bl fetch8;  b \target
.endm
.macro IMM16_OP name, target
op_\name\()_16: bl fetch16; b \target
.endm

IMM8_OP  09, alu_ora8;  IMM16_OP 09, alu_ora16
IMM8_OP  29, alu_and8;  IMM16_OP 29, alu_and16
IMM8_OP  49, alu_eor8;  IMM16_OP 49, alu_eor16
IMM8_OP  69, alu_adc8;  IMM16_OP 69, alu_adc16
IMM8_OP  89, alu_bit8_imm; IMM16_OP 89, alu_bit16_imm
IMM8_OP  A9, alu_lda8;  IMM16_OP A9, alu_lda16
IMM8_OP  C9, alu_cmp8;  IMM16_OP C9, alu_cmp16
IMM8_OP  E9, alu_sbc8;  IMM16_OP E9, alu_sbc16
IMM8_OP  A0, alu_ldy8;  IMM16_OP A0, alu_ldy16
IMM8_OP  A2, alu_ldx8;  IMM16_OP A2, alu_ldx16
IMM8_OP  C0, alu_cpy8;  IMM16_OP C0, alu_cpy16
IMM8_OP  E0, alu_cpx8;  IMM16_OP E0, alu_cpx16

/* ---- Group-1 Read-ALU Memory Stubs (3 insns = 12 B each) ---- */
.macro LD_STUBS opname, alu8, alu16
op_\opname\()_ix_m8:    bl ea_ix;    bl read8;  b \alu8
op_\opname\()_ix_m16:   bl ea_ix;    bl read16; b \alu16
op_\opname\()_sr_m8:    bl ea_sr;    bl read8;  b \alu8
op_\opname\()_sr_m16:   bl ea_sr;    bl read16; b \alu16
op_\opname\()_dp_m8:    bl ea_dp;    bl read8;  b \alu8
op_\opname\()_dp_m16:   bl ea_dp;    bl read16; b \alu16
op_\opname\()_indl_m8:  bl ea_indl;  bl read8;  b \alu8
op_\opname\()_indl_m16: bl ea_indl;  bl read16; b \alu16
op_\opname\()_ab_m8:    bl ea_ab;    bl read8;  b \alu8
op_\opname\()_ab_m16:   bl ea_ab;    bl read16; b \alu16
op_\opname\()_abl_m8:   bl ea_abl;   bl read8;  b \alu8
op_\opname\()_abl_m16:  bl ea_abl;   bl read16; b \alu16
op_\opname\()_iyc_m8:   bl ea_iy_c;  bl read8;  b \alu8
op_\opname\()_iyc_m16:  bl ea_iy_c;  bl read16; b \alu16
op_\opname\()_iyu_m8:   bl ea_iy_u;  bl read8;  b \alu8
op_\opname\()_iyu_m16:  bl ea_iy_u;  bl read16; b \alu16
op_\opname\()_ind_m8:   bl ea_ind;   bl read8;  b \alu8
op_\opname\()_ind_m16:  bl ea_ind;   bl read16; b \alu16
op_\opname\()_sriy_m8:  bl ea_sriy;  bl read8;  b \alu8
op_\opname\()_sriy_m16: bl ea_sriy;  bl read16; b \alu16
op_\opname\()_dpx_m8:   bl ea_dpx;   bl read8;  b \alu8
op_\opname\()_dpx_m16:  bl ea_dpx;   bl read16; b \alu16
op_\opname\()_ily_m8:   bl ea_ily;   bl read8;  b \alu8
op_\opname\()_ily_m16:  bl ea_ily;   bl read16; b \alu16
op_\opname\()_abyc_m8:  bl ea_aby_c; bl read8;  b \alu8
op_\opname\()_abyc_m16: bl ea_aby_c; bl read16; b \alu16
op_\opname\()_abyu_m8:  bl ea_aby_u; bl read8;  b \alu8
op_\opname\()_abyu_m16: bl ea_aby_u; bl read16; b \alu16
op_\opname\()_abxc_m8:  bl ea_abx_c; bl read8;  b \alu8
op_\opname\()_abxc_m16: bl ea_abx_c; bl read16; b \alu16
op_\opname\()_abxu_m8:  bl ea_abx_u; bl read8;  b \alu8
op_\opname\()_abxu_m16: bl ea_abx_u; bl read16; b \alu16
op_\opname\()_ablx_m8:  bl ea_ablx;  bl read8;  b \alu8
op_\opname\()_ablx_m16: bl ea_ablx;  bl read16; b \alu16
.endm

LD_STUBS ora, alu_ora8, alu_ora16
LD_STUBS and, alu_and8, alu_and16
LD_STUBS eor, alu_eor8, alu_eor16
LD_STUBS adc, alu_adc8, alu_adc16
LD_STUBS lda, alu_lda8, alu_lda16
LD_STUBS cmp, alu_cmp8, alu_cmp16
LD_STUBS sbc, alu_sbc8, alu_sbc16

/* ---- STA / STX / STY / STZ Stubs ---- */
.macro STA_STUB mode, eafn
op_sta_\mode\()_m8:  bl \eafn; uxtb r1, r6; b write8_next
op_sta_\mode\()_m16: bl \eafn; mov  r1, r6; b write16_next
.endm

STA_STUB ix,   ea_ix
STA_STUB sr,   ea_sr
STA_STUB dp,   ea_dp
STA_STUB indl, ea_indl
STA_STUB ab,   ea_ab
STA_STUB abl,  ea_abl
STA_STUB iy,   ea_iy_u
STA_STUB ind,  ea_ind
STA_STUB sriy, ea_sriy
STA_STUB dpx,  ea_dpx
STA_STUB ily,  ea_ily
STA_STUB aby,  ea_aby_u
STA_STUB abx,  ea_abx_u
STA_STUB ablx, ea_ablx

.macro STZ_STUB mode, eafn
op_stz_\mode\()_m8:  bl \eafn; mov r1, #0; b write8_next
op_stz_\mode\()_m16: bl \eafn; mov r1, #0; b write16_next
.endm

STZ_STUB dp,  ea_dp
STZ_STUB dpx, ea_dpx
STZ_STUB ab,  ea_ab
STZ_STUB abx, ea_abx_u

op_stx_dp_x8:   bl ea_dp;  mov r1, r7; b write8_next
op_stx_dp_x16:  bl ea_dp;  mov r1, r7; b write16_next
op_stx_dpy_x8:  bl ea_dpy; mov r1, r7; b write8_next
op_stx_dpy_x16: bl ea_dpy; mov r1, r7; b write16_next
op_stx_ab_x8:   bl ea_ab;  mov r1, r7; b write8_next
op_stx_ab_x16:  bl ea_ab;  mov r1, r7; b write16_next

op_sty_dp_x8:   bl ea_dp;  mov r1, r8; b write8_next
op_sty_dp_x16:  bl ea_dp;  mov r1, r8; b write16_next
op_sty_dpx_x8:  bl ea_dpx; mov r1, r8; b write8_next
op_sty_dpx_x16: bl ea_dpx; mov r1, r8; b write16_next
op_sty_ab_x8:   bl ea_ab;  mov r1, r8; b write8_next
op_sty_ab_x16:  bl ea_ab;  mov r1, r8; b write16_next

/* ---- BIT / LDX / LDY / CPX / CPY Memory Stubs ---- */
op_bit_dp_m8:    bl ea_dp;    bl read8;  b alu_bit8
op_bit_dp_m16:   bl ea_dp;    bl read16; b alu_bit16
op_bit_dpx_m8:   bl ea_dpx;   bl read8;  b alu_bit8
op_bit_dpx_m16:  bl ea_dpx;   bl read16; b alu_bit16
op_bit_ab_m8:    bl ea_ab;    bl read8;  b alu_bit8
op_bit_ab_m16:   bl ea_ab;    bl read16; b alu_bit16
op_bit_abxc_m8:  bl ea_abx_c; bl read8;  b alu_bit8
op_bit_abxc_m16: bl ea_abx_c; bl read16; b alu_bit16
op_bit_abxu_m8:  bl ea_abx_u; bl read8;  b alu_bit8
op_bit_abxu_m16: bl ea_abx_u; bl read16; b alu_bit16

op_ldx_dp_x8:    bl ea_dp;    bl read8;  b alu_ldx8
op_ldx_dp_x16:   bl ea_dp;    bl read16; b alu_ldx16
op_ldx_dpy_x8:   bl ea_dpy;   bl read8;  b alu_ldx8
op_ldx_dpy_x16:  bl ea_dpy;   bl read16; b alu_ldx16
op_ldx_ab_x8:    bl ea_ab;    bl read8;  b alu_ldx8
op_ldx_ab_x16:   bl ea_ab;    bl read16; b alu_ldx16
op_ldx_abyc_x8:  bl ea_aby_c; bl read8;  b alu_ldx8
op_ldx_abyu_x16: bl ea_aby_u; bl read16; b alu_ldx16

op_ldy_dp_x8:    bl ea_dp;    bl read8;  b alu_ldy8
op_ldy_dp_x16:   bl ea_dp;    bl read16; b alu_ldy16
op_ldy_dpx_x8:   bl ea_dpx;   bl read8;  b alu_ldy8
op_ldy_dpx_x16:  bl ea_dpx;   bl read16; b alu_ldy16
op_ldy_ab_x8:    bl ea_ab;    bl read8;  b alu_ldy8
op_ldy_ab_x16:   bl ea_ab;    bl read16; b alu_ldy16
op_ldy_abxc_x8:  bl ea_abx_c; bl read8;  b alu_ldy8
op_ldy_abxu_x16: bl ea_abx_u; bl read16; b alu_ldy16

op_cpx_dp_x8:    bl ea_dp;    bl read8;  b alu_cpx8
op_cpx_dp_x16:   bl ea_dp;    bl read16; b alu_cpx16
op_cpx_ab_x8:    bl ea_ab;    bl read8;  b alu_cpx8
op_cpx_ab_x16:   bl ea_ab;    bl read16; b alu_cpx16

op_cpy_dp_x8:    bl ea_dp;    bl read8;  b alu_cpy8
op_cpy_dp_x16:   bl ea_dp;    bl read16; b alu_cpy16
op_cpy_ab_x8:    bl ea_ab;    bl read8;  b alu_cpy8
op_cpy_ab_x16:   bl ea_ab;    bl read16; b alu_cpy16

/* ---- RMW Memory Stubs (2 insns = 8 B each) ---- */
.macro RMW_STUBS opname
op_\opname\()_dp_m8:   bl ea_dp;    b rmw_\opname\()8
op_\opname\()_dp_m16:  bl ea_dp;    b rmw_\opname\()16
op_\opname\()_dpx_m8:  bl ea_dpx;   b rmw_\opname\()8
op_\opname\()_dpx_m16: bl ea_dpx;   b rmw_\opname\()16
op_\opname\()_ab_m8:   bl ea_ab;    b rmw_\opname\()8
op_\opname\()_ab_m16:  bl ea_ab;    b rmw_\opname\()16
op_\opname\()_abx_m8:  bl ea_abx_u; b rmw_\opname\()8
op_\opname\()_abx_m16: bl ea_abx_u; b rmw_\opname\()16
.endm

RMW_STUBS asl
RMW_STUBS lsr
RMW_STUBS rol
RMW_STUBS ror
RMW_STUBS inc
RMW_STUBS dec

op_tsb_dp_m8:  bl ea_dp; b rmw_tsb8
op_tsb_dp_m16: bl ea_dp; b rmw_tsb16
op_tsb_ab_m8:  bl ea_ab; b rmw_tsb8
op_tsb_ab_m16: bl ea_ab; b rmw_tsb16
op_trb_dp_m8:  bl ea_dp; b rmw_trb8
op_trb_dp_m16: bl ea_dp; b rmw_trb16
op_trb_ab_m8:  bl ea_ab; b rmw_trb8
op_trb_ab_m16: bl ea_ab; b rmw_trb16

.balign 4
.global bb_cpu65816_arm_hot_end
bb_cpu65816_arm_hot_end:
.size bb_cpu65816_arm_hot, .-bb_cpu65816_arm_hot


/* ============================================================================
 * COLD SECTION (outside <= 12 KiB hot block!)
 * ============================================================================ */
.section .text.cpu65816_cold, "ax", %progbits
.balign 32
.global bb_cpu65816_arm_cold
.type bb_cpu65816_arm_cold, %function
bb_cpu65816_arm_cold:

/* ---- Select active dispatch table based on (E, M, X) in r5 ---- */
select_dispatch_tbl:
    and   r0, r5, #0x30
    lsr   r0, r0, #4            /* 0..3: (M<<1)|X */
    tst   r5, #(1 << 24)        /* E == 1? */
    beq   1f
    cmp   r0, #3
    moveq r0, #4
1:
    ldr   r12, =dispatch_tables_base
    add   r12, r12, r0, lsl #10 /* each table is 256 * 4 = 1024 B */
    str   r12, [r11, #OFF_DISPATCH_TBL]
    bx    lr

select_dispatch_next:
    bl    select_dispatch_tbl
    b     next_op
.ltorg

/* ---- SampleIRQ: cpum->PIN_Delay = ((P ^ I_FLAG) | 1) & CombinedNIState ---- */
sample_irq:
    ldr   r1, [r11, #OFF_COMBINED_NI_PTR]
    ldrb  r1, [r1]
    eor   r0, r5, #0x04
    orr   r0, r0, #0x01
    and   r0, r0, r1
    ldr   r2, [r11, #OFF_PIN_DELAY_PTR]
    str   r0, [r2]
    orrs  r0, r0, r1
    movne r2, #0
    strne r2, [r11, #OFF_PC_END_DISP]
    bx    lr

/* ---- Leaf EA & branch slow-fetch wrappers ---- */
branch_not_taken_slow:
    bl    slow_fetch8
    b     next_op

branch_taken_slow:
    bl    slow_fetch8
    DO_IO r2
    sxtb  r0, r0
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    add   r0, r1, r0
    b     set_pc_next

ea_dp_slow:    push {r3, lr}; bl slow_fetch8;  pop {r3, lr}; b ea_dp_add
ea_dpx_slow:   push {r3, lr}; bl slow_fetch8;  pop {r3, lr}; b ea_dpx_add
ea_dpy_slow:   push {r3, lr}; bl slow_fetch8;  pop {r3, lr}; b ea_dpy_add
ea_sr_slow:    push {r3, lr}; bl slow_fetch8;  pop {r3, lr}; b ea_sr_add
ea_ab_slow:    push {r3, lr}; bl slow_fetch16; pop {r3, lr}; b ea_ab_bank
ea_abx_u_slow: push {r3, lr}; bl slow_fetch16; pop {r3, lr}; b ea_abx_u_add
ea_abx_c_slow: push {r3, lr}; bl slow_fetch16; pop {r3, lr}; b ea_abx_c_add
ea_aby_u_slow: push {r3, lr}; bl slow_fetch16; pop {r3, lr}; b ea_aby_u_add
ea_aby_c_slow: push {r3, lr}; bl slow_fetch16; pop {r3, lr}; b ea_aby_c_add

/* ---- Slow operand fetch (page cross, slow page, or irq_watch active) ---- */
/* Preserves r3? No need for callers except push {r3, lr} */
slow_fetch8:
    push  {r3, lr}
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    uxth  r1, r1                /* r1 = PC */
    and   r0, r5, #0x00FF0000
    orr   r0, r0, r1            /* r0 = PCPBR */
    /* Advance PC = (PC + 1) & 0xFFFF in slow mode first */
    add   r2, r1, #1
    uxth  r4, r2
    mov   r2, #0
    str   r2, [r11, #OFF_PC_DELTA]
    str   r2, [r11, #OFF_PC_END_DISP]
    /* Read byte via read8 (uses FastPage if available, else slow_read8!) */
    bl    read8
    pop   {r3, pc}

slow_fetch16:
    push  {r3, lr}
    bl    slow_fetch8
    str   r0, [sp]
    bl    slow_fetch8
    ldr   r1, [sp]
    orr   r0, r1, r0, lsl #8
    pop   {r3, pc}

/* ---- Slow bus read/write (calls C CPU_Read / CPU_Write with exact sync) ---- */
/* slow_read8: r0 = addr -> r0 = byte */
slow_read8:
    push  {r3, lr}
    /* Sync timestamp & mdr to CPUM before C call */
    ldr   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    sub   r1, r1, r10
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    str   r1, [r2]
    ldrb  r1, [r11, #OFF_MDR]
    ldr   r2, [r11, #OFF_MDR_PTR]
    strb  r1, [r2]
    /* Call slow_read(cpum, addr) */
    mov   r1, r0
    ldr   r0, [r11, #OFF_CPUM]
    ldr   r3, [r11, #OFF_SLOW_READ]
    blx   r3
    /* Store mdr and reload timing + dispatch table */
    strb  r0, [r11, #OFF_MDR]
    ldr   r1, [r11, #OFF_NEXT_EVENT_TS_PTR]
    ldr   r1, [r1]
    str   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    ldr   r2, [r2]
    sub   r10, r1, r2
    ldr   r12, [r11, #OFF_DISPATCH_TBL]
    /* If PIN_Delay | CombinedNIState became non-zero (e.g. SA-1 sync on read), disarm fast PC */
    ldr   r1, [r11, #OFF_PIN_DELAY_PTR]
    ldr   r1, [r1]
    ldr   r2, [r11, #OFF_COMBINED_NI_PTR]
    ldrb  r2, [r2]
    orrs  r1, r1, r2
    movne r2, #0
    strne r2, [r11, #OFF_PC_END_DISP]
    pop   {r3, pc}

/* slow_read16 & read16_cross: r0 = addr -> r0 = uint16 (reads addr then addr+1) */
slow_read16:
read16_cross:
    push  {r0, r1, r2, lr}
    bl    read8
    str   r0, [sp, #4]
    ldr   r0, [sp]
    add   r0, r0, #1
    bl    read8
    ldr   r1, [sp, #4]
    orr   r0, r1, r0, lsl #8
    add   sp, sp, #12
    pop   {pc}

/* slow_write8: r0 = addr, r1 = byte */
slow_write8:
    push  {r0, lr}
    /* Sync timestamp & mdr to CPUM before C call */
    ldr   r2, [r11, #OFF_NEXT_EVENT_CACHE]
    sub   r2, r2, r10
    ldr   r3, [r11, #OFF_TIMESTAMP_PTR]
    str   r2, [r3]
    ldr   r3, [r11, #OFF_MDR_PTR]
    strb  r1, [r3]
    /* Call slow_write(cpum, addr, val) */
    mov   r2, r1
    mov   r1, r0
    ldr   r0, [r11, #OFF_CPUM]
    ldr   r3, [r11, #OFF_SLOW_WRITE]
    blx   r3
    /* Reload timing, dispatch table; only disarm fast PC if memsel, irq_watch, or SA-1 ROM bank ($2220-$2223) changed! */
    ldr   r1, [r11, #OFF_NEXT_EVENT_TS_PTR]
    ldr   r1, [r1]
    str   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    ldr   r2, [r2]
    sub   r10, r1, r2
    ldr   r12, [r11, #OFF_DISPATCH_TBL]
    ldr   r2, [r11, #OFF_MEMSEL_PTR]
    ldrb  r2, [r2]
    ldrb  r3, [r11, #OFF_MEMSEL]
    strb  r2, [r11, #OFF_MEMSEL]
    cmp   r2, r3
    bne   1f
    ldr   r1, [r11, #OFF_PIN_DELAY_PTR]
    ldr   r1, [r1]
    ldr   r2, [r11, #OFF_COMBINED_NI_PTR]
    ldrb  r2, [r2]
    orrs  r1, r1, r2
    bne   1f
    ldr   r0, [sp]
    uxth  r0, r0
    sub   r0, r0, #0x2200
    sub   r0, r0, #0x0020
    cmp   r0, #4
    bhs   2f
1:
    mov   r2, #0
    str   r2, [r11, #OFF_PC_END_DISP]
2:
    pop   {r0, pc}

/* slow_write16 & write16_cross: r0 = addr, r1 = uint16 (lo at addr, hi at addr+1) */
slow_write16:
write16_cross:
    push  {r0, r1, r2, lr}
    uxtb  r1, r1
    bl    write8
    ldr   r0, [sp]
    add   r0, r0, #1
    ldr   r1, [sp, #4]
    lsr   r1, r1, #8
    bl    write8
    add   sp, sp, #12
    pop   {pc}

/* ---- VecRead (sets VectorPull on SA-1 during vector fetch) ---- */
vec_read:
    push  {r3, lr}
    ldr   r2, [r11, #OFF_VECTOR_PULL_PTR]
    cmp   r2, #0
    movne r1, #1
    strbne r1, [r2]
    bl    read16
    ldr   r2, [r11, #OFF_VECTOR_PULL_PTR]
    cmp   r2, #0
    movne r1, #0
    strbne r1, [r2]
    pop   {r3, pc}

/* ---- ISequence(r0 = vector address in bank 0) ---- */
isequence:
    push  {r0, lr}
    uxtb  r1, r5, ror #16       /* PBR */
    bl    push8
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    uxth  r1, r1                /* PC */
    bl    push16
    uxtb  r1, r5                /* P */
    bl    push8
    bic   r5, r5, #0x08         /* clear D */
    orr   r5, r5, #0x04         /* set I */
    bic   r5, r5, #0x00FF0000   /* PBR = 0 */
    ldr   r0, [sp]
    bl    vec_read
    uxth  r4, r0
    mov   r1, #0
    str   r1, [r11, #OFF_PC_DELTA]
    str   r1, [r11, #OFF_PC_END_DISP]
    pop   {r1, pc}

/* ---- slow_fetch_or_irq: handles PIN_Delay, SampleIRQ, and PC page refill ---- */
slow_fetch_or_irq:
    ldr   r1, [r11, #OFF_PIN_DELAY_PTR]
    ldr   r0, [r1]
    cmp   r0, #0
    bne   handle_pin_delay

    /* PIN_Delay == 0: check CombinedNIState */
    ldr   r1, [r11, #OFF_COMBINED_NI_PTR]
    ldrb  r1, [r1]
    cmp   r1, #0
    bne   fetch_with_cni_active

    /* Both PIN_Delay == 0 and CombinedNIState == 0: try fast PC page refill! */
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    uxth  r1, r1                /* r1 = PC */
    and   r0, r5, #0x00FF0000
    orr   r0, r0, r1            /* r0 = PCPBR */
    mov   r2, r0, lsr #8        /* page = PCPBR >> 8 (0..65535) */
    ldr   r3, [r11, #OFF_FAST_PAGE_TBL]
    ldr   r2, [r3, r2, lsl #2]
    ands  r3, r2, #0x0F
    beq   fetch_slow_page
    cmp   r3, #1
    ldrbeq r3, [r11, #OFF_MEMSEL]
    bic   r2, r2, #0xFF         /* r2 = host_page_base (256B aligned) */
    and   r0, r1, #0xFF         /* offset in page */
    add   r4, r2, r0            /* new pc_ptr */
    bic   r1, r1, #0xFF         /* PC & 0xFF00 */
    sub   r1, r1, r2            /* pc_delta = (PC & 0xFF00) - host_page_base */
    str   r1, [r11, #OFF_PC_DELTA]
    add   r0, r2, #256          /* pc_end_disp = host_page_base + 256 */
    str   r0, [r11, #OFF_PC_END_DISP]
    str   r3, [r11, #OFF_PC_CYC]
    /* Fetch opcode and dispatch! */
    ldrb  r0, [r4], #1
    sub   r10, r10, r3
    strb  r0, [r11, #OFF_MDR]
    ldr   pc, [r12, r0, lsl #2]

fetch_slow_page:
    /* r0 = PCPBR, r1 = PC */
    add   r2, r1, #1
    uxth  r4, r2
    mov   r2, #0
    str   r2, [r11, #OFF_PC_DELTA]
    str   r2, [r11, #OFF_PC_END_DISP]
    bl    slow_read8
    ldr   pc, [r12, r0, lsl #2]

fetch_with_cni_active:
    /* r1 = CombinedNIState != 0 -> SampleIRQ(), keep pc_end_disp = 0, fetch opcode */
    eor   r0, r5, #0x04
    orr   r0, r0, #0x01
    and   r0, r0, r1
    ldr   r2, [r11, #OFF_PIN_DELAY_PTR]
    str   r0, [r2]
    bl    slow_fetch8
    ldr   pc, [r12, r0, lsl #2]

handle_pin_delay:
    /* r0 = pind != 0 */
    tst   r0, #0xC1
    beq   do_irq
    tst   r0, #0x40
    bne   do_reset
    tst   r0, #0x01
    bne   do_nmi

    /* DMA IRQ/NMI delay kludge (pind & 0x80, !(pind & 0x41)) */
    bl    sample_irq
    bl    slow_fetch8           /* r0 = opcode, PC++ */
    tst   r5, #0x20             /* M == 1? */
    beq   1f
    cmp   r0, #0xA9             /* LDA #imm8 */
    ldreq r1, [r11, #OFF_PIN_DELAY_PTR]
    moveq r2, #0
    streq r2, [r1]
1:
    tst   r5, #0x10             /* X == 1? */
    beq   2f
    cmp   r0, #0xA2             /* LDX #imm8 */
    ldreq r1, [r11, #OFF_PIN_DELAY_PTR]
    moveq r2, #0
    streq r2, [r1]
2:
    ldr   pc, [r12, r0, lsl #2]

do_irq:
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    uxth  r1, r1
    and   r0, r5, #0x00FF0000
    orr   r0, r0, r1
    bl    read8                 /* dummy OpRead(PCPBR) */
    DO_IO r2
    ldr   r0, =0xFFEE
    bl    isequence
    ldr   r1, [r11, #OFF_PIN_DELAY_PTR]
    mov   r2, #0
    str   r2, [r1]
    b     next_op

do_nmi:
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    uxth  r1, r1
    and   r0, r5, #0x00FF0000
    orr   r0, r0, r1
    bl    read8                 /* dummy OpRead(PCPBR) */
    DO_IO r2
    ldr   r0, =0xFFEA
    bl    isequence
    ldr   r1, [r11, #OFF_COMBINED_NI_PTR]
    ldrb  r2, [r1]
    bic   r2, r2, #0x01
    strb  r2, [r1]
    ldr   r1, [r11, #OFF_PIN_DELAY_PTR]
    mov   r2, #0
    str   r2, [r1]
    b     next_op

do_reset:
    mov   r5, #(1 << 24)        /* E = 1, PBR = 0, DBR = 0 */
    orr   r5, r5, #0x34         /* P = M | X | I */
    ldr   r9, =0x01FD           /* D = 0, S = 0x01FD */
    ldr   r0, =0xFFFC
    bl    vec_read
    uxth  r4, r0
    mov   r1, #0
    str   r1, [r11, #OFF_PC_DELTA]
    str   r1, [r11, #OFF_PC_END_DISP]
    ldr   r2, [r11, #OFF_PIN_DELAY_PTR]
    str   r1, [r2]
    bl    select_dispatch_tbl
    b     next_op

/* ---- Cold Rare Opcodes ---- */
op_00:      /* BRK */
    bl    fetch8
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    uxth  r1, r1
    and   r0, r5, #0x00FF0000
    orr   r0, r0, r1
    bl    read8                 /* 2nd OpRead(PCPBR) without PC++ */
    ldr   r0, =0xFFE6
    bl    isequence
    bl    sample_irq
    b     next_op

op_02:      /* COP */
    bl    fetch8
    ldr   r1, [r11, #OFF_PC_DELTA]
    add   r1, r1, r4
    uxth  r1, r1
    and   r0, r5, #0x00FF0000
    orr   r0, r0, r1
    bl    read8
    ldr   r0, =0xFFE4
    bl    isequence
    bl    sample_irq
    b     next_op

op_42:      /* WDM */
    bl    fetch8
    b     next_op

op_FB:      /* XCE */
    and   r0, r5, #0x01         /* new_E = P.C */
    lsr   r1, r5, #24           /* old_E */
    and   r1, r1, #0x01
    bic   r5, r5, #0x01
    bic   r5, r5, #(1 << 24)
    orr   r5, r5, r1            /* P.C = old_E */
    orr   r5, r5, r0, lsl #24   /* E = new_E */
    DO_IO r2
    b     select_dispatch_next

op_DB:      /* STP */
    ldr   r1, [r11, #OFF_HALTED_PTR]
    ldrb  r2, [r1]
    orr   r2, r2, #HALTED_STP
    strb  r2, [r1]
    cmp   r10, #0
    movgt r10, #0
    b     next_op

op_CB:      /* WAI */
    bl    sample_irq
    ldr   r1, [r11, #OFF_COMBINED_NI_PTR]
    ldrb  r2, [r1]
    cmp   r2, #0
    bne   next_op
    ldr   r1, [r11, #OFF_HALTED_PTR]
    ldrb  r2, [r1]
    orr   r2, r2, #HALTED_WAI
    strb  r2, [r1]
    cmp   r10, #0
    movgt r10, #0
    b     next_op

/* ---- Block Transfer MVN (0x54) & MVP (0x44) ---- */
.macro MVX_OP name, inc, mask_insn
op_\name:
    bl    fetch8                /* dstbank -> DBR */
    bic   r5, r5, #0xFF00
    orr   r5, r5, r0, lsl #8
    bl    fetch8                /* srcbank */
    orr   r0, r7, r0, lsl #16   /* (SB << 16) | X */
    bl    read8
    mov   r1, r0
    and   r0, r5, #0xFF00
    orr   r0, r8, r0, lsl #8    /* (DBR << 16) | Y */
    bl    write8
    add   r7, r7, #\inc
    \mask_insn r7, r7
    add   r8, r8, #\inc
    \mask_insn r8, r8
    ldr   r2, [r11, #OFF_IO_CYC]
    sub   r10, r10, r2, lsl #1
    sub   r6, r6, #1
    uxth  r6, r6
    ldr   r1, =0xFFFF
    cmp   r6, r1
    beq   next_op
    ldr   r0, [r11, #OFF_PC_DELTA]
    add   r0, r0, r4
    sub   r0, r0, #3
    b     set_pc_next
.endm

MVX_OP 44_x8,  -1, uxtb
MVX_OP 44_x16, -1, uxth
MVX_OP 54_x8,   1, uxtb
MVX_OP 54_x16,  1, uxth

/* ---- BCD ADC/SBC (bit-exact match to Core65816.inc!) ---- */
adc8_bcd_cold:
    /* r0 = arg (0..255), r6[7:0] = AA */
    and   r1, r6, #0xFF         /* r1 = AA */
    and   r2, r1, #0x0F
    and   r3, r0, #0x0F
    add   r2, r2, r3
    and   r3, r5, #0x01
    add   r2, r2, r3            /* r2 = a */
    and   r3, r1, #0xF0
    and   lr, r0, #0xF0
    add   r3, r3, lr            /* r3 = b */
    bic   r5, r5, #0x41         /* clear V & C */
    cmp   r2, #0x09
    addhi r3, r3, #0x10
    addhi r2, r2, #0x06
    /* V = ((~(AA ^ arg) & (AA ^ b)) >> 1) & 0x40 */
    eor   lr, r1, r0
    mvn   lr, lr
    eor   r1, r1, r3
    and   lr, lr, r1
    lsr   lr, lr, #1
    and   lr, lr, #0x40
    orr   r5, r5, lr
    cmp   r3, #0x90
    orrhi r5, r5, #0x01
    addhi r3, r3, #0x60
    and   r2, r2, #0x0F
    and   r3, r3, #0xF0
    orr   r0, r2, r3
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

adc16_bcd_cold:
    /* r0 = arg (0..65535), r6 = AA (0..65535); save r4,r7 temporarily on stack */
    push  {r4, r7, r8, lr}
    and   r1, r6, #0x000F
    and   r2, r0, #0x000F
    add   r1, r1, r2
    and   r2, r5, #0x01
    add   r1, r1, r2            /* r1 = a */

    and   r2, r6, #0x00F0
    and   r3, r0, #0x00F0
    add   r2, r2, r3            /* r2 = b */

    and   r3, r6, #0x0F00
    and   r4, r0, #0x0F00
    add   r3, r3, r4            /* r3 = c */

    and   r4, r6, #0xF000
    and   r7, r0, #0xF000
    add   r4, r4, r7            /* r4 = d */

    bic   r5, r5, #0x41
    cmp   r1, #0x0009
    addhi r2, r2, #0x0010
    addhi r1, r1, #0x0006
    cmp   r2, #0x0090
    addhi r3, r3, #0x0100
    addhi r2, r2, #0x0060
    cmp   r3, #0x0900
    addhi r4, r4, #0x1000
    addhi r3, r3, #0x0600

    /* V = ((~(AA ^ arg) & (AA ^ d)) >> 9) & 0x40 */
    eor   r7, r6, r0
    mvn   r7, r7
    eor   r8, r6, r4
    and   r7, r7, r8
    lsr   r7, r7, #9
    and   r7, r7, #0x40
    orr   r5, r5, r7

    cmp   r4, #0x9000
    orrhi r5, r5, #0x01
    addhi r4, r4, #0x6000

    and   r1, r1, #0x000F
    and   r2, r2, #0x00F0
    and   r3, r3, #0x0F00
    and   r4, r4, #0xF000
    orr   r6, r1, r2
    orr   r6, r6, r3
    orr   r6, r6, r4
    pop   {r4, r7, r8, lr}
    SET_ZN16 r6
    b     next_op

sbc8_bcd_cold:
    /* r0 = arg (0..255), invert to ~arg & 0xFF */
    eor   r0, r0, #0xFF
    and   r1, r6, #0xFF         /* r1 = AA */
    and   r2, r1, #0x0F
    and   r3, r0, #0x0F
    add   r2, r2, r3
    and   r3, r5, #0x01
    add   r2, r2, r3            /* r2 = a */
    and   r3, r1, #0xF0
    and   lr, r0, #0xF0
    add   r3, r3, lr
    and   lr, r2, #0x10
    add   r3, r3, lr            /* r3 = b */
    bic   r5, r5, #0x41
    lsr   lr, r3, #8
    and   lr, lr, #0x01
    orr   r5, r5, lr            /* C = (b >> 8) & 1 */
    cmp   r2, #0x10
    sublo r2, r2, #0x06
    /* V = ((~(AA ^ arg) & (AA ^ b)) >> 1) & 0x40 */
    eor   lr, r1, r0
    mvn   lr, lr
    eor   r1, r1, r3
    and   lr, lr, r1
    lsr   lr, lr, #1
    and   lr, lr, #0x40
    orr   r5, r5, lr
    cmp   r3, #0x100
    sublo r3, r3, #0x60
    and   r2, r2, #0x0F
    and   r3, r3, #0xF0
    orr   r0, r2, r3
    bic   r6, r6, #0xFF
    orr   r6, r6, r0
    SET_ZN8 r0
    b     next_op

sbc16_bcd_cold:
    /* r0 = arg (0..65535), invert to (~arg) & 0xFFFF */
    mvn   r0, r0
    uxth  r0, r0
    push  {r4, r7, r8, lr}
    and   r1, r6, #0x000F
    and   r2, r0, #0x000F
    add   r1, r1, r2
    and   r2, r5, #0x01
    add   r1, r1, r2            /* r1 = a */

    and   r2, r6, #0x00F0
    and   r3, r0, #0x00F0
    add   r2, r2, r3
    and   r3, r1, #0x0010
    add   r2, r2, r3            /* r2 = b */

    and   r3, r6, #0x0F00
    and   r4, r0, #0x0F00
    add   r3, r3, r4
    and   r4, r2, #0x0100
    add   r3, r3, r4            /* r3 = c */

    and   r4, r6, #0xF000
    and   r7, r0, #0xF000
    add   r4, r4, r7
    and   r7, r3, #0x1000
    add   r4, r4, r7            /* r4 = d */

    bic   r5, r5, #0x41
    lsr   r7, r4, #16
    and   r7, r7, #0x01
    orr   r5, r5, r7            /* C = (d >> 16) & 1 */

    cmp   r1, #0x0010
    sublo r1, r1, #0x0006
    cmp   r2, #0x0100
    sublo r2, r2, #0x0060
    cmp   r3, #0x1000
    sublo r3, r3, #0x0600

    /* V = ((~(AA ^ arg) & (AA ^ d)) >> 9) & 0x40 */
    eor   r7, r6, r0
    mvn   r7, r7
    eor   r8, r6, r4
    and   r7, r7, r8
    lsr   r7, r7, #9
    and   r7, r7, #0x40
    orr   r5, r5, r7

    cmp   r4, #0x10000
    sublo r4, r4, #0x6000

    and   r1, r1, #0x000F
    and   r2, r2, #0x00F0
    and   r3, r3, #0x0F00
    and   r4, r4, #0xF000
    orr   r6, r1, r2
    orr   r6, r6, r3
    orr   r6, r6, r4
    pop   {r4, r7, r8, lr}
    SET_ZN16 r6
    b     next_op
.size bb_cpu65816_arm_cold, .-bb_cpu65816_arm_cold

/* ============================================================================
 * ENTRY / OUTER LOOP / EXIT: void bb_cpu65816_arm_run(CPU65816ArmState* st)
 * ============================================================================ */
.balign 32
.global bb_cpu65816_arm_run
.type bb_cpu65816_arm_run, %function
bb_cpu65816_arm_run:
    push  {r4-r11, r12, lr}     /* 10 regs = 40 bytes (8-byte aligned!) */
    mov   r11, r0

    /* Load 65816 registers into ARMv6K register file */
    ldrh  r4, [r11, #OFF_REG_PC]
    mov   r0, #0
    str   r0, [r11, #OFF_PC_DELTA]
    str   r0, [r11, #OFF_PC_END_DISP]

    ldrb  r5, [r11, #OFF_REG_P]
    ldrb  r1, [r11, #OFF_REG_DBR]
    orr   r5, r5, r1, lsl #8
    ldrb  r1, [r11, #OFF_REG_PBR]
    orr   r5, r5, r1, lsl #16
    ldrb  r1, [r11, #OFF_REG_E]
    cmp   r1, #0
    orrne r5, r5, #(1 << 24)

    ldrh  r6, [r11, #OFF_REG_C]
    ldrh  r7, [r11, #OFF_REG_X]
    ldrh  r8, [r11, #OFF_REG_Y]
    ldrh  r9, [r11, #OFF_REG_S]
    ldrh  r1, [r11, #OFF_REG_D]
    orr   r9, r9, r1, lsl #16

    /* Sync mdr & memsel from CPUM */
    ldr   r1, [r11, #OFF_MDR_PTR]
    ldrb  r1, [r1]
    strb  r1, [r11, #OFF_MDR]
    ldr   r1, [r11, #OFF_MEMSEL_PTR]
    ldrb  r1, [r1]
    strb  r1, [r11, #OFF_MEMSEL]

    /* Set running_mask = ~0U */
    ldr   r1, [r11, #OFF_RUNNING_MASK_PTR]
    mvn   r2, #0
    str   r2, [r1]

    /* Select active dispatch table */
    bl    select_dispatch_tbl

    /* Load initial cycles_left = next_event_ts - timestamp */
    ldr   r1, [r11, #OFF_NEXT_EVENT_TS_PTR]
    ldr   r1, [r1]
    str   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    ldr   r2, [r2]
    sub   r10, r1, r2
    b     outer_loop

outer_loop_halted:
    /* halted != 0 */
    tst   r0, #HALTED_DMA
    beq   check_wai_stp

    /* Flush timestamp & mdr, call cpum->RunDMA() */
    ldr   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    sub   r1, r1, r10
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    str   r1, [r2]
    ldrb  r1, [r11, #OFF_MDR]
    ldr   r2, [r11, #OFF_MDR_PTR]
    strb  r1, [r2]
    ldr   r0, [r11, #OFF_CPUM]
    ldr   r3, [r11, #OFF_RUN_DMA]
    blx   r3
    /* Reload timing, mdr, memsel, dispatch table; disarm fast PC */
    ldr   r1, [r11, #OFF_MDR_PTR]
    ldrb  r1, [r1]
    strb  r1, [r11, #OFF_MDR]
    ldr   r1, [r11, #OFF_NEXT_EVENT_TS_PTR]
    ldr   r1, [r1]
    str   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    ldr   r2, [r2]
    sub   r10, r1, r2
    ldr   r2, [r11, #OFF_MEMSEL_PTR]
    ldrb  r2, [r2]
    strb  r2, [r11, #OFF_MEMSEL]
    ldr   r12, [r11, #OFF_DISPATCH_TBL]
    mov   r2, #0
    str   r2, [r11, #OFF_PC_END_DISP]

    /* Reload halted after RunDMA */
    ldr   r1, [r11, #OFF_HALTED_PTR]
    ldrb  r0, [r1]

check_wai_stp:
    cmp   r0, #0
    beq   next_op
    tst   r0, #HALTED_DMA
    bne   next_op
    tst   r0, #HALTED_WAI
    beq   halt_advance_ts
    ldr   r1, [r11, #OFF_COMBINED_NI_PTR]
    ldrb  r2, [r1]
    cmp   r2, #0
    beq   halt_advance_ts

    /* WAI wakeup: SampleIRQ(), 3x IO(), halted = 0 */
    bl    sample_irq
    ldr   r2, [r11, #OFF_IO_CYC]
    add   r3, r2, r2, lsl #1    /* 3 * io_cycles */
    sub   r10, r10, r3
    ldr   r1, [r11, #OFF_HALTED_PTR]
    mov   r2, #0
    strb  r2, [r1]
    b     next_op

halt_advance_ts:
    cmp   r10, #0
    movgt r10, #0
    b     next_op

exit_cpu_run:
    /* Flush timestamp & mdr to CPUM and architectural registers back to state */
    ldr   r1, [r11, #OFF_NEXT_EVENT_CACHE]
    sub   r1, r1, r10
    ldr   r2, [r11, #OFF_TIMESTAMP_PTR]
    str   r1, [r2]
    ldrb  r1, [r11, #OFF_MDR]
    ldr   r2, [r11, #OFF_MDR_PTR]
    strb  r1, [r2]

    ldr   r0, [r11, #OFF_PC_DELTA]
    add   r0, r0, r4
    strh  r0, [r11, #OFF_REG_PC]
    strb  r5, [r11, #OFF_REG_P]
    lsr   r0, r5, #8
    strb  r0, [r11, #OFF_REG_DBR]
    lsr   r0, r5, #16
    strb  r0, [r11, #OFF_REG_PBR]
    lsr   r0, r5, #24
    and   r0, r0, #1
    strb  r0, [r11, #OFF_REG_E]

    strh  r6, [r11, #OFF_REG_C]
    strh  r7, [r11, #OFF_REG_X]
    strh  r8, [r11, #OFF_REG_Y]
    strh  r9, [r11, #OFF_REG_S]
    lsr   r0, r9, #16
    strh  r0, [r11, #OFF_REG_D]

    pop   {r4-r11, r12, pc}
.size bb_cpu65816_arm_run, .-bb_cpu65816_arm_run

.ltorg

/* ============================================================================
 * DISPATCH TABLES (5 x 256 x 4 B = 5 KiB in .rodata.cpu65816_tbl)
 * ============================================================================ */
.section .rodata.cpu65816_tbl, "a", %progbits
.balign 32

/* Macro emitting one 256-entry (1024 B) dispatch table parameterized by M/X widths:
 *   mw = 8 or 16, ms = m8 or m16
 *   xw = 8 or 16, xs = x8 or x16
 *   xc = c (when X=1, 8-bit index -> page-cross check) or u (when X=0, 16-bit -> uncond IO)
 */
.macro EMIT_TABLE ms, mw, xs, xw, xc
    /* 0x00..0x0F */
    .word op_00, op_ora_ix_\ms, op_02, op_ora_sr_\ms
    .word op_tsb_dp_\ms, op_ora_dp_\ms, op_asl_dp_\ms, op_ora_indl_\ms
    .word op_08, op_09_\mw, op_0A_\ms, op_0B
    .word op_tsb_ab_\ms, op_ora_ab_\ms, op_asl_ab_\ms, op_ora_abl_\ms
    /* 0x10..0x1F */
    .word op_10, op_ora_iy\xc\()_\ms, op_ora_ind_\ms, op_ora_sriy_\ms
    .word op_trb_dp_\ms, op_ora_dpx_\ms, op_asl_dpx_\ms, op_ora_ily_\ms
    .word op_18, op_ora_aby\xc\()_\ms, op_1A_\ms, op_1B
    .word op_trb_ab_\ms, op_ora_abx\xc\()_\ms, op_asl_abx_\ms, op_ora_ablx_\ms
    /* 0x20..0x2F */
    .word op_20, op_and_ix_\ms, op_22, op_and_sr_\ms
    .word op_bit_dp_\ms, op_and_dp_\ms, op_rol_dp_\ms, op_and_indl_\ms
    .word op_28, op_29_\mw, op_2A_\ms, op_2B
    .word op_bit_ab_\ms, op_and_ab_\ms, op_rol_ab_\ms, op_and_abl_\ms
    /* 0x30..0x3F */
    .word op_30, op_and_iy\xc\()_\ms, op_and_ind_\ms, op_and_sriy_\ms
    .word op_bit_dpx_\ms, op_and_dpx_\ms, op_rol_dpx_\ms, op_and_ily_\ms
    .word op_38, op_and_aby\xc\()_\ms, op_3A_\ms, op_3B
    .word op_bit_abx\xc\()_\ms, op_and_abx\xc\()_\ms, op_rol_abx_\ms, op_and_ablx_\ms
    /* 0x40..0x4F */
    .word op_40, op_eor_ix_\ms, op_42, op_eor_sr_\ms
    .word op_44_\xs, op_eor_dp_\ms, op_lsr_dp_\ms, op_eor_indl_\ms
    .word op_48_\ms, op_49_\mw, op_4A_\ms, op_4B
    .word op_4C, op_eor_ab_\ms, op_lsr_ab_\ms, op_eor_abl_\ms
    /* 0x50..0x5F */
    .word op_50, op_eor_iy\xc\()_\ms, op_eor_ind_\ms, op_eor_sriy_\ms
    .word op_54_\xs, op_eor_dpx_\ms, op_lsr_dpx_\ms, op_eor_ily_\ms
    .word op_58, op_eor_aby\xc\()_\ms, op_5A_\xs, op_5B
    .word op_5C, op_eor_abx\xc\()_\ms, op_lsr_abx_\ms, op_eor_ablx_\ms
    /* 0x60..0x6F */
    .word op_60, op_adc_ix_\ms, op_62, op_adc_sr_\ms
    .word op_stz_dp_\ms, op_adc_dp_\ms, op_ror_dp_\ms, op_adc_indl_\ms
    .word op_68_\ms, op_69_\mw, op_6A_\ms, op_6B
    .word op_6C, op_adc_ab_\ms, op_ror_ab_\ms, op_adc_abl_\ms
    /* 0x70..0x7F */
    .word op_70, op_adc_iy\xc\()_\ms, op_adc_ind_\ms, op_adc_sriy_\ms
    .word op_stz_dpx_\ms, op_adc_dpx_\ms, op_ror_dpx_\ms, op_adc_ily_\ms
    .word op_78, op_adc_aby\xc\()_\ms, op_7A_\xs, op_7B
    .word op_7C, op_adc_abx\xc\()_\ms, op_ror_abx_\ms, op_adc_ablx_\ms
    /* 0x80..0x8F */
    .word op_80, op_sta_ix_\ms, op_82, op_sta_sr_\ms
    .word op_sty_dp_\xs, op_sta_dp_\ms, op_stx_dp_\xs, op_sta_indl_\ms
    .word op_88_\xs, op_89_\mw, op_8A_\ms, op_8B
    .word op_sty_ab_\xs, op_sta_ab_\ms, op_stx_ab_\xs, op_sta_abl_\ms
    /* 0x90..0x9F */
    .word op_90, op_sta_iy_\ms, op_sta_ind_\ms, op_sta_sriy_\ms
    .word op_sty_dpx_\xs, op_sta_dpx_\ms, op_stx_dpy_\xs, op_sta_ily_\ms
    .word op_98_\ms, op_sta_aby_\ms, op_9A, op_9B_\xs
    .word op_stz_ab_\ms, op_sta_abx_\ms, op_stz_abx_\ms, op_sta_ablx_\ms
    /* 0xA0..0xAF */
    .word op_A0_\xw, op_lda_ix_\ms, op_A2_\xw, op_lda_sr_\ms
    .word op_ldy_dp_\xs, op_lda_dp_\ms, op_ldx_dp_\xs, op_lda_indl_\ms
    .word op_A8_\xs, op_A9_\mw, op_AA_\xs, op_AB
    .word op_ldy_ab_\xs, op_lda_ab_\ms, op_ldx_ab_\xs, op_lda_abl_\ms
    /* 0xB0..0xBF */
    .word op_B0, op_lda_iy\xc\()_\ms, op_lda_ind_\ms, op_lda_sriy_\ms
    .word op_ldy_dpx_\xs, op_lda_dpx_\ms, op_ldx_dpy_\xs, op_lda_ily_\ms
    .word op_B8, op_lda_aby\xc\()_\ms, op_BA_\xs, op_BB_\xs
    .word op_ldy_abx\xc\()_\xs, op_lda_abx\xc\()_\ms, op_ldx_aby\xc\()_\xs, op_lda_ablx_\ms
    /* 0xC0..0xCF */
    .word op_C0_\xw, op_cmp_ix_\ms, op_C2, op_cmp_sr_\ms
    .word op_cpy_dp_\xs, op_cmp_dp_\ms, op_dec_dp_\ms, op_cmp_indl_\ms
    .word op_C8_\xs, op_C9_\mw, op_CA_\xs, op_CB
    .word op_cpy_ab_\xs, op_cmp_ab_\ms, op_dec_ab_\ms, op_cmp_abl_\ms
    /* 0xD0..0xDF */
    .word op_D0, op_cmp_iy\xc\()_\ms, op_cmp_ind_\ms, op_cmp_sriy_\ms
    .word op_D4, op_cmp_dpx_\ms, op_dec_dpx_\ms, op_cmp_ily_\ms
    .word op_D8, op_cmp_aby\xc\()_\ms, op_DA_\xs, op_DB
    .word op_DC, op_cmp_abx\xc\()_\ms, op_dec_abx_\ms, op_cmp_ablx_\ms
    /* 0xE0..0xEF */
    .word op_E0_\xw, op_sbc_ix_\ms, op_E2, op_sbc_sr_\ms
    .word op_cpx_dp_\xs, op_sbc_dp_\ms, op_inc_dp_\ms, op_sbc_indl_\ms
    .word op_E8_\xs, op_E9_\mw, op_EA, op_EB
    .word op_cpx_ab_\xs, op_sbc_ab_\ms, op_inc_ab_\ms, op_sbc_abl_\ms
    /* 0xF0..0xFF */
    .word op_F0, op_sbc_iy\xc\()_\ms, op_sbc_ind_\ms, op_sbc_sriy_\ms
    .word op_F4, op_sbc_dpx_\ms, op_inc_dpx_\ms, op_sbc_ily_\ms
    .word op_F8, op_sbc_aby\xc\()_\ms, op_FA_\xs, op_FB
    .word op_FC, op_sbc_abx\xc\()_\ms, op_inc_abx_\ms, op_sbc_ablx_\ms
.endm

dispatch_tables_base:
tbl_m0x0: EMIT_TABLE m16, 16, x16, 16, u
tbl_m0x1: EMIT_TABLE m16, 16, x8,  8,  c
tbl_m1x0: EMIT_TABLE m8,  8,  x16, 16, u
tbl_m1x1: EMIT_TABLE m8,  8,  x8,  8,  c
tbl_emu:  EMIT_TABLE m8,  8,  x8,  8,  c

#endif /* __arm__ && !__thumb__ && BB_SNES_CPU_ARM */

.section .note.GNU-stack, "", %progbits
