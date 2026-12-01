/* GPL-2.0-or-later. Check the caller's preserved registers around the ARM loop. */
.syntax unified
.arm
.text
.global check_upload_registers
.type check_upload_registers, %function
check_upload_registers:
    push {r4-r12, lr}
    mov r4, #4
    mov r5, #5
    mov r6, #6
    mov r7, #7
    mov r8, #8
    mov r9, #9
    mov r10, #10
    mov r11, #11
    bl test_paired_upload
    cmp r4, #4
    cmpeq r5, #5
    cmpeq r6, #6
    cmpeq r7, #7
    cmpeq r8, #8
    cmpeq r9, #9
    cmpeq r10, #10
    cmpeq r11, #11
    moveq r0, #1
    movne r0, #0
    pop {r4-r12, pc}
.size check_upload_registers, . - check_upload_registers
.section .note.GNU-stack,"",%progbits
