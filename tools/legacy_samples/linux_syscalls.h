/* Minimal RV32 Linux syscall shim for SpiceOS legacy-Linux sample programs.
 *
 * These are the standard Linux user-ABI syscalls (a7 = number, a0..a5 = args,
 * a0 = result or -errno). A sample includes this header to talk to the Linux
 * personality without needing a libc. */
#ifndef SPICEOS_SAMPLE_LINUX_SYSCALLS_H
#define SPICEOS_SAMPLE_LINUX_SYSCALLS_H

#include <stdint.h>

#define LINUX_SYS_OPENAT       56
#define LINUX_SYS_CLOSE        57
#define LINUX_SYS_LSEEK        62
#define LINUX_SYS_READ         63
#define LINUX_SYS_WRITE        64
#define LINUX_SYS_EXIT_GROUP   94
#define LINUX_SYS_UNAME        160
#define LINUX_SYS_GETPID       172
#define LINUX_SYS_BRK          214
#define LINUX_SYS_MUNMAP       215
#define LINUX_SYS_MMAP         222
#define LINUX_SYS_MPROTECT     226

#define LINUX_AT_FDCWD         (-100)
#define LINUX_O_RDONLY         0
#define LINUX_O_WRONLY         1
#define LINUX_O_CREAT          0100
#define LINUX_O_TRUNC          01000
#define LINUX_O_APPEND         02000
#define LINUX_SEEK_SET         0
#define LINUX_SEEK_END         2
#define LINUX_PROT_NONE        0
#define LINUX_PROT_READ        1
#define LINUX_PROT_WRITE       2
#define LINUX_MAP_PRIVATE      2
#define LINUX_MAP_ANONYMOUS    0x20
#define LINUX_MAP_FAILED       (-1)

static inline long linux_syscall6(long number, long a0, long a1, long a2,
	long a3, long a4, long a5)
{
	register long r0 __asm__("a0") = a0;
	register long r1 __asm__("a1") = a1;
	register long r2 __asm__("a2") = a2;
	register long r3 __asm__("a3") = a3;
	register long r4 __asm__("a4") = a4;
	register long r5 __asm__("a5") = a5;
	register long r7 __asm__("a7") = number;
	__asm__ volatile("ecall"
		: "+r"(r0)
		: "r"(r1), "r"(r2), "r"(r3), "r"(r4), "r"(r5), "r"(r7)
		: "memory");
	return r0;
}

static inline long linux_write(long fd, const void *buffer, long length)
{
	return linux_syscall6(LINUX_SYS_WRITE, fd, (long)(uintptr_t)buffer, length, 0, 0, 0);
}
static inline long linux_read(long fd, void *buffer, long length)
{
	return linux_syscall6(LINUX_SYS_READ, fd, (long)(uintptr_t)buffer, length, 0, 0, 0);
}
static inline long linux_openat(const char *path, long flags)
{
	return linux_syscall6(LINUX_SYS_OPENAT, LINUX_AT_FDCWD, (long)(uintptr_t)path, flags, 0, 0, 0);
}
static inline long linux_close(long fd)
{
	return linux_syscall6(LINUX_SYS_CLOSE, fd, 0, 0, 0, 0, 0);
}
static inline long linux_lseek(long fd, long offset, long origin)
{
	return linux_syscall6(LINUX_SYS_LSEEK, fd, offset, origin, 0, 0, 0);
}
static inline long linux_brk(void *address)
{
	return linux_syscall6(LINUX_SYS_BRK, (long)(uintptr_t)address, 0, 0, 0, 0, 0);
}
static inline long linux_mmap(void *address, long length, long protection, long flags)
{
	return linux_syscall6(LINUX_SYS_MMAP, (long)(uintptr_t)address, length,
		protection, flags, (long)-1, 0);
}
static inline long linux_munmap(void *address, long length)
{
	return linux_syscall6(LINUX_SYS_MUNMAP, (long)(uintptr_t)address, length, 0, 0, 0, 0);
}
static inline long linux_mprotect(void *address, long length, long protection)
{
	return linux_syscall6(LINUX_SYS_MPROTECT, (long)(uintptr_t)address, length,
		protection, 0, 0, 0);
}
static inline long linux_getpid(void)
{
	return linux_syscall6(LINUX_SYS_GETPID, 0, 0, 0, 0, 0, 0);
}
static inline long linux_uname(void *buffer)
{
	return linux_syscall6(LINUX_SYS_UNAME, (long)(uintptr_t)buffer, 0, 0, 0, 0, 0);
}
static inline __attribute__((noreturn)) void linux_exit(int code)
{
	linux_syscall6(LINUX_SYS_EXIT_GROUP, code, 0, 0, 0, 0, 0);
	for (;;) { }
}

#endif /* SPICEOS_SAMPLE_LINUX_SYSCALLS_H */
