.syntax unified
.arch armv6k
.arm
.section .bb_hot.text.ps1_atlas_scan,"ax",%progbits
.p2align 2
.global ps1_atlas_search_2x2
.type ps1_atlas_search_2x2,%function

/* Search a 32x32 matrix of unsigned 64-bit priorities. Each window's
 * priority is the larger of its two column maxima. Keep ties in row order.
 * The upper five bits of r11 hold the right column. The low bits hold
 * y << 16. Column zero pairs with an artificial maximum on the left.
 * When the top cell already meets the best priority, the bottom cell
 * cannot make either window touching that column a new minimum. Keep
 * the top as a lower bound until the next column replaces it. The full
 * path remains bounded below the original search's instruction count.
 * Derive the bottom address from the advanced top pointer so a rejected
 * column needs no other pointer update. */
ps1_atlas_search_2x2:
	push    {r4-r11}
	mvn     r8, #0                  @ Best priority, low word
	mvn     r9, #0                  @ Best priority, high word
	mov     r10, #0                 @ Packed sentinel decodes to -1
	mov     r11, #0

.Lrow:
	mvn     r6, #0                @ Artificial left column for x = 0
	mvn     r7, #0

.Lwindow:
	ldrd    r2, r3, [r0], #8
	cmp     r3, r9
	cmpeq   r2, r8
	bhs     .Lnext
	ldrd    r4, r5, [r0, #248]    @ One row minus the top's post-increment
	cmp     r3, r5
	cmpeq   r2, r4
	movlo   r2, r4
	movlo   r3, r5                @ Right column maximum in r2:r3
	cmp     r7, r3
	cmpeq   r6, r2
	movlo   r6, r2
	movlo   r7, r3                @ Window maximum in r6:r7
	cmp     r7, r9
	cmpeq   r6, r8
	movlo   r8, r6
	movlo   r9, r7
	movlo   r10, r11
.Lnext:
	mov     r6, r2
	mov     r7, r3                @ Right column becomes left for next window
	adds    r11, r11, #0x08000000
	bcc     .Lwindow

	add     r11, r11, #0x10000
	cmp     r11, #0x1f0000
	blo     .Lrow

	bic     r0, r10, #0xf8000000
	add     r0, r0, r10, lsr #27
	sub     r0, r0, #1
	pop     {r4-r11}
	bx      lr
.size ps1_atlas_search_2x2, .-ps1_atlas_search_2x2

.section .note.GNU-stack,"",%progbits
