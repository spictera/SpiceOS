OUTPUT_ARCH(riscv)
ENTRY(app_main)
SECTIONS {
	. = DEFINED(__webcore_smoke) ? 0x20000 : 0x10000;
	__app_start = .;
	.app_header : { 
		KEEP(*(.app_header)) 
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
	.init_array : ALIGN(16) {
		__init_array_start = .;
		KEEP(*(SORT_BY_INIT_PRIORITY(.init_array.*)))
		KEEP(*(.init_array))
		__init_array_end = .;
	}
	.fini_array : ALIGN(16) {
		__fini_array_start = .;
		KEEP(*(SORT_BY_INIT_PRIORITY(.fini_array.*)))
		KEEP(*(.fini_array))
		__fini_array_end = .;
	}
	.got : ALIGN(16) { 
		*(.got .got.*) 
	}
	.app_relocs : ALIGN(16) { 
		__app_reloc_start = .; 
		KEEP(*(__cap_relocs)) 
		__app_reloc_end = .; 
	}
	__app_file_end = .;
	.bss (NOLOAD) : ALIGN(65536) { 	
		*(.sbss .sbss.*) 
		*(.bss .bss.*) 
		*(COMMON) . = ALIGN(16); 
	}
	__app_memory_end = .;
}
ASSERT(__app_memory_end - __app_start <= (DEFINED(__webcore_smoke) ? 128 : 64) * 1024 * 1024, "application exceeds loader limit")
ASSERT(ADDR(.app_header) == __app_start, "application header moved from link address")
