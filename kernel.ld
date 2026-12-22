OUTPUT_ARCH(riscv)
ENTRY(_start)

MEMORY
{
    RAM (rwx) : ORIGIN = 0x80000000, LENGTH = 1024M
}

SECTIONS
{
    .text : ALIGN(16) {
        *(.text.boot)
        *(.text .text.*)
    } > RAM

    .rodata : ALIGN(16) {
        *(.rodata .rodata.*)
    } > RAM

    .data : ALIGN(16) {
        *(.data .data.*)
        *(.sdata .sdata.*)
    } > RAM

    __cap_relocs : ALIGN(16) {
        __start___cap_relocs = .;
        KEEP(*(__cap_relocs))
        __stop___cap_relocs = .;
    } > RAM

    .bss : ALIGN(16) {
        _bss_start = .;
        *(.sbss .sbss.*)
        *(.bss .bss.*)
        *(COMMON)
        . = ALIGN(16);
        _bss_end = .;
    } > RAM

    .stack (NOLOAD) : ALIGN(16) {
        _stack_bottom = .;
        . += __boot_stack_bytes;
        _stack_top = .;
    } > RAM

    .boot_modules 0x81000000 : ALIGN(4096) {
        _boot_modules_start = .;
        KEEP(*(.filesystem_server))
        _boot_modules_payload_end = .;
        . = 0x81410000;
        _boot_modules_end = .;
    } > RAM

    .networking_module 0x81410000 : ALIGN(4096) {
        KEEP(*(.networking_server))
        . = 0x81500000;
    } > RAM

    .workbench_slot 0x81500000 : {
        _workbench_load_start = .;
        . += 0x800000;
        _workbench_load_end = .;
    } > RAM

    .installer_package 0x81d00000 : ALIGN(16) {
        _installer_package_start = .;
        KEEP(*(.installer_package))
        _installer_package_end = .;
    } > RAM

    _heap_start = ABSOLUTE(SIZEOF(.installer_package) ? ALIGN(_installer_package_end, 0x200000) : 0x81d00000);
    _heap_end = ORIGIN(RAM) + LENGTH(RAM);
}

ASSERT(_stack_top <= _boot_modules_start, "Kernel data/stack overlaps boot modules")
ASSERT(_installer_package_end <= 0x88000000, "Installer payload overlaps the QEMU firmware ELF staging area")
ASSERT(_heap_start >= _workbench_load_end, "Physical allocator overlaps Workbench")
ASSERT((_heap_start % 4096) == 0, "Physical heap must be page aligned")
