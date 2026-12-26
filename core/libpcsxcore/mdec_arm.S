/* The movie decoder (MDEC) for ARMv6: 24-bit colour output and the inverse
 * transform. mdec.c has the same in C for other processors; tests/mdec
 * compares them.
 *
 * void mdec_rgb24_arm(const int *blk, unsigned char *image)
 *   blk    Cr, Cb, Y1..Y4, 64 ints each, as rl2blk leaves them
 *   image  16 x 16 pixels, R G B bytes; word aligned
 *
 * A sample is ssat8(((Y << 10) + chroma + (1 << 19)) >> 20) + 128 with 32-bit
 * wrapping sums. The top halfword of the sum is that value with four more
 * fraction bits: two of them go into one register, SSAT16 #12 saturates both,
 * and bits 4 to 11 of each half are the bytes. (Saturating to 12 bits and
 * dropping 4 equals dropping 4 and saturating to 8.) The 128 is an exclusive
 * or on the finished word. Whole words are stored: the C version wrote 768
 * single bytes a macroblock.
 *
 * GPL-2.0-or-later, as mdec.c. */

#include "arm_features.h"

#ifdef HAVE_ARMV6

	.syntax unified
	.arm
	.section .text.mdec_rgb24_arm, "ax", %progbits
	.global mdec_rgb24_arm
	.type mdec_rgb24_arm, %function
	.align 2

/* Four pixels of one row: words r0 g0 b0 r1 | g1 b1 r2 g2 | b2 r3 g3 b3.
 * r1 r2 r3 = R G B sums of the left pixel pair, r4 r5 r6 of the right one;
 * r0 Y, r11 output, r9 0x00ff00ff, r10 0x80808080. \a \b hold y0 y1 on entry;
 * with \next the y0 y1 of the row after it are left in \t \b.
 * Bytes 1 and 3 of a word are worked out before bytes 0 and 2, and the next
 * load sits between: SSAT16 results are ready two instructions later, and
 * one that is shifted one more. */
.macro row_of_4 a, b, t, yofs, oofs, next
	@ word 0: r0 g0 b0 r1
	add	\t, r2, \a, lsl #10
	add	r14, r1, \b, lsl #10
	pkhtb	r14, r14, \t, asr #16		@ g0 r1
	add	\t, r1, \a, lsl #10
	ssat16	r14, #12, r14
	add	\a, r3, \a, lsl #10
	pkhtb	\a, \a, \t, asr #16		@ r0 b0
	ssat16	\a, #12, \a
	ldr	\t, [r0, #\yofs + 8]		@ y2
	and	r14, r9, r14, lsr #4
	and	\a, r9, \a, lsr #4
	orr	r14, \a, r14, lsl #8
	@ word 1: g1 b1 r2 g2
	add	\a, r3, \b, lsl #10
	eor	r14, r14, r10
	str	r14, [r11, #\oofs]
	add	r14, r5, \t, lsl #10
	pkhtb	r14, r14, \a, asr #16		@ b1 g2
	add	\a, r2, \b, lsl #10
	ssat16	r14, #12, r14
	add	\b, r4, \t, lsl #10
	pkhtb	\b, \b, \a, asr #16		@ g1 r2
	ssat16	\b, #12, \b
	ldr	\a, [r0, #\yofs + 12]		@ y3
	and	r14, r9, r14, lsr #4
	and	\b, r9, \b, lsr #4
	orr	r14, \b, r14, lsl #8
	@ word 2: b2 r3 g3 b3
	eor	r14, r14, r10
	add	\b, r4, \a, lsl #10
	str	r14, [r11, #\oofs + 4]
	add	r14, r6, \a, lsl #10
	pkhtb	r14, r14, \b, asr #16		@ r3 b3
	add	\b, r6, \t, lsl #10
	ssat16	r14, #12, r14
	add	\a, r5, \a, lsl #10
	pkhtb	\a, \a, \b, asr #16		@ b2 g3
	ssat16	\a, #12, \a
	.if \next
	ldr	\t, [r0, #\yofs + 32]
	ldr	\b, [r0, #\yofs + 36]
	.endif
	and	r14, r9, r14, lsr #4
	and	\a, r9, \a, lsr #4
	orr	r14, \a, r14, lsl #8
	eor	r14, r14, r10
	str	r14, [r11, #\oofs + 8]
.endm
mdec_rgb24_arm:
	push	{r4-r11, lr}
	sub	sp, sp, #8 * 12 + 16
	/* sp+0 chroma sums of a row, 8 x R G B; sp+96 blk, sp+100 Y, sp+104 row */
	ldr	r9, =0x00ff00ff
	mov	r10, #0x80
	orr	r10, r10, r10, lsl #8
	orr	r10, r10, r10, lsl #16
	add	r12, r0, #2 * 64 * 4		@ Y1
	mov	r11, r1				@ output
	mov	r8, #0
.Lrow:
	str	r12, [sp, #100]
	str	r8, [sp, #104]
	/* R = 1434 Cr, G = -351 Cb - 728 Cr, B = 1807 Cb, each with the rounding */
	mov	r14, sp
	ldr	r1, =1434
	ldr	r2, =1807
	ldr	r3, =-351
	ldr	r4, =-728
	mov	r5, #1 << 19
	mov	r12, #4
	str	r11, [sp, #108]
.Lchroma:
	ldr	r7, [r0, #64 * 4]		@ Cb
	ldr	r6, [r0], #4			@ Cr
	ldr	r8, [r0, #64 * 4]
	mla	r11, r3, r7, r5
	mla	r7, r2, r7, r5
	mla	r11, r4, r6, r11
	mla	r6, r1, r6, r5
	stmia	r14!, {r6, r11}
	str	r7, [r14], #4
	ldr	r6, [r0], #4
	mla	r11, r3, r8, r5
	mla	r8, r2, r8, r5
	mla	r11, r4, r6, r11
	mla	r6, r1, r6, r5
	subs	r12, r12, #1
	stmia	r14!, {r6, r11}
	str	r8, [r14], #4
	bne	.Lchroma
	ldr	r11, [sp, #108]
	str	r0, [sp, #96]
	ldr	r0, [sp, #100]			@ Y of this row pair
	mov	r14, sp
.Lunit:
	ldr	r7, [r0]
	ldr	r8, [r0, #4]
	ldmia	r14!, {r1-r6}
	str	r14, [sp, #108]
	row_of_4 r7, r8, r12, 0, 0, 1
	row_of_4 r12, r8, r7, 32, 48, 0
	ldr	r14, [sp, #108]
	add	r11, r11, #12
	add	r0, r0, #16
	/* the second half of the row is in the next Y block */
	sub	r12, r14, sp
	cmp	r12, #48
	addeq	r0, r0, #64 * 4 - 32
	cmp	r12, #96
	bne	.Lunit
	add	r11, r11, #48			@ the second row is done
	ldr	r8, [sp, #104]
	ldr	r12, [sp, #100]
	add	r8, r8, #1
	ldr	r0, [sp, #96]
	add	r12, r12, #64
	cmp	r8, #4
	addeq	r12, r12, #64 * 4		@ Y3
	cmp	r8, #8
	bne	.Lrow
	add	sp, sp, #8 * 12 + 16
	pop	{r4-r11, pc}
	.ltorg
	.size mdec_rgb24_arm, . - mdec_rgb24_arm

/* void mdec_idct_arm(int *block, int used_col)
 *
 * The inverse transform of one block, the same sums as idct() in mdec.c.
 * used_col is -1 for a block with only its first coefficient, else a mask of
 * the columns with something below row 0. The rows need only the columns in
 * use: most blocks of a movie have nothing right of the fourth or even the
 * second one, and get a shorter row.
 *
 * K1 = 1.414, K2 = 1.848, K3 = 2.613 - 1.848 = 1.848 - 1.082 (all << 12): the
 * C version's two products with a shared factor are written out, which is
 * the same in 32 bits. */
#define K1 r10
#define K2 r11
#define K3 r12

/* r1-r8 in, r1-r8 out; r9 r14 used */
.macro idct8
	add	r9, r1, r5			@ s04
	sub	r14, r1, r5			@ d04
	sub	r5, r3, r7
	add	r3, r3, r7			@ s26
	mul	r5, r5, K1
	sub	r7, r4, r6			@ d35
	add	r4, r4, r6			@ s35
	add	r1, r9, r3			@ os07
	sub	r6, r2, r8			@ d17
	add	r2, r2, r8			@ s17
	rsb	r5, r3, r5, asr #12		@ d26
	sub	r9, r9, r3			@ os34
	sub	r3, r14, r5			@ os25
	add	r14, r14, r5			@ os16
	mul	r5, r7, K2
	mul	r7, r7, K3
	add	r8, r2, r4			@ od07
	mla	r7, r6, K2, r7
	mul	r6, r6, K3
	sub	r2, r2, r4
	mul	r2, r2, K1
	rsb	r7, r8, r7, asr #12		@ od16
	sub	r5, r5, r6
	add	r1, r1, r8
	rsb	r6, r7, r2, asr #12		@ od25
	add	r2, r14, r7
	add	r5, r6, r5, asr #12		@ od34
	sub	r7, r14, r7
	add	r3, r3, r6
	sub	r8, r1, r8, lsl #1
	sub	r4, r9, r5
	add	r5, r9, r5
	sub	r6, r3, r6, lsl #1
.endm

	.section .text.mdec_idct_arm, "ax", %progbits
	.global mdec_idct_arm
	.type mdec_idct_arm, %function
	.align 2
mdec_idct_arm:
	cmn	r1, #1
	push	{r4-r11, lr}
	beq	.Lflat
	ldr	K1, =5793
	ldr	K2, =7568
	ldr	K3, =3135
	orr	r2, r1, #0x100			@ ends the columns
	push	{r0, r1, r2}			@ block, columns in use, columns left
.Lcolumn:
	ldr	r14, [sp, #8]
	movs	r14, r14, lsr #1
	beq	.Lrows
	str	r14, [sp, #8]
	ldr	r1, [r0]
	bcc	.Lfirst_only
	ldr	r2, [r0, #32]
	ldr	r3, [r0, #64]
	ldr	r4, [r0, #96]
	ldr	r5, [r0, #128]
	ldr	r6, [r0, #160]
	ldr	r7, [r0, #192]
	ldr	r8, [r0, #224]
	idct8
	str	r1, [r0], #4
	str	r2, [r0, #28]
	str	r3, [r0, #60]
	str	r4, [r0, #92]
	str	r5, [r0, #124]
	str	r6, [r0, #156]
	str	r7, [r0, #188]
	str	r8, [r0, #220]
	b	.Lcolumn
.Lfirst_only:
	cmp	r1, #0
	addeq	r0, r0, #4
	beq	.Lcolumn
	ldr	r3, [sp]
	ldr	r2, [sp, #4]
	sub	r3, r0, r3
	mov	r4, #1
	mov	r3, r3, lsr #2
	orr	r2, r2, r4, lsl r3		@ in use now
	str	r2, [sp, #4]
	str	r1, [r0], #4
	str	r1, [r0, #28]
	str	r1, [r0, #60]
	str	r1, [r0, #92]
	str	r1, [r0, #124]
	str	r1, [r0, #156]
	str	r1, [r0, #188]
	str	r1, [r0, #220]
	b	.Lcolumn

.Lrows:
	pop	{r0, r1, r2}
	add	r2, r0, #256
	push	{r2}
	cmp	r1, #1
	beq	.Lrow1
	tst	r1, #0xf0
	bne	.Lrow8
	tst	r1, #0x0c
	beq	.Lrow2
.Lrow4:
	ldmia	r0, {r1-r4}
	mul	r5, r3, K1
	add	r9, r1, r3			@ os07
	add	r8, r2, r4			@ od07
	sub	r6, r2, r4
	mul	r7, r4, K3
	sub	r14, r1, r3			@ os34
	mla	r7, r2, K2, r7
	rsb	r5, r3, r5, asr #12		@ d26
	mul	r6, r6, K1
	sub	r3, r1, r5			@ os25
	mul	r4, r4, K2
	add	r1, r1, r5			@ os16
	mul	r2, r2, K3
	rsb	r7, r8, r7, asr #12		@ od16
	rsb	r6, r7, r6, asr #12		@ od25
	sub	r4, r4, r2
	add	r2, r1, r7
	add	r5, r6, r4, asr #12		@ od34
	sub	r7, r1, r7
	add	r1, r9, r8
	sub	r8, r9, r8
	add	r3, r3, r6
	sub	r4, r14, r5
	add	r5, r14, r5
	sub	r6, r3, r6, lsl #1
	ldr	r14, [sp]
	stmia	r0!, {r1-r8}
	cmp	r0, r14
	bne	.Lrow4
	b	.Ldone
.Lrow8:
	ldmia	r0, {r1-r8}
	idct8
	ldr	r14, [sp]
	stmia	r0!, {r1-r8}
	cmp	r0, r14
	bne	.Lrow8
	b	.Ldone
.Lrow2:
	ldmia	r0, {r1, r2}
	ldr	r14, [sp]
	mul	r7, r2, K2
	mul	r6, r2, K1
	mul	r5, r2, K3
	rsb	r7, r2, r7, asr #12		@ od16
	sub	r8, r1, r2
	rsb	r6, r7, r6, asr #12		@ od25
	rsb	r5, r5, #0
	add	r9, r1, r2
	add	r5, r6, r5, asr #12		@ od34
	add	r2, r1, r7
	sub	r7, r1, r7
	add	r3, r1, r6
	sub	r6, r1, r6
	sub	r4, r1, r5
	add	r5, r1, r5
	mov	r1, r9
	stmia	r0!, {r1-r8}
	cmp	r0, r14
	bne	.Lrow2
.Ldone:
	add	sp, sp, #4
	pop	{r4-r11, pc}

.Lrow1:						@ only the first column
	pop	{r14}
1:	ldr	r1, [r0]
	mov	r2, r1
	mov	r3, r1
	mov	r4, r1
	stmia	r0!, {r1-r4}
	stmia	r0!, {r1-r4}
	cmp	r0, r14
	bne	1b
	pop	{r4-r11, pc}
.Lflat:						@ only the first coefficient
	ldr	r1, [r0]
	mov	r2, r1
	mov	r3, r1
	mov	r4, r1
	mov	r5, r1
	mov	r6, r1
	mov	r7, r1
	mov	r8, r1
	.rept	8
	stmia	r0!, {r1-r8}
	.endr
	pop	{r4-r11, pc}
	.ltorg
	.size mdec_idct_arm, . - mdec_idct_arm
#endif

	.section .note.GNU-stack, "", %progbits
