OUTPUT_ARCH(riscv)
ENTRY(main) 

SECTIONS
{
    . = 0x81000000;
    __filesystem_image_start = .;

    .filesystem_header : { KEEP(*(.filesystem_header)) }
    .text : ALIGN(16) { *(.text .text.*) }
    .rodata : ALIGN(16) { *(.rodata .rodata.*) }
    .data : ALIGN(16) { *(.data .data.*) *(.sdata .sdata.*) }
    .filesystem_cap_relocs : ALIGN(16) {
        __filesystem_cap_reloc_start = .;
        KEEP(*(__cap_relocs))
        __filesystem_cap_reloc_end = .;
    }
    .bss (NOLOAD) : ALIGN(16) {
        __filesystem_bss_start = .;
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        __filesystem_bss_end = .;
    }
}


ASSERT(__filesystem_bss_end - __filesystem_image_start <= 0x410000, "Filesystem exceeds boot module slot")
