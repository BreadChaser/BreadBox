/* Compact ARMv6K scanline video kernels for GBA rendering (Old/New 3DS + ARMv6K Linux).
 * Pure ARMv6K ISA (no ARMv7 encodings), one input section and local literal pool per kernel.
 */
	.syntax unified
	.arm

/* GbaTextArmArgs offsets */
.equ TA_MAP_PTR,    0
.equ TA_SECOND_PTR, 4
.equ TA_TILE_BASE,  8
.equ TA_PALTBL,     12
.equ TA_DEST_PTR,   16
.equ TA_VFLIP_OFF,  20
.equ TA_COUNT,      24
.equ TA_PIXEL_RUN,  28
.equ TA_TILE_HOFF,  32
.equ TA_BG_COMB,    36
.equ TA_PX_COMB,    40
.equ TA_DUAL_OFF,   44

/* Pixel modes for macros:
 *   0 = FULLCOLOR (u16)
 *   1 = STCKCOLOR (u32)
 *   2 = INDXCOLOR (u16)
 *   3 = INDXCOLOR (u32)
 *   4 = DUALCOLOR (u16 + [dst, dual_off])
 */

/* =========================================================================
 * 1. TEXT BG 4BPP SCANLINE KERNEL GENERATOR
 * =========================================================================
 * Register convention inside full/partial tile rendering:
 *   r0  = map_ptr (advances by +2 per tile)
 *   r1  = tile_base
 *   r2  = dest_ptr (advances by +2 or +4 per pixel)
 *   r3  = tile/pixel loop counter
 *   r4  = tile halfword (scratch inside pixel loop)
 *   r5  = subpal (FULL/DUAL) or pxflg (INDX/STCK)
 *   r6  = tilepix (u32, nibbles shifted right)
 *   r7  = scratch (nibble / addr)
 *   r8  = scratch (pixel value / old dst)
 *   r9  = vflip_off
 *   r10 = paltbl (FULL/DUAL) or px_comb (INDX/STCK)
 *   r11 = bg_val (paltbl[0] for FULL/DUAL, bg_comb for INDX/STCK)
 *   r12 = 0x0F0F0F0F (non-DUAL) or dual_off (DUAL)
 *   lr  = scratch (second pixel / temp)
 *   [sp, #0] = const GbaTextArmArgs *a
 *   [sp, #4] = remaining count
 *   [sp, #8] = remaining pixel_run
 */

.macro TEXT4_EMIT_PIX mode, isbase, off_bytes, mask_imm, shift_op
	ands	r7, r6, #\mask_imm
.if \mode == 0 || \mode == 4
	addne	r7, r5, r7, \shift_op
	ldrhne	r8, [r7]
  .if \isbase
	moveq	r8, r11
	strh	r8, [r2, #\off_bytes]
    .if \mode == 4
	add	r7, r2, #\off_bytes
	strh	r8, [r7, r12]
    .endif
  .else
	strhne	r8, [r2, #\off_bytes]
    .if \mode == 4
	addne	r7, r2, #\off_bytes
	strhne	r8, [r7, r12]
    .endif
  .endif
.elseif \mode == 1
  .if \isbase
    .if \mask_imm == 0xF0
	orrne	r7, r5, r7, lsr #4
    .else
	orrne	r7, r5, r7
    .endif
	moveq	r7, r11
	str	r7, [r2, #\off_bytes]
  .else
	ldrne	r8, [r2, #\off_bytes]
    .if \mask_imm == 0xF0
	orrne	r7, r5, r7, lsr #4
    .else
	orrne	r7, r5, r7
    .endif
	orrne	r8, r7, r8, lsl #16
	strne	r8, [r2, #\off_bytes]
  .endif
.elseif \mode == 2
  .if \isbase
    .if \mask_imm == 0xF0
	orrne	r7, r5, r7, lsr #4
    .else
	orrne	r7, r5, r7
    .endif
	moveq	r7, r11
	strh	r7, [r2, #\off_bytes]
  .else
    .if \mask_imm == 0xF0
	orrne	r7, r5, r7, lsr #4
    .else
	orrne	r7, r5, r7
    .endif
	strhne	r7, [r2, #\off_bytes]
  .endif
.elseif \mode == 3
  .if \isbase
    .if \mask_imm == 0xF0
	orrne	r7, r5, r7, lsr #4
    .else
	orrne	r7, r5, r7
    .endif
	moveq	r7, r11
	str	r7, [r2, #\off_bytes]
  .else
    .if \mask_imm == 0xF0
	orrne	r7, r5, r7, lsr #4
    .else
	orrne	r7, r5, r7
    .endif
	strne	r7, [r2, #\off_bytes]
  .endif
.endif
.endm

.macro TEXT4_HFLIP_REV mode
	rev	r6, r6
.if \mode == 4
	ldr	r5, =0x0F0F0F0F
	and	r8, r6, r5
	and	r6, r6, r5, lsl #4
.else
	and	r8, r6, r12
	and	r6, r6, r12, lsl #4
.endif
	mov	r6, r6, lsr #4
	orr	r6, r6, r8, lsl #4
.endm

.macro TEXT4_SETUP_PAL mode, isbase
.if \mode == 0 || \mode == 4
	mov	r5, r4, lsr #12
	add	r5, r10, r5, lsl #5
.elseif \mode == 1 && \isbase
	mov	r5, r4, lsr #12
	orr	r5, r10, r5, lsl #4
	orr	r5, r5, r11, lsl #16
.else
	mov	r5, r4, lsr #12
	orr	r5, r10, r5, lsl #4
.endif
.endm

.macro TEXT4_PARTIAL_LOOP mode, isbase, step
	/* r3 = count (1..7), r6 = shifted tilepix, r5 = subpal/pxflg */
90:
	ands	r7, r6, #0xF
.if \mode == 0 || \mode == 4
	addne	r7, r5, r7, lsl #1
	ldrhne	r8, [r7]
  .if \isbase
	moveq	r8, r11
	strh	r8, [r2]
    .if \mode == 4
	strh	r8, [r2, r12]
    .endif
  .else
	strhne	r8, [r2]
    .if \mode == 4
	strhne	r8, [r2, r12]
    .endif
  .endif
.elseif \mode == 1
  .if \isbase
	orrne	r7, r5, r7
	moveq	r7, r11
	str	r7, [r2]
  .else
	ldrne	r8, [r2]
	orrne	r7, r5, r7
	orrne	r8, r7, r8, lsl #16
	strne	r8, [r2]
  .endif
.elseif \mode == 2
  .if \isbase
	orrne	r7, r5, r7
	moveq	r7, r11
	strh	r7, [r2]
  .else
	orrne	r7, r5, r7
	strhne	r7, [r2]
  .endif
.elseif \mode == 3
  .if \isbase
	orrne	r7, r5, r7
	moveq	r7, r11
	str	r7, [r2]
  .else
	orrne	r7, r5, r7
	strne	r7, [r2]
  .endif
.endif
	mov	r6, r6, lsr #4
	add	r2, r2, #\step
	subs	r3, r3, #1
	bne	90b
.endm

.macro DEFINE_TEXT_4BPP name, mode, isbase
	.section .gba_video.text.\name, "ax", %progbits
	.balign 4
	.global \name
	.type \name, %function
\name:
	push	{r4-r11, lr}
	sub	sp, sp, #12
	str	r0, [sp, #0]
	ldr	r4, [r0, #TA_COUNT]
	cmp	r4, #0
	beq	.L\name\()_exit
	str	r4, [sp, #4]
	ldr	r5, [r0, #TA_PIXEL_RUN]
	str	r5, [sp, #8]

	ldr	r1, [r0, #TA_TILE_BASE]
	ldr	r2, [r0, #TA_DEST_PTR]
	ldr	r9, [r0, #TA_VFLIP_OFF]
.if \mode == 0 || \mode == 4
	ldr	r10, [r0, #TA_PALTBL]
	ldrh	r11, [r10]
.else
	ldr	r10, [r0, #TA_PX_COMB]
	ldr	r11, [r0, #TA_BG_COMB]
.endif
.if \mode == 4
	ldr	r12, [r0, #TA_DUAL_OFF]
.else
	ldr	r12, =0x0F0F0F0F
.endif
	ldr	r3, [r0, #TA_TILE_HOFF]
	ldr	r0, [r0, #TA_MAP_PTR]

.if \mode == 1 || \mode == 3
  .set STEP4, 4
.else
  .set STEP4, 2
.endif

	/* --- Phase 1: Left partial tile (if tile_hoff != 0) --- */
	cmp	r3, #0
	beq	.L\name\()_blk1
	rsb	r7, r3, #8			/* partial_hcnt = 8 - tile_hoff */
	ldr	r8, [sp, #4]			/* count */
	cmp	r8, r7
	movlt	r7, r8				/* todraw = min(count, partial_hcnt) */
	sub	r8, r8, r7
	str	r8, [sp, #4]
	ldr	r8, [sp, #8]			/* pixel_run */
	sub	r8, r8, r7
	str	r8, [sp, #8]

	ldrh	r4, [r0], #2
	mov	r5, r4, lsl #22
	add	r5, r1, r5, lsr #17
	tst	r4, #0x800
	addne	r5, r5, r9
	ldr	r6, [r5]
	tst	r4, #0x400
	beq	.L\name\()_p1_nohf
	TEXT4_HFLIP_REV \mode
.L\name\()_p1_nohf:
	mov	r8, r3, lsl #2			/* tile_hoff * 4 */
	mov	r6, r6, lsr r8
	TEXT4_SETUP_PAL \mode, \isbase
	mov	r3, r7
	TEXT4_PARTIAL_LOOP \mode, \isbase, STEP4

	ldr	r4, [sp, #4]
	cmp	r4, #0
	beq	.L\name\()_exit

	/* --- Phase 2: Block 1 full tiles --- */
.L\name\()_blk1:
	ldr	r4, [sp, #4]			/* count */
	ldr	r5, [sp, #8]			/* pixel_run */
	cmp	r4, r5
	movle	r3, r4
	movgt	r3, r5
	movs	r3, r3, lsr #3			/* todraw = min(count, pixel_run) / 8 */
	beq	.L\name\()_switch
	sub	r4, r4, r3, lsl #3
	str	r4, [sp, #4]
	sub	r5, r5, r3, lsl #3
	str	r5, [sp, #8]
	bl	.L\name\()_full_loop
	ldr	r4, [sp, #4]
	cmp	r4, #0
	beq	.L\name\()_exit

	/* --- Phase 3: Charblock switch + Block 2 full tiles --- */
.L\name\()_switch:
	ldr	r5, [sp, #8]
	cmp	r5, #0
	ldreq	r7, [sp, #0]
	ldreq	r0, [r7, #TA_SECOND_PTR]

	ldr	r4, [sp, #4]
	movs	r3, r4, lsr #3
	beq	.L\name\()_tail
	and	r4, r4, #7
	str	r4, [sp, #4]
	bl	.L\name\()_full_loop

	/* --- Phase 4: Right partial tile (count & 7) --- */
.L\name\()_tail:
	ldr	r3, [sp, #4]
	cmp	r3, #0
	beq	.L\name\()_exit
	ldrh	r4, [r0], #2
	mov	r5, r4, lsl #22
	add	r5, r1, r5, lsr #17
	tst	r4, #0x800
	addne	r5, r5, r9
	ldr	r6, [r5]
	tst	r4, #0x400
	beq	.L\name\()_p2_nohf
	TEXT4_HFLIP_REV \mode
.L\name\()_p2_nohf:
	TEXT4_SETUP_PAL \mode, \isbase
	TEXT4_PARTIAL_LOOP \mode, \isbase, STEP4

.L\name\()_exit:
	add	sp, sp, #12
	pop	{r4-r11, pc}

	/* Shared full-tile inner loop: r3 = num_tiles (> 0) */
.L\name\()_full_loop:
	ldrh	r4, [r0], #2
	mov	r5, r4, lsl #22
	add	r5, r1, r5, lsr #17
	tst	r4, #0x800
	addne	r5, r5, r9
	ldr	r6, [r5]
	cmp	r6, #0
	beq	.L\name\()_zero_tile
	tst	r4, #0x400
	beq	.L\name\()_nohf
	TEXT4_HFLIP_REV \mode
.L\name\()_nohf:
	TEXT4_SETUP_PAL \mode, \isbase

	TEXT4_EMIT_PIX \mode, \isbase, (0*STEP4), 0x0F, lsl #1
	TEXT4_EMIT_PIX \mode, \isbase, (1*STEP4), 0xF0, lsr #3
	mov	r6, r6, lsr #8
	TEXT4_EMIT_PIX \mode, \isbase, (2*STEP4), 0x0F, lsl #1
	TEXT4_EMIT_PIX \mode, \isbase, (3*STEP4), 0xF0, lsr #3
	mov	r6, r6, lsr #8
	TEXT4_EMIT_PIX \mode, \isbase, (4*STEP4), 0x0F, lsl #1
	TEXT4_EMIT_PIX \mode, \isbase, (5*STEP4), 0xF0, lsr #3
	mov	r6, r6, lsr #8
	TEXT4_EMIT_PIX \mode, \isbase, (6*STEP4), 0x0F, lsl #1
	TEXT4_EMIT_PIX \mode, \isbase, (7*STEP4), 0xF0, lsr #3

	add	r2, r2, #(8*STEP4)
	subs	r3, r3, #1
	bne	.L\name\()_full_loop
	bx	lr

.L\name\()_zero_tile:
.if \isbase
  .if \mode == 1 || \mode == 3
	str	r11, [r2, #0]
	str	r11, [r2, #4]
	str	r11, [r2, #8]
	str	r11, [r2, #12]
	str	r11, [r2, #16]
	str	r11, [r2, #20]
	str	r11, [r2, #24]
	str	r11, [r2, #28]
  .elseif \mode == 4
	strh	r11, [r2, #0]
	strh	r11, [r2, #2]
	strh	r11, [r2, #4]
	strh	r11, [r2, #6]
	strh	r11, [r2, #8]
	strh	r11, [r2, #10]
	strh	r11, [r2, #12]
	strh	r11, [r2, #14]
	add	r7, r2, r12
	strh	r11, [r7, #0]
	strh	r11, [r7, #2]
	strh	r11, [r7, #4]
	strh	r11, [r7, #6]
	strh	r11, [r7, #8]
	strh	r11, [r7, #10]
	strh	r11, [r7, #12]
	strh	r11, [r7, #14]
  .else
	strh	r11, [r2, #0]
	strh	r11, [r2, #2]
	strh	r11, [r2, #4]
	strh	r11, [r2, #6]
	strh	r11, [r2, #8]
	strh	r11, [r2, #10]
	strh	r11, [r2, #12]
	strh	r11, [r2, #14]
  .endif
.endif
	add	r2, r2, #(8*STEP4)
	subs	r3, r3, #1
	bne	.L\name\()_full_loop
	bx	lr
	.ltorg
	.size \name, . - \name
.endm

DEFINE_TEXT_4BPP gba_text_4bpp_full_base_arm,   0, 1
DEFINE_TEXT_4BPP gba_text_4bpp_full_over_arm,   0, 0
DEFINE_TEXT_4BPP gba_text_4bpp_stck_base_arm,   1, 1
DEFINE_TEXT_4BPP gba_text_4bpp_stck_over_arm,   1, 0
DEFINE_TEXT_4BPP gba_text_4bpp_indx16_base_arm, 2, 1
DEFINE_TEXT_4BPP gba_text_4bpp_indx16_over_arm, 2, 0
DEFINE_TEXT_4BPP gba_text_4bpp_indx32_base_arm, 3, 1
DEFINE_TEXT_4BPP gba_text_4bpp_indx32_over_arm, 3, 0
DEFINE_TEXT_4BPP gba_text_4bpp_dual_base_arm,   4, 1
DEFINE_TEXT_4BPP gba_text_4bpp_dual_over_arm,   4, 0


/* =========================================================================
 * 2. TEXT BG 8BPP SCANLINE KERNEL GENERATOR
 * ========================================================================= */

.macro TEXT8_EMIT_BYTE mode, isbase, off_bytes, word_reg
	ands	r7, \word_reg, #0xFF
.if \mode == 0 || \mode == 4
	addne	r7, r10, r7, lsl #1
	ldrhne	r8, [r7]
  .if \isbase
	moveq	r8, r11
	strh	r8, [r2, #\off_bytes]
    .if \mode == 4
	add	r7, r2, #\off_bytes
	strh	r8, [r7, r12]
    .endif
  .else
	strhne	r8, [r2, #\off_bytes]
    .if \mode == 4
	addne	r7, r2, #\off_bytes
	strhne	r8, [r7, r12]
    .endif
  .endif
.elseif \mode == 1
  .if \isbase
	orrne	r7, r5, r7
	moveq	r7, r11
	str	r7, [r2, #\off_bytes]
  .else
	ldrne	r8, [r2, #\off_bytes]
	orrne	r7, r10, r7
	orrne	r8, r7, r8, lsl #16
	strne	r8, [r2, #\off_bytes]
  .endif
.elseif \mode == 2
  .if \isbase
	orrne	r7, r10, r7
	moveq	r7, r11
	strh	r7, [r2, #\off_bytes]
  .else
	orrne	r7, r10, r7
	strhne	r7, [r2, #\off_bytes]
  .endif
.elseif \mode == 3
  .if \isbase
	orrne	r7, r10, r7
	moveq	r7, r11
	str	r7, [r2, #\off_bytes]
  .else
	orrne	r7, r10, r7
	strne	r7, [r2, #\off_bytes]
  .endif
.endif
.endm

.macro TEXT8_FULL_BASE_PAIR low_shift, high_shift, offset
	uxtb	r7, r6, ror #\low_shift
	uxtb	r8, r6, ror #\high_shift
	add	r7, r10, r7, lsl #1
	add	r8, r10, r8, lsl #1
	ldrh	r7, [r7]
	ldrh	r8, [r8]
	strh	r7, [r2, #\offset]
	strh	r8, [r2, #(\offset + 2)]
.endm

.macro TEXT8_EMIT_WORD4 mode, isbase, step, lbl_zero
	cmp	r6, #0
	beq	\lbl_zero
.if \mode == 0 && \isbase
	/* Palette entry zero is the base-layer backdrop. Issue the two
	 * lookups independently, without testing each index for zero. */
	TEXT8_FULL_BASE_PAIR 0, 8, 0
	TEXT8_FULL_BASE_PAIR 16, 24, 4
.else
	TEXT8_EMIT_BYTE \mode, \isbase, (0*\step), r6
	mov	r6, r6, lsr #8
	TEXT8_EMIT_BYTE \mode, \isbase, (1*\step), r6
	mov	r6, r6, lsr #8
	TEXT8_EMIT_BYTE \mode, \isbase, (2*\step), r6
	mov	r6, r6, lsr #8
	TEXT8_EMIT_BYTE \mode, \isbase, (3*\step), r6
.endif
	b	\lbl_zero\()_done
\lbl_zero:
.if \isbase
  .if \mode == 1 || \mode == 3
	str	r11, [r2, #0]
	str	r11, [r2, #4]
	str	r11, [r2, #8]
	str	r11, [r2, #12]
  .elseif \mode == 4
	strh	r11, [r2, #0]
	strh	r11, [r2, #2]
	strh	r11, [r2, #4]
	strh	r11, [r2, #6]
	add	r7, r2, r12
	strh	r11, [r7, #0]
	strh	r11, [r7, #2]
	strh	r11, [r7, #4]
	strh	r11, [r7, #6]
  .else
	strh	r11, [r2, #0]
	strh	r11, [r2, #2]
	strh	r11, [r2, #4]
	strh	r11, [r2, #6]
  .endif
.endif
\lbl_zero\()_done:
	add	r2, r2, #(4*\step)
.endm

.macro TEXT8_PARTIAL_LOOP mode, isbase, step
	/* r4 = tile_ptr, r6 = current src index, r7 = dir (+1 or -1), r3 = count (1..7) */
91:
	ldrb	r8, [r4, r6]
	cmp	r8, #0
.if \mode == 0 || \mode == 4
	addne	r8, r10, r8, lsl #1
	ldrhne	r8, [r8]
  .if \isbase
	moveq	r8, r11
	strh	r8, [r2]
    .if \mode == 4
	strh	r8, [r2, r12]
    .endif
  .else
	strhne	r8, [r2]
    .if \mode == 4
	strhne	r8, [r2, r12]
    .endif
  .endif
.elseif \mode == 1
  .if \isbase
	orrne	r8, r5, r8
	moveq	r8, r11
	str	r8, [r2]
  .else
	ldrne	lr, [r2]
	orrne	r8, r10, r8
	orrne	lr, r8, lr, lsl #16
	strne	lr, [r2]
  .endif
.elseif \mode == 2
  .if \isbase
	orrne	r8, r10, r8
	moveq	r8, r11
	strh	r8, [r2]
  .else
	orrne	r8, r10, r8
	strhne	r8, [r2]
  .endif
.elseif \mode == 3
  .if \isbase
	orrne	r8, r10, r8
	moveq	r8, r11
	str	r8, [r2]
  .else
	orrne	r8, r10, r8
	strne	r8, [r2]
  .endif
.endif
	add	r6, r6, r7
	add	r2, r2, #\step
	subs	r3, r3, #1
	bne	91b
.endm

.macro DEFINE_TEXT_8BPP name, mode, isbase
	.section .gba_video.text.\name, "ax", %progbits
	.balign 4
	.global \name
	.type \name, %function
\name:
	push	{r4-r11, lr}
	sub	sp, sp, #12
	str	r0, [sp, #0]
	ldr	r4, [r0, #TA_COUNT]
	cmp	r4, #0
	beq	.L\name\()_exit
	str	r4, [sp, #4]
	ldr	r5, [r0, #TA_PIXEL_RUN]
	str	r5, [sp, #8]

	ldr	r1, [r0, #TA_TILE_BASE]
	ldr	r2, [r0, #TA_DEST_PTR]
	ldr	r9, [r0, #TA_VFLIP_OFF]
.if \mode == 0 || \mode == 4
	ldr	r10, [r0, #TA_PALTBL]
	ldrh	r11, [r10]
.else
	ldr	r10, [r0, #TA_PX_COMB]
	ldr	r11, [r0, #TA_BG_COMB]
.endif
.if \mode == 1 && \isbase
	orr	r5, r10, r11, lsl #16
.endif
.if \mode == 4
	ldr	r12, [r0, #TA_DUAL_OFF]
.endif
	ldr	r3, [r0, #TA_TILE_HOFF]
	ldr	r0, [r0, #TA_MAP_PTR]

.if \mode == 1 || \mode == 3
  .set STEP8, 4
.else
  .set STEP8, 2
.endif

	/* --- Phase 1: Left partial tile --- */
	cmp	r3, #0
	beq	.L\name\()_blk1
	rsb	r7, r3, #8
	ldr	r8, [sp, #4]
	cmp	r8, r7
	movlt	r7, r8
	sub	r8, r8, r7
	str	r8, [sp, #4]
	ldr	r8, [sp, #8]
	sub	r8, r8, r7
	str	r8, [sp, #8]

	ldrh	r4, [r0], #2
	mov	r6, r4, lsl #22
	add	r6, r1, r6, lsr #16
	tst	r4, #0x800
	addne	r6, r6, r9
	tst	r4, #0x400
	mov	r4, r6				/* r4 = tile_ptr */
	rsbne	r6, r3, #7			/* hflip: start at 7 - tile_hoff, step -1 */
	mvnne	r8, #0
	moveq	r6, r3				/* nohflip: start at tile_hoff, step +1 */
	moveq	r8, #1
	mov	r3, r7				/* count */
	mov	r7, r8				/* dir */
	TEXT8_PARTIAL_LOOP \mode, \isbase, STEP8

	ldr	r4, [sp, #4]
	cmp	r4, #0
	beq	.L\name\()_exit

	/* --- Phase 2: Block 1 full tiles --- */
.L\name\()_blk1:
	ldr	r4, [sp, #4]
	ldr	r8, [sp, #8]
	cmp	r4, r8
	movle	r3, r4
	movgt	r3, r8
	movs	r3, r3, lsr #3
	beq	.L\name\()_switch
	sub	r4, r4, r3, lsl #3
	str	r4, [sp, #4]
	sub	r8, r8, r3, lsl #3
	str	r8, [sp, #8]
	bl	.L\name\()_full_loop
	ldr	r4, [sp, #4]
	cmp	r4, #0
	beq	.L\name\()_exit

	/* --- Phase 3: Charblock switch + Block 2 full tiles --- */
.L\name\()_switch:
	ldr	r8, [sp, #8]
	cmp	r8, #0
	ldreq	r7, [sp, #0]
	ldreq	r0, [r7, #TA_SECOND_PTR]

	ldr	r4, [sp, #4]
	movs	r3, r4, lsr #3
	beq	.L\name\()_tail
	and	r4, r4, #7
	str	r4, [sp, #4]
	bl	.L\name\()_full_loop

	/* --- Phase 4: Right partial tile --- */
.L\name\()_tail:
	ldr	r3, [sp, #4]
	cmp	r3, #0
	beq	.L\name\()_exit
	ldrh	r4, [r0], #2
	mov	r6, r4, lsl #22
	add	r6, r1, r6, lsr #16
	tst	r4, #0x800
	addne	r6, r6, r9
	tst	r4, #0x400
	mov	r4, r6
	movne	r6, #7
	mvnne	r7, #0
	moveq	r6, #0
	moveq	r7, #1
	TEXT8_PARTIAL_LOOP \mode, \isbase, STEP8

.L\name\()_exit:
	add	sp, sp, #12
	pop	{r4-r11, pc}

.L\name\()_full_loop:
	/* Save lr in stack? No, keep lr intact! Use r4 as second word (w1) */
	ldrh	r4, [r0], #2
	mov	r7, r4, lsl #22
	add	r7, r1, r7, lsr #16
	tst	r4, #0x800
	addne	r7, r7, r9
	ldr	r6, [r7, #0]			/* w0 */
	tst	r4, #0x400
	ldr	r4, [r7, #4]			/* w1 */
	beq	.L\name\()_nohf8
	rev	r7, r4				/* reversed w1 -> new w0 */
	rev	r4, r6				/* reversed w0 -> new w1 */
	mov	r6, r7
.L\name\()_nohf8:
	TEXT8_EMIT_WORD4 \mode, \isbase, STEP8, .L\name\()_w0z
	mov	r6, r4
	TEXT8_EMIT_WORD4 \mode, \isbase, STEP8, .L\name\()_w1z
	subs	r3, r3, #1
	bne	.L\name\()_full_loop
	bx	lr
	.ltorg
	.size \name, . - \name
.endm

DEFINE_TEXT_8BPP gba_text_8bpp_full_base_arm,   0, 1
DEFINE_TEXT_8BPP gba_text_8bpp_full_over_arm,   0, 0
DEFINE_TEXT_8BPP gba_text_8bpp_stck_base_arm,   1, 1
DEFINE_TEXT_8BPP gba_text_8bpp_stck_over_arm,   1, 0
DEFINE_TEXT_8BPP gba_text_8bpp_indx16_base_arm, 2, 1
DEFINE_TEXT_8BPP gba_text_8bpp_indx16_over_arm, 2, 0
DEFINE_TEXT_8BPP gba_text_8bpp_indx32_base_arm, 3, 1
DEFINE_TEXT_8BPP gba_text_8bpp_indx32_over_arm, 3, 0
DEFINE_TEXT_8BPP gba_text_8bpp_dual_base_arm,   4, 1
DEFINE_TEXT_8BPP gba_text_8bpp_dual_over_arm,   4, 0


/* =========================================================================
 * 3. COLOR-EFFECT COMPOSITORS (RGB565: merge_blend & merge_brightness)
 * ========================================================================= */
	.section .gba_video.text.gba_merge_blend_arm, "ax", %progbits
	.balign 4

/* void gba_merge_blend_arm(u16 *dst, const u32 *src, u32 count,
 *                          const u16 *pal, const u32 *bp0,
 *                          const u32 *bp1, u32 flags)
 * flags: bits 0..1=bldtype (0=OBJ,1=BLEND,2=BRIGHT,3=DARK),
 *        bit 2=st_objs, bit 3=can_saturate, bits 8..12=brightf */
	.global gba_merge_blend_arm
	.type gba_merge_blend_arm, %function
gba_merge_blend_arm:
	push	{r4-r11, lr}
	cmp	r2, #0
	popeq	{r4-r11, pc}
	ldr	r4, [sp, #36]			/* bp0 */
	ldr	r5, [sp, #40]			/* bp1 */
	ldr	r6, [sp, #44]			/* flags */

	/* Build blend_mask in r12:
	 * bldtype==1: st_objs ? 0xA00 : 0x200
	 * bldtype!=1: st_objs ? 0x800 : 0x000 */
	and	r7, r6, #3			/* bldtype */
	mov	r12, #0
	cmp	r7, #1
	moveq	r12, #0x200
	tst	r6, #4				/* st_objs */
	orrne	r12, r12, #0x800

	ldr	r10, =0x07E0F81F		/* BLND_MSK (RGB565) */
	ldr	r11, =0x000001FF		/* 511 */

	/* Dispatch into fast non-fade vs fade loops (saturate checked cleanly) */
	cmp	r7, #2
	bge	.Lmb_fade_entry
	tst	r6, #8				/* can_saturate */
	bne	.Lmb_sat_entry

	/* Fast loop: OBJ_BLEND / BLEND_ONLY, non-saturating (2-px plain fast path) */
	cmp	r2, #2
	blt	.Lmb_nosat_loop
.Lmb_nosat_pair:
	ldmia	r1!, {r8, r9}
	orr	r7, r8, r9
	tst	r7, #0x04000000
	bne	.Lmb_nosat_pair_slow
	and	r7, r8, r11
	and	lr, r9, r11
	add	r7, r3, r7, lsl #1
	add	lr, r3, lr, lsl #1
	ldrh	r7, [r7]
	ldrh	lr, [lr]
	strh	r7, [r0], #2
	strh	lr, [r0], #2
	subs	r2, r2, #2
	cmp	r2, #2
	bge	.Lmb_nosat_pair
	cmp	r2, #0
	popeq	{r4-r11, pc}
	b	.Lmb_nosat_loop
.Lmb_nosat_pair_slow:
	sub	r1, r1, #8
.Lmb_nosat_loop:
	ldr	r8, [r1], #4
	tst	r8, #0x04000000
	tstne	r8, r12
	beq	.Lmb_nosat_plain
	and	r7, r8, r11
	and	r9, r11, r8, lsr #16
	ldr	r7, [r4, r7, lsl #2]
	ldr	r9, [r5, r9, lsl #2]
	add	r7, r7, r9
	and	r7, r10, r7, lsr #4
	orr	r7, r7, r7, lsr #16
	strh	r7, [r0], #2
	subs	r2, r2, #1
	bne	.Lmb_nosat_loop
	pop	{r4-r11, pc}
.Lmb_nosat_plain:
	and	r7, r8, r11
	add	r7, r3, r7, lsl #1
	ldrh	r7, [r7]
	strh	r7, [r0], #2
	subs	r2, r2, #1
	popeq	{r4-r11, pc}
	cmp	r2, #2
	bge	.Lmb_nosat_pair
	b	.Lmb_nosat_loop

	/* Fast loop: OBJ_BLEND / BLEND_ONLY, saturating (hoisted overflow mask) */
.Lmb_sat_entry:
	ldr	lr, =0x08010020			/* OVFG | OVFR | OVFB (hoisted!) */
	cmp	r2, #2
	blt	.Lmb_sat_loop
.Lmb_sat_pair:
	ldmia	r1!, {r8, r9}
	orr	r7, r8, r9
	tst	r7, #0x04000000
	bne	.Lmb_sat_pair_slow
	and	r7, r8, r11
	and	r6, r9, r11
	add	r7, r3, r7, lsl #1
	add	r6, r3, r6, lsl #1
	ldrh	r7, [r7]
	ldrh	r6, [r6]
	strh	r7, [r0], #2
	strh	r6, [r0], #2
	subs	r2, r2, #2
	cmp	r2, #2
	bge	.Lmb_sat_pair
	cmp	r2, #0
	popeq	{r4-r11, pc}
	b	.Lmb_sat_loop
.Lmb_sat_pair_slow:
	sub	r1, r1, #8
.Lmb_sat_loop:
	ldr	r8, [r1], #4
	tst	r8, #0x04000000
	tstne	r8, r12
	beq	.Lmb_sat_plain
	and	r7, r8, r11
	and	r9, r11, r8, lsr #16
	ldr	r7, [r4, r7, lsl #2]
	ldr	r9, [r5, r9, lsl #2]
	add	r7, r7, r9
	mov	r7, r7, lsr #4
	tst	r7, lr
	beq	.Lmb_sat_store
	tst	r7, #0x08000000
	orrne	r7, r7, #0x07E00000
	tst	r7, #0x00010000
	orrne	r7, r7, #0x0000F800
	tst	r7, #0x00000020
	orrne	r7, r7, #0x0000001F
.Lmb_sat_store:
	and	r7, r7, r10
	orr	r7, r7, r7, lsr #16
	strh	r7, [r0], #2
	subs	r2, r2, #1
	bne	.Lmb_sat_loop
	pop	{r4-r11, pc}
.Lmb_sat_plain:
	and	r7, r8, r11
	add	r7, r3, r7, lsl #1
	ldrh	r7, [r7]
	strh	r7, [r0], #2
	subs	r2, r2, #1
	popeq	{r4-r11, pc}
	cmp	r2, #2
	bge	.Lmb_sat_pair
	b	.Lmb_sat_loop

	/* BLEND_BRIGHT (r7==2) / BLEND_DARK (r7==3) with optional ST-OBJ blend
	 * Hoists brightf (lr) and RGB565 brightness mask (0x07C0F81F in [sp,-4] or split regs). */
.Lmb_fade_entry:
	/* r6 = flags: bits 8..12 = brightf, bit 3 = can_saturate, bit 0 = 0(BRIGHT)/1(DARK) */
	mov	lr, r6, lsr #8
	and	lr, lr, #0x1F			/* lr = brightf (hoisted!) */
	tst	r6, #1
	bne	.Lmb_dark_entry

	/* --- BLEND_BRIGHT + optional ST-OBJ --- */
	tst	r12, r12
	bne	.Lmb_bright_st_loop
	/* No ST-OBJs possible (r12 == 0): hoist 0x07C0F81F into r4! */
	ldr	r4, =0x07C0F81F
.Lmb_bright_nost_loop:
	ldr	r8, [r1], #4
	and	r7, r8, r11
	add	r7, r3, r7, lsl #1
	ldrh	r7, [r7]
	tst	r8, #0x200
	beq	.Lmb_bn_store
	orr	r7, r7, r7, lsl #16
	and	r7, r7, r4
	sub	r8, r4, r7
	mul	r8, r8, lr
	and	r8, r4, r8, lsr #4
	add	r7, r7, r8
	orr	r7, r7, r7, lsr #16
.Lmb_bn_store:
	strh	r7, [r0], #2
	subs	r2, r2, #1
	bne	.Lmb_bright_nost_loop
	pop	{r4-r11, pc}

.Lmb_bright_st_loop:
	ldr	r8, [r1], #4
	tst	r8, #0x04000000
	tstne	r8, r12
	bne	.Lmb_fade_st_blend_b
	and	r7, r8, r11
	add	r7, r3, r7, lsl #1
	ldrh	r7, [r7]
	tst	r8, #0x200
	beq	.Lmb_bs_store
	ldr	r9, =0x07C0F81F
	orr	r7, r7, r7, lsl #16
	and	r7, r7, r9
	sub	r8, r9, r7
	mul	r8, r8, lr
	and	r8, r9, r8, lsr #4
	add	r7, r7, r8
	orr	r7, r7, r7, lsr #16
.Lmb_bs_store:
	strh	r7, [r0], #2
	subs	r2, r2, #1
	bne	.Lmb_bright_st_loop
	pop	{r4-r11, pc}
.Lmb_fade_st_blend_b:
	and	r7, r8, r11
	and	r9, r11, r8, lsr #16
	ldr	r7, [r4, r7, lsl #2]
	ldr	r9, [r5, r9, lsl #2]
	add	r7, r7, r9
	mov	r7, r7, lsr #4
	tst	r6, #8
	beq	.Lmb_bs_bstore
	ldr	r9, =0x08010020
	tst	r7, r9
	beq	.Lmb_bs_bstore
	tst	r7, #0x08000000
	orrne	r7, r7, #0x07E00000
	tst	r7, #0x00010000
	orrne	r7, r7, #0x0000F800
	tst	r7, #0x00000020
	orrne	r7, r7, #0x0000001F
.Lmb_bs_bstore:
	and	r7, r7, r10
	orr	r7, r7, r7, lsr #16
	strh	r7, [r0], #2
	subs	r2, r2, #1
	bne	.Lmb_bright_st_loop
	pop	{r4-r11, pc}

	/* --- BLEND_DARK + optional ST-OBJ --- */
.Lmb_dark_entry:
	tst	r12, r12
	bne	.Lmb_dark_st_loop
	ldr	r4, =0x07C0F81F
.Lmb_dark_nost_loop:
	ldr	r8, [r1], #4
	and	r7, r8, r11
	add	r7, r3, r7, lsl #1
	ldrh	r7, [r7]
	tst	r8, #0x200
	beq	.Lmb_dn_store
	orr	r7, r7, r7, lsl #16
	and	r7, r7, r4
	mul	r8, r7, lr
	and	r8, r4, r8, lsr #4
	sub	r7, r7, r8
	orr	r7, r7, r7, lsr #16
.Lmb_dn_store:
	strh	r7, [r0], #2
	subs	r2, r2, #1
	bne	.Lmb_dark_nost_loop
	pop	{r4-r11, pc}

.Lmb_dark_st_loop:
	ldr	r8, [r1], #4
	tst	r8, #0x04000000
	tstne	r8, r12
	bne	.Lmb_fade_st_blend_d
	and	r7, r8, r11
	add	r7, r3, r7, lsl #1
	ldrh	r7, [r7]
	tst	r8, #0x200
	beq	.Lmb_ds_store
	ldr	r9, =0x07C0F81F
	orr	r7, r7, r7, lsl #16
	and	r7, r7, r9
	mul	r8, r7, lr
	and	r8, r9, r8, lsr #4
	sub	r7, r7, r8
	orr	r7, r7, r7, lsr #16
.Lmb_ds_store:
	strh	r7, [r0], #2
	subs	r2, r2, #1
	bne	.Lmb_dark_st_loop
	pop	{r4-r11, pc}
.Lmb_fade_st_blend_d:
	and	r7, r8, r11
	and	r9, r11, r8, lsr #16
	ldr	r7, [r4, r7, lsl #2]
	ldr	r9, [r5, r9, lsl #2]
	add	r7, r7, r9
	mov	r7, r7, lsr #4
	tst	r6, #8
	beq	.Lmb_ds_bstore
	ldr	r9, =0x08010020
	tst	r7, r9
	beq	.Lmb_ds_bstore
	tst	r7, #0x08000000
	orrne	r7, r7, #0x07E00000
	tst	r7, #0x00010000
	orrne	r7, r7, #0x0000F800
	tst	r7, #0x00000020
	orrne	r7, r7, #0x0000001F
.Lmb_ds_bstore:
	and	r7, r7, r10
	orr	r7, r7, r7, lsr #16
	strh	r7, [r0], #2
	subs	r2, r2, #1
	bne	.Lmb_dark_st_loop
	pop	{r4-r11, pc}
	.ltorg
	.size gba_merge_blend_arm, . - gba_merge_blend_arm


/* void gba_merge_brightness_arm(u16 *srcdst, u32 count, const u16 *pal,
 *                               u32 y, u32 brighten) */
	.section .gba_video.text.gba_merge_brightness_arm, "ax", %progbits
	.balign 4
	.global gba_merge_brightness_arm
	.type gba_merge_brightness_arm, %function
gba_merge_brightness_arm:
	push	{r4-r9, lr}
	cmp	r1, #0
	popeq	{r4-r9, pc}
	ldr	r4, [sp, #28]			/* brighten (0 or 1) */
	ldr	r5, =0x07C0F81F
	ldr	r6, =0x000001FF
	ldr	r9, =0x02000200
	cmp	r4, #0
	beq	.Lmbr_dark_entry

	/* Align r0 to 4 bytes if odd halfword */
	tst	r0, #2
	beq	.Lmbr_bright_pair_chk
	ldrh	r7, [r0]
	and	r8, r7, r6
	add	r8, r2, r8, lsl #1
	ldrh	r8, [r8]
	tst	r7, #0x200
	beq	.Lmbr_b_align_st
	orr	r8, r8, r8, lsl #16
	and	r8, r8, r5
	sub	r12, r5, r8
	mul	r12, r12, r3
	and	r12, r5, r12, lsr #4
	add	r8, r8, r12
	orr	r8, r8, r8, lsr #16
.Lmbr_b_align_st:
	strh	r8, [r0], #2
	subs	r1, r1, #1
	popeq	{r4-r9, pc}
.Lmbr_bright_pair_chk:
	cmp	r1, #2
	blt	.Lmbr_bright_loop
.Lmbr_bright_pair:
	ldr	r7, [r0]
	tst	r7, r9
	bne	.Lmbr_bright_pair_slow
	and	r8, r7, r6
	and	lr, r6, r7, lsr #16
	add	r8, r2, r8, lsl #1
	add	lr, r2, lr, lsl #1
	ldrh	r8, [r8]
	ldrh	lr, [lr]
	pkhbt	r8, r8, lr, lsl #16
	str	r8, [r0], #4
	subs	r1, r1, #2
	cmp	r1, #2
	bge	.Lmbr_bright_pair
	cmp	r1, #0
	popeq	{r4-r9, pc}
	b	.Lmbr_bright_loop
.Lmbr_bright_pair_slow:
.Lmbr_bright_loop:
	ldrh	r7, [r0]
	and	r8, r7, r6
	add	r8, r2, r8, lsl #1
	ldrh	r8, [r8]
	tst	r7, #0x200
	beq	.Lmbr_b_plain_st
	orr	r8, r8, r8, lsl #16
	and	r8, r8, r5
	sub	r12, r5, r8
	mul	r12, r12, r3
	and	r12, r5, r12, lsr #4
	add	r8, r8, r12
	orr	r8, r8, r8, lsr #16
	strh	r8, [r0], #2
	subs	r1, r1, #1
	bne	.Lmbr_bright_loop
	pop	{r4-r9, pc}
.Lmbr_b_plain_st:
	strh	r8, [r0], #2
	subs	r1, r1, #1
	popeq	{r4-r9, pc}
	tst	r0, #2
	bne	.Lmbr_bright_loop
	cmp	r1, #2
	bge	.Lmbr_bright_pair
	b	.Lmbr_bright_loop

.Lmbr_dark_entry:
	tst	r0, #2
	beq	.Lmbr_dark_pair_chk
	ldrh	r7, [r0]
	and	r8, r7, r6
	add	r8, r2, r8, lsl #1
	ldrh	r8, [r8]
	tst	r7, #0x200
	beq	.Lmbr_d_align_st
	orr	r8, r8, r8, lsl #16
	and	r8, r8, r5
	mul	r12, r8, r3
	and	r12, r5, r12, lsr #4
	sub	r8, r8, r12
	orr	r8, r8, r8, lsr #16
.Lmbr_d_align_st:
	strh	r8, [r0], #2
	subs	r1, r1, #1
	popeq	{r4-r9, pc}
.Lmbr_dark_pair_chk:
	cmp	r1, #2
	blt	.Lmbr_dark_loop
.Lmbr_dark_pair:
	ldr	r7, [r0]
	tst	r7, r9
	bne	.Lmbr_dark_pair_slow
	and	r8, r7, r6
	and	lr, r6, r7, lsr #16
	add	r8, r2, r8, lsl #1
	add	lr, r2, lr, lsl #1
	ldrh	r8, [r8]
	ldrh	lr, [lr]
	pkhbt	r8, r8, lr, lsl #16
	str	r8, [r0], #4
	subs	r1, r1, #2
	cmp	r1, #2
	bge	.Lmbr_dark_pair
	cmp	r1, #0
	popeq	{r4-r9, pc}
	b	.Lmbr_dark_loop
.Lmbr_dark_pair_slow:
.Lmbr_dark_loop:
	ldrh	r7, [r0]
	and	r8, r7, r6
	add	r8, r2, r8, lsl #1
	ldrh	r8, [r8]
	tst	r7, #0x200
	beq	.Lmbr_d_plain_st
	orr	r8, r8, r8, lsl #16
	and	r8, r8, r5
	mul	r12, r8, r3
	and	r12, r5, r12, lsr #4
	sub	r8, r8, r12
	orr	r8, r8, r8, lsr #16
	strh	r8, [r0], #2
	subs	r1, r1, #1
	bne	.Lmbr_dark_loop
	pop	{r4-r9, pc}
.Lmbr_d_plain_st:
	strh	r8, [r0], #2
	subs	r1, r1, #1
	popeq	{r4-r9, pc}
	tst	r0, #2
	bne	.Lmbr_dark_loop
	cmp	r1, #2
	bge	.Lmbr_dark_pair
	b	.Lmbr_dark_loop
	.ltorg
	.size gba_merge_brightness_arm, . - gba_merge_brightness_arm

	.section .note.GNU-stack, "", %progbits
