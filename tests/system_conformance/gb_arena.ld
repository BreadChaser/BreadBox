/* Host representation of the reclaimed C++ core sections. The sanitizer's
 * priority init/fini arrays still belong to the process. */
SECTIONS
{
  .gb_init : {
    __bb_gb_init_start = .;
    KEEP(*(.gb_init))
    __bb_gb_init_end = .;
  }
  .gb_fini : {
    __bb_gb_fini_start = .;
    KEEP(*(.gb_fini))
    __bb_gb_fini_end = .;
  }
  /* The core's mutable initialized data, as system-linker.py brackets it. */
  .gb_data : {
    . = ALIGN(8);
    __bb_gb_data_start = .;
    KEEP(*(.sysdata.gb .sysdata.gb.*))
    . = ALIGN(8);
    __bb_gb_data_end = .;
  }
}
INSERT AFTER .data;

SECTIONS
{
  .gb_bss (NOLOAD) : {
    gb_bss_begin = .;
    gb-arena.o(.bss .bss.* COMMON)
    gb_bss_end = .;
  }
}
INSERT BEFORE .bss;
