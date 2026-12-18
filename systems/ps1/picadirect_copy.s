.syntax unified
.arch armv6k
.arm
.section .bb_hot.text.ps1_pica_draw_copy,"ax",%progbits
.p2align 2
.global picadirect_copy_tail
.type picadirect_copy_tail,%function

/* Copy an aligned command template, preserving adjacent command words.
 * The common 84-byte tail is three loads and stores of seven words. */
picadirect_copy_tail:
	cmp     r2, #84
	bne     memcpy
	push    {r4-r8, lr}
	ldmia   r1!, {r2-r8}
	stmia   r0!, {r2-r8}
	ldmia   r1!, {r2-r8}
	stmia   r0!, {r2-r8}
	ldmia   r1, {r2-r8}
	stmia   r0, {r2-r8}
	pop     {r4-r8, pc}
.size picadirect_copy_tail, .-picadirect_copy_tail

.section .note.GNU-stack,"",%progbits
