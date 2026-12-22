/*
 * Linux-personality sample: mmap / munmap / mprotect in the SpiceOS hybrid
 * compartment.
 *
 * On a conventional Linux kernel these syscalls reprogram page tables. SpiceOS
 * is a single-address-space capability OS (SASOS): there is no page table to
 * edit, so a mapping is a region of the guest arena backed by its own bounded
 * capability. This sample proves that mapping, the capability bounds and the
 * PROT_READ/PROT_WRITE protection are enforced by the compartment's map
 * callback rather than by an MMU:
 *
 *   1. mmap() an anonymous page and write a pattern into it;
 *   2. make it read-only with mprotect(PROT_READ) and read the pattern back;
 *   3. store to the read-only page: the compartment refuses the access and the
 *      interpreter reports a memory fault (checked by the host runner);
 *   4. munmap() the region.
 *
 * Build (see the Makefile `test-linux-mmap` target):
 *   clang --target=riscv32-unknown-elf -march=rv32im -mabi=ilp32 \
 *     -ffreestanding -nostdlib -O2 -c linux_mmap_sample.c -o mmap.o
 *   ld.lld -m elf32lriscv -T linux_sample.ld mmap.o -o mmap.elf
 */

#include <stdint.h>
#include "linux_syscalls.h"

int main(void)
{
	/* 1. Map one anonymous page, read-write. */
	long region = linux_mmap(0, 4096, LINUX_PROT_READ | LINUX_PROT_WRITE,
		LINUX_MAP_PRIVATE | LINUX_MAP_ANONYMOUS);
	if (region < 0 || region == LINUX_MAP_FAILED)
		linux_exit(1);
	char *memory = (char *)(uintptr_t)region;

	/* The mapping must be zero-filled by the map callback. */
	if (memory[0] != 0)
		linux_exit(2);

	/* 2. Write a pattern and read it back. */
	for (unsigned i = 0; i < 4096; i++)
		memory[i] = (char)(i ^ 0x5A);
	for (unsigned i = 0; i < 4096; i++)
		if (memory[i] != (char)(i ^ 0x5A))
			linux_exit(3);
	linux_write(1, "mmap: wrote and read back 4096 bytes\n", 37);

	/* 3. Make it read-only. Reads still work... */
	if (linux_mprotect(memory, 4096, LINUX_PROT_READ) < 0)
		linux_exit(4);
	if (memory[0] != (char)(0 ^ 0x5A))
		linux_exit(5);
	linux_write(1, "mprotect: region is now read-only\n", 34);

	/* ...and a store must fault. The host runner sees the fault and checks the
	 * interpreter stopped here instead of letting the write through. */
	linux_write(1, "about to store to read-only mapping\n", 36);
	memory[0] = 0;
	/* Unreachable if protection is enforced. */
	linux_write(2, "ERROR: write to read-only mapping was allowed\n", 47);
	linux_exit(6);

	(void)linux_munmap;
}
