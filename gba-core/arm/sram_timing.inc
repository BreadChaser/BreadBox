/* GPL-2.0-or-later. ARM save-bus byte timing, outside the pinned stub code. */
.pushsection .gba_sram_timing.text,"ax",%progbits
.align 2

/* Install only the SRAM entries in the runtime copies. The source tables
 * keep their established function pointers and positions. 17 entries per
 * width: the invalid slot precedes the sixteen address regions. */
defsymbl(install_sram_byte_handlers)
  ldr r0, =st_lookup_tables
  .equ sram_load_table, ld_lookup_tables - st_lookup_tables
  adr r1, .Lsram_ldrb
  str r1, [r0, #sram_load_table + 15 * 4]
  str r1, [r0, #sram_load_table + 16 * 4]
  adr r1, .Lsram_ldrsb
  str r1, [r0, #sram_load_table + (17 + 15) * 4]
  str r1, [r0, #sram_load_table + (17 + 16) * 4]
  adr r1, .Lsram_strb
  str r1, [r0, #15 * 4]
  adr r1, .Lsram_strb_mirror
  str r1, [r0, #16 * 4]
  bx lr
.size install_sram_byte_handlers, .-install_sram_byte_handlers

.Lsram_strb:
  ldr r2, =ws_cyc_nseq + 0xE * 2
  ldrb r2, [r2]
  add reg_cycles, reg_cycles, r2
  sub reg_cycles, reg_cycles, #1
  b ext_store_u8
.Lsram_ldrb:
  ldr r1, =ld_slow_u8
  b .Lsram_byte_wait
.Lsram_ldrsb:
  ldr r1, =ld_slow_s8
  b .Lsram_byte_wait
.Lsram_strb_mirror:
  ldr r1, =ext_store_ignore
.Lsram_byte_wait:
  /* ARMv6's saturating lookup also sends some unmapped addresses to F.
   * Count only the waits. The generated instruction includes the bus clock. */
  save_flags()
  tst r0, #0xf0000000
  ldreq r2, =ws_cyc_nseq + 0xE * 2
  ldreqb r2, [r2]
  addeq reg_cycles, reg_cycles, r2
  subeq reg_cycles, reg_cycles, #1
  restore_flags()
  bx r1

.ltorg
.popsection
