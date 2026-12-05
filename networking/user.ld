OUTPUT_ARCH(riscv)
ENTRY(main)
SECTIONS {
	. = 0x81410000;
	__networking_image_start = .;
	.networking_header : {
		 KEEP(*(.networking_header)) 
	}
	.text : ALIGN(16) { 
		*(.text .text.*) 
	}
	.rodata : ALIGN(16) { 
		*(.rodata .rodata.*) 
	}
	.data : ALIGN(16) { 
		*(.data .data.*) 
		*(.sdata .sdata.*) 
	}
	.networking_cap_relocs : ALIGN(16) {
		__networking_cap_reloc_start = .;
		KEEP(*(__cap_relocs))
		__networking_cap_reloc_end = .;
	}
	__networking_file_end = .;
	.bss (NOLOAD) : ALIGN(65536) {
		__networking_bss_start = .;
		*(.sbss .sbss.*) *(.bss .bss.*) *(COMMON)
		. = ALIGN(16);
		__networking_bss_end = .;
	}
}
ASSERT(__networking_bss_end <= 0x81500000, "Networking module exceeds its reserved slot")
