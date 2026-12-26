/* SPDX-License-Identifier: GPL-2.0-or-later */
.syntax unified
.arm
.section .gba_mixer_switch.text, "ax", %progbits
.align 2
.global gba_mixer_update_arm
.type gba_mixer_update_arm, %function
gba_mixer_update_arm:
    /* The shared flag-collapse path uses the flags saved in r9. */
    ldr r0, [lr, #-12]
    str r0, [r11, #60]
    mrs r9, cpsr
    sub r1, r0, #0x03000000
    cmp r1, #0x8000
    bhs 1f
    eor r1, r1, r1, lsr #8
    and r1, r1, #252
    ldr r0, =gba_mixer_locations
    ldr r1, [r0, r1]
    cmp r1, #0
    ble 1f
    uxth r1, r1
    ldr r0, [r11, #60]
    sub r0, r0, #0x03000000
    cmp r0, r1
    beq 2f
1:  b gpsp_arm_update_gba_flags_saved

2:
    /* This entry is installed only after IWRAM recognition. Save the
     * same state as arm_stub.S and return into the pinned stub's common
     * tail at its first cmp r0, #0, after its restored-register pop. */
    ldr r0, [r11, #64]
    bic r0, r0, #0xf0000000
    and r9, r9, #0xf0000000
    orr r0, r0, r9
    str r0, [r11, #64]
    str r3, [r11]
    str r4, [r11, #4]
    str r5, [r11, #24]
    str r6, [r11, #36]
    str r7, [r11, #48]
    str r8, [r11, #56]
    mvn r0, r12
    push {r2, r3, r12, lr}
    bl gba_mixer_update
    pop {r2, r3, r12, lr}
    ldr r9, [r11, #64]
    b gpsp_arm_update_gba_result_ready
.size gba_mixer_update_arm, .-gba_mixer_update_arm
.section .note.GNU-stack,"",%progbits
