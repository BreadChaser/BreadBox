/*
 * BreadBox Compact ARMv6K SPC700 Threaded Interpreter (Step D3)
 * Target: Old 3DS ARM11 MPCore (ARMv6K, 16 KiB 4-way L1I / 16 KiB 4-way L1D)
 * Hot .text budget: <= 4.0 KiB (fits alongside 10.13 KiB 65816 inside 16 KiB L1I!).
 *
 * GPL-2.0-or-later.
 */

#if defined(__arm__) && !defined(__thumb__) && defined(BB_SNES_CPU_ARM) && BB_SNES_CPU_ARM

.syntax unified
.arch armv6k
.arm

/* ---- SPC700ArmState offsets (must match apu_spc700_arm_bridge.h) ---- */
.equ OFF_DSP_BASE_CYC,    0
.equ OFF_DSP_READ_LIMIT,  4
.equ OFF_DISPATCH_TBL,    8
.equ OFF_CYCLE_HACKY_TBL, 12
.equ OFF_APURAM,          16
.equ OFF_IPL,             20
.equ OFF_CONTROL_PTR,     24
.equ OFF_CTX,             28

.equ OFF_DSP_FLUSH,       32
.equ OFF_MMIO_READ,       36
.equ OFF_MMIO_WRITE,      40
.equ OFF_IPL_HLE_STEP,    44

.equ OFF_REG_PC,          48
.equ OFF_REG_PSW,         50
.equ OFF_REG_A,           51
.equ OFF_REG_X,           52
.equ OFF_REG_Y,           53
.equ OFF_REG_SP,          54
.equ OFF_REG_HALTED,      55
.equ OFF_OPCODE_SAVER,    56
.equ OFF_CYCLE_COUNTER,   60

/*
 * Fixed ARMv6K Register Map:
 *   r0..r3 : scratch / EA / bus arguments (helpers preserve r2, r3!)
 *   r4     : PC (16-bit, always masked 0x0000..0xFFFF)
 *   r5     : A  (8-bit, zero-extended 0x00..0xFF)
 *   r6     : X  (8-bit, zero-extended 0x00..0xFF)
 *   r7     : Y  (8-bit, zero-extended 0x00..0xFF)
 *   r8     : (SP << 24) | PSW  (r8[31:24]=SP wraps 8-bit naturally; r8[23:8]=0; r8[7:0]=PSW)
 *   r9     : APURAM* (64 KiB direct pointer)
 *   r10    : cycle_counter (signed int32; decremented by 1 per SPC700 cycle)
 *   r11    : SPC700ArmState*
 *   r12    : 256-entry opcode dispatch table pointer (preserved across helpers)
 */

.macro SET_ZN8 valreg
    bic   r8, r8, #0x82
    lsls  r1, \valreg, #24
    orrmi r8, r8, #0x80
    orreq r8, r8, #0x02
.endm

.macro SET_ZN16 valreg
    bic   r8, r8, #0x82
    lsls  r1, \valreg, #16
    orrmi r8, r8, #0x80
    orreq r8, r8, #0x02
.endm

/* ============================================================================
 * HOT SECTION (<= 4.0 KiB target, 32-byte aligned)
 * ============================================================================ */
.section .text.spc700_hot, "ax", %progbits
.balign 32
.global bb_spc700_arm_hot_start
.global bb_spc700_arm_run
.type bb_spc700_arm_run, %function
bb_spc700_arm_hot_start:

bb_spc700_arm_run:
    push  {r3, r4-r11, lr}         /* 40 bytes -> 8-byte aligned! */
    mov   r11, r0

    /* Load architectural state into r4..r12 */
    ldrh  r4, [r11, #OFF_REG_PC]
    ldrb  r5, [r11, #OFF_REG_A]
    ldrb  r6, [r11, #OFF_REG_X]
    ldrb  r7, [r11, #OFF_REG_Y]
    ldrb  r8, [r11, #OFF_REG_PSW]
    ldrb  r0, [r11, #OFF_REG_SP]
    orr   r8, r8, r0, lsl #24
    ldr   r9, [r11, #OFF_APURAM]
    ldr   r10, [r11, #OFF_CYCLE_COUNTER]
    ldr   r12, [r11, #OFF_DISPATCH_TBL]

    /* Check Halted (0=running, 1=SLEEP/STOP/IPL_HLE, 2=deferred MOV dp,dp to $F4-$F7) */
    ldrb  r0, [r11, #OFF_REG_HALTED]
    cmp   r0, #0
    bne   spc_handle_halted

    ldr   r0, [r11, #OFF_OPCODE_SAVER]
    cmp   r0, #0
    blt   next_op
    mvn   r1, #0
    str   r1, [r11, #OFF_OPCODE_SAVER]
    b     skip_opcode

/* ---- Main instruction dispatch loop (15 ARMv6K instructions!) ---- */
.balign 32
next_op:
    sub   r10, r10, #1
    ldr   r1, [r11, #OFF_DSP_READ_LIMIT]
    cmp   r10, r1
    blt   next_op_slow
    sub   r1, r4, #0x00F0
    cmp   r1, #16
    blo   next_op_slow
    add   r1, r4, #0x40
    tst   r1, #0x10000
    bne   next_op_slow
    ldrb  r0, [r9, r4]
    add   r4, r4, #1
skip_opcode:
    ldr   r1, [r11, #OFF_CYCLE_HACKY_TBL]
    ldrb  r2, [r1, r0]
    cmp   r10, r2
    blt   save_op_and_exit
    ldr   pc, [r12, r0, lsl #2]

next_op_slow:
    mov   r0, r4
    add   r4, r4, #1
    uxth  r4, r4
    bl    read8_after_dec
    b     skip_opcode

save_op_and_exit:
    str   r0, [r11, #OFF_OPCODE_SAVER]

exit_run:
    ldr   r1, [r11, #OFF_DSP_BASE_CYC]
    subs  r1, r1, r10
    ble   1f
    ldr   r0, [r11, #OFF_CTX]
    ldr   r3, [r11, #OFF_DSP_FLUSH]
    blx   r3
    str   r10, [r11, #OFF_DSP_BASE_CYC]
    sub   r0, r10, r0
    str   r0, [r11, #OFF_DSP_READ_LIMIT]
1:
    strh  r4, [r11, #OFF_REG_PC]
    strb  r5, [r11, #OFF_REG_A]
    strb  r6, [r11, #OFF_REG_X]
    strb  r7, [r11, #OFF_REG_Y]
    strb  r8, [r11, #OFF_REG_PSW]
    mov   r0, r8, lsr #24
    strb  r0, [r11, #OFF_REG_SP]
    str   r10, [r11, #OFF_CYCLE_COUNTER]
    pop   {r3, r4-r11, pc}

/* ============================================================================
 * BUS & ADDRESSING HELPERS (all preserve r2, r3, r12!)
 * ============================================================================ */

fetch8:
    sub   r10, r10, #1
    ldr   r1, [r11, #OFF_DSP_READ_LIMIT]
    cmp   r10, r1
    blt   fetch8_slow
    sub   r1, r4, #0x00F0
    cmp   r1, #16
    blo   fetch8_slow
    add   r1, r4, #0x40
    tst   r1, #0x10000
    bne   fetch8_slow
    ldrb  r0, [r9, r4]
    add   r4, r4, #1
    bx    lr

fetch8_slow:
    mov   r0, r4
    add   r4, r4, #1
    uxth  r4, r4
    b     read8_after_dec

fetch16:
    push  {r2, lr}
    bl    fetch8
    mov   r2, r0
    bl    fetch8
    orr   r0, r2, r0, lsl #8
    pop   {r2, pc}

read_dp:
    tst   r8, #0x20
    orrne r0, r0, #0x100
read8:
    sub   r10, r10, #1
read8_after_dec:
    ldr   r1, [r11, #OFF_DSP_READ_LIMIT]
    cmp   r10, r1
    blt   read8_flush
    sub   r1, r0, #0x00F0
    cmp   r1, #16
    blo   read8_mmio
    add   r1, r0, #0x40
    tst   r1, #0x10000
    bne   read8_ipl
    ldrb  r0, [r9, r0]
    bx    lr

write_dp:
    tst   r8, #0x20
    orrne r0, r0, #0x100
write8:
    sub   r10, r10, #1
    push  {r0, r1, r2, r3, r12, lr} /* 24 bytes -> 8-byte aligned */
    ldr   r1, [r11, #OFF_DSP_BASE_CYC]
    sub   r1, r1, r10
    ldr   r0, [r11, #OFF_CTX]
    ldr   r3, [r11, #OFF_DSP_FLUSH]
    blx   r3
    str   r10, [r11, #OFF_DSP_BASE_CYC]
    sub   r0, r10, r0
    str   r0, [r11, #OFF_DSP_READ_LIMIT]
    ldmia sp, {r0, r1}
    strb  r1, [r9, r0]
    sub   r2, r0, #0x00F0
    cmp   r2, #16
    bhs   1f
    mov   r2, r1
    mov   r1, r0
    ldr   r0, [r11, #OFF_CTX]
    ldr   r3, [r11, #OFF_MMIO_WRITE]
    blx   r3
    sub   r0, r10, r0
    str   r0, [r11, #OFF_DSP_READ_LIMIT]
1:
    add   sp, sp, #8
    pop   {r2, r3, r12, pc}

push8:
    mov   r0, r8, lsr #24
    orr   r0, r0, #0x100
    sub   r8, r8, #0x01000000
    b     write8

pop8:
    add   r8, r8, #0x01000000
    mov   r0, r8, lsr #24
    orr   r0, r0, #0x100
    b     read8

/* Shared EA helpers (preserve r2, r3, r12) */
get_ead_dpx:
    push  {r2, lr}
    bl    fetch8
    add   r0, r0, r6
    uxtb  r0, r0
    sub   r10, r10, #1
    pop   {r2, pc}

get_ead_dpy:
    push  {r2, lr}
    bl    fetch8
    add   r0, r0, r7
    uxtb  r0, r0
    sub   r10, r10, #1
    pop   {r2, pc}

get_ea_absx:
    push  {r2, lr}
    bl    fetch16
    add   r0, r0, r6
    uxth  r0, r0
    sub   r10, r10, #1
    pop   {r2, pc}

get_ea_absy:
    push  {r2, lr}
    bl    fetch16
    add   r0, r0, r7
    uxth  r0, r0
    sub   r10, r10, #1
    pop   {r2, pc}

get_ea_idxindir:
    push  {r2, lr}
    bl    get_ead_dpx
    mov   r2, r0
    bl    read_dp
    add   r1, r2, #1
    mov   r2, r0
    uxtb  r0, r1
    bl    read_dp
    orr   r0, r2, r0, lsl #8
    pop   {r2, pc}

get_ea_indiridx:
    push  {r2, lr}
    bl    fetch8
    mov   r2, r0
    bl    read_dp
    add   r1, r2, #1
    mov   r2, r0
    uxtb  r0, r1
    bl    read_dp
    orr   r0, r2, r0, lsl #8
    add   r0, r0, r7
    uxth  r0, r0
    sub   r10, r10, #1
    pop   {r2, pc}

/* ============================================================================
 * 72 ALU OPCODES: OR (0), AND (1), EOR (2), CMP (3), ADC (4), SBC (5)
 * ============================================================================ */
alu_apply:
    add   pc, pc, r2, lsl #2
    nop
    b     alu_do_or
    b     alu_do_and
    b     alu_do_eor
    b     alu_do_cmp
    b     alu_do_adc
    /* fall through to alu_do_sbc (op == 5) */

alu_do_sbc:
    and   r2, r8, #1
    eor   r2, r2, #1
    sub   r2, r0, r2
    sub   r2, r2, r1
    bic   r8, r8, #0xCB
    tst   r2, #0x100
    orreq r8, r8, #0x01
    eor   r1, r0, r1
    eor   r0, r0, r2
    and   r0, r0, r1
    tst   r0, #0x80
    orrne r8, r8, #0x40
    eor   r1, r1, r2
    tst   r1, #0x10
    orreq r8, r8, #0x08
    uxtb  r0, r2
alu_zn8_ret:
    SET_ZN8 r0
    bx    lr

alu_do_or:
    orr   r0, r0, r1
    b     alu_zn8_ret
alu_do_and:
    and   r0, r0, r1
    b     alu_zn8_ret
alu_do_eor:
    eor   r0, r0, r1
    b     alu_zn8_ret

alu_do_cmp:
    sub   r2, r0, r1
    bic   r8, r8, #0x83
    tst   r2, #0x100
    orreq r8, r8, #0x01
    lsls  r1, r2, #24
    orrmi r8, r8, #0x80
    orreq r8, r8, #0x02
    bx    lr

alu_do_adc:
    and   r2, r8, #1
    add   r2, r2, r0
    add   r2, r2, r1
    bic   r8, r8, #0xCB
    tst   r2, #0x100
    orrne r8, r8, #0x01
    eor   r1, r0, r1
    eor   r0, r0, r2
    bic   r0, r0, r1
    tst   r0, #0x80
    orrne r8, r8, #0x40
    eor   r1, r1, r2
    tst   r1, #0x10
    orrne r8, r8, #0x08
    uxtb  r0, r2
    b     alu_zn8_ret

alu_a_finish:
    mov   r1, r0
    mov   r0, r5
    bl    alu_apply
    mov   r5, r0
    b     next_op

op_alu_a_imm:
    lsr   r2, r0, #5
    bl    fetch8
    b     alu_a_finish
op_alu_a_dp:
    lsr   r2, r0, #5
    bl    fetch8
    bl    read_dp
    b     alu_a_finish
op_alu_a_dpx:
    lsr   r2, r0, #5
    bl    get_ead_dpx
    bl    read_dp
    b     alu_a_finish
op_alu_a_abs:
    lsr   r2, r0, #5
    bl    fetch16
    bl    read8
    b     alu_a_finish
op_alu_a_absx:
    lsr   r2, r0, #5
    bl    get_ea_absx
    bl    read8
    b     alu_a_finish
op_alu_a_absy:
    lsr   r2, r0, #5
    bl    get_ea_absy
    bl    read8
    b     alu_a_finish
op_alu_a_ind:
    lsr   r2, r0, #5
    sub   r10, r10, #1
    mov   r0, r6
    bl    read_dp
    b     alu_a_finish
op_alu_a_idxind:
    lsr   r2, r0, #5
    bl    get_ea_idxindir
    bl    read8
    b     alu_a_finish
op_alu_a_indidx:
    lsr   r2, r0, #5
    bl    get_ea_indiridx
    bl    read8
    b     alu_a_finish

alu_dp_finish:
    mov   r3, r0
    push  {r1, r2}
    bl    read_dp
    pop   {r1, r2}
    cmp   r2, #3
    beq   alu_dp_cmp
    bl    alu_apply
    mov   r1, r0
    mov   r0, r3
    bl    write_dp
    b     next_op
alu_dp_cmp:
    bl    alu_do_cmp
    sub   r10, r10, #1
    b     next_op

op_alu_dp_dp:
    lsr   r2, r0, #5
    bl    fetch8
    bl    read_dp
    mov   r3, r0
    bl    fetch8
    mov   r1, r3
    b     alu_dp_finish
op_alu_dp_imm:
    lsr   r2, r0, #5
    bl    fetch8
    mov   r3, r0
    bl    fetch8
    mov   r1, r3
    b     alu_dp_finish
op_alu_ind_ind:
    lsr   r2, r0, #5
    sub   r10, r10, #1
    mov   r0, r7
    bl    read_dp
    mov   r1, r0
    mov   r0, r6
    b     alu_dp_finish

cmp_x_finish:
    mov   r1, r0
    mov   r0, r6
    bl    alu_do_cmp
    b     next_op
cmp_y_finish:
    mov   r1, r0
    mov   r0, r7
    bl    alu_do_cmp
    b     next_op

op_cmp_x_imm:                      /* 0xC8 */
    bl    fetch8
    b     cmp_x_finish
op_cmp_x_dp:                       /* 0x3E */
    bl    fetch8
    bl    read_dp
    b     cmp_x_finish
op_cmp_x_abs:                      /* 0x1E */
    bl    fetch16
    bl    read8
    b     cmp_x_finish
op_cmp_y_imm:                      /* 0xAD */
    bl    fetch8
    b     cmp_y_finish
op_cmp_y_dp:                       /* 0x7E */
    bl    fetch8
    bl    read_dp
    b     cmp_y_finish
op_cmp_y_abs:                      /* 0x5E */
    bl    fetch16
    bl    read8
    b     cmp_y_finish

/* ============================================================================
 * MOV OPCODES
 * ============================================================================ */
mov_a_done:
    mov   r5, r0
    SET_ZN8 r5
    b     next_op
mov_x_done:
    mov   r6, r0
    SET_ZN8 r6
    b     next_op
mov_y_done:
    mov   r7, r0
    SET_ZN8 r7
    b     next_op

op_mov_a_imm:                      /* 0xE8 */
    bl    fetch8
    b     mov_a_done
op_mov_a_dp:                       /* 0xE4 */
    bl    fetch8
    bl    read_dp
    b     mov_a_done
op_mov_a_dpx:                      /* 0xF4 */
    bl    get_ead_dpx
    bl    read_dp
    b     mov_a_done
op_mov_a_abs:                      /* 0xE5 */
    bl    fetch16
    bl    read8
    b     mov_a_done
op_mov_a_absx:                     /* 0xF5 */
    bl    get_ea_absx
    bl    read8
    b     mov_a_done
op_mov_a_absy:                     /* 0xF6 */
    bl    get_ea_absy
    bl    read8
    b     mov_a_done
op_mov_a_ind:                      /* 0xE6 */
    sub   r10, r10, #1
    mov   r0, r6
    bl    read_dp
    b     mov_a_done
op_mov_a_indpi:                    /* 0xBF */
    sub   r10, r10, #1
    mov   r0, r6
    bl    read_dp
    sub   r10, r10, #1
    add   r6, r6, #1
    uxtb  r6, r6
    b     mov_a_done
op_mov_a_idxind:                   /* 0xE7 */
    bl    get_ea_idxindir
    bl    read8
    b     mov_a_done
op_mov_a_indidx:                   /* 0xF7 */
    bl    get_ea_indiridx
    bl    read8
    b     mov_a_done

op_mov_x_imm:                      /* 0xCD */
    bl    fetch8
    b     mov_x_done
op_mov_x_dp:                       /* 0xF8 */
    bl    fetch8
    bl    read_dp
    b     mov_x_done
op_mov_x_dpy:                      /* 0xF9 */
    bl    get_ead_dpy
    bl    read_dp
    b     mov_x_done
op_mov_x_abs:                      /* 0xE9 */
    bl    fetch16
    bl    read8
    b     mov_x_done

op_mov_y_imm:                      /* 0x8D */
    bl    fetch8
    b     mov_y_done
op_mov_y_dp:                       /* 0xEB */
    bl    fetch8
    bl    read_dp
    b     mov_y_done
op_mov_y_dpx:                      /* 0xFB */
    bl    get_ead_dpx
    bl    read_dp
    b     mov_y_done
op_mov_y_abs:                      /* 0xEC */
    bl    fetch16
    bl    read8
    b     mov_y_done

op_mov_a_x:                        /* 0x7D */
    sub   r10, r10, #1
    mov   r0, r6
    b     mov_a_done
op_mov_a_y:                        /* 0xDD */
    sub   r10, r10, #1
    mov   r0, r7
    b     mov_a_done
op_mov_x_a:                        /* 0x5D */
    sub   r10, r10, #1
    mov   r0, r5
    b     mov_x_done
op_mov_x_sp:                       /* 0x9D */
    sub   r10, r10, #1
    mov   r0, r8, lsr #24
    b     mov_x_done
op_mov_y_a:                        /* 0xFD */
    sub   r10, r10, #1
    mov   r0, r5
    b     mov_y_done
op_mov_sp_x:                       /* 0xBD */
    sub   r10, r10, #1
    bic   r8, r8, #0xFF000000
    orr   r8, r8, r6, lsl #24
    b     next_op

store_dp_dummy:
    mov   r3, r0
    bl    read_dp
    mov   r0, r3
    mov   r1, r2
    bl    write_dp
    b     next_op
store_abs_dummy:
    mov   r3, r0
    bl    read8
    mov   r0, r3
    mov   r1, r2
    bl    write8
    b     next_op

op_mov_dp_a:                       /* 0xC4 */
    mov   r2, r5
    bl    fetch8
    b     store_dp_dummy
op_mov_dp_x:                       /* 0xD8 */
    mov   r2, r6
    bl    fetch8
    b     store_dp_dummy
op_mov_dp_y:                       /* 0xCB */
    mov   r2, r7
    bl    fetch8
    b     store_dp_dummy
op_mov_dpx_a:                      /* 0xD4 */
    mov   r2, r5
    bl    get_ead_dpx
    b     store_dp_dummy
op_mov_dpx_y:                      /* 0xDB */
    mov   r2, r7
    bl    get_ead_dpx
    b     store_dp_dummy
op_mov_dpy_x:                      /* 0xD9 */
    mov   r2, r6
    bl    get_ead_dpy
    b     store_dp_dummy
op_mov_dp_imm:                     /* 0x8F */
    bl    fetch8
    mov   r2, r0
    bl    fetch8
    b     store_dp_dummy
op_mov_abs_a:                      /* 0xC5 */
    mov   r2, r5
    bl    fetch16
    b     store_abs_dummy
op_mov_abs_x:                      /* 0xC9 */
    mov   r2, r6
    bl    fetch16
    b     store_abs_dummy
op_mov_abs_y:                      /* 0xCC */
    mov   r2, r7
    bl    fetch16
    b     store_abs_dummy
op_mov_absx_a:                     /* 0xD5 */
    mov   r2, r5
    bl    get_ea_absx
    b     store_abs_dummy
op_mov_absy_a:                     /* 0xD6 */
    mov   r2, r5
    bl    get_ea_absy
    b     store_abs_dummy
op_mov_ind_a:                      /* 0xC6 */
    sub   r10, r10, #1
    mov   r2, r5
    mov   r0, r6
    b     store_dp_dummy
op_mov_indpi_a:                    /* 0xAF */
    sub   r10, r10, #2
    mov   r0, r6
    mov   r1, r5
    bl    write_dp
    add   r6, r6, #1
    uxtb  r6, r6
    b     next_op
op_mov_idxind_a:                   /* 0xC7 */
    mov   r2, r5
    bl    get_ea_idxindir
    b     store_abs_dummy
op_mov_indidx_a:                   /* 0xD7 */
    mov   r2, r5
    bl    get_ea_indiridx
    b     store_abs_dummy

op_mov_dp_dp:                      /* 0xFA */
    bl    fetch8
    bl    read_dp
    mov   r2, r0
    bl    fetch8
    cmp   r10, #1
    blt   mov_dp_dp_defer_check
1:
    mov   r1, r2
    bl    write_dp
    b     next_op

/* ============================================================================
 * 24+6 RMW OPCODES: ASL(0), ROL(1), LSR(2), ROR(3), DEC(4), INC(5)
 * ============================================================================ */
rmw_apply:
    add   pc, pc, r2, lsl #2
    nop
    b     rmw_asl
    b     rmw_rol
    b     rmw_lsr
    b     rmw_ror
    b     rmw_dec
    /* fall through to rmw_inc */
rmw_inc:
    add   r0, r0, #1
    uxtb  r0, r0
    b     alu_zn8_ret
rmw_dec:
    sub   r0, r0, #1
    uxtb  r0, r0
    b     alu_zn8_ret
rmw_asl:
    bic   r8, r8, #0x01
    tst   r0, #0x80
    orrne r8, r8, #0x01
    lsl   r0, r0, #1
    uxtb  r0, r0
    b     alu_zn8_ret
rmw_rol:
    and   r1, r8, #0x01
    bic   r8, r8, #0x01
    tst   r0, #0x80
    orrne r8, r8, #0x01
    orr   r0, r1, r0, lsl #1
    uxtb  r0, r0
    b     alu_zn8_ret
rmw_lsr:
    bic   r8, r8, #0x01
    tst   r0, #0x01
    orrne r8, r8, #0x01
    lsr   r0, r0, #1
    b     alu_zn8_ret
rmw_ror:
    lsl   r1, r8, #7
    bic   r8, r8, #0x01
    tst   r0, #0x01
    orrne r8, r8, #0x01
    orr   r0, r1, r0, lsr #1
    uxtb  r0, r0
    b     alu_zn8_ret

op_rmw_a:
    lsr   r2, r0, #5
    mov   r0, r5
    bl    rmw_apply
    mov   r5, r0
    sub   r10, r10, #1
    b     next_op
op_rmw_dp:
    lsr   r2, r0, #5
    bl    fetch8
rmw_dp_common:
    mov   r3, r0
    bl    read_dp
    bl    rmw_apply
    mov   r1, r0
    mov   r0, r3
    bl    write_dp
    b     next_op
op_rmw_dpx:
    lsr   r2, r0, #5
    bl    get_ead_dpx
    b     rmw_dp_common
op_rmw_abs:
    lsr   r2, r0, #5
    bl    fetch16
    mov   r3, r0
    bl    read8
    bl    rmw_apply
    mov   r1, r0
    mov   r0, r3
    bl    write8
    b     next_op

op_dec_x:                          /* 0x1D */
    sub   r10, r10, #1
    sub   r0, r6, #1
    uxtb  r0, r0
    b     mov_x_done
op_inc_x:                          /* 0x3D */
    sub   r10, r10, #1
    add   r0, r6, #1
    uxtb  r0, r0
    b     mov_x_done
op_dec_y:                          /* 0xDC */
    sub   r10, r10, #1
    sub   r0, r7, #1
    uxtb  r0, r0
    b     mov_y_done
op_inc_y:                          /* 0xFC */
    sub   r10, r10, #1
    add   r0, r7, #1
    uxtb  r0, r0
    b     mov_y_done

/* ============================================================================
 * BIT OPS: SET1/CLR1 (16), OR1/AND1/EOR1/MOV1/NOT1 (8)
 * ============================================================================ */
op_setclr1:
    mov   r2, r0
    bl    fetch8
    mov   r3, r0
    bl    read_dp
    lsr   r1, r2, #5
    mov   r12, #1
    lsl   r1, r12, r1
    ldr   r12, [r11, #OFF_DISPATCH_TBL]
    tst   r2, #0x10
    orreq r1, r0, r1
    bicne r1, r0, r1
    mov   r0, r3
    bl    write_dp
    b     next_op

op_c_mb:
    mov   r2, r0
    bl    fetch16
    lsr   r3, r0, #13
    bic   r0, r0, #0xE000
    bl    read8
    and   r1, r2, #0xA0            /* bwn true ONLY for 0x2A and 0x6A */
    cmp   r1, #0x20
    mvneq r0, r0
    lsr   r0, r0, r3
    and   r0, r0, #1
    lsr   r1, r2, #6               /* 0=OR1, 1=AND1, 2=EOR1/MOV1 */
    cmp   r1, #1
    blo   1f
    beq   2f
    tst   r2, #0x20
    bne   3f
    eor   r8, r8, r0               /* EOR1 */
    sub   r10, r10, #1
    b     next_op
3:  bic   r8, r8, #1               /* MOV1 C, m.b */
    orr   r8, r8, r0
    b     next_op
1:  orr   r8, r8, r0               /* OR1 */
    sub   r10, r10, #1
    b     next_op
2:  cmp   r0, #0                   /* AND1 */
    biceq r8, r8, #1
    b     next_op

op_mb_c_mov1:                      /* 0xCA */
    bl    fetch16
    lsr   r2, r0, #13
    bic   r3, r0, #0xE000
    mov   r0, r3
    bl    read8
    mov   r1, #1
    bic   r0, r0, r1, lsl r2
    and   r1, r8, #1
    orr   r1, r0, r1, lsl r2
    sub   r10, r10, #1
    mov   r0, r3
    bl    write8
    b     next_op

op_mb_not1:                        /* 0xEA */
    bl    fetch16
    lsr   r2, r0, #13
    bic   r3, r0, #0xE000
    mov   r0, r3
    bl    read8
    mov   r1, #1
    eor   r1, r0, r1, lsl r2
    mov   r0, r3
    bl    write8
    b     next_op

/* ============================================================================
 * 16-BIT WORD OPS: ADDW, SUBW, CMPW, MOVW, INCW, DECW
 * ============================================================================ */
read_dp16:
    push  {r3, lr}
    bl    fetch8
    mov   r3, r0
    bl    read_dp
    add   r1, r3, #1
    mov   r3, r0
    cmp   r2, #0
    subne r10, r10, #1
    uxtb  r0, r1
    bl    read_dp
    orr   r0, r3, r0, lsl #8
    pop   {r3, pc}

op_movw_ya_dp:                     /* 0xBA */
    mov   r2, #1
    bl    read_dp16
    uxtb  r5, r0
    lsr   r7, r0, #8
    SET_ZN16 r0
    b     next_op

op_cmpw_ya_dp:                     /* 0x5A */
    mov   r2, #0
    bl    read_dp16
    orr   r1, r5, r7, lsl #8
    sub   r2, r1, r0
    bic   r8, r8, #0x83
    tst   r2, #0x10000
    orreq r8, r8, #0x01
    SET_ZN16 r2
    b     next_op

op_addw_ya_dp:                     /* 0x7A */
    mov   r2, #1
    bl    read_dp16
    orr   r1, r5, r7, lsl #8
    add   r2, r1, r0
    bic   r8, r8, #0xCB
    tst   r2, #0x10000
    orrne r8, r8, #0x01
    eor   r0, r1, r0
    eor   r1, r1, r2
    bic   r1, r1, r0
    tst   r1, #0x8000
    orrne r8, r8, #0x40
    eor   r0, r0, r2
    tst   r0, #0x1000
    orrne r8, r8, #0x08
    uxtb  r5, r2
    uxtb  r7, r2, ror #8
    SET_ZN16 r2
    b     next_op

op_subw_ya_dp:                     /* 0x9A */
    mov   r2, #1
    bl    read_dp16
    orr   r1, r5, r7, lsl #8
    sub   r2, r1, r0
    bic   r8, r8, #0xCB
    tst   r2, #0x10000
    orreq r8, r8, #0x01
    eor   r0, r1, r0
    eor   r1, r1, r2
    and   r1, r1, r0
    tst   r1, #0x8000
    orrne r8, r8, #0x40
    eor   r0, r0, r2
    tst   r0, #0x1000
    orreq r8, r8, #0x08
    uxtb  r5, r2
    uxtb  r7, r2, ror #8
    SET_ZN16 r2
    b     next_op

op_movw_dp_ya:                     /* 0xDA */
    bl    fetch8
    mov   r3, r0
    bl    read_dp
    mov   r0, r3
    mov   r1, r5
    bl    write_dp
    add   r0, r3, #1
    uxtb  r0, r0
    mov   r1, r7
    bl    write_dp
    b     next_op

op_decw_dp:                        /* 0x1A */
    mvn   r2, #0
    b     decw_incw_common
op_incw_dp:                        /* 0x3A */
    mov   r2, #1
decw_incw_common:
    bl    fetch8
    mov   r3, r0
    bl    read_dp
    add   r2, r0, r2
    uxth  r2, r2
    mov   r0, r3
    uxtb  r1, r2
    bl    write_dp
    add   r3, r3, #1
    uxtb  r3, r3
    mov   r0, r3
    bl    read_dp
    add   r2, r2, r0, lsl #8
    uxth  r2, r2
    mov   r0, r3
    lsr   r1, r2, #8
    bl    write_dp
    SET_ZN16 r2
    b     next_op

/* ============================================================================
 * BRANCHES, CBNE, DBNZ, BBS/BBC, JUMPS, CALLS, RETURNS, STACK, FLAGS
 * ============================================================================ */
branch_take:
    sxtb  r0, r0
    sub   r10, r10, #2
    add   r4, r4, r0
    uxth  r4, r4
    b     next_op

op_bra:                            /* 0x2F */
    bl    fetch8
    b     branch_take

/* 0x10/30/50/70/90/B0/D0/F0: BPL/BMI/BVC/BVS/BCC/BCS/BNE/BEQ */
op_bxx:
    mov   r2, r0
    bl    fetch8
    adr   r1, bxx_mask_tbl
    ldrb  r1, [r1, r2, lsr #6]
    and   r1, r8, r1               /* 0 if flag clear, nonzero if flag set */
    cmp   r1, #0
    movne r1, #0x20                /* normalize to bit 5 */
    eor   r1, r1, r2               /* bit 5 == 0 iff condition matches! */
    tst   r1, #0x20
    beq   branch_take
    b     next_op
bxx_mask_tbl:
    .byte 0x80, 0x40, 0x01, 0x02

op_bbx:                            /* 0x03..0xF3 */
    mov   r2, r0
    bl    fetch8
    bl    read_dp
    mov   r3, r0
    bl    fetch8
    sub   r10, r10, #1
    lsr   r1, r2, #5
    lsr   r3, r3, r1
    lsr   r2, r2, #4
    eor   r3, r3, r2
    tst   r3, #1
    bne   branch_take
    b     next_op

op_cbne_dp:                        /* 0x2E */
    bl    fetch8
cbne_common:
    bl    read_dp
    mov   r3, r0
    bl    fetch8
    sub   r10, r10, #1
    cmp   r5, r3
    bne   branch_take
    b     next_op
op_cbne_dpx:                       /* 0xDE */
    bl    get_ead_dpx
    b     cbne_common

op_dbnz_y:                         /* 0xFE */
    bl    fetch8
    sub   r10, r10, #2
    sub   r7, r7, #1
    uxtb  r7, r7
    cmp   r7, #0
    bne   branch_take
    b     next_op

op_dbnz_dp:                        /* 0x6E */
    bl    fetch8
    mov   r3, r0
    bl    read_dp
    sub   r2, r0, #1
    uxtb  r2, r2
    mov   r0, r3
    mov   r1, r2
    bl    write_dp
    bl    fetch8
    cmp   r2, #0
    bne   branch_take
    b     next_op

op_jmp:                            /* 0x5F */
    bl    fetch16
    mov   r4, r0
    b     next_op

op_jmpii:                          /* 0x1F */
    bl    get_ea_absx
    mov   r3, r0
    bl    read8
    mov   r2, r0
    add   r0, r3, #1
    uxth  r0, r0
    bl    read8
    orr   r4, r2, r0, lsl #8
    b     next_op

op_call:                           /* 0x3F */
    bl    fetch16
    mov   r2, r0
    sub   r10, r10, #1
    lsr   r1, r4, #8
    bl    push8
    uxtb  r1, r4
    bl    push8
    sub   r10, r10, #2
    mov   r4, r2
    b     next_op

op_ret:                            /* 0x6F */
    bl    pop8
    mov   r2, r0
    bl    pop8
    orr   r4, r2, r0, lsl #8
    sub   r10, r10, #2
    b     next_op

op_push_psw:                       /* 0x0D */
    uxtb  r1, r8
    b     push_common
op_push_a:                         /* 0x2D */
    mov   r1, r5
    b     push_common
op_push_x:                         /* 0x4D */
    mov   r1, r6
    b     push_common
op_push_y:                         /* 0x6D */
    mov   r1, r7
push_common:
    sub   r10, r10, #1
    bl    push8
    sub   r10, r10, #1
    b     next_op

pop_io:
    push  {r2, lr}
    sub   r10, r10, #1
    bl    pop8
    sub   r10, r10, #1
    pop   {r2, pc}

op_pop_psw:                        /* 0x8E */
    bl    pop_io
    bic   r8, r8, #0xFF
    orr   r8, r8, r0
    b     next_op
op_pop_a:                          /* 0xAE */
    bl    pop_io
    mov   r5, r0
    b     next_op
op_pop_x:                          /* 0xCE */
    bl    pop_io
    mov   r6, r0
    b     next_op
op_pop_y:                          /* 0xEE */
    bl    pop_io
    mov   r7, r0
    b     next_op

op_nop:                            /* 0x00 */
    sub   r10, r10, #1
    b     next_op
op_clrp:                           /* 0x20 */
    sub   r10, r10, #1
    bic   r8, r8, #0x20
    b     next_op
op_setp:                           /* 0x40 */
    sub   r10, r10, #1
    orr   r8, r8, #0x20
    b     next_op
op_clrc:                           /* 0x60 */
    sub   r10, r10, #1
    bic   r8, r8, #0x01
    b     next_op
op_setc:                           /* 0x80 */
    sub   r10, r10, #1
    orr   r8, r8, #0x01
    b     next_op
op_clrv:                           /* 0xE0 */
    sub   r10, r10, #1
    bic   r8, r8, #0x48
    b     next_op
op_notc:                           /* 0xED */
    eor   r8, r8, #0x01
    sub   r10, r10, #2
    b     next_op
op_ei:                             /* 0xA0 */
    orr   r8, r8, #0x04
    sub   r10, r10, #2
    b     next_op
op_di:                             /* 0xC0 */
    bic   r8, r8, #0x04
    sub   r10, r10, #2
    b     next_op

op_xcn:                            /* 0x9F */
    orr   r0, r5, r5, lsl #8
    lsr   r5, r0, #4
    uxtb  r5, r5
    SET_ZN8 r5
    sub   r10, r10, #4
    b     next_op

op_mul:                            /* 0xCF */
    mul   r0, r7, r5
    uxtb  r5, r0
    lsr   r7, r0, #8
    SET_ZN8 r7
    sub   r10, r10, #8
    b     next_op

.pool
.balign 32
.global bb_spc700_arm_hot_end
bb_spc700_arm_hot_end:
.size bb_spc700_arm_run, .-bb_spc700_arm_run

/* ============================================================================
 * COLD SECTION (rare ops, slow bus paths, IPL_HLE/Halted — out of L1I hot set!)
 * ============================================================================ */
.section .text.spc700_cold, "ax", %progbits
.balign 32
.global bb_spc700_arm_cold
.type bb_spc700_arm_cold, %function
bb_spc700_arm_cold:

read8_ipl:
    ldr   r1, [r11, #OFF_CONTROL_PTR]
    ldrb  r1, [r1]
    tst   r1, #0x80
    ldrbeq r0, [r9, r0]
    bxeq  lr
    ldr   r1, [r11, #OFF_IPL]
    and   r0, r0, #0x3F
    ldrb  r0, [r1, r0]
    bx    lr

read8_flush:
    push  {r0, r1, r2, r3, r12, lr}
    ldr   r1, [r11, #OFF_DSP_BASE_CYC]
    sub   r1, r1, r10
    ldr   r0, [r11, #OFF_CTX]
    ldr   r3, [r11, #OFF_DSP_FLUSH]
    blx   r3
    str   r10, [r11, #OFF_DSP_BASE_CYC]
    sub   r0, r10, r0
    str   r0, [r11, #OFF_DSP_READ_LIMIT]
    pop   {r0, r1, r2, r3, r12, lr}
    sub   r1, r0, #0x00F0
    cmp   r1, #16
    blo   read8_mmio
    add   r1, r0, #0x40
    tst   r1, #0x10000
    bne   read8_ipl
    ldrb  r0, [r9, r0]
    bx    lr

read8_mmio:
    push  {r0, r1, r2, r3, r12, lr}
    ldr   r1, [r11, #OFF_DSP_BASE_CYC]
    subs  r1, r1, r10
    ble   1f
    ldr   r0, [r11, #OFF_CTX]
    ldr   r3, [r11, #OFF_DSP_FLUSH]
    blx   r3
    str   r10, [r11, #OFF_DSP_BASE_CYC]
    sub   r0, r10, r0
    str   r0, [r11, #OFF_DSP_READ_LIMIT]
1:
    ldr   r1, [sp, #0]
    ldr   r0, [r11, #OFF_CTX]
    ldr   r3, [r11, #OFF_MMIO_READ]
    blx   r3
    add   sp, sp, #8
    pop   {r2, r3, r12, pc}

mov_dp_dp_defer_check:
    tst   r8, #0x20
    bne   1f
    bic   r1, r0, #3
    cmp   r1, #0xF4
    bne   1f
    orr   r1, r2, r0, lsl #8
    str   r1, [r11, #OFF_OPCODE_SAVER]
    mov   r1, #2
    strb  r1, [r11, #OFF_REG_HALTED]
    b     exit_run
1:
    mov   r1, r2
    bl    write_dp
    b     next_op

spc_handle_halted:
    tst   r0, #2
    beq   halted_balted
    cmp   r10, #1
    blt   exit_run
    ldr   r1, [r11, #OFF_OPCODE_SAVER]
    uxtb  r0, r1, ror #8
    uxtb  r1, r1
    bl    write8
    mov   r0, #0
    strb  r0, [r11, #OFF_REG_HALTED]
    mvn   r0, #0
    str   r0, [r11, #OFF_OPCODE_SAVER]
    b     next_op

halted_balted:
    cmp   r10, #0
    ble   exit_run
    add   r1, r4, #0x40
    tst   r1, #0x10000
    beq   halted_io_only
    ldr   r3, [r11, #OFF_IPL_HLE_STEP]
    cmp   r3, #0
    beq   halted_io_only
    ldr   r1, [r11, #OFF_DSP_BASE_CYC]
    subs  r1, r1, r10
    ble   1f
    ldr   r0, [r11, #OFF_CTX]
    ldr   r3, [r11, #OFF_DSP_FLUSH]
    blx   r3
    str   r10, [r11, #OFF_DSP_BASE_CYC]
    sub   r0, r10, r0
    str   r0, [r11, #OFF_DSP_READ_LIMIT]
1:
    strh  r4, [r11, #OFF_REG_PC]
    strb  r5, [r11, #OFF_REG_A]
    strb  r6, [r11, #OFF_REG_X]
    strb  r7, [r11, #OFF_REG_Y]
    strb  r8, [r11, #OFF_REG_PSW]
    mov   r0, r8, lsr #24
    strb  r0, [r11, #OFF_REG_SP]
    str   r10, [r11, #OFF_CYCLE_COUNTER]
    ldr   r0, [r11, #OFF_CTX]
    mov   r1, r11
    ldr   r3, [r11, #OFF_IPL_HLE_STEP]
    blx   r3
    ldrh  r4, [r11, #OFF_REG_PC]
    ldrb  r5, [r11, #OFF_REG_A]
    ldrb  r6, [r11, #OFF_REG_X]
    ldrb  r7, [r11, #OFF_REG_Y]
    ldrb  r8, [r11, #OFF_REG_PSW]
    ldrb  r0, [r11, #OFF_REG_SP]
    orr   r8, r8, r0, lsl #24
    ldr   r10, [r11, #OFF_CYCLE_COUNTER]
    ldr   r12, [r11, #OFF_DISPATCH_TBL]
    ldrb  r0, [r11, #OFF_REG_HALTED]
    cmp   r0, #0
    beq   next_op
    b     halted_balted

halted_io_only:
    mov   r10, #0
    b     exit_run

op_tset1:                          /* 0x0E */
    mov   r2, #1
    b     tsetclr_common
op_tclr1:                          /* 0x4E */
    mov   r2, #0
tsetclr_common:
    bl    fetch16
    mov   r3, r0
    bl    read8
    push  {r0, r2}
    mov   r0, r3
    bl    read8
    pop   {r0, r2}
    sub   r1, r5, r0
    SET_ZN8 r1
    cmp   r2, #0
    orrne r1, r0, r5
    biceq r1, r0, r5
    mov   r0, r3
    bl    write8
    b     next_op

op_pcall:                          /* 0x4F */
    bl    fetch8
    orr   r2, r0, #0xFF00
    sub   r10, r10, #2
    lsr   r1, r4, #8
    bl    push8
    uxtb  r1, r4
    bl    push8
    mov   r4, r2
    b     next_op

op_tcall:                          /* 0x01..0xF1 */
    lsr   r2, r0, #4
    lsr   r1, r4, #8
    bl    push8
    uxtb  r1, r4
    bl    push8
    sub   r10, r10, #1
    mov   r3, #0xFF00
    orr   r3, r3, #0xDE
    sub   r3, r3, r2, lsl #1
    mov   r0, r3
    bl    read8
    mov   r2, r0
    add   r0, r3, #1
    bl    read8
    orr   r4, r2, r0, lsl #8
    sub   r10, r10, #2
    b     next_op

op_brk:                            /* 0x0F */
    lsr   r1, r4, #8
    bl    push8
    uxtb  r1, r4
    bl    push8
    uxtb  r1, r8
    bl    push8
    mov   r0, #0xFF00
    orr   r0, r0, #0xDE
    bl    read8
    mov   r2, r0
    mov   r0, #0xFF00
    orr   r0, r0, #0xDF
    bl    read8
    orr   r4, r2, r0, lsl #8
    orr   r8, r8, #0x10
    bic   r8, r8, #0x04
    sub   r10, r10, #2
    b     next_op

op_reti:                           /* 0x7F */
    bl    pop8
    bic   r8, r8, #0xFF
    orr   r8, r8, r0
    b     op_ret

op_div:                            /* 0x9E */
    and   r0, r7, #0x0F
    and   r1, r6, #0x0F
    sub   r0, r0, r1
    bic   r8, r8, #0x48
    tst   r0, #0x10
    orreq r8, r8, #0x08
    orr   r0, r5, r7, lsl #8
    lsl   r0, r0, #15
    lsl   r1, r6, #24
    sub   r3, r1, #1
    mov   r2, #9
1:
    lsls  r0, r0, #1
    bcs   2f
    cmp   r0, r1
    subhs r0, r0, r3
    b     3f
2:
    cmp   r0, r1
    sublo r0, r0, r3
3:
    subs  r2, r2, #1
    bne   1b
    uxtb  r5, r0
    lsr   r7, r0, #24
    tst   r0, #0x100
    orrne r8, r8, #0x40
    SET_ZN8 r5
    sub   r10, r10, #11
    b     next_op

op_daa:                            /* 0xDF */
    tst   r8, #0x01
    bne   1f
    cmp   r5, #0x99
    bls   2f
1:
    add   r5, r5, #0x60
    uxtb  r5, r5
    orr   r8, r8, #0x01
2:
    tst   r8, #0x08
    bne   3f
    and   r0, r5, #0x0F
    cmp   r0, #0x09
    bls   4f
3:
    add   r5, r5, #0x06
    uxtb  r5, r5
4:
    SET_ZN8 r5
    sub   r10, r10, #2
    b     next_op

op_das:                            /* 0xBE */
    tst   r8, #0x01
    beq   1f
    cmp   r5, #0x99
    bls   2f
1:
    sub   r5, r5, #0x60
    uxtb  r5, r5
    bic   r8, r8, #0x01
2:
    tst   r8, #0x08
    beq   3f
    and   r0, r5, #0x0F
    cmp   r0, #0x09
    bls   4f
3:
    sub   r5, r5, #0x06
    uxtb  r5, r5
4:
    SET_ZN8 r5
    sub   r10, r10, #2
    b     next_op

op_sleep_stop:                     /* 0xEF, 0xFF */
    mov   r0, #1
    strb  r0, [r11, #OFF_REG_HALTED]
    b     halted_balted

.pool
.size bb_spc700_arm_cold, .-bb_spc700_arm_cold

/* ============================================================================
 * 256-ENTRY DISPATCH TABLE (1 KiB)
 * ============================================================================ */
.section .rodata.spc700_tbl, "a", %progbits
.balign 32
.global bb_spc700_arm_dispatch_tbl
bb_spc700_arm_dispatch_tbl:
    /* 0x00..0x0F */
    .word op_nop, op_tcall, op_setclr1, op_bbx, op_alu_a_dp, op_alu_a_abs, op_alu_a_ind, op_alu_a_idxind
    .word op_alu_a_imm, op_alu_dp_dp, op_c_mb, op_rmw_dp, op_rmw_abs, op_push_psw, op_tset1, op_brk
    /* 0x10..0x1F */
    .word op_bxx, op_tcall, op_setclr1, op_bbx, op_alu_a_dpx, op_alu_a_absx, op_alu_a_absy, op_alu_a_indidx
    .word op_alu_dp_imm, op_alu_ind_ind, op_decw_dp, op_rmw_dpx, op_rmw_a, op_dec_x, op_cmp_x_abs, op_jmpii
    /* 0x20..0x2F */
    .word op_clrp, op_tcall, op_setclr1, op_bbx, op_alu_a_dp, op_alu_a_abs, op_alu_a_ind, op_alu_a_idxind
    .word op_alu_a_imm, op_alu_dp_dp, op_c_mb, op_rmw_dp, op_rmw_abs, op_push_a, op_cbne_dp, op_bra
    /* 0x30..0x3F */
    .word op_bxx, op_tcall, op_setclr1, op_bbx, op_alu_a_dpx, op_alu_a_absx, op_alu_a_absy, op_alu_a_indidx
    .word op_alu_dp_imm, op_alu_ind_ind, op_incw_dp, op_rmw_dpx, op_rmw_a, op_inc_x, op_cmp_x_dp, op_call
    /* 0x40..0x4F */
    .word op_setp, op_tcall, op_setclr1, op_bbx, op_alu_a_dp, op_alu_a_abs, op_alu_a_ind, op_alu_a_idxind
    .word op_alu_a_imm, op_alu_dp_dp, op_c_mb, op_rmw_dp, op_rmw_abs, op_push_x, op_tclr1, op_pcall
    /* 0x50..0x5F */
    .word op_bxx, op_tcall, op_setclr1, op_bbx, op_alu_a_dpx, op_alu_a_absx, op_alu_a_absy, op_alu_a_indidx
    .word op_alu_dp_imm, op_alu_ind_ind, op_cmpw_ya_dp, op_rmw_dpx, op_rmw_a, op_mov_x_a, op_cmp_y_abs, op_jmp
    /* 0x60..0x6F */
    .word op_clrc, op_tcall, op_setclr1, op_bbx, op_alu_a_dp, op_alu_a_abs, op_alu_a_ind, op_alu_a_idxind
    .word op_alu_a_imm, op_alu_dp_dp, op_c_mb, op_rmw_dp, op_rmw_abs, op_push_y, op_dbnz_dp, op_ret
    /* 0x70..0x7F */
    .word op_bxx, op_tcall, op_setclr1, op_bbx, op_alu_a_dpx, op_alu_a_absx, op_alu_a_absy, op_alu_a_indidx
    .word op_alu_dp_imm, op_alu_ind_ind, op_addw_ya_dp, op_rmw_dpx, op_rmw_a, op_mov_a_x, op_cmp_y_dp, op_reti
    /* 0x80..0x8F */
    .word op_setc, op_tcall, op_setclr1, op_bbx, op_alu_a_dp, op_alu_a_abs, op_alu_a_ind, op_alu_a_idxind
    .word op_alu_a_imm, op_alu_dp_dp, op_c_mb, op_rmw_dp, op_rmw_abs, op_mov_y_imm, op_pop_psw, op_mov_dp_imm
    /* 0x90..0x9F */
    .word op_bxx, op_tcall, op_setclr1, op_bbx, op_alu_a_dpx, op_alu_a_absx, op_alu_a_absy, op_alu_a_indidx
    .word op_alu_dp_imm, op_alu_ind_ind, op_subw_ya_dp, op_rmw_dpx, op_rmw_a, op_mov_x_sp, op_div, op_xcn
    /* 0xA0..0xAF */
    .word op_ei, op_tcall, op_setclr1, op_bbx, op_alu_a_dp, op_alu_a_abs, op_alu_a_ind, op_alu_a_idxind
    .word op_alu_a_imm, op_alu_dp_dp, op_c_mb, op_rmw_dp, op_rmw_abs, op_cmp_y_imm, op_pop_a, op_mov_indpi_a
    /* 0xB0..0xBF */
    .word op_bxx, op_tcall, op_setclr1, op_bbx, op_alu_a_dpx, op_alu_a_absx, op_alu_a_absy, op_alu_a_indidx
    .word op_alu_dp_imm, op_alu_ind_ind, op_movw_ya_dp, op_rmw_dpx, op_rmw_a, op_mov_sp_x, op_das, op_mov_a_indpi
    /* 0xC0..0xCF */
    .word op_di, op_tcall, op_setclr1, op_bbx, op_mov_dp_a, op_mov_abs_a, op_mov_ind_a, op_mov_idxind_a
    .word op_cmp_x_imm, op_mov_abs_x, op_mb_c_mov1, op_mov_dp_y, op_mov_abs_y, op_mov_x_imm, op_pop_x, op_mul
    /* 0xD0..0xDF */
    .word op_bxx, op_tcall, op_setclr1, op_bbx, op_mov_dpx_a, op_mov_absx_a, op_mov_absy_a, op_mov_indidx_a
    .word op_mov_dp_x, op_mov_dpy_x, op_movw_dp_ya, op_mov_dpx_y, op_dec_y, op_mov_a_y, op_cbne_dpx, op_daa
    /* 0xE0..0xEF */
    .word op_clrv, op_tcall, op_setclr1, op_bbx, op_mov_a_dp, op_mov_a_abs, op_mov_a_ind, op_mov_a_idxind
    .word op_mov_a_imm, op_mov_x_abs, op_mb_not1, op_mov_y_dp, op_mov_y_abs, op_notc, op_pop_y, op_sleep_stop
    /* 0xF0..0xFF */
    .word op_bxx, op_tcall, op_setclr1, op_bbx, op_mov_a_dpx, op_mov_a_absx, op_mov_a_absy, op_mov_a_indidx
    .word op_mov_x_dp, op_mov_x_dpy, op_mov_dp_dp, op_mov_y_dpx, op_inc_y, op_mov_y_a, op_dbnz_y, op_sleep_stop

.section .note.GNU-stack, "", %progbits

#endif /* __arm__ && !__thumb__ && BB_SNES_CPU_ARM */
