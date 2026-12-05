OUTPUT_ARCH(riscv)
ENTRY(main)

SECTIONS
{
	. = 0x81500000;
	__workbench_image_start = .;

	.workbench_header : { 
		KEEP(*(.workbench_header)) 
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
	.workbench_cap_relocs : ALIGN(16) {
		__workbench_cap_reloc_start = .;
		KEEP(*(__cap_relocs))
		__workbench_cap_reloc_end = .;
	}
	__workbench_file_end = .;
	.bss (NOLOAD) : ALIGN(262144) {
		__workbench_bss_start = .;
		*(.sbss .sbss.*)
		*(.bss .bss.*)
		*(COMMON)
		. = ALIGN(16);
		__workbench_bss_end = .;
	}
}

/* SpiceFS file and loader slot limits must fail at link time. */
ASSERT(__workbench_file_end - __workbench_image_start <= 8388608, "Workbench exceeds SpiceFS 8 MiB file limit")
ASSERT(__workbench_bss_end - __workbench_image_start <= 8388608, "Workbench exceeds 8 MiB loader slot")
