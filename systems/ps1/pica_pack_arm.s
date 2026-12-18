	.syntax unified
	.arm
	.arch armv6k

/*
 * void ps1_pica_pack_verts(
 *     const u32 *w,      // r0: PS1 GP0 polygon packet
 *     u32 *ow,           // r1: destination vertex buffer (3 or 6 x 3 words)
 *     u32 flags,         // r2: b0=quad, b1=textured, b2=gouraud_pkt, b3=need_clamp, b4=gouraud_col
 *     u32 ox16_oy16,     // r3: low16=(s16)(ox*16+8), high16=(s16)(oy*16+7)
 *     u32 du_dv,         // [sp+0]: if textured: low16=(s16)du, high16=(s16)dv; else flat_uv
 *     u32 colbits        // [sp+4]: if gouraud_col: alpha bits; else precomputed flat_col
 * );
 *
 * Streams finished vertices directly to ow (order 0,1,2 for tris; 0,1,2,1,3,2
 * for quads) with zero stack bounce and zero reads from ow.
 */
	.section .bb_hot.text.ps1_pica_pack, "ax", %progbits
	.p2align 5
	.global ps1_pica_pack_verts
	.type ps1_pica_pack_verts, %function
ps1_pica_pack_verts:
	push	{r4-r11, lr}
	ldr	r8, [sp, #36]		/* du_dv (or flat_uv) */
	ldr	r10, [sp, #40]		/* colbits (alpha if gouraud_col, else flat_col) */
	mov	r11, r10

	sxth	r4, r3			/* ox16 */
	asr	r5, r3, #16		/* oy16 */

	/* Word stride in bytes: (1 + textured + gouraud_pkt) * 4 */
	mov	r12, #4
	tst	r2, #2
	addne	r12, r12, #4
	tst	r2, #4
	addne	r12, r12, #4

	tst	r2, #2
	beq	.L_no_tex_unpack
	sxth	r6, r8			/* du */
	asr	r7, r8, #16		/* dv */
	b	.L_start_verts
.L_no_tex_unpack:
	mov	r6, r8			/* flat_uv */

.L_start_verts:
	mov	lr, #0

.L_vloop:
	ldr	r3, [r0, #4]		/* xy */
	lsl	r8, r3, #21
	add	r8, r4, r8, asr #17	/* gx = ox16 + sext11(xy)*16 */
	lsl	r3, r3, #5
	asr	r3, r3, #21
	add	r3, r5, r3, lsl #4	/* gy = oy16 + sext11(xy>>16)*16 */

	tst	r2, #8
	beq	.L_no_clamp
	mov	r9, #0x4000
	sub	r9, r9, #1		/* 16383 */
	cmp	r8, r9
	movge	r8, r9
	mov	r9, #0x2000
	sub	r9, r9, #1		/* 8191 */
	cmp	r3, r9
	movge	r3, r9
.L_no_clamp:
	pkhbt	r3, r8, r3, lsl #16	/* packed xy */

	tst	r2, #2
	beq	.L_flat_uv
	ldr	r8, [r0, #8]
	uxtab	r9, r6, r8		/* u = (uv & 0xff) + du */
	uxtab	r8, r7, r8, ror #8	/* v = ((uv >> 8) & 0xff) + dv */
	pkhbt	r8, r9, r8, lsl #16	/* packed uv */
	b	.L_do_col
.L_flat_uv:
	mov	r8, r6

.L_do_col:
	tst	r2, #16
	beq	.L_store
	ldr	r11, [r0]
	bic	r11, r11, #0xff000000
	orr	r11, r11, r10

.L_store:
	add	r0, r0, r12
	cmp	lr, #1
	blt	.L_store_v0
	beq	.L_store_v1
	cmp	lr, #2
	beq	.L_store_v2
	add	r9, r1, #48
	stmia	r9, {r3, r8, r11}
	pop	{r4-r11, pc}

.L_store_v0:
	stmia	r1, {r3, r8, r11}
	mov	lr, #1
	b	.L_vloop

.L_store_v1:
	add	r9, r1, #12
	stmia	r9, {r3, r8, r11}
	tst	r2, #1
	addne	r9, r1, #36
	stmiane	r9, {r3, r8, r11}
	mov	lr, #2
	b	.L_vloop

.L_store_v2:
	add	r9, r1, #24
	stmia	r9, {r3, r8, r11}
	tst	r2, #1
	popeq	{r4-r11, pc}
	add	r9, r1, #60
	stmia	r9, {r3, r8, r11}
	mov	lr, #3
	b	.L_vloop

	.size ps1_pica_pack_verts, .-ps1_pica_pack_verts
	.section .note.GNU-stack,"",%progbits
