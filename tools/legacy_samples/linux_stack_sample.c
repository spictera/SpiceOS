/*
 * Linux-personality sample for a SpiceOS hybrid legacy compartment.
 *
 * This is an ordinary 32-bit RISC-V Linux-style program: it includes no
 * SpiceOS header, uses the standard RV32 Linux user ABI (a7 = syscall number,
 * a0..a5 = args, a0 = result or -errno) and only talks to the kernel through
 * `ecall`. Running it under legacy.library's LINUX personality proves the
 * compartment, the RV32IM interpreter and the Linux syscall dispatcher work
 * together.
 *
 * What it does (chosen to exercise the guest *stack*):
 *   - builds a message in a stack-allocated buffer via a recursive helper,
 *   - prints it to stdout with write(1, ...),
 *   - opens a file passed by name and copies it to stdout,
 *   - returns a status that encodes how many bytes it printed.
 *
 * Build:
 *   clang --target=riscv32-unknown-elf -march=rv32im -mabi=ilp32 \
 *     -ffreestanding -nostdlib -O2 -c tools/legacy_samples/linux_stack_sample.c
 *   ld.lld -m elf32lriscv -T tools/legacy_samples/linux_sample.ld ...
 *
 * Run it on the build host (loads the ELF, runs the interpreter, real files):
 *   make test-linux-sample
 */

#include <stdint.h>
#include "linux_syscalls.h"

/* A deliberately non-trivial amount of stack work: a recursive function with
 * a stack-local buffer per frame. This proves guest stack allocation, sp
 * adjustment and frame-pointer-free calls all work in the interpreter. */
static int build_message(char *out, int index, int depth)
{
	char frame[32]; /* per-frame buffer on the guest stack */
	(void)frame;
	if (depth <= 0)
		return index;
	/* Recurse first, then append, so the message reads a..h in order. */
	index = build_message(out, index, depth - 1);
	out[index++] = (char)('a' + (depth - 1) % 26);
	return index;
}

static long copy_file_to_stdout(const char *path)
{
	long fd = linux_openat(path, LINUX_O_RDONLY);
	if (fd < 0)
		return fd;
	char buffer[256]; /* stack buffer */
	long total = 0;
	for (;;)
	{
		long n = linux_read(fd, buffer, sizeof(buffer));
		if (n <= 0)
			break;
		long written = linux_write(1, buffer, n);
		if (written < 0)
		{
			linux_close(fd);
			return written;
		}
		total += written;
	}
	linux_close(fd);
	return total;
}

int main(void)
{
	(void)linux_lseek;
	/* 1. A greeting built on the stack. */
	char greeting[64];
	int length = 0;
	static const char prefix[] = "linux-sample: ";
	for (unsigned i = 0; i < sizeof(prefix) - 1; i++)
		greeting[length++] = prefix[i];
	length = build_message(greeting, length, 8);
	greeting[length++] = '\n';
	linux_write(1, greeting, length);

	/* 2. Show the Linux ABI is live: uname + getpid. */
	char utsname[6 * 65];
	if (linux_uname(utsname) == 0)
	{
		/* sysname is the first 65-byte field. */
		long n = 0;
		while (n < 64 && utsname[n]) n++;
		linux_write(1, "sysname=", 8);
		linux_write(1, utsname, n);
		linux_write(1, "\n", 1);
	}
	if (linux_getpid() > 0)
		linux_write(1, "getpid ok\n", 10);

	/* 3. Copy a file to stdout if one was provided (argv is not yet
	 * materialised, so use the well-known path the host test prepares). */
	long copied = copy_file_to_stdout("/linux-sample.txt");
	if (copied > 0)
	{
		char summary[16];
		int n = 0;
		summary[n++] = 'b'; summary[n++] = 'y'; summary[n++] = 't';
		summary[n++] = 'e'; summary[n++] = 's'; summary[n++] = '=';
		/* decimal digits */
		char digits[10]; int d = 0;
		unsigned value = (unsigned)copied;
		if (value == 0) digits[d++] = '0';
		while (value) { digits[d++] = (char)('0' + value % 10); value /= 10; }
		while (d > 0) summary[n++] = digits[--d];
		summary[n++] = '\n';
		linux_write(1, summary, n);
	}

	/* Exit with a distinctive code so the host harness can assert on it. */
	linux_exit(42);
}
