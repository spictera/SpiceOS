/* Linker script for the Linux-personality sample: place every loadable
 * section at or above LEGACY_BASE_ADDRESS (0x80000) so the hybrid compartment
 * loader accepts the ELF32 image. */
ENTRY(main)
SECTIONS
{
  . = 0x80000;
  .text : { *(.text*) }
  .rodata : { *(.rodata*) *(.srodata*) }
  .data : { *(.data*) *(.sdata*) }
  .bss : { *(.bss*) *(.sbss*) *(COMMON) }
  /DISCARD/ : { *(.comment) *(.riscv.attributes) }
}
