#include "../libraries/legacy_library.h"
#include "dispatch.h"
#include "linux_syscall.h"
#include "legacy_elf.h"
#include "legacy_isa.h"
#include "stack.h"
#include "libraries/dos_library.h"
#include "devices/virtio.entropy/entropy.h"
#include <proto/exec.h>
#include <exec/execbase.h>
#include <exec/memory.h>
#include <stddef.h>
#include <string.h>

/* Hybrid legacy RISC-V compartment runtime.
 *
 * A legacy process is an ELF32 RISC-V image executed by the small RV32IM
 * interpreter in legacy/legacy_isa.c. The guest's entire address space is one
 * bounded CHERI capability (the "arena"); every guest load/store and service
 * pointer is translated into a capability derived from that arena and checked
 * against its bounds before use. The guest therefore holds no capability it
 * could forge or widen, and cannot reach any host object except through the
 * typed service calls in legacy_dispatch.c.
 *
 * One host task runs each compartment. The task loop executes a bounded batch
 * of guest instructions, then yields to the scheduler so other SpiceOS tasks
 * keep running; this keeps the legacy program preemptible without any change
 * to the scheduler.
 */

#define LEGACY_MAX_COMPARTMENTS 8u
#define LEGACY_TASK_STACK_SIZE  (64u * 1024u)
#define LEGACY_BATCH            (8u * 1024u)  /* instructions between yields */

/* The guest address space between the loaded image and the stack is split:
 * the heap (brk / Amiga AllocVec) grows up to LEGACY_HEAP_LIMIT; the Linux
 * mmap allocator grows up from LEGACY_MMAP_BASE toward the stack. Both are
 * defined in exec/legacy_compat.h so the host test runner uses the same split. */

#define LEGACY_GUEST_STACK_BASE (LEGACY_STACK_TOP - LEGACY_STACK_SIZE)
#define LEGACY_MAX_PORTS        16u
#define LEGACY_MAX_FILES        16u
#define LEGACY_MAX_LIBS         16u
#define LEGACY_MAX_MAPPINGS     32u
#define LEGACY_HOST_HANDLE_BASE 0x100u
#define HOST_DIR_BASE           0x1000
#define LEGACY_PIPE_CAPACITY    (4u * 1024u)
#define LEGACY_PIPE_BASE        0x800u

/* A pipe is a fixed-size host buffer, *not* shared guest memory: the guest
 * only ever sees two handles and copies data in/out through read/write. Two
 * fds (read end, write end) reference one Pipe_t. */
typedef struct LegacyPipe {
	uint8_t  buffer[LEGACY_PIPE_CAPACITY];
	uint32_t head, tail, used;
	uint32_t readers, writers;
	uint8_t  used_slot;
} LegacyPipe_t;

static LegacyPipe_t legacy_pipes[8];
static uint32_t legacy_pipe_count;

/* One Linux mmap region. In a SpiceOS (SASOS) there is no page table to
 * reprogram: the region's bounds are a capability derived from the arena, and
 * the compartment's map callback refuses arena access inside a mapped region
 * unless the access matches that region's capability bounds and permission.
 * That capability (the guest's "MMU") is what carries the protection. */

typedef struct LegacyMapping {
	uint32_t address;      /* guest address of the region */
	uint32_t length;       /* bytes, page-aligned */
	uint32_t protection;   /* LINUX_PROT_* */
	uint8_t  active;
} LegacyMapping_t;

/* Guest syscall register convention (implemented by legacy_stub.S):
 *   t6 (x31) = family (LEGACY_LIB_*)
 *   a6 (x16) = function number
 *   a0..a5   = arguments
 *   a0       = result
 * The interpreter overwrites a7 on ecall to flag a legacy service call, so
 * the family travels in t6 and is copied into a7 just before dispatch. */

typedef struct LegacyHostState {
	LegacyCompartment_t *compartment;
	MessagePort_t *ports[LEGACY_MAX_PORTS];
	uint32_t port_count;
	DOSFile_t *files[LEGACY_MAX_FILES];
	uint32_t file_count;
	DOSDirectory_t *directories[LEGACY_MAX_FILES];
	uint32_t directory_count;
	LegacyPipe_t *pipes[LEGACY_MAX_FILES];
	uint32_t pipe_fds[LEGACY_MAX_FILES];
	uint32_t pipe_fd_count;
	DOSLibrary_t *dos;
	uint32_t library_count;
	uint32_t heap_cursor; /* offset from LEGACY_BASE_ADDRESS */
	uint32_t map_cursor;  /* next free guest address for mmap */
	int pid;
	int parent_pid;
} LegacyHostState_t;

struct LegacyCompartment {
	Task_t task;
	_Alignas(64) uint8_t task_stack[LEGACY_TASK_STACK_SIZE];
	LegacyCpu_t cpu;
	void *arena;              /* bounded capability for [0, arena_size) */
	void *allocation;         /* exact AllocVec result to pass to FreeVec */
	uint32_t arena_size;
	uint32_t entry;
	uint32_t image_low;
	uint32_t image_high;
	int64_t exit_code;
	uint32_t flags;
	uint32_t personality;     /* LEGACY_PERSONALITY_AMIGA or _LINUX */
	int32_t state;            /* 0=free, 1=loading, 2=running, 3=finished */
	uint32_t stop;
	int pid;                  /* Linux pid (compartment index + 1) */
	struct LegacyCompartment *parent_compartment;
	LegacyMapping_t mappings[LEGACY_MAX_MAPPINGS];
	volatile uint32_t lock;
	char name[64];
};

static LegacyCompartment_t compartments[LEGACY_MAX_COMPARTMENTS];
static volatile uint32_t legacy_lock;
static int legacy_initialised = 1;

static void LockLegacy(void)
{
	while (__atomic_exchange_n(&legacy_lock, 1u, __ATOMIC_ACQUIRE))
		WaitWord(&legacy_lock, 1u);
}
static void LegacyGuestTask(void);
static int LegacyLoadImage(LegacyCompartment_t *compartment, const char *path,
	uint32_t requested_personality, uint32_t argc, const char *const *argv, int *status);
static LegacyPipe_t *HostPipeFor(LegacyHostState_t *state, int handle, int *is_write);
static void UnlockLegacy(void)
{
	__atomic_store_n(&legacy_lock, 0u, __ATOMIC_RELEASE);
	WakeWord(&legacy_lock, 1u);
}

static LegacyCompartment_t *LegacyCompartmentForTask(const Task_t *task)
{
	for (unsigned i = 0; i < LEGACY_MAX_COMPARTMENTS; i++)
		if (&compartments[i].task == task)
			return &compartments[i];
	return 0;
}

/* --- guest memory translation ------------------------------------------- */

/* Find the active mapping that contains [address, address+size). Returns NULL
 * if the range is not wholly inside one mapping. */
static const LegacyMapping_t *LegacyFindMapping(const LegacyCompartment_t *compartment, uint32_t address, uint32_t size, uint32_t *offset_out)
{
	for (unsigned i = 0; i < LEGACY_MAX_MAPPINGS; i++)
	{
		const LegacyMapping_t *mapping = &compartment->mappings[i];
		if (!mapping->active)
			continue;
		if (address < mapping->address || address - mapping->address >= mapping->length)
			continue;
		uint32_t offset = address - mapping->address;
		if (size > mapping->length - offset)
			return NULL; /* Access would run past the mapping's bounds. */
		if (offset_out) *offset_out = offset;
		return mapping;
	}
	return NULL;
}

/* Is the range inside any active mapping at all (even partially)? */
static int LegacyTouchesMapping(const LegacyCompartment_t *compartment, uint32_t address, uint32_t size)
{
	for (unsigned i = 0; i < LEGACY_MAX_MAPPINGS; i++)
	{
		const LegacyMapping_t *mapping = &compartment->mappings[i];
		if (!mapping->active)
			continue;
		uint32_t end = address + size;
		uint32_t map_end = mapping->address + mapping->length;
		if (address < map_end && end > mapping->address)
			return 1;
	}
	return 0;
}

/* Map [address, address+size) inside the arena to a bounded host capability
 * with only the requested access permission. Returns NULL outside the arena,
 * which the caller treats as a guest fault.
 *
 * A mapped region (Linux mmap) is protected by its own capability bounds and
 * permission: an access inside a mapping must stay within it and obey its
 * PROT_READ/PROT_WRITE encoding, and the arena's own capability does not reach
 * inside a mapping. That per-region capability is the SASOS stand-in for an
 * MMU mapping. */

static void *LegacyArenaMap(void *owner, uint32_t address, uint32_t size, int write)
{
	LegacyCompartment_t *compartment = (LegacyCompartment_t *)owner;
	if (!compartment || !compartment->arena || !size)
		return NULL;
	if (address < LEGACY_BASE_ADDRESS || address >= LEGACY_BASE_ADDRESS + compartment->arena_size)
		return NULL;
	uint32_t offset = address - LEGACY_BASE_ADDRESS;
	if (size > compartment->arena_size - offset)
		return NULL;

	uint32_t mapping_offset = 0;
	const LegacyMapping_t *mapping = LegacyFindMapping(compartment, address, size, &mapping_offset);
	if (!mapping)
	{
		/* An access that runs into a mapped region (but is not wholly inside
		 * one, or straddles two) is refused: the mapping's bounds are absolute. */
		if (LegacyTouchesMapping(compartment, address, size))
			return NULL;
	}
	else
	{
		/* Enforce the region's PROT_WRITE: a read-only mapping cannot be stored. */
		if (write && !(mapping->protection & LINUX_PROT_WRITE))
			return NULL;
		/* Enforce the region's PROT_READ: a PROT_NONE mapping is inaccessible. */
		if (!write && !(mapping->protection & LINUX_PROT_READ))
			return NULL;
	}

	uint64_t host_address = __builtin_cheri_base_get(compartment->arena) + offset;
	void *cap = __builtin_cheri_address_set(compartment->arena, host_address);
#if defined(__CHERI_PURE_CAPABILITY__)
	cap = __builtin_cheri_bounds_set_exact(cap, size);
	if (!__builtin_cheri_tag_get(cap))
		return NULL;
	cap = __builtin_cheri_perms_and(cap, write
		? (__CHERI_CAP_PERMISSION_PERMIT_LOAD__ | __CHERI_CAP_PERMISSION_PERMIT_STORE__)
		: __CHERI_CAP_PERMISSION_PERMIT_LOAD__);
#else
	(void)write;
#endif
	return cap;
}

/* --- host services bound to the guest ---------------------------------- */

static uint32_t HostAlloc(void *owner, uint32_t bytes, uint32_t flags)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	LegacyCompartment_t *compartment = state->compartment;
	uint32_t cursor = (state->heap_cursor + 15u) & ~15u;
	uint64_t total = (uint64_t)bytes + 16u;
	if (total > LEGACY_HEAP_LIMIT || cursor > LEGACY_HEAP_LIMIT - total)
		return 0;
	uint8_t *header = (uint8_t *)__builtin_cheri_address_set(compartment->arena,
		__builtin_cheri_base_get(compartment->arena) + cursor);
	state->heap_cursor = cursor + (uint32_t)total;
	header[8]  = (uint8_t)bytes;
	header[9]  = (uint8_t)(bytes >> 8);
	header[10] = (uint8_t)(bytes >> 16);
	header[11] = (uint8_t)(bytes >> 24);
	if (flags & MEMF_CLEAR)
		memset(header + 16, 0, bytes);
	return (uint32_t)(LEGACY_BASE_ADDRESS + cursor + 16u);
}

static int HostFree(void *owner, uint32_t handle, uint32_t bytes)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	LegacyCompartment_t *compartment = state->compartment;
	(void)bytes;
	if (handle < LEGACY_BASE_ADDRESS)
		return 0;
	uint32_t offset = handle - LEGACY_BASE_ADDRESS;
	if (offset < 16u || offset > compartment->arena_size)
		return 0;
	return offset < state->heap_cursor;
}

static int HostOpenLibrary(void *owner, const char *name, uint32_t version)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	if (state->library_count >= LEGACY_MAX_LIBS || !name)
		return 0;
	if (strcmp(name, "exec.library") && strcmp(name, "dos.library") &&
		strcmp(name, "utility.library") && strcmp(name, "intuition.library"))
		return 0;
	if (version > 50u)
		return 0;
	state->library_count++;
	return (int)(LEGACY_HOST_HANDLE_BASE + state->library_count);
}

static int HostCloseLibrary(void *owner, uint32_t handle)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	return handle >= LEGACY_HOST_HANDLE_BASE + 1u &&
		handle <= LEGACY_HOST_HANDLE_BASE + state->library_count ? 1 : 0;
}

static uint32_t HostCreatePort(void *owner)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	if (state->port_count >= LEGACY_MAX_PORTS)
		return 0;
	MessagePort_t *port = CreateMsgPort();
	if (!port)
		return 0;
	state->ports[state->port_count++] = port;
	return LEGACY_HOST_HANDLE_BASE + state->port_count - 1u;
}

static int HostDeletePort(void *owner, uint32_t handle)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	if (handle < LEGACY_HOST_HANDLE_BASE || handle >= LEGACY_HOST_HANDLE_BASE + state->port_count)
		return 0;
	uint32_t index = handle - LEGACY_HOST_HANDLE_BASE;
	if (!state->ports[index])
		return 0;
	int result = DeleteMsgPort(state->ports[index]);
	if (result)
		state->ports[index] = 0;
	return result;
}

static int HostPutMsg(void *owner, uint32_t port, uint32_t message)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	if (port < LEGACY_HOST_HANDLE_BASE || port >= LEGACY_HOST_HANDLE_BASE + state->port_count)
		return 0;
	return state->ports[port - LEGACY_HOST_HANDLE_BASE] != 0 && message != 0;
}
static uint32_t HostGetMsg(void *owner, uint32_t port) { (void)owner; (void)port; return 0; }
static int HostReplyMsg(void *owner, uint32_t message) { (void)owner; return message != 0; }
static uint32_t HostWaitPort(void *owner, uint32_t port) { (void)owner; (void)port; return 0; }

/* --- dos.library-backed file services ---------------------------------- */

static DOSLibrary_t *LegacyDos(LegacyHostState_t *state)
{
	if (!state->dos)
		state->dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME, DOS_LIBRARY_VERSION);
	return state->dos;
}

static int HostOpenFile(void *owner, const char *path, uint32_t mode)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	if (!dos)
		return -1;
	uint32_t flags;
	switch (mode)
	{
		case 0: flags = DOS_OPEN_READ; break;
		case 1: flags = DOS_OPEN_WRITE; break;
		case 2: flags = DOS_OPEN_WRITE | DOS_OPEN_CREATE | DOS_OPEN_TRUNC; break;
		case 3: flags = DOS_OPEN_WRITE | DOS_OPEN_CREATE | DOS_OPEN_APPEND; break;
		default: return -1;
	}
	int slot = -1;
	for (uint32_t i = 0; i < state->file_count; i++)
		if (!state->files[i]) { slot = (int)i; break; }
	if (slot < 0 && state->file_count >= LEGACY_MAX_FILES)
		return -1;
	DOSFile_t *file;
	if (dos->library.version >= DOS_FLAGS_LIBRARY_VERSION)
	{
		int error = 0;
		file = dos->OpenFileFlags(path, flags, &error);
	}
	else
		file = dos->OpenFile(path,
			mode == 0 ? DOS_MODE_READ :
			(mode == 1 ? DOS_MODE_WRITE : DOS_MODE_APPEND));
	if (!file)
		return -1;
	if (slot < 0)
		slot = (int)state->file_count++;
	state->files[slot] = file;
	return slot;
}

static DOSFile_t *HostFile(LegacyHostState_t *state, int handle)
{
	if (handle < 0 || (uint32_t)handle >= state->file_count)
		return 0;
	return state->files[handle];
}

static int64_t HostReadFile(void *owner, int handle, void *buffer, uint64_t length)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	int is_write = 0;
	LegacyPipe_t *pipe = HostPipeFor(state, handle, &is_write);
	if (pipe)
	{
		if (is_write) return -1;
		uint8_t *out = (uint8_t *)buffer;
		uint64_t produced = 0;
		while (produced < length && pipe->used)
		{
			out[produced++] = pipe->buffer[pipe->head];
			pipe->head = (pipe->head + 1u) % LEGACY_PIPE_CAPACITY;
			pipe->used--;
		}
		return (int64_t)produced;
	}
	DOSLibrary_t *dos = LegacyDos(state);
	DOSFile_t *file = HostFile(state, handle);
	if (!dos || !file)
		return -1;
	return dos->ReadFile(file, buffer, length > LEGACY_IMAGE_LIMIT ? LEGACY_IMAGE_LIMIT : length);
}

static int64_t HostWriteFile(void *owner, int handle, const void *buffer, uint64_t length)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	int is_write = 0;
	LegacyPipe_t *pipe = HostPipeFor(state, handle, &is_write);
	if (pipe)
	{
		if (!is_write) return -1;
		const uint8_t *in = (const uint8_t *)buffer;
		uint64_t accepted = 0;
		while (accepted < length && pipe->used < LEGACY_PIPE_CAPACITY)
		{
			pipe->buffer[pipe->tail] = in[accepted++];
			pipe->tail = (pipe->tail + 1u) % LEGACY_PIPE_CAPACITY;
			pipe->used++;
		}
		return (int64_t)accepted;
	}
	DOSLibrary_t *dos = LegacyDos(state);
	DOSFile_t *file = HostFile(state, handle);
	if (!dos || !file)
		return -1;
	return dos->WriteFile(file, buffer, length > LEGACY_IMAGE_LIMIT ? LEGACY_IMAGE_LIMIT : length);
}

static int64_t HostSeekFile(void *owner, int handle, int64_t offset, int origin)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	DOSFile_t *file = HostFile(state, handle);
	if (!dos || !file)
		return -1;
	return dos->SeekFile(file, offset, origin);
}

static int HostCloseFile(void *owner, int handle)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	if (dos && handle >= HOST_DIR_BASE &&
		(uint32_t)(handle - HOST_DIR_BASE) < state->directory_count)
	{
		uint32_t index = (uint32_t)(handle - HOST_DIR_BASE);
		DOSDirectory_t *directory = state->directories[index];
		if (!directory)
			return -1;
		int result = dos->CloseDir(directory);
		state->directories[index] = 0;
		return result;
	}
	DOSFile_t *file = HostFile(state, handle);
	if (!dos || !file)
	{
		/* Closing a pipe end: drop the reference, free the pipe when unused. */
		int is_write = 0;
		LegacyPipe_t *pipe = HostPipeFor(state, handle, &is_write);
		if (pipe)
		{
			if (is_write) { if (pipe->writers) pipe->writers--; }
			else if (pipe->readers) pipe->readers--;
			if (pipe->readers == 0 && pipe->writers == 0) pipe->used_slot = 0;
			return 0;
		}
		return -1;
	}
	int result = dos->CloseFile(file);
	if (result == 0)
		state->files[handle] = 0;
	return result;
}

static int HostDeleteFile(void *owner, const char *path)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	return dos ? dos->DeleteFile(path) : -1;
}
static int HostCreateDir(void *owner, const char *path)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	return dos ? dos->CreateDir(path) : -1;
}
static int HostDeleteDir(void *owner, const char *path)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	return dos ? dos->DeleteDir(path) : -1;
}

/* Directory handles are indices into the state's directory table; the guest
 * receives HOST_DIR_BASE + index so they cannot collide with file handles. */

static int HostOpenDir(void *owner, const char *path)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	if (!dos)
		return -1;
	int slot = -1;
	for (uint32_t i = 0; i < state->directory_count; i++)
		if (!state->directories[i]) { slot = (int)i; break; }
	if (slot < 0 && state->directory_count >= LEGACY_MAX_FILES)
		return -1;
	DOSDirectory_t *directory = dos->OpenDir(path);
	if (!directory)
		return -1;
	if (slot < 0)
		slot = (int)state->directory_count++;
	state->directories[slot] = directory;
	return HOST_DIR_BASE + slot;
}

static int HostReadDir(void *owner, int handle, char *name, size_t capacity)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	if (!dos || handle < HOST_DIR_BASE ||
		(uint32_t)(handle - HOST_DIR_BASE) >= state->directory_count)
		return -1;
	DOSDirectory_t *directory = state->directories[handle - HOST_DIR_BASE];
	if (!directory)
		return 0;
	SpiceFSFileInfo_t entry;
	int result = dos->ReadDir(directory, &entry);
	if (result <= 0)
		return result; /* 0 = end of directory, negative = error */
	if (!capacity) return -1;
	size_t length = 0;
	while (entry.name[length] && length + 1 < capacity) length++;
	for (size_t i = 0; i < length; i++) name[i] = entry.name[i];
	name[length] = 0;
	return 1;
}

static int HostStatPath(void *owner, const char *path, uint32_t *mode, uint64_t *size)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	if (!dos || !dos->Inspect)
		return -1;
	SpiceFSMetadata_t metadata;
	uint64_t file_size = 0;
	bool is_directory = false;
	if (dos->Inspect(path, &metadata, &file_size, &is_directory) < 0)
		return -2; /* ENOENT */
	if (mode) *mode = (is_directory ? 0040000u : 0100000u) | 0600u;
	if (size) *size = file_size;
	return 0;
}

static int HostChangeDir(void *owner, const char *path)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	return dos ? dos->ChangeDir(path) : -1;
}
static int HostGetCurrentDir(void *owner, char *buffer, size_t capacity)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	return dos ? dos->GetCurrentDir(buffer, capacity) : -1;
}
_Static_assert(SPICE_FS_PERM_READ == 0x01 && SPICE_FS_PERM_UPDATE == 0x04 && SPICE_FS_PERM_EXECUTE == 0x10,
	"Linux faccessat permission mapping must match SpiceFS");

static int HostCheckAccess(void *owner, const char *path, uint8_t permissions)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	return dos && dos->library.version >= DOS_ACCESS_LIBRARY_VERSION ?
		dos->CheckAccess(path, permissions) : -1;
}

static int HostRenamePath(void *owner, const char *old_path, const char *new_path)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	DOSLibrary_t *dos = LegacyDos(state);
	if (!dos || dos->library.version < DOS_MOVE_LIBRARY_VERSION || !dos->MovePaths)
		return -1;
	SpiceFSMove_t move;
	size_t old_len = strlen(old_path);
	size_t new_len = strlen(new_path);
	if (old_len >= sizeof(move.source) || new_len >= sizeof(move.destination))
		return -1;
	memcpy(move.source, old_path, old_len + 1);
	memcpy(move.destination, new_path, new_len + 1);
	return dos->MovePaths(&move, 1);
}

static int64_t HostGetRandom(void *owner, void *buffer, uint64_t length)
{
	(void)owner;
	if (!buffer || length == 0)
		return 0;
	if (length > VIRTIO_RNG_MAX_READ)
		length = VIRTIO_RNG_MAX_READ;
	return VirtioRNGRead((uint8_t *)buffer, (size_t)length);
}

static int HostGetPid(void *owner)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	return state->compartment->pid;
}
static int HostExit(void *owner, int code)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	state->compartment->exit_code = code;
	state->compartment->stop      = 1;
	return 0;
}

/* Linux brk: the guest heap lives between the end of the image and the guest
 * stack. The break is stored as an offset from LEGACY_BASE_ADDRESS in
 * heap_cursor (shared with the Amiga bump allocator). */
static uint32_t HostHeapEnd(void *owner)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	return LEGACY_BASE_ADDRESS + state->heap_cursor;
}

static uint32_t HostHeapSet(void *owner, uint32_t address)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	uint32_t current = LEGACY_BASE_ADDRESS + state->heap_cursor;
	uint32_t minimum = (state->compartment->image_high - LEGACY_BASE_ADDRESS + 15u) & ~15u;
	uint32_t limit = LEGACY_HEAP_LIMIT - LEGACY_BASE_ADDRESS;
	if (address < LEGACY_BASE_ADDRESS)
		return current;
	uint32_t offset = address - LEGACY_BASE_ADDRESS;
	if (offset < minimum || offset > limit)
		return current; /* Failure: Linux brk returns the unchanged break. */
	state->heap_cursor = offset;
	return address;
}

/* --- Linux mmap/munmap/mprotect (SASOS capability regions) -------------- */

/* Round a length up to a 4 KiB page, as Linux mmap requires. */
static uint32_t LegacyPageRound(uint32_t length)
{
	return (length + 0xFFFu) & ~0xFFFu;
}

static LegacyMapping_t *LegacyAllocMapping(LegacyCompartment_t *compartment)
{
	for (unsigned i = 0; i < LEGACY_MAX_MAPPINGS; i++)
		if (!compartment->mappings[i].active)
			return &compartment->mappings[i];
	return 0;
}

static int64_t HostMmap(void *owner, uint32_t address, uint32_t length, uint32_t protection, uint32_t flags)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	LegacyCompartment_t *compartment = state->compartment;
	uint32_t rounded = LegacyPageRound(length);
	if (rounded == 0 || rounded > LEGACY_MMAP_LIMIT - LEGACY_MMAP_BASE)
		return -LINUX_ENOMEM;
	/* Choose an address: the caller's hint if it is page-aligned and free,
	 * otherwise the next free slot above the mmap cursor. Only anonymous
	 * mappings are supported (the dispatcher already checked the flags). */
	uint32_t chosen = 0;
	if ((flags & LINUX_MAP_FIXED) && address >= LEGACY_MMAP_BASE && address <= LEGACY_MMAP_LIMIT - rounded && (address & 0xFFFu) == 0)
	{
		int clash = 0;
		for (unsigned i = 0; i < LEGACY_MAX_MAPPINGS && !clash; i++)
		{
			const LegacyMapping_t *m = &compartment->mappings[i];
			if (!m->active) continue;
			if (address < m->address + m->length && address + rounded > m->address)
				clash = 1;
		}
		if (!clash)
			chosen = address;
	}
	if (!chosen)
	{
		uint32_t cursor = state->map_cursor ? state->map_cursor : LEGACY_MMAP_BASE;
		if (cursor < LEGACY_MMAP_BASE) cursor = LEGACY_MMAP_BASE;
		cursor = (cursor + 0xFFFu) & ~0xFFFu;
		if (cursor > LEGACY_MMAP_LIMIT - rounded)
			return -LINUX_ENOMEM;
		chosen = cursor;
		state->map_cursor = cursor + rounded;
	}
	LegacyMapping_t *mapping = LegacyAllocMapping(compartment);
	if (!mapping)
		return -LINUX_ENOMEM;
	mapping->address    = chosen;
	mapping->length     = rounded;
	mapping->protection = protection;
	mapping->active     = 1;
	/* Anonymous mappings are zero-filled. The arena is already zeroed at load
	 * time, but a region reused after munmap may hold old bytes: clear it. */
	uint8_t *base = (uint8_t *)__builtin_cheri_address_set(compartment->arena,
		__builtin_cheri_base_get(compartment->arena) + (chosen - LEGACY_BASE_ADDRESS));
	memset(base, 0, rounded);
	return (int64_t)chosen;
}

static int HostMunmap(void *owner, uint32_t address, uint32_t length)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	LegacyCompartment_t *compartment = state->compartment;
	uint32_t rounded = LegacyPageRound(length);
	int found = 0;
	for (unsigned i = 0; i < LEGACY_MAX_MAPPINGS; i++)
	{
		LegacyMapping_t *m = &compartment->mappings[i];
		if (!m->active) continue;
		/* Linux munmap unmaps the range; we require the range to match the
		 * whole mapping, since the SASOS has no partial-capability split. */
		if (address <= m->address && address + rounded >= m->address + m->length)
		{
			m->active = 0;
			found = 1;
		}
	}
	return found ? 0 : -LINUX_EINVAL;
}

static int HostMprotect(void *owner, uint32_t address, uint32_t length, uint32_t protection)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	LegacyCompartment_t *compartment = state->compartment;
	uint32_t rounded = LegacyPageRound(length);
	for (unsigned i = 0; i < LEGACY_MAX_MAPPINGS; i++)
	{
		LegacyMapping_t *m = &compartment->mappings[i];
		if (!m->active) continue;
		if (address <= m->address && address + rounded >= m->address + m->length)
		{
			m->protection = protection;
			return 0;
		}
	}
	return -LINUX_EINVAL;
}

/* --- Linux process services (pipe, dup2, fork, execve, wait4) ------------
 *
 * A SpiceOS compartment is one process: one bounded arena capability. fork()
 * therefore allocates a *new* compartment with a fresh arena and copies the
 * parent's arena into it, so parent and child share no writable memory. A
 * pipe is a host-side buffer (LegacyPipe_t) referenced only by handles; the
 * guest moves bytes through read/write, never through shared memory.
 */

static LegacyPipe_t *HostPipeAllocate(void)
{
	for (unsigned i = 0; i < 8; i++)
	{
		if (legacy_pipes[i].used_slot) continue;
		memset(&legacy_pipes[i], 0, sizeof(legacy_pipes[i]));
		legacy_pipes[i].used_slot = 1;
		legacy_pipes[i].readers = 1;
		legacy_pipes[i].writers = 1;
		legacy_pipe_count++;
		return &legacy_pipes[i];
	}
	return 0;
}

static uint32_t PipeHandleIndex(const LegacyPipe_t *pipe)
{
	return (uint32_t)(pipe - legacy_pipes);
}

static int64_t HostPipe(void *owner, int fds[2])
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	if (state->pipe_fd_count + 2 > LEGACY_MAX_FILES)
		return -LINUX_EMFILE;
	LegacyPipe_t *pipe = HostPipeAllocate();
	if (!pipe)
		return -LINUX_EMFILE;
	uint32_t base = LEGACY_PIPE_BASE + state->pipe_fd_count;
	state->pipes[state->pipe_fd_count]     = pipe;
	state->pipe_fds[state->pipe_fd_count]  = base;      /* read end */
	state->pipe_fd_count++;
	state->pipes[state->pipe_fd_count]     = pipe;
	state->pipe_fds[state->pipe_fd_count]  = base + 1u; /* write end */
	state->pipe_fd_count++;
	fds[0] = (int)base;
	fds[1] = (int)(base + 1u);
	return 0;
}

/* Find the pipe backing a guest file descriptor, and whether it is the read or
 * write end. Returns 0 when the handle is not a pipe. */
static LegacyPipe_t *HostPipeFor(LegacyHostState_t *state, int handle, int *is_write)
{
	for (uint32_t i = 0; i < state->pipe_fd_count; i++)
	{
		if (state->pipe_fds[i] != (uint32_t)handle) continue;
		if (is_write) *is_write = (i & 1u) != 0;
		return state->pipes[i];
	}
	return 0;
}

/* Minimal dup2 for pipe handles: duplicate a pipe end onto a new handle (or
 * onto a requested handle). File descriptors are not duplicated yet. */
static int HostDup2(void *owner, int old_handle, int new_handle)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	int is_write = 0;
	LegacyPipe_t *pipe = HostPipeFor(state, old_handle, &is_write);
	if (!pipe) return -LINUX_ENOSYS;
	if (state->pipe_fd_count >= LEGACY_MAX_FILES) return -LINUX_EMFILE;
	uint32_t target = new_handle >= 0 ? (uint32_t)new_handle
		: (LEGACY_PIPE_BASE + state->pipe_fd_count);
	/* Drop the old entry for `target` if present, then add a new one. */
	for (uint32_t i = 0; i < state->pipe_fd_count; i++)
		if (state->pipe_fds[i] == target) { state->pipe_fds[i] = 0; }
	state->pipes[state->pipe_fd_count]    = pipe;
	state->pipe_fds[state->pipe_fd_count] = target;
	state->pipe_fd_count++;
	if (is_write) pipe->writers++; else pipe->readers++;
	return (int)target;
}

static int HostWait4(void *owner, int pid, int *status, int options)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	LegacyCompartment_t *self = state->compartment;
	(void)options;
	for (unsigned i = 0; i < LEGACY_MAX_COMPARTMENTS; i++)
	{
		LegacyCompartment_t *child = &compartments[i];
		if (child == self || child->parent_compartment != self) continue;
		if (child->state != 3) continue; /* not exited yet */
		if (pid > 0 && child->pid != pid) continue;
		if (status) *status = (int)((child->exit_code & 0xFF) << 8);
		int reaped = child->pid;
		child->parent_compartment = 0;
		/* The child's arena/task are released by the reaper path in
		 * LegacyRelease; mark it free once its exit status is collected. */
		child->state = 0;
		return reaped;
	}
	return -LINUX_ECHILD;
}

static int HostGetPpid(void *owner)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	return state->compartment->parent_compartment
		? state->compartment->parent_compartment->pid : 0;
}

/* Allocate a fresh arena for a forked child and copy the parent's arena into
 * it. This is the heart of the isolation model: the child gets its own arena
 * capability, bounded to the same size, with a private copy of the memory --
 * parent and child cannot see each other's writes. */
static void *LegacyCloneArena(LegacyCompartment_t *parent, void **out_allocation)
{
	uint32_t arena_size = parent->arena_size;
	size_t bounded = __builtin_cheri_round_representable_length(arena_size);
	size_t alignment = ~__builtin_cheri_representable_alignment_mask(bounded);
	void *allocation = AllocVec(bounded + alignment, MEMF_ANY);
	if (!allocation) return 0;
	uint64_t base = (__builtin_cheri_address_get(allocation) + alignment) & ~(uint64_t)alignment;
	void *arena = __builtin_cheri_bounds_set_exact(__builtin_cheri_address_set(allocation, base), arena_size);
	if (!__builtin_cheri_tag_get(arena)) { FreeVec(allocation); return 0; }
	uint8_t *destination = (uint8_t *)__builtin_cheri_address_set(arena, __builtin_cheri_base_get(arena));
	uint8_t *source = (uint8_t *)__builtin_cheri_address_set(parent->arena, __builtin_cheri_base_get(parent->arena));
	memcpy(destination, source, arena_size);
	*out_allocation = allocation;
	return arena;
}

/* Linux fork(): spawn a new compartment as a private copy of the caller. */
static int HostFork(void *owner)
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	LegacyCompartment_t *parent = state->compartment;
	LegacyCompartment_t *child = 0;
	LockLegacy();
	for (unsigned i = 0; i < LEGACY_MAX_COMPARTMENTS; i++)
		if (compartments[i].state == 0) { child = &compartments[i]; break; }
	if (!child) { UnlockLegacy(); return -LINUX_EAGAIN; }
	/* Claim the slot while still holding the table lock. */
	child->state = 1;
	child->stop = 0;
	child->exit_code = 0;
	child->parent_compartment = parent;
	child->pid = (int)(child - compartments) + 1;
	child->personality = parent->personality;
	child->arena_size = parent->arena_size;
	child->image_low = parent->image_low;
	child->image_high = parent->image_high;
	child->entry = parent->entry;
	memcpy(child->mappings, parent->mappings, sizeof(child->mappings));
	memcpy(child->cpu.x, parent->cpu.x, sizeof(child->cpu.x));
	child->cpu = parent->cpu;
	child->cpu.personality = parent->personality;
	UnlockLegacy();
	/* Copy the parent's arena into a brand-new bounded capability. */
	void *allocation = 0;
	child->arena = LegacyCloneArena(parent, &allocation);
	if (!child->arena)
	{
		LockLegacy(); child->state = 0; UnlockLegacy();
		return -LINUX_ENOMEM;
	}
	child->allocation = allocation;
	child->cpu.x[10] = 0; /* fork returns 0 in the child */
	if (!AddTask(&child->task, LegacyGuestTask, child->task_stack,
		(int)sizeof(child->task_stack), 0))
	{
		FreeVec(allocation);
		LockLegacy(); child->state = 0; UnlockLegacy();
		return -LINUX_EAGAIN;
	}
	LockLegacy();
	child->state = 2;
	UnlockLegacy();
	return child->pid;
}

/* Linux execve(): reload the image into the current compartment's arena. The
 * pid and arena capability are kept; only the contents change. */
static int HostExecve(void *owner, const char *path, char *const argv[], char *const envp[])
{
	LegacyHostState_t *state = (LegacyHostState_t *)owner;
	LegacyCompartment_t *compartment = state->compartment;
	(void)envp;
	uint32_t saved_state = (uint32_t)compartment->state;
	compartment->state = 1; /* pause: prevent others from treating it as running */
	/* LegacyLoadImage allocates a NEW arena; free the old one after a swap. */
	void *old_arena = compartment->arena;
	void *old_allocation = compartment->allocation;
	uint32_t old_size = compartment->arena_size;
	int load_status = 0;
	uint32_t argc = 0;
	if (argv)
		while (argc < LEGACY_MAX_ARGS && argv[argc]) argc++;
	if (!LegacyLoadImage(compartment, path, compartment->personality, argc, (const char *const *)argv, &load_status))
	{
		compartment->arena = old_arena;
		compartment->allocation = old_allocation;
		compartment->arena_size = old_size;
		compartment->state = (int32_t)saved_state;
		return -LINUX_ENOENT;
	}
	memset(compartment->mappings, 0, sizeof(compartment->mappings));
	state->heap_cursor = (compartment->image_high - LEGACY_BASE_ADDRESS + 15u) & ~15u;
	state->map_cursor = 0;
	if (old_allocation) FreeVec(old_allocation);
	compartment->state = (int32_t)saved_state;
	return 0;
}

static LegacyHostServices_t MakeServices(LegacyHostState_t *state)
{
	LegacyHostServices_t services = { 0 };
	services.alloc           = HostAlloc;
	services.free            = HostFree;
	services.open_library    = HostOpenLibrary;
	services.close_library   = HostCloseLibrary;
	services.create_port     = HostCreatePort;
	services.delete_port     = HostDeletePort;
	services.put_msg         = HostPutMsg;
	services.get_msg         = HostGetMsg;
	services.reply_msg       = HostReplyMsg;
	services.wait_port       = HostWaitPort;
	services.open_file       = HostOpenFile;
	services.read_file       = HostReadFile;
	services.write_file      = HostWriteFile;
	services.seek_file       = HostSeekFile;
	services.close_file      = HostCloseFile;
	services.delete_file     = HostDeleteFile;
	services.create_dir      = HostCreateDir;
	services.delete_dir      = HostDeleteDir;
	services.open_dir        = HostOpenDir;
	services.read_dir        = HostReadDir;
	services.stat_path       = HostStatPath;
	services.change_dir      = HostChangeDir;
	services.get_current_dir = HostGetCurrentDir;
	services.check_access    = HostCheckAccess;
	services.heap_end        = HostHeapEnd;
	services.heap_set        = HostHeapSet;
	services.mmap            = HostMmap;
	services.munmap          = HostMunmap;
	services.mprotect        = HostMprotect;
	services.pipe            = HostPipe;
	services.dup2            = HostDup2;
	services.fork            = HostFork;
	services.wait4           = HostWait4;
	services.execve          = HostExecve;
	services.getppid         = HostGetPpid;
	services.rename_path     = HostRenamePath;
	services.get_random      = HostGetRandom;
	services.get_pid         = HostGetPid;
	services.exit            = HostExit;
	services.owner           = state;
	return services;
}

/* --- the guest task ------------------------------------------------------ */

static void LegacyGuestTask(void)
{
	LegacyCompartment_t *compartment = LegacyCompartmentForTask(GetCurrentTask());
	if (!compartment)
		return;

	LegacyHostState_t state;
	memset(&state, 0, sizeof(state));
	state.compartment = compartment;
	state.heap_cursor = (compartment->image_high - LEGACY_BASE_ADDRESS + 15u) & ~15u;
	LegacyHostServices_t services = MakeServices(&state);
	LegacyGuestMemory_t guest = { LegacyArenaMap, compartment };
	LegacyBus_t bus = { LegacyArenaMap, compartment };

	while (!compartment->stop)
	{
		int step = LegacyCpuRun(&compartment->cpu, &bus, LEGACY_BATCH);
		if (step == LEGACY_STEP_YIELD)
		{
			/* ecall: the interpreter advanced PC and left every guest register
			 * intact. Dispatch by personality; the syscall convention is fixed by
			 * the compartment, never by a register value. */
			if (compartment->personality == LEGACY_PERSONALITY_LINUX)
				LinuxDispatchSyscall(compartment->cpu.x, &guest, &services);
			else
				LegacyDispatchSyscall(compartment->cpu.x, &guest, &services);
			if (compartment->stop)
				break;
		}
		else if (step == LEGACY_STEP_ILLEGAL)
		{
			compartment->exit_code = -10;
			break;
		}
		else if (step == LEGACY_STEP_FAULT)
		{
			compartment->exit_code = -11;
			break;
		}
		else if (step == LEGACY_STEP_BUDGET)
		{
			/* Yield to the scheduler so other tasks can run. */
			__asm__ volatile("ecall" ::: "memory");
		}
	}
	if (compartment->state == 2)
		compartment->state = 3;
}

/* --- public interface ---------------------------------------------------- */

static int LegacyLoadImage(LegacyCompartment_t *compartment, const char *path,
	uint32_t requested_personality, uint32_t argc, const char *const *argv, int *status)
{
	DOSLibrary_t *dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME, DOS_LIBRARY_VERSION);
	if (!dos) 
	{ 
		*status = LEGACY_STATUS_EIO; 
		return 0; 
	}
	DOSFile_t *file = 0;
	int failure = LEGACY_STATUS_EIO;
	if (dos->library.version >= DOS_FLAGS_LIBRARY_VERSION)
	{
		volatile int error = 0;
		file = dos->OpenFileFlags(path, DOS_OPEN_READ, (int *)&error);
	}
	else
		file = dos->OpenFile(path, DOS_MODE_READ);
	if (!file) 
	{ 
		failure = LEGACY_STATUS_ENOENT; 
		goto done; }
	int64_t size = dos->SeekFile(file, 0, 2);
	if (size <= 0 || size > (int64_t)LEGACY_ELF_MAX_FILE)
	{ 
		failure = LEGACY_STATUS_EFORMAT; 
		goto done; 
	}
	if (dos->SeekFile(file, 0, 0)) 
	{ 
		failure = LEGACY_STATUS_EIO; 
		goto done; 
	}

	uint8_t *temporary = (uint8_t *)AllocVec((size_t)size, MEMF_ANY);
	if (!temporary) 
	{ 
		failure = LEGACY_STATUS_ENOMEM; 
		goto done; 
	}
	int64_t got = dos->ReadFile(file, temporary, (uint64_t)size);
	if (got != size) 
	{ 
		FreeVec(temporary); 
		failure = LEGACY_STATUS_EIO; 
		goto done; 
	}
	LegacyImage_t image;
	if (!LegacyElfParse(temporary, (size_t)size, &image))
	{
		FreeVec(temporary);
		failure = LEGACY_STATUS_EFORMAT;
		goto done;
	}

	uint32_t arena_size = LEGACY_STACK_TOP - LEGACY_BASE_ADDRESS;
	size_t bounded = __builtin_cheri_round_representable_length(arena_size);
	size_t alignment = ~__builtin_cheri_representable_alignment_mask(bounded);
	void *allocation = AllocVec(bounded + alignment, MEMF_ANY);
	if (!allocation)
	{
		FreeVec(temporary);
		failure = LEGACY_STATUS_ENOMEM;
		goto done;
	}
	uint64_t base = (__builtin_cheri_address_get(allocation) + alignment) & ~(uint64_t)alignment;
	void *arena = __builtin_cheri_bounds_set_exact( __builtin_cheri_address_set(allocation, base), arena_size);
	if (!__builtin_cheri_tag_get(arena))
	{
		FreeVec(allocation);
		FreeVec(temporary);
		failure = LEGACY_STATUS_ENOMEM;
		goto done;
	}
	uint8_t *arena_base = (uint8_t *)__builtin_cheri_address_set(arena,
		__builtin_cheri_base_get(arena));
	memset(arena_base, 0, arena_size);
	for (unsigned i = 0; i < image.segment_count; i++)
	{
		const LegacySegment_t *segment = &image.segments[i];
		uint32_t offset = segment->vaddr - LEGACY_BASE_ADDRESS;
		if (offset + segment->filesz > arena_size)
		{
			FreeVec(allocation);
			FreeVec(temporary);
			failure = LEGACY_STATUS_EFORMAT;
			goto done;
		}
		memcpy(arena_base + offset, temporary + segment->offset, segment->filesz);
	}
	/* Place the program header table in the arena for AT_PHDR (musl reads
	 * PT_TLS from it to initialise its thread pointer). */
	uint32_t phdr_address = LegacyElfPlacePhdrs(arena_base, arena_size, temporary,
		&image, &image.load_high);
	FreeVec(temporary);

	compartment->arena           = arena;
	compartment->allocation      = allocation;
	compartment->arena_size      = arena_size;
	compartment->entry           = image.entry;
	compartment->image_low       = image.load_low;
	compartment->image_high      = image.load_high;
	compartment->personality     = requested_personality == LEGACY_PERSONALITY_AUTO ? LegacyElfPersonality(&image) : requested_personality;
	memset(&compartment->cpu, 0, sizeof(compartment->cpu));
	compartment->cpu.pc          = image.entry;
	compartment->cpu.personality = compartment->personality;
	/* Lay out the initial stack (Linux argc/argv/auxv frame) inside the arena. */
	LegacyAuxv_t auxv = { 0 };
	auxv.phdr = phdr_address;
	auxv.phnum = image.phdr_count;
	auxv.phent = image.phdr_entry;
	auxv.pagesz = LEGACY_PAGE_SIZE;
	auxv.entry = image.entry;
	compartment->cpu.x[2]        = LegacySetupStack(arena_base, arena_size, compartment->personality, argc, argv, &auxv);
	if (!compartment->cpu.x[2])
	{
		FreeVec(allocation);
		failure = LEGACY_STATUS_ENOMEM;
		goto done;
	}
	failure = LEGACY_STATUS_OK;
done:
	if (file) dos->CloseFile(file);
	CloseLibrary(&dos->library);
	*status = failure;
	return failure == LEGACY_STATUS_OK;
}

static LegacyCompartment_t *LegacyRun(const char *path, const LegacyRunOptions_t *options, int *status)
{
	if (status) *status = LEGACY_STATUS_EINVAL;
	if (!path || !legacy_initialised)
		return 0;
	LockLegacy();
	LegacyCompartment_t *compartment = 0;
	for (unsigned i = 0; i < LEGACY_MAX_COMPARTMENTS; i++)
		if (compartments[i].state == 0) { compartment = &compartments[i]; break; }
	if (!compartment)
	{
		UnlockLegacy();
		if (status) *status = LEGACY_STATUS_EBUSY;
		return 0;
	}
	compartment->state      = 1;
	compartment->stop       = 0;
	compartment->exit_code  = 0;
	compartment->pid        = (int)(compartment - compartments) + 1;
	compartment->parent_compartment = 0;
	compartment->arena      = 0;
	compartment->allocation = 0;
	compartment->arena_size = 0;
	compartment->flags      = options ? options->flags : 0;
	memset(compartment->mappings, 0, sizeof(compartment->mappings));
	{
		size_t length = strlen(path);
		if (length >= sizeof(compartment->name)) length = sizeof(compartment->name) - 1;
		memcpy(compartment->name, path, length);
		compartment->name[length] = 0;
	}
	UnlockLegacy();

	int load_status = LEGACY_STATUS_EIO;
	uint32_t requested_personality = options ? options->personality : LEGACY_PERSONALITY_AUTO;
	uint32_t argc = options ? options->argument_count : 0;
	const char *const *argv = options ? options->arguments : 0;
	if (!LegacyLoadImage(compartment, path, requested_personality, argc, argv, &load_status))
	{
		LockLegacy();
		compartment->state = 0;
		UnlockLegacy();
		if (status) *status = load_status;
		return 0;
	}

	/* Linux _start reads argc/argv from the stack frame built above. */
	compartment->cpu.x[10] = 0;
	compartment->cpu.x[11] = 0;

	if (!AddTask(&compartment->task, LegacyGuestTask, compartment->task_stack,
		(int)sizeof(compartment->task_stack), 0))
	{
		LockLegacy();
		if (compartment->allocation)
			FreeVec(compartment->allocation);
		compartment->allocation = 0;
		compartment->arena      = 0;
		compartment->state      = 0;
		UnlockLegacy();
		if (status) *status = LEGACY_STATUS_EBUSY;
		return 0;
	}
	LockLegacy();
	compartment->state = 2;
	UnlockLegacy();
	if (status) *status = LEGACY_STATUS_OK;
	return compartment;
}

static LegacyCompartment_t *LegacyValid(LegacyCompartment_t *compartment)
{
	for (unsigned i = 0; i < LEGACY_MAX_COMPARTMENTS; i++)
		if (&compartments[i] == compartment && compartment->state)
			return compartment;
	return 0;
}

static int LegacyRunning(LegacyCompartment_t *compartment)
{
	if (!LegacyValid(compartment))
		return LEGACY_STATUS_EINVAL;
	return compartment->state == 2;
}

static int LegacyExitCode(LegacyCompartment_t *compartment)
{
	if (!LegacyValid(compartment))
		return 0;
	return (int)compartment->exit_code;
}

static int LegacyStop(LegacyCompartment_t *compartment)
{
	if (!LegacyValid(compartment))
		return 0;
	compartment->stop = 1;
	return 1;
}

static int LegacyWait(LegacyCompartment_t *compartment, uint32_t wait_ms)
{
	if (!LegacyValid(compartment))
		return 0;
	uint64_t spins = (uint64_t)wait_ms * 1000u;
	for (uint64_t i = 0; i < spins; i++)
	{
		if (compartment->state != 2)
			return 1;
		__asm__ volatile("ecall" ::: "memory");
	}
	return compartment->state != 2;
}

static int LegacyRelease(LegacyCompartment_t *compartment)
{
	if (!LegacyValid(compartment))
		return 0;
	if (compartment->state == 2)
		return 0;
	LockLegacy();
	if (compartment->allocation)
		FreeVec(compartment->allocation);
	compartment->allocation = 0;
	compartment->arena      = 0;
	compartment->arena_size = 0;
	compartment->state      = 0;
	UnlockLegacy();
	return 1;
}

LegacyLibrary_t LegacyLibrary = {
	.library = {
		.name    = LEGACY_LIBRARY_NAME,
		.version = LEGACY_LIBRARY_VERSION,
	},
	.Run      = LegacyRun,
	.Running  = LegacyRunning,
	.ExitCode = LegacyExitCode,
	.Stop     = LegacyStop,
	.Wait     = LegacyWait,
	.Release  = LegacyRelease,
};

void InitLegacyLibrary(void)
{
	legacy_initialised = 1;
}
