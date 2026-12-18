/* Byte and halfword patches of ARM and Thumb blocks that share words, blocks
 * translated inside a span whose markers are retained, an EWRAM linked chain
 * and an IWRAM wrap at the range limit. Results go to Mode 3 VRAM [0..9] and
 * the host suite compares them with mGBA (gba-range). */
.syntax unified
.cpu arm7tdmi
.arm
.text
.global _start

_start:
    b boot
    .space 0xa8
    .ascii "BBR2"
    .space 16

boot:
    ldr r0, =0x04000000
    ldr r1, =0x0403
    strh r1, [r0]
    ldr sp, =0x03007e00

    /* Dummy block so later blocks have non-zero cache offsets */
    ldr r0, =0x03000400
    ldr r1, =0xe12fff1e         /* bx lr */
    str r1, [r0]
    mov lr, pc
    bx r0

    /* === CASE 1 (B2 bug): Thumb + ARM at same entry 0x03000500, STRH upper halfword === */
    /* Place Thumb `bx lr` (0x4770) at 0x03000500, execute in Thumb to set tag[0]=VALID, tag[1]=0 */
    ldr r0, =0x03000500
    ldr r1, =0x00004770
    str r1, [r0]
    ldr r0, =0x03000501
    mov lr, pc
    bx r0
    /* Now overwrite 0x03000500 with ARM: mov r0, #10 (0xe3a0000a); bx lr (0xe12fff1e) */
    /* Wait: writing 0x03000500 retires the Thumb block & clears tag[0]! Instead keep Thumb block ALIVE! */
    /* How to keep Thumb block alive at 0x03000500 while executing ARM at 0x03000500?
     * Write BOTH bytes first BEFORE executing Thumb!
     * Look: ARM `add r0, r0, #10` = 0xe280000a. In Thumb, low halfword 0x000a = `lsls r2, r1, #0` (not exit).
     * Even simpler: make low halfword 0x4770! Is 0xe???4770 a valid ARM insn?
     * 0xe3a04770 = `mov r4, #0x01c00000` (ROR 14 of 0x70 = 0x70 << 18 = 0x01c00000)!
     * Wait: 0xe3a04770 -> low halfword 0x4770 = Thumb `bx lr` (1-insn Thumb block!!),
     *                   high halfword 0xe3a0 = ARM `mov r4, #...`!
     * Change high halfword via STRH from 0xe3a0 (`mov r4, #0x01c00000`) to 0xe3a0 -> 0xe3e0 (`mvn r4, ...`)
     * OR 0xe2844770 (`add r4, r4, #0x01c00000`) -> wait: let's return (r4 >> 22) & 0xff!
     *   - Before STRH: 0xe3a04770 (`mov r4, #0x01c00000`) -> r4 >> 22 = 7!
     *   - Patch 0x03000502 via STRH to 0xe3e0 (`mvn r4, #0x01c00000` = 0xfe3fffff) -> (r4 >> 22) & 0xff = 0xf8 (248)!
     * Let's double check!
     *   ARM `0xe3a04770`: cond=E, 001 1101 0 (MOV), Rn=0, Rd=4, rot=7 (ROR 14), imm8=0x70.
     *   ROR(0x70, 14) = 0x70 << (32-14) = 0x70 << 18 = 0x01c00000.
     *   (0x01c00000 >> 22) & 0xff = 7.
     *   ARM `0xe3e04770`: cond=E, 001 1111 0 (MVN), Rn=0, Rd=4, rot=7, imm8=0x70.
     *   ~0x01c00000 = 0xfe3fffff. (0xfe3fffff >> 22) & 0xff = 0xf8 = 248!
     *   And Thumb at 0x03000500 reads halfword 0x4770 = `bx lr` (exits immediately in 2 bytes, tags ONLY 0x500, NOT 0x502!!).
     */
    ldr r0, =0x03000500
    ldr r1, =0xe3a04770
    str r1, [r0]
    ldr r1, =0xe1a00b24         /* mov r0, r4, lsr #22 */
    str r1, [r0, #4]
    ldr r1, =0xe20000ff         /* and r0, r0, #0xff */
    str r1, [r0, #8]
    ldr r1, =0xe12fff1e         /* bx lr */
    str r1, [r0, #12]
    /* 1) Execute Thumb at 0x03000501 -> allocates VALID_TAG at tag[0x500], leaves tag[0x502]==0! */
    ldr r0, =0x03000501
    mov lr, pc
    bx r0
    /* 2) Execute ARM at 0x03000500 -> tag[0x500] already VALID, so allocate_tag_arm SKIPPED!
     *    scan_block(arm) sees address32(tags, 0x500) != 0, so smc_write_arm_yes SKIPPED!
     *    In 9c10d732, tag[0x502] REMAINS 0! */
    ldr r0, =0x03000500
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #0]           /* [0] = 7 (before) */
    /* 3) STRH upper halfword at 0x03000502 to 0xe3e0 (MVN) */
    ldr r0, =0x03000502
    ldr r1, =0xe3e0
    strh r1, [r0]
    /* 4) Execute ARM at 0x03000500 again -> expect 248 (stale returns 7!) */
    ldr r0, =0x03000500
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #2]           /* [1] = 248 (after STRH) */

    /* === CASE 2 (B2 bug, NO shared entry!): Thumb bx lr at 0x03000606 inside ARM block 0x03000600 === */
    /* 0x03000600: nop (0xe1a00000)
     * 0x03000604: ARM word whose high halfword at 0x03000606 is 0x4770? Wait: 0x4770xxxx has cond=4 (MI)!
     * Even simpler: 0x03000604 = `mov r0, #20` (0xe3a00014), wait high halfword is 0xe3a0 = Thumb `b +0x744` (unconditional branch!).
     * WAIT! In Thumb, 0xe3a0 IS an unconditional branch (`b` with 11-bit offset 0x3a0 = +0x740 -> 0x03000606 + 4 + 0x740 = 0x03000d4a)!
     * Put `bx lr` (0x4770) at 0x03000d4a!
     * Then executing Thumb at 0x03000607 (`0x03000606 | 1`) executes ONLY the 2-byte Thumb `b 0x03000d4a`,
     * which allocates VALID_TAG at tag[0x606] and leaves tag[0x604] == 0!!
     * Brilliant!! Let's verify offset:
     *   op = 0xe3a0: bits[15:11] = 11100 (0x1c = Thumb B), imm11 = 0x3a0 (positive, < 0x400).
     *   target = 0x03000606 + 4 + 2*0x3a0 = 0x0300060a + 0x740 = 0x03000d4a!
     */
    ldr r0, =0x03000d4a
    ldr r1, =0x4770
    strh r1, [r0]               /* Thumb bx lr at 0x03000d4a */

    ldr r0, =0x03000600
    ldr r1, =0xe1a00000         /* nop */
    str r1, [r0]
    ldr r1, =0xe3a00014         /* mov r0, #20 (high halfword = 0xe3a0 = Thumb b 0x03000d4a!) */
    str r1, [r0, #4]
    ldr r1, =0xe12fff1e         /* bx lr */
    str r1, [r0, #8]
    /* 1) Execute Thumb at 0x03000607 -> tags ONLY 0x03000606 (leaves 0x03000604 tag == 0!) */
    ldr r0, =0x03000607
    mov lr, pc
    bx r0
    /* 2) Execute ARM at 0x03000600 -> scan_block(arm) at 0x604 sees address32 != 0 -> skips tagging 0x604! */
    ldr r0, =0x03000600
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #4]           /* [2] = 20 (before) */
    /* 3) STRH lower halfword at 0x03000604 to 0x001d (#29) */
    ldr r0, =0x03000604
    mov r1, #29
    strh r1, [r0]
    /* 4) Execute ARM at 0x03000600 -> expect 29 (stale returns 20!) */
    ldr r0, =0x03000600
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #6]           /* [3] = 29 (after STRH) */

    /* === CASE 3 (B2 bug, STRB variant): same shape at 0x03000640 / 0x03000646 -> 0x03000d8a === */
    ldr r0, =0x03000d8a
    ldr r1, =0x4770
    strh r1, [r0]
    ldr r0, =0x03000640
    ldr r1, =0xe1a00000
    str r1, [r0]
    ldr r1, =0xe3a0001e         /* mov r0, #30 (high halfword 0xe3a0 -> Thumb b 0x03000d8a) */
    str r1, [r0, #4]
    ldr r1, =0xe12fff1e
    str r1, [r0, #8]
    ldr r0, =0x03000647
    mov lr, pc
    bx r0
    ldr r0, =0x03000640
    mov lr, pc
    bx r0
    ldr r0, =0x03000644
    mov r1, #39
    strb r1, [r0]               /* STRB changes #30 -> #39 */
    ldr r0, =0x03000640
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #8]           /* [4] = 39 (after STRB) */

    /* === CASE 4 (B1 range-retag-drain): keep_tags=true -> new block inside span -> drain -> patch new block === */
    /* D1 at 0x03000700..0x0300070c: nop; mov r0, #40; bx lr */
    ldr r0, =0x03000700
    ldr r1, =0xe1a00000
    str r1, [r0]
    ldr r1, =0xe3a00028         /* mov r0, #40 */
    str r1, [r0, #4]
    ldr r1, =0xe12fff1e
    str r1, [r0, #8]
    mov lr, pc
    bx r0
    /* Trigger STMIA across [0x03000700, 0x0300070c] where 0x700..0x708 are tagged and 0x70c is UNTAGGED!
     * That writes D1 with earlier words and ends on untagged 0x70c -> range_finish_stm -> keep_tags=true! */
    ldr r0, =0x03000700
    ldr r1, =0xe1a00000
    ldr r2, =0xe3a0002a         /* mov r0, #42 at 0x03000704 */
    ldr r3, =0xe12fff1e         /* bx lr at 0x03000708 */
    mov r4, #0                  /* untagged word at 0x0300070c */
    stmia r0, {r1, r2, r3, r4}
    /* Now translate NEW block D2 at 0x03000704 (inside retained [0x700, 0x70c)!) */
    ldr r0, =0x03000704
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #10]          /* [5] = 42 */
    /* Warm unrelated D3 at 0x03000780 and patch via scalar STR -> triggers smc_invalidate_range -> range_drain_retained() */
    ldr r0, =0x03000780
    ldr r1, =0xe3a0002b         /* mov r0, #43 */
    str r1, [r0]
    ldr r1, =0xe12fff1e
    str r1, [r0, #4]
    mov lr, pc
    bx r0
    ldr r0, =0x03000780
    ldr r1, =0xe3a0002c         /* mov r0, #44 -> scalar SMC drains retained_lo/hi! */
    str r1, [r0]
    /* Now patch D2 at 0x03000704 via scalar STR -> must STILL be tagged after range_drain_retained! */
    ldr r0, =0x03000704
    ldr r1, =0xe3a0002d         /* mov r0, #45 */
    str r1, [r0]
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #12]          /* [6] = 45 */

    /* === CASE 5 (B1 range-retag-drain): EWRAM linked chain retired with keep_tags=true -> drain -> re-patch === */
    ldr r0, =0x02001000
    ldr r1, =0xea000006         /* b 0x02001020 */
    str r1, [r0]
    ldr r0, =0x02001020
    ldr r1, =0xe3a00032         /* mov r0, #50 */
    str r1, [r0]
    ldr r1, =0xe12fff1e
    str r1, [r0, #4]
    ldr r0, =0x02001000
    mov lr, pc
    bx r0
    /* Retire EWRAM_B via STMIA ending on untagged 0x02001028 -> retained_lo[0]=0x1020, retained_hi[0]=0x1028 */
    ldr r0, =0x02001020
    ldr r1, =0xe3a00037         /* mov r0, #55 */
    ldr r2, =0xe12fff1e
    mov r3, #0
    stmia r0, {r1, r2, r3}
    /* Drain via scalar SMC on D3 (0x03000780) */
    ldr r0, =0x03000780
    ldr r1, =0xe3a0002e         /* mov r0, #46 */
    str r1, [r0]
    /* Call EWRAM_A -> must reach new EWRAM_B (55) */
    ldr r0, =0x02001000
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #14]          /* [7] = 55 */
    /* Patch EWRAM_B again via scalar STR -> 59 */
    ldr r0, =0x02001020
    ldr r1, =0xe3a0003b         /* mov r0, #59 */
    str r1, [r0]
    ldr r0, =0x02001000
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #16]          /* [8] = 59 */

    /* === CASE 6 (B1 range-retag-drain): range_retained_tags=true -> IWRAM wrap forces RANGE_LIMIT -> drain === */
    /* Warm F0 at 0x03000740..0x03000748 */
    ldr r0, =0x03000740
    ldr r1, =0xe3a0003c         /* mov r0, #60 */
    str r1, [r0]
    ldr r1, =0xe12fff1e
    str r1, [r0, #4]
    mov lr, pc
    bx r0
    /* Retire F0 with keep_tags=true via STMIA ending on untagged 0x03000748 */
    ldr r0, =0x03000740
    ldr r1, =0xe3a0003d         /* mov r0, #61 */
    ldr r2, =0xe12fff1e
    mov r3, #0
    stmia r0, {r1, r2, r3}
    /* Now execute a wrapping ARM block at 0x03007ffc (nop at 0x7ffc, bx lr at 0x8000 -> mirror of 0x0000)! */
    ldr r0, =0x03000000
    ldr r1, =0xe12fff1e         /* bx lr at 0x03000000 (mirrored at 0x03008000) */
    str r1, [r0]
    ldr r0, =0x03007ffc
    ldr r1, =0xe1a00000         /* nop at 0x03007ffc */
    str r1, [r0]
    mov lr, pc
    bx r0                       /* range_record sees size=8 > bank_size-offset=4 -> ram_range_count = RANGE_LIMIT! */
    /* Now translate F1 at 0x03000740 (NOT recorded in ram_ranges because ram_range_count == RANGE_LIMIT!) */
    ldr r0, =0x03000740
    mov lr, pc
    bx r0
    /* Trigger scalar SMC at 0x03000780 -> smc_invalidate_range calls range_drain_retained() with RANGE_LIMIT! */
    ldr r0, =0x03000780
    ldr r1, =0xe3a0002f         /* mov r0, #47 */
    str r1, [r0]
    /* Patch F1 at 0x03000740 -> 66 */
    ldr r0, =0x03000740
    ldr r1, =0xe3a00042         /* mov r0, #66 */
    str r1, [r0]
    mov lr, pc
    bx r0
    ldr r2, =0x06000000
    strh r0, [r2, #18]          /* [9] = 66 */

done:
    b done
.ltorg
