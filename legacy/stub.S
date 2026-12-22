/*
 * Startup stub for legacy 32-bit RISC-V programs running in a SpiceOS hybrid
 * compartment. Link it into the guest image with the program's own objects:
 *
 *   riscv32-unknown-elf-ld -Ttext=0x80000 --entry _legacy_start \
 *       crt_legacy.o main.o -o program.elf
 *
 * The compartment host loads the ELF32 image, sets sp to LEGACY_STACK_TOP and
 * jumps to the image entry point (see exec/legacy_compat.h). This stub calls
 * the program's main() and then requests a clean exit through the compat
 * service vector so the host can report the exit status.
 */

	.section .text.legacy_start, "ax"
	.globl _legacy_start
	.type _legacy_start, @function
_legacy_start:
	/* Align the stack to 16 bytes as the RISC-V psABI requires. */
	andi	sp, sp, -16
	/* argc = 0, argv = NULL: the host has not materialised arguments yet. */
	li	a0, 0
	li	a1, 0
	call	main
	/* a0 holds main's return value: ask the host to exit with it. */
	li	t6, 5            /* LEGACY_LIB_LEGACY */
	li	a6, 3            /* LEGACY_COMPAT_EXIT */
	ecall
1:
	j	1b
	.size _legacy_start, . - _legacy_start

	/*
	 * AmigaOS-style vector trampoline.
	 *
	 * Classic binaries call a library function as `jsr -offset(a6)`. The host
	 * passes each guest library a small table of entry stubs in a6; every
	 * stub loads the matching vector number into a6 (the guest call used a6
	 * as the library base) and issues the legacy service call. The table's
	 * layout is fixed by the offsets in exec/legacy_compat.h.
	 *
	 * __legacy_vector:
	 *   t6 = family, a6 = function number, args in a0..a5, result in a0.
	 */
	.globl	__legacy_vector
	.type	__legacy_vector, @function
__legacy_vector:
	ecall
	ret
	.size	__legacy_vector, . - __legacy_vector

	.section .note.GNU-stack,"",@progbits
