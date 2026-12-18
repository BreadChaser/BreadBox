.syntax unified
.arch armv6k
.arm
.section .bb_hot.text.ps1_atlas_scan_u32,"ax",%progbits
.p2align 5
.global ps1_atlas_search_2x2_u32
.type ps1_atlas_search_2x2_u32,%function

/* Search a 32x32 matrix of unsigned 32-bit priorities (4 KiB). Each 2x2
 * window's priority is the larger of its two column maxima. Keep ties in
 * row order, exiting early on priority 0. */
ps1_atlas_search_2x2_u32:
	push    {r4, r5}
	mvn     r1, #0                  @ Best priority
	mov     r12, #0                 @ Packed sentinel decodes to -1
	mov     r5, #0                  @ Upper 5 bits = x, bits 20..16 = y

.Lrow_u32:
	mvn     r3, #0                  @ Artificial left column for x = 0

.Lwindow_u32:
	ldr     r2, [r0], #4            @ top[x]
	cmp     r2, r1
	bhs     .Lnext_u32
	ldr     r4, [r0, #124]          @ bottom[x] (one 128-byte row minus 4)
	cmp     r2, r4
	movlo   r2, r4                  @ right column max in r2
	cmp     r3, r2
	movlo   r3, r2                  @ window max in r3
	cmp     r3, r1
	bhs     .Lnext_u32
	mov     r1, r3
	mov     r12, r5
	cmp     r1, #0
	beq     .Ldone_u32
.Lnext_u32:
	mov     r3, r2
	adds    r5, r5, #0x08000000
	bcc     .Lwindow_u32

	add     r5, r5, #0x10000
	cmp     r5, #0x1f0000
	blo     .Lrow_u32

.Ldone_u32:
	bic     r0, r12, #0xf8000000
	add     r0, r0, r12, lsr #27
	sub     r0, r0, #1
	pop     {r4, r5}
	bx      lr
.size ps1_atlas_search_2x2_u32, .-ps1_atlas_search_2x2_u32

.section .note.GNU-stack,"",%progbits
