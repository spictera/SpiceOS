/* Host tests for the RV32 Linux user-ABI syscall dispatcher. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "exec/legacy_compat.h"
#include "legacy/dispatch.h"
#include "legacy/linux_syscall.h"

typedef struct Arena {
	uint8_t memory[8192];
	char text[64];
	int written;
	int exit_code;
	int opened;
	char opened_path[64];
} Arena;

static void *ArenaMap(void *owner, uint32_t address, uint32_t size, int write)
{
	Arena *a = (Arena *)owner;
	(void)write;
	if (address < LEGACY_BASE_ADDRESS || address >= LEGACY_BASE_ADDRESS + sizeof(a->memory))
		return NULL;
	uint32_t offset = address - LEGACY_BASE_ADDRESS;
	if (size > sizeof(a->memory) - offset)
		return NULL;
	return a->memory + offset;
}

static int OpenStub(void *owner, const char *path, uint32_t mode)
{
	Arena *a = (Arena *)owner;
	a->opened++;
	strncpy(a->opened_path, path, sizeof(a->opened_path) - 1);
	(void)mode;
	return strcmp(path, "/hello") == 0 ? 5 : -2;
}
static int64_t ReadStub(void *owner, int handle, void *buffer, uint64_t length)
{
	(void)owner;
	if (handle != 5) return -1;
	uint64_t n = length < 5 ? length : 5;
	memcpy(buffer, "abcde", (size_t)n);
	return (int64_t)n;
}
static int64_t WriteStub(void *owner, int handle, const void *buffer, uint64_t length)
{
	Arena *a = (Arena *)owner;
	if (handle != 6) return -1;
	uint64_t n = length < (uint64_t)(sizeof(a->text) - 2 - a->written)
		? length : (uint64_t)(sizeof(a->text) - 2 - a->written);
	memcpy(a->text + a->written, buffer, (size_t)n);
	a->written += (int)n;
	a->text[a->written] = 0;
	return (int64_t)n;
}
static int64_t SeekStub(void *owner, int handle, int64_t offset, int origin)
{
	(void)owner; (void)origin;
	return handle == 5 ? offset : -1;
}
static int CloseStub(void *owner, int handle) { (void)owner; return handle == 5 ? 0 : -1; }
static int DeleteStub(void *owner, const char *path) { (void)owner; return strcmp(path, "/gone") == 0 ? 0 : -2; }
static int DirStub(void *owner, const char *path) { (void)owner; return strlen(path) ? 0 : -1; }
static int ExitStub(void *owner, int code) { ((Arena *)owner)->exit_code = code; return 0; }
static int OpenDirStub(void *owner, const char *path) { (void)owner; return strcmp(path, "/long") == 0 ? 42 : -2; }
static int ReadDirStub(void *owner, int handle, char *name, size_t capacity)
{
	static int emitted;
	(void)owner;
	if (handle != 42) return -7;
	if (emitted) { emitted = 0; return 0; }
	const char *long_name = "this-filename-is-intentionally-longer-than-64-bytes-to-test-getdents64-bounds";
	size_t len = strlen(long_name);
	if (len + 1 > capacity) return -1;
	memcpy(name, long_name, len + 1);
	emitted = 1;
	return 1;
}
static int StatStub(void *owner, const char *path, uint32_t *mode, uint64_t *size)
{
	(void)owner;
	if (strcmp(path, "/hello") != 0) return -2;
	if (mode) *mode = 0100644;
	if (size) *size = 123;
	return 0;
}
static int CwdStub(void *owner, char *buffer, size_t capacity)
{
	(void)owner;
	const char *cwd = "/work";
	size_t len = strlen(cwd) + 1;
	if (len > capacity) return -1;
	memcpy(buffer, cwd, len);
	return 0;
}
static int ChdirStub(void *owner, const char *path) { (void)owner; return strcmp(path, "/work") == 0 ? 0 : -2; }
static uint8_t last_access_perms;
static int AccessStub(void *owner, const char *path, uint8_t permissions)
{
	(void)owner;
	last_access_perms = permissions;
	return strcmp(path, "/hello") == 0 ? 0 : -2;
}
static char renamed_from[64], renamed_to[64];
static int RenameStub(void *owner, const char *old_path, const char *new_path)
{
	(void)owner;
	strncpy(renamed_from, old_path, sizeof(renamed_from) - 1);
	strncpy(renamed_to, new_path, sizeof(renamed_to) - 1);
	return 0;
}
static int Dup2Stub(void *owner, int old_fd, int new_fd) { (void)owner; (void)new_fd; return old_fd == 5 ? 9 : -9; }
static int64_t RandomStub(void *owner, void *buffer, uint64_t length)
{
	(void)owner;
	memset(buffer, 0xA5, (size_t)length);
	return (int64_t)length;
}
static int GetPidStub(void *owner) { (void)owner; return 7; }

/* Recording mmap stubs: prove the dispatcher passes addr/length/prot/flags
 * through (the kernel implements the SASOS capability region itself). */
typedef struct MmapStub {
	uint32_t address, length, protection, flags;
	int mmap_calls, munmap_calls, mprotect_calls;
	uint32_t munmap_address, munmap_length;
	uint32_t mprotect_protection;
} MmapStub;
static MmapStub mmap_log;
static int64_t MmapStubFn(void *owner, uint32_t address, uint32_t length,
	uint32_t protection, uint32_t flags)
{
	(void)owner;
	mmap_log.address = address; mmap_log.length = length;
	mmap_log.protection = protection; mmap_log.flags = flags;
	mmap_log.mmap_calls++;
	if (address == 0xBAD0) return -LINUX_ENOMEM;
	return (int64_t)(LEGACY_BASE_ADDRESS + 0x1000);
}
static int MunmapStub(void *owner, uint32_t address, uint32_t length)
{
	(void)owner; mmap_log.munmap_calls++;
	mmap_log.munmap_address = address; mmap_log.munmap_length = length;
	return address == LEGACY_BASE_ADDRESS + 0x1000 ? 0 : -LINUX_EINVAL;
}
static int MprotectStub(void *owner, uint32_t address, uint32_t length, uint32_t protection)
{
	(void)owner; (void)address; (void)length;
	mmap_log.mprotect_calls++; mmap_log.mprotect_protection = protection;
	return 0;
}

static LegacyHostServices_t MakeServices(Arena *arena)
{
	LegacyHostServices_t s = { 0 };
	s.open_file = OpenStub;
	s.read_file = ReadStub;
	s.write_file = WriteStub;
	s.seek_file = SeekStub;
	s.close_file = CloseStub;
	s.delete_file = DeleteStub;
	s.create_dir = DirStub;
	s.mmap = MmapStubFn;
	s.munmap = MunmapStub;
	s.mprotect = MprotectStub;
	s.open_dir = OpenDirStub;
	s.read_dir = ReadDirStub;
	s.stat_path = StatStub;
	s.change_dir = ChdirStub;
	s.get_current_dir = CwdStub;
	s.check_access = AccessStub;
	s.rename_path = RenameStub;
	s.dup2 = Dup2Stub;
	s.get_random = RandomStub;
	s.get_pid = GetPidStub;
	s.exit = ExitStub;
	s.owner = arena;
	return s;
}

static void PutString(uint8_t *mem, uint32_t guest_address, const char *text)
{
	memcpy(mem + (guest_address - LEGACY_BASE_ADDRESS), text, strlen(text) + 1);
}

int main(void)
{
	static _Alignas(16) uint8_t memory[8192];
	memset(memory, 0, sizeof(memory));
	Arena arena;
	memset(&arena, 0, sizeof(arena));
	memcpy(arena.memory, memory, sizeof(memory));
	LegacyGuestMemory_t guest = { ArenaMap, &arena };
	LegacyHostServices_t services = MakeServices(&arena);
	uint32_t regs[32];

	/* write(6, "hi", 2) uses the Linux a7 syscall number and a0..a2 args. */
	PutString(arena.memory, LEGACY_BASE_ADDRESS + 0x100, "hi");
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_WRITE; regs[10] = 6;
	regs[11] = LEGACY_BASE_ADDRESS + 0x100; regs[12] = 2;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 2 && strcmp(arena.text, "hi") == 0);
	/* Linux a7 must not have been overwritten by the dispatcher. */
	assert(regs[17] == LINUX_NR_WRITE);

	/* read(5, buf, 3) copies into the guest arena. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_READ; regs[10] = 5;
	regs[11] = LEGACY_BASE_ADDRESS + 0x200; regs[12] = 3;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 3);
	assert(memcmp(arena.memory + 0x200, "abc", 3) == 0);

	/* openat(AT_FDCWD, "/hello", O_RDONLY) -> handle 5; unknown file -> -ENOENT. */
	PutString(arena.memory, LEGACY_BASE_ADDRESS + 0x300, "/hello");
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_OPENAT; regs[10] = (uint32_t)LINUX_AT_FDCWD;
	regs[11] = LEGACY_BASE_ADDRESS + 0x300; regs[12] = LINUX_O_RDONLY;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 5 && arena.opened == 1);
	PutString(arena.memory, LEGACY_BASE_ADDRESS + 0x340, "/missing");
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_OPENAT; regs[10] = (uint32_t)LINUX_AT_FDCWD;
	regs[11] = LEGACY_BASE_ADDRESS + 0x340; regs[12] = LINUX_O_RDONLY;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == (uint32_t)(-LINUX_ENOENT));

	/* A bad file descriptor reports -EBADF. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_CLOSE; regs[10] = 99;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == (uint32_t)(-LINUX_EBADF));

	/* A syscall that is not implemented reports -ENOSYS and returns -1. */
	memset(regs, 0, sizeof(regs));
	regs[17] = 9999;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == -1);
	assert(regs[10] == (uint32_t)(-LINUX_ENOSYS));

	/* A guest pointer outside the arena is -EFAULT, never dereferenced. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_UNLINKAT; regs[10] = (uint32_t)LINUX_AT_FDCWD;
	regs[11] = 0x40000000u;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == (uint32_t)(-LINUX_EFAULT));

	/* uname() fills a guest utsname buffer. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_UNAME; regs[10] = LEGACY_BASE_ADDRESS + 0x400;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 0);
	assert(!memcmp(arena.memory + 0x400, "Linux", 5));

	/* exit_group(7) invokes the host exit callback. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_EXIT_GROUP; regs[10] = 7;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(arena.exit_code == 7);

	/* getpid/getuid return positive ids; gettimeofday zeroes the guest buffer. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_GETPID;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 7);
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_GETUID;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 1000);
	memset(arena.memory + 0x500, 0xFF, 16);
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_GETTIMEOFDAY; regs[11] = LEGACY_BASE_ADDRESS + 0x500;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 0);
	assert(arena.memory[0x500] == 0 && arena.memory[0x507] == 0);
	memset(arena.memory + 0x500, 0xEE, 16);
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_CLOCK_GETTIME64; regs[11] = LEGACY_BASE_ADDRESS + 0x500;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 0);
	for (unsigned i = 0; i < 16; i++) assert(arena.memory[0x500 + i] == 0);

	/* mmap(0, 8192, READ|WRITE, PRIVATE|ANON) passes the request to the
	 * platform and returns its chosen address. */
	memset(&mmap_log, 0, sizeof(mmap_log));
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_MMAP; regs[10] = 0; regs[11] = 8192;
	regs[12] = LINUX_PROT_READ | LINUX_PROT_WRITE;
	regs[13] = LINUX_MAP_PRIVATE | LINUX_MAP_ANONYMOUS;
	regs[14] = (uint32_t)-1; regs[15] = 0;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == LEGACY_BASE_ADDRESS + 0x1000);
	assert(mmap_log.mmap_calls == 1 && mmap_log.length == 8192);
	assert(mmap_log.protection == (LINUX_PROT_READ | LINUX_PROT_WRITE));

	/* A non-page-aligned length is rejected, a file-backed map is ENOSYS. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_MMAP; regs[10] = 0; regs[11] = 100;
	regs[12] = LINUX_PROT_READ; regs[13] = LINUX_MAP_PRIVATE | LINUX_MAP_ANONYMOUS;
	regs[14] = (uint32_t)-1;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == (uint32_t)(-LINUX_EINVAL));
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_MMAP; regs[10] = 0; regs[11] = 4096;
	regs[12] = LINUX_PROT_READ; regs[13] = LINUX_MAP_PRIVATE; regs[14] = 3;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == (uint32_t)(-LINUX_ENOSYS));

	/* munmap() and mprotect() forward the address/length/protection. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_MUNMAP; regs[10] = LEGACY_BASE_ADDRESS + 0x1000; regs[11] = 8192;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 0 && mmap_log.munmap_calls == 1 && mmap_log.munmap_length == 8192);
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_MPROTECT; regs[10] = LEGACY_BASE_ADDRESS + 0x1000;
	regs[11] = 8192; regs[12] = LINUX_PROT_READ;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 0 && mmap_log.mprotect_calls == 1 &&
		mmap_log.mprotect_protection == LINUX_PROT_READ);

	puts("PASS: RV32 Linux syscall dispatch, a7 number intact, -errno, mmap/munmap/mprotect and bounds refusal");

	/* getcwd / chdir */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_GETCWD; regs[10] = LEGACY_BASE_ADDRESS + 0x600; regs[11] = 32;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 6);
	assert(strcmp((char *)(arena.memory + 0x600), "/work") == 0);
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_GETCWD; regs[10] = LEGACY_BASE_ADDRESS + 0x600; regs[11] = 2;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == (uint32_t)(-LINUX_ERANGE));
	PutString(arena.memory, LEGACY_BASE_ADDRESS + 0x640, "/work");
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_CHDIR; regs[10] = LEGACY_BASE_ADDRESS + 0x640;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 0);

	/* faccessat / readlinkat / renameat / renameat2 */
	PutString(arena.memory, LEGACY_BASE_ADDRESS + 0x680, "/hello");
	PutString(arena.memory, LEGACY_BASE_ADDRESS + 0x6a0, "/hello2");
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_FACCESSAT; regs[10] = (uint32_t)LINUX_AT_FDCWD;
	regs[11] = LEGACY_BASE_ADDRESS + 0x680; regs[12] = LINUX_R_OK | LINUX_W_OK | LINUX_X_OK;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 0);
	assert(last_access_perms == (0x01u | 0x04u | 0x10u));
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_READLINKAT; regs[10] = (uint32_t)LINUX_AT_FDCWD;
	regs[11] = LEGACY_BASE_ADDRESS + 0x680;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == (uint32_t)(-LINUX_EINVAL));
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_RENAMEAT; regs[10] = (uint32_t)LINUX_AT_FDCWD;
	regs[11] = LEGACY_BASE_ADDRESS + 0x680; regs[12] = (uint32_t)LINUX_AT_FDCWD;
	regs[13] = LEGACY_BASE_ADDRESS + 0x6a0;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 0);
	assert(strcmp(renamed_from, "/hello") == 0 && strcmp(renamed_to, "/hello2") == 0);

	/* fcntl64 / getrandom */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_FCNTL64; regs[10] = 5; regs[11] = LINUX_F_GETFL;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 0);
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_FCNTL64; regs[10] = 5; regs[11] = LINUX_F_DUPFD_CLOEXEC;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 9);
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_GETRANDOM; regs[10] = LEGACY_BASE_ADDRESS + 0x700; regs[11] = 32;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 32);
	assert(arena.memory[0x700] == 0xA5 && arena.memory[0x71f] == 0xA5);

	/* getdents64 handles filenames > 64 bytes without stack overflow and sets d_ino != 0. */
	memset(regs, 0, sizeof(regs));
	regs[17] = LINUX_NR_GETDENTS64; regs[10] = 42;
	regs[11] = LEGACY_BASE_ADDRESS + 0x800; regs[12] = 512;
	assert(LinuxDispatchSyscall(regs, &guest, &services) == 0 && (int32_t)regs[10] > 64);
	assert(arena.memory[0x800] == 1); /* nonzero d_ino */
	assert(strstr((char *)(arena.memory + 0x800 + 19), "longer-than-64-bytes") != NULL);
	puts("PASS: getcwd/chdir/faccessat/renameat/readlinkat/fcntl64/getrandom/clock_gettime64 and long getdents64");
	return 0;
}
