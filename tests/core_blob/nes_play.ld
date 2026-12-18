/* Keep the core's constructors and destructors out of the host startup and exit. */
SECTIONS
{
 .nes_test_init : {
  nes_init_start = .;
  KEEP(*(.nes_test_init))
  nes_init_end = .;
 }
 .nes_test_fini : {
  nes_fini_start = .;
  KEEP(*(.nes_test_fini))
  nes_fini_end = .;
 }
}
INSERT AFTER .data;
