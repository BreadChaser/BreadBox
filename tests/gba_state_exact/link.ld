ENTRY(_start)
SECTIONS {
	. = 0x08000000;
	.text : { *(.header) *(.text*) *(.rodata*) }
	/DISCARD/ : { *(.ARM.*) *(.comment) *(.note*) *(.eh_frame*) *(.data*) *(.bss*) }
}
