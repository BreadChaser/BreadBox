.syntax unified
.arch armv6k
.arm
.section .bb_hot.text.ps1_pica_decode,"ax",%progbits
.p2align 5

/* Decode one unwindowed 32x32 4-bit PS1 texture tile into 4 Morton bands.
 * r0 = src (row 0, 4-byte aligned, stride 2048 B), r1 = top band dst (8-byte aligned),
 * r2 = pal[16], r3 = band_step_bytes (aw * 32). */
.global ps1_decode_4bit_tile
.type ps1_decode_4bit_tile,%function
ps1_decode_4bit_tile:
	push    {r4-r11, lr}
	mov     r8, r3
	ldr     r10, .Loff_hi
	ldr     r11, .Loff_lo
	mov     lr, #32
.Lrow4:
	and     ip, r10, #0xff
	add     ip, r1, ip
	ror     r10, r10, #8
	mov     r9, #4
.Lword4:
	ldr     r3, [r0], #4
	and     r4, r3, #15
	and     r5, r3, #0xf0
	and     r6, r3, #0xf00
	and     r7, r3, #0xf000
	ldr     r4, [r2, r4, lsl #2]
	ldr     r5, [r2, r5, lsr #2]
	ldr     r6, [r2, r6, lsr #6]
	ldr     r7, [r2, r7, lsr #10]
	strd    r4, r5, [ip]
	strd    r6, r7, [ip, #16]
	lsr     r3, r3, #16
	and     r4, r3, #15
	and     r5, r3, #0xf0
	and     r6, r3, #0xf00
	lsr     r7, r3, #12
	ldr     r4, [r2, r4, lsl #2]
	ldr     r5, [r2, r5, lsr #2]
	ldr     r6, [r2, r6, lsr #6]
	ldr     r7, [r2, r7, lsl #2]
	strd    r4, r5, [ip, #64]
	strd    r6, r7, [ip, #80]
	add     ip, ip, #256
	subs    r9, r9, #1
	bne     .Lword4
	add     r0, r0, #2032
	subs    lr, lr, #1
	beq     .Ldone4
	tst     lr, #3
	eoreq   r10, r10, r11
	eoreq   r11, r11, r10
	eoreq   r10, r10, r11
	tsteq   lr, #7
	subeq   r1, r1, r8
	b       .Lrow4
.Ldone4:
	pop     {r4-r11, pc}
.Loff_hi:
	.word   0x8088a0a8
.Loff_lo:
	.word   0x00082028
.size ps1_decode_4bit_tile, . - ps1_decode_4bit_tile

/* Decode one unwindowed 32x32 8-bit PS1 texture tile into 4 Morton bands.
 * r0 = src (row 0, 4-byte aligned, stride 2048 B), r1 = top band dst (8-byte aligned),
 * r2 = pal[256], r3 = band_step_bytes (aw * 32). */
.p2align 5
.global ps1_decode_8bit_tile
.type ps1_decode_8bit_tile,%function
ps1_decode_8bit_tile:
	push    {r4-r11, lr}
	mov     r8, r3
	ldr     r10, .Loff_hi
	ldr     r11, .Loff_lo
	mov     lr, #32
.Lrow8:
	and     ip, r10, #0xff
	add     ip, r1, ip
	ror     r10, r10, #8
	mov     r9, #4
.Lword8:
	ldr     r3, [r0], #4
	uxtb    r4, r3
	uxtb    r5, r3, ror #8
	uxtb    r6, r3, ror #16
	lsr     r7, r3, #24
	ldr     r4, [r2, r4, lsl #2]
	ldr     r5, [r2, r5, lsl #2]
	ldr     r6, [r2, r6, lsl #2]
	ldr     r7, [r2, r7, lsl #2]
	strd    r4, r5, [ip]
	strd    r6, r7, [ip, #16]
	ldr     r3, [r0], #4
	uxtb    r4, r3
	uxtb    r5, r3, ror #8
	uxtb    r6, r3, ror #16
	lsr     r7, r3, #24
	ldr     r4, [r2, r4, lsl #2]
	ldr     r5, [r2, r5, lsl #2]
	ldr     r6, [r2, r6, lsl #2]
	ldr     r7, [r2, r7, lsl #2]
	strd    r4, r5, [ip, #64]
	strd    r6, r7, [ip, #80]
	add     ip, ip, #256
	subs    r9, r9, #1
	bne     .Lword8
	add     r0, r0, #2016
	subs    lr, lr, #1
	beq     .Ldone8
	tst     lr, #3
	eoreq   r10, r10, r11
	eoreq   r11, r11, r10
	eoreq   r10, r10, r11
	tsteq   lr, #7
	subeq   r1, r1, r8
	b       .Lrow8
.Ldone8:
	pop     {r4-r11, pc}
.size ps1_decode_8bit_tile, . - ps1_decode_8bit_tile
.section .note.GNU-stack,"",%progbits
