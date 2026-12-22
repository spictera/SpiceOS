/* Host tests for the hybrid legacy service-call dispatcher (exec/dos/utility). */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "exec/legacy_compat.h"
#include "libraries/legacy_dispatch.h"

typedef struct Arena {
	uint8_t *base;
	uint32_t size;
	int allocations;
	int frozen;
} Arena;

static void *ArenaMap(void *owner, uint32_t address, uint32_t size, int write)
{
	Arena *a = (Arena *)owner;
	if (address < LEGACY_BASE_ADDRESS || address >= LEGACY_BASE_ADDRESS + a->size)
		return NULL;
	uint32_t offset = address - LEGACY_BASE_ADDRESS;
	if (size > a->size - offset)
		return NULL;
	(void)write;
	return a->base + offset;
}

static uint32_t AllocStub(void *owner, uint32_t bytes, uint32_t flags)
{
	Arena *a = (Arena *)owner;
	a->allocations++;
	if (bytes == 0 || (flags & 1u)) return 0;
	return 0x1000u + a->allocations;
}
static int FreeStub(void *owner, uint32_t handle, uint32_t bytes)
{
	Arena *a = (Arena *)owner;
	(void)bytes;
	return handle >= 0x1001u && a->allocations > 0 ? 1 : 0;
}
static int OpenLibStub(void *owner, const char *name, uint32_t version)
{
	(void)owner; (void)version;
	return strcmp(name, "dos.library") == 0 ? 7 : 0;
}
static int CloseLibStub(void *owner, uint32_t handle) { (void)owner; return handle == 7; }
static int PutMsgStub(void *owner, uint32_t port, uint32_t message)
{
	(void)owner; (void)message; return port == 3 ? 1 : 0;
}
static uint32_t GetMsgStub(void *owner, uint32_t port) { (void)owner; return port == 3 ? 0x20 : 0; }
static int ReplyMsgStub(void *owner, uint32_t message) { (void)owner; return message == 0x20; }
static uint32_t CreatePortStub(void *owner) { (void)owner; return 3; }
static int DeletePortStub(void *owner, uint32_t port) { (void)owner; return port == 3; }
static uint32_t WaitPortStub(void *owner, uint32_t port) { (void)owner; return port == 3 ? 3 : 0; }

static int OpenStub(void *owner, const char *path, uint32_t mode)
{
	(void)owner;
	return (strcmp(path, "SYS:test.txt") == 0 && mode == 1) ? 5 : -1;
}
static int64_t ReadStub(void *owner, int handle, void *buffer, uint64_t length)
{
	(void)owner;
	if (handle != 5 || length < 4) return -1;
	memcpy(buffer, "hi!\n", 4);
	return 4;
}
static int64_t WriteStub(void *owner, int handle, const void *buffer, uint64_t length)
{
	(void)owner; (void)buffer; return handle == 6 ? (int64_t)length : -1;
}
static int64_t SeekStub(void *owner, int handle, int64_t offset, int origin)
{
	(void)owner; return handle == 5 ? offset + origin : -1;
}
static int CloseStub(void *owner, int handle) { (void)owner; return handle == 5 ? 0 : -1; }
static int DeleteStub(void *owner, const char *path) { (void)owner; return strcmp(path, "/gone") == 0 ? 0 : -1; }
static int DirStub(void *owner, const char *path) { (void)owner; return strlen(path) ? 0 : -1; }
static int CwdStub(void *owner, char *buffer, size_t capacity) { (void)owner; (void)buffer; (void)capacity; return 0; }
static int ExitStub(void *owner, int code) { *((int *)owner) = code; return 0; }

static LegacyHostServices_t Services(Arena *arena, int *exit_code)
{
	LegacyHostServices_t s = { 0 };
	s.alloc = AllocStub; s.free = FreeStub;
	s.open_library = OpenLibStub; s.close_library = CloseLibStub;
	s.put_msg = PutMsgStub; s.get_msg = GetMsgStub; s.reply_msg = ReplyMsgStub;
	s.create_port = CreatePortStub; s.delete_port = DeletePortStub; s.wait_port = WaitPortStub;
	s.open_file = OpenStub; s.read_file = ReadStub; s.write_file = WriteStub;
	s.seek_file = SeekStub; s.close_file = CloseStub; s.delete_file = DeleteStub;
	s.create_dir = DirStub; s.change_dir = DirStub; s.get_current_dir = CwdStub;
	s.exit = ExitStub; s.owner = arena;
	(void)exit_code;
	return s;
}

static void PutString(uint8_t *mem, uint32_t guest_address, const char *text)
{
	uint32_t offset = guest_address - LEGACY_BASE_ADDRESS;
	memcpy(mem + offset, text, strlen(text) + 1);
}

int main(void)
{
	static _Alignas(16) uint8_t memory[8192];
	memset(memory, 0, sizeof(memory));
	Arena arena = { memory, sizeof(memory), 0, 0 };
	LegacyGuestMemory_t guest = { ArenaMap, &arena };
	int exit_code = -1;
	LegacyHostServices_t services = Services(&arena, &exit_code);
	uint32_t regs[32];

	/* exec AllocVec(bytes, flags) -> integer handle */
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_ALLOCVEC;
	regs[10] = 64; regs[11] = 0;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 0x1001u && arena.allocations == 1);

	/* exec FreeVec(handle) */
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_FREEVEC; regs[10] = 0x1001u;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 1);

	/* exec OpenLibrary("dos.library", 1) -> handle, CloseLibrary(handle) */
	PutString(memory, LEGACY_BASE_ADDRESS + 0x100, "dos.library");
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_OPENLIBRARY;
	regs[10] = LEGACY_BASE_ADDRESS + 0x100; regs[11] = 1;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 7);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_CLOSELIBRARY; regs[10] = 7;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 1);

	/* message ports: CreateMsgPort/PutMsg/GetMsg/ReplyMsg/WaitPort */
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_CREATEPORT;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 3);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_PUTMSG; regs[10] = 3; regs[11] = 0x20;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 1);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_GETMSG; regs[10] = 3;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 0x20);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_REPLYMSG; regs[10] = 0x20;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 1);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_EXEC; regs[16] = LEGACY_EXEC_DELETEPORT; regs[10] = 3;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 1);

	/* dos Open("SYS:test.txt", MODE_READ) -> 5; Read -> 4 bytes "hi!\n" */
	PutString(memory, LEGACY_BASE_ADDRESS + 0x200, "SYS:test.txt");
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_DOS; regs[16] = LEGACY_DOS_OPEN;
	regs[10] = LEGACY_BASE_ADDRESS + 0x200; regs[11] = 1;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 5);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_DOS; regs[16] = LEGACY_DOS_READ;
	regs[10] = 5; regs[11] = LEGACY_BASE_ADDRESS + 0x300; regs[12] = 4;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == 4);
	assert(memcmp(memory + 0x300, "hi!\n", 4) == 0);

	/* dos Seek/Write/Close with a valid handle */
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_DOS; regs[16] = LEGACY_DOS_LSEEK;
	regs[10] = 5; regs[11] = 8; regs[12] = 1;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 9);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_DOS; regs[16] = LEGACY_DOS_WRITE;
	regs[10] = 6; regs[11] = LEGACY_BASE_ADDRESS + 0x300; regs[12] = 4;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 4);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_DOS; regs[16] = LEGACY_DOS_CLOSE; regs[10] = 5;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 0);

	/* A guest pointer outside the arena is refused, never dereferenced. */
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_DOS; regs[16] = LEGACY_DOS_OPEN;
	regs[10] = 0x40000000u; regs[11] = 1;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == (uint32_t)LEGACY_E_INVALID);

	/* A string running past the end of the arena is refused. */
	memcpy(memory + sizeof(memory) - 4, "abcdef", 4);
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_DOS; regs[16] = LEGACY_DOS_DELETEFILE;
	regs[10] = LEGACY_BASE_ADDRESS + sizeof(memory) - 4;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == (uint32_t)LEGACY_E_INVALID);

	/* utility tolower/toupper and compat query. */
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_UTILITY; regs[16] = LEGACY_UTIL_TOUPPER; regs[10] = 'q';
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 'Q');
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_UTILITY; regs[16] = LEGACY_UTIL_TOLOWER; regs[10] = 'Q';
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0 && regs[10] == 'q');
	memset(regs, 0, sizeof(regs));
	regs[31] = LEGACY_LIB_LEGACY; regs[16] = LEGACY_COMPAT_QUERY;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == 0);
	assert(regs[10] == LEGACY_COMPAT_ABI_VERSION);

	/* unknown family reports not implemented */
	memset(regs, 0, sizeof(regs));
	regs[31] = 99; regs[16] = 1;
	assert(LegacyDispatchSyscall(regs, &guest, &services) == -1);
	assert(regs[10] == (uint32_t)LEGACY_E_NOTIMPL);

	puts("PASS: legacy exec/dos/utility service dispatch, bounds refusal and compat query");
	return 0;
}
