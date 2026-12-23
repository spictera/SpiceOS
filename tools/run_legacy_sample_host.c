/* Host runner for Linux-personality legacy ELF32 samples.
 *
 * Mirrors legacy/library.c's Linux compartment loop on the build host:
 *   - parse the ELF32 image with LegacyElfParse,
 *   - copy its PT_LOAD segments into an arena at LEGACY_BASE_ADDRESS,
 *   - run the RV32IM interpreter (legacy/legacy_isa.c) with the Linux syscall
 *     dispatcher (legacy/linux_syscall.c) bound to real host files,
 *   - report the guest's stdout and exit status.
 *
 * The runner also models the process side of the ABI enough to exercise
 * fork/execve/wait4/pipe2: a small process table where each process owns a
 * *private* arena (its own mmap'd region) and its own CPU state. fork() copies
 * the parent's whole arena into the child's new arena; a pipe is a host-side
 * buffer (never shared guest memory). This is the same isolation model the
 * kernel compartment uses (one process = one bounded capability), just
 * without CHERI.
 *
 * Usage: run-legacy-sample <sample.elf> [scratch-directory]
 */
#define _DEFAULT_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <dirent.h>
#include <unistd.h>

#include "exec/legacy_compat.h"
#include "legacy/legacy_elf.h"
#include "legacy/stack.h"
#include "legacy/legacy_isa.h"
#include "legacy/dispatch.h"
#include "legacy/linux_syscall.h"

#define HARNESS_MAX_MAPPINGS  32u
#define HARNESS_MAX_PROCESSES 8u
#define HARNESS_MAX_PIPES     16u
#define HARNESS_PIPE_CAPACITY 4096u
#define HARNESS_MAX_FDS       32u
#define HARNESS_MAX_DIRS      32u
#define HARNESS_PIPE_BASE     0x2000

/* The runner splits the arena the same way legacy/library.c does: the heap
 * grows up to LEGACY_HEAP_LIMIT, mmap regions occupy the space between
 * LEGACY_MMAP_BASE and the stack. */
#define LEGACY_HEAP_LIMIT (LEGACY_MMAP_BASE - 1u)

typedef struct HarnessMapping {
	uint32_t address;
	uint32_t length;
	uint32_t protection;
	int active;
} HarnessMapping_t;

typedef struct HarnessPipe {
	uint8_t buffer[HARNESS_PIPE_CAPACITY];
	uint32_t head, tail, used;
	uint32_t readers, writers;
	int active;
} HarnessPipe_t;

/* A guest file descriptor. The host descriptor/handle is the object, plus the
 * type so read/write/close route to the right thing. */
typedef enum HarnessFdKind { FD_NONE = 0, FD_HOST, FD_DIR, FD_PIPE_READ, FD_PIPE_WRITE } HarnessFdKind_t;

typedef struct HarnessFd {
	HarnessFdKind_t kind;
	int host;          /* host fd, DIR index, or pipe index */
} HarnessFd_t;

typedef struct Runner {
	uint8_t *arena;         /* this process's own [LEGACY_BASE_ADDRESS, STACK_TOP) */
	uint32_t arena_size;
	uint32_t heap_break;    /* guest program break (brk) */
	uint32_t map_cursor;    /* next free address for mmap */
	HarnessMapping_t mappings[HARNESS_MAX_MAPPINGS];
	HarnessFd_t fds[HARNESS_MAX_FDS];
	LegacyCpu_t cpu;        /* this process's register state */
	int exit_code;
	int exited;
	int exec_requested;
	int blocked; /* a syscall would block; replay the ecall next turn */
	uint64_t instructions;
	int pid;
	int parent_pid;
	int active;
	char scratch[512];
} Runner;

static Runner processes[HARNESS_MAX_PROCESSES];
static HarnessPipe_t pipes[HARNESS_MAX_PIPES];
static DIR *dir_table[HARNESS_MAX_DIRS];
static uint32_t next_pid = 2;

static HarnessMapping_t *MappingContaining(Runner *runner, uint32_t address, uint32_t size,
	int *write_allowed)
{
	for (unsigned i = 0; i < HARNESS_MAX_MAPPINGS; i++)
	{
		HarnessMapping_t *m = &runner->mappings[i];
		if (!m->active) continue;
		if (address < m->address || address - m->address >= m->length) continue;
		uint32_t offset = address - m->address;
		if (size > m->length - offset) return NULL;
		if (write_allowed) *write_allowed = (m->protection & LINUX_PROT_WRITE) != 0;
		return m;
	}
	return NULL;
}

static int TouchesMapping(Runner *runner, uint32_t address, uint32_t size)
{
	for (unsigned i = 0; i < HARNESS_MAX_MAPPINGS; i++)
	{
		HarnessMapping_t *m = &runner->mappings[i];
		if (!m->active) continue;
		if (address < m->address + m->length && address + size > m->address)
			return 1;
	}
	return 0;
}

static void *ArenaMap(void *owner, uint32_t address, uint32_t size, int write)
{
	Runner *runner = (Runner *)owner;
	if (address < LEGACY_BASE_ADDRESS || address >= LEGACY_BASE_ADDRESS + runner->arena_size)
		return NULL;
	uint32_t offset = address - LEGACY_BASE_ADDRESS;
	if (size > runner->arena_size - offset)
		return NULL;
	int write_allowed = 1;
	HarnessMapping_t *mapping = MappingContaining(runner, address, size, &write_allowed);
	if (!mapping)
	{
		if (TouchesMapping(runner, address, size))
			return NULL;
	}
	else
	{
		if (write && !write_allowed) return NULL;
		if (!write && !(mapping->protection & LINUX_PROT_READ)) return NULL;
	}
	return runner->arena + offset;
}

static void HarnessHostPath(const Runner *runner, const char *path, char *full, size_t capacity)
{
	if (path[0] == '/')
		snprintf(full, capacity, "%s%s", runner->scratch, path);
	else
		snprintf(full, capacity, "%s/%s", runner->scratch, path);
}

static HarnessFd_t *Fd(Runner *runner, int handle)
{
	if (handle < 0 || (uint32_t)handle >= HARNESS_MAX_FDS) return NULL;
	if (runner->fds[handle].kind == FD_NONE) return NULL;
	return &runner->fds[handle];
}

static int FdAllocate(Runner *runner, HarnessFdKind_t kind, int host)
{
	for (unsigned i = 3; i < HARNESS_MAX_FDS; i++)
	{
		if (runner->fds[i].kind == FD_NONE)
		{
			runner->fds[i].kind = kind;
			runner->fds[i].host = host;
			return (int)i;
		}
	}
	return -LINUX_EMFILE;
}

static HarnessPipe_t *PipeAllocate(void)
{
	for (unsigned i = 0; i < HARNESS_MAX_PIPES; i++)
	{
		if (pipes[i].active) continue;
		memset(&pipes[i], 0, sizeof(pipes[i]));
		pipes[i].active = 1;
		return &pipes[i];
	}
	return NULL;
}

static uint32_t PipeIndex(HarnessPipe_t *pipe)
{
	return (uint32_t)(pipe - pipes);
}

/* --- host file services ------------------------------------------------ */

static int HarnessOpen(void *owner, const char *path, uint32_t mode)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	HarnessHostPath(runner, path, full, sizeof(full));
	int host_flags;
	switch (mode)
	{
	case 0: host_flags = O_RDONLY; break;
	case 1: host_flags = O_WRONLY; break;
	case 2: host_flags = O_WRONLY | O_CREAT | O_TRUNC; break;
	case 3: host_flags = O_WRONLY | O_CREAT | O_APPEND; break;
	default: return -LINUX_EINVAL;
	}
	int fd = open(full, host_flags, 0644);
	if (fd < 0)
		return errno == ENOENT ? -LINUX_ENOENT : -LINUX_EIO;
	int handle = FdAllocate(runner, FD_HOST, fd);
	if (handle < 0) { close(fd); return handle; }
	return handle;
}

static int64_t HarnessRead(void *owner, int handle, void *buffer, uint64_t length)
{
	Runner *runner = (Runner *)owner;
	if (handle == 0) /* stdin: not connected */
		return 0;
	HarnessFd_t *fd = Fd(runner, handle);
	if (!fd)
		return -LINUX_EBADF;
	if (fd->kind == FD_PIPE_READ)
	{
		HarnessPipe_t *pipe = &pipes[fd->host];
		if (pipe->used == 0 && pipe->writers > 0)
		{
			runner->blocked = 1; /* would block: replay the ecall after others run */
			return -LINUX_EAGAIN;
		}
		uint64_t produced = 0;
		uint8_t *out = (uint8_t *)buffer;
		while (produced < length && pipe->used)
		{
			out[produced++] = pipe->buffer[pipe->head];
			pipe->head = (pipe->head + 1u) % HARNESS_PIPE_CAPACITY;
			pipe->used--;
		}
		return (int64_t)produced;
	}
	if (fd->kind != FD_HOST)
		return -LINUX_EBADF;
	ssize_t n = read(fd->host, buffer, length);
	return n < 0 ? -LINUX_EIO : n;
}

static int64_t HarnessWrite(void *owner, int handle, const void *buffer, uint64_t length)
{
	Runner *runner = (Runner *)owner;
	if (handle == 1 || handle == 2)
	{
		ssize_t n = write(handle == 1 ? STDOUT_FILENO : STDERR_FILENO, buffer, length);
		return n < 0 ? -LINUX_EIO : n;
	}
	HarnessFd_t *fd = Fd(runner, handle);
	if (!fd)
		return -LINUX_EBADF;
	if (fd->kind == FD_PIPE_WRITE)
	{
		HarnessPipe_t *pipe = &pipes[fd->host];
		if (pipe->readers == 0)
			return -LINUX_EPIPE;
		uint64_t accepted = 0;
		const uint8_t *in = (const uint8_t *)buffer;
		while (accepted < length && pipe->used < HARNESS_PIPE_CAPACITY)
		{
			pipe->buffer[pipe->tail] = in[accepted++];
			pipe->tail = (pipe->tail + 1u) % HARNESS_PIPE_CAPACITY;
			pipe->used++;
		}
		return (int64_t)accepted;
	}
	if (fd->kind != FD_HOST)
		return -LINUX_EBADF;
	ssize_t n = write(fd->host, buffer, length);
	return n < 0 ? -LINUX_EIO : n;
}

static int64_t HarnessSeek(void *owner, int handle, int64_t offset, int origin)
{
	Runner *runner = (Runner *)owner;
	HarnessFd_t *fd = Fd(runner, handle);
	if (!fd || fd->kind != FD_HOST)
		return -LINUX_EBADF;
	off_t r = lseek(fd->host, offset, origin);
	return r < 0 ? -LINUX_EIO : r;
}

static int HarnessOpenDir(void *owner, const char *path)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	HarnessHostPath(runner, path, full, sizeof(full));
	DIR *directory = opendir(full);
	if (!directory)
		return errno == ENOENT ? -LINUX_ENOENT : -LINUX_EIO;
	for (unsigned i = 0; i < HARNESS_MAX_DIRS; i++)
	{
		if (!dir_table[i])
		{
			dir_table[i] = directory;
			int handle = FdAllocate(runner, FD_DIR, (int)i);
			if (handle < 0) { dir_table[i] = NULL; closedir(directory); return handle; }
			return handle;
		}
	}
	closedir(directory);
	return -LINUX_EMFILE;
}

static int HarnessReadDir(void *owner, int handle, char *name, size_t capacity)
{
	Runner *runner = (Runner *)owner;
	HarnessFd_t *fd = Fd(runner, handle);
	if (!fd) return -LINUX_ENOTDIR;
	if (fd->kind != FD_DIR) return -LINUX_ENOTDIR;
	DIR *directory = dir_table[fd->host];
	if (!directory) return -LINUX_EBADF;
	struct dirent *entry = readdir(directory);
	if (!entry) return 0;
	snprintf(name, capacity, "%s", entry->d_name);
	return 1;
}

static int HarnessDirCloseIndex(int index)
{
	if (index < 0 || index >= (int)HARNESS_MAX_DIRS) return -LINUX_EBADF;
	DIR *directory = dir_table[index];
	if (!directory) return -LINUX_EBADF;
	dir_table[index] = NULL;
	return closedir(directory) == 0 ? 0 : -LINUX_EBADF;
}

static int HarnessClose(void *owner, int handle)
{
	Runner *runner = (Runner *)owner;
	if (handle <= 2) return 0;
	HarnessFd_t *fd = Fd(runner, handle);
	if (!fd) return -LINUX_EBADF;
	int result = 0;
	switch (fd->kind)
	{
	case FD_DIR:
		result = HarnessDirCloseIndex(fd->host);
		break;
	case FD_PIPE_READ:
		if (pipes[fd->host].readers) pipes[fd->host].readers--;
		break;
	case FD_PIPE_WRITE:
		if (pipes[fd->host].writers) pipes[fd->host].writers--;
		break;
	case FD_HOST:
		result = close(fd->host) == 0 ? 0 : -LINUX_EBADF;
		break;
	default:
		break;
	}
	fd->kind = FD_NONE;
	return result;
}

static int HarnessDelete(void *owner, const char *path)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	HarnessHostPath(runner, path, full, sizeof(full));
	return unlink(full) == 0 ? 0 : -LINUX_ENOENT;
}

static int HarnessCreateDir(void *owner, const char *path)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	HarnessHostPath(runner, path, full, sizeof(full));
	return mkdir(full, 0755) == 0 ? 0 : -LINUX_EIO;
}

static int HarnessDeleteDir(void *owner, const char *path)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	HarnessHostPath(runner, path, full, sizeof(full));
	return rmdir(full) == 0 ? 0 : -LINUX_EIO;
}

static int HarnessStatPath(void *owner, const char *path, uint32_t *mode, uint64_t *size)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	HarnessHostPath(runner, path, full, sizeof(full));
	struct stat info;
	if (stat(full, &info) != 0)
		return errno == ENOENT ? -LINUX_ENOENT : -LINUX_EIO;
	if (mode) *mode = (uint32_t)info.st_mode;
	if (size) *size = (uint64_t)info.st_size;
	return 0;
}

static int HarnessExit(void *owner, int code)
{
	Runner *runner = (Runner *)owner;
	runner->exit_code = code;
	runner->exited = 1;
	return 0;
}

/* --- memory ------------------------------------------------------------ */

static uint32_t HarnessHeapEnd(void *owner)
{
	return ((Runner *)owner)->heap_break;
}

static uint32_t HarnessHeapSet(void *owner, uint32_t address)
{
	Runner *runner = (Runner *)owner;
	if (address < runner->heap_break || address > LEGACY_HEAP_LIMIT)
		return runner->heap_break;
	runner->heap_break = address;
	return address;
}

static HarnessMapping_t *HarnessFreeMapping(Runner *runner)
{
	for (unsigned i = 0; i < HARNESS_MAX_MAPPINGS; i++)
		if (!runner->mappings[i].active)
			return &runner->mappings[i];
	return NULL;
}

static int64_t HarnessMmap(void *owner, uint32_t address, uint32_t length,
	uint32_t protection, uint32_t flags)
{
	Runner *runner = (Runner *)owner;
	uint32_t rounded = (length + LEGACY_PAGE_SIZE - 1u) & ~(LEGACY_PAGE_SIZE - 1u);
	if (rounded == 0 || rounded > LEGACY_MMAP_LIMIT - LEGACY_MMAP_BASE)
		return -LINUX_ENOMEM;
	uint32_t chosen = 0;
	if ((flags & LINUX_MAP_FIXED) && address >= LEGACY_MMAP_BASE &&
		address <= LEGACY_MMAP_LIMIT - rounded && (address & (LEGACY_PAGE_SIZE - 1u)) == 0)
		chosen = address;
	if (!chosen)
	{
		uint32_t cursor = runner->map_cursor ? runner->map_cursor : LEGACY_MMAP_BASE;
		cursor = (cursor + LEGACY_PAGE_SIZE - 1u) & ~(LEGACY_PAGE_SIZE - 1u);
		if (cursor > LEGACY_MMAP_LIMIT - rounded)
			return -LINUX_ENOMEM;
		chosen = cursor;
		runner->map_cursor = cursor + rounded;
	}
	HarnessMapping_t *mapping = HarnessFreeMapping(runner);
	if (!mapping)
		return -LINUX_ENOMEM;
	mapping->address = chosen;
	mapping->length = rounded;
	mapping->protection = protection;
	mapping->active = 1;
	memset(runner->arena + (chosen - LEGACY_BASE_ADDRESS), 0, rounded);
	return (int64_t)chosen;
}

static int HarnessMunmap(void *owner, uint32_t address, uint32_t length)
{
	Runner *runner = (Runner *)owner;
	uint32_t rounded = (length + LEGACY_PAGE_SIZE - 1u) & ~(LEGACY_PAGE_SIZE - 1u);
	int found = 0;
	for (unsigned i = 0; i < HARNESS_MAX_MAPPINGS; i++)
	{
		HarnessMapping_t *m = &runner->mappings[i];
		if (!m->active) continue;
		if (address <= m->address && address + rounded >= m->address + m->length)
		{
			m->active = 0;
			found = 1;
		}
	}
	return found ? 0 : -LINUX_EINVAL;
}

static int HarnessMprotect(void *owner, uint32_t address, uint32_t length,
	uint32_t protection)
{
	Runner *runner = (Runner *)owner;
	uint32_t rounded = (length + LEGACY_PAGE_SIZE - 1u) & ~(LEGACY_PAGE_SIZE - 1u);
	for (unsigned i = 0; i < HARNESS_MAX_MAPPINGS; i++)
	{
		HarnessMapping_t *m = &runner->mappings[i];
		if (!m->active) continue;
		if (address <= m->address && address + rounded >= m->address + m->length)
		{
			m->protection = protection;
			return 0;
		}
	}
	return -LINUX_EINVAL;
}

/* --- process services: pipe, dup, fork, execve, wait4 ------------------ */

static int64_t HarnessPipe(void *owner, int fds[2])
{
	Runner *runner = (Runner *)owner;
	HarnessPipe_t *pipe = PipeAllocate();
	if (!pipe)
		return -LINUX_EMFILE;
	int read_handle = FdAllocate(runner, FD_PIPE_READ, (int)PipeIndex(pipe));
	int write_handle = FdAllocate(runner, FD_PIPE_WRITE, (int)PipeIndex(pipe));
	if (read_handle < 0 || write_handle < 0)
	{
		if (read_handle >= 0) runner->fds[read_handle].kind = FD_NONE;
		if (write_handle >= 0) runner->fds[write_handle].kind = FD_NONE;
		pipe->active = 0;
		return -LINUX_EMFILE;
	}
	pipe->readers = 1;
	pipe->writers = 1;
	fds[0] = read_handle;
	fds[1] = write_handle;
	return 0;
}

static int HarnessDup2(void *owner, int old_handle, int new_handle)
{
	Runner *runner = (Runner *)owner;
	HarnessFd_t *source = Fd(runner, old_handle);
	if (!source)
		return -LINUX_EBADF;
	if (new_handle < 0)
	{
		int allocated = FdAllocate(runner, source->kind, source->host);
		if (allocated < 0) return allocated;
		/* Share the underlying pipe/host object by bumping its reference. */
		if (source->kind == FD_PIPE_READ) pipes[source->host].readers++;
		if (source->kind == FD_PIPE_WRITE) pipes[source->host].writers++;
		return allocated;
	}
	if (new_handle < 3 || new_handle >= (int)HARNESS_MAX_FDS)
		return -LINUX_EBADF;
	/* Close whatever is at new_handle first (dup2 semantics), then duplicate. */
	if (runner->fds[new_handle].kind != FD_NONE)
		HarnessClose(runner, new_handle);
	runner->fds[new_handle] = *source;
	if (source->kind == FD_PIPE_READ) pipes[source->host].readers++;
	if (source->kind == FD_PIPE_WRITE) pipes[source->host].writers++;
	return new_handle;
}

static int HarnessGetPpid(void *owner)
{
	return ((Runner *)owner)->parent_pid;
}

static int HarnessFork(void *owner);

static int HarnessWait4(void *owner, int pid, int *status, int options)
{
	Runner *parent = (Runner *)owner;
	(void)options;
	int wanted = pid <= 0 ? -1 : pid;
	/* Find a zombie child (exited) of this parent and reap it. */
	for (unsigned i = 0; i < HARNESS_MAX_PROCESSES; i++)
	{
		Runner *child = &processes[i];
		if (!child->active) continue;
		if (child == parent) continue;
		if (child->parent_pid != parent->pid) continue;
		if (wanted > 0 && child->pid != wanted) continue;
		if (!child->exited) continue;
		if (status) *status = (child->exit_code & 0xFF) << 8;
		int reaped = child->pid;
		child->active = 0;
		if (child->arena && child->arena != MAP_FAILED)
			munmap(child->arena, child->arena_size);
		child->arena = NULL;
		return reaped;
	}
	/* If a live child matches, block: scheduler replays this wait4 later. */
	for (unsigned i = 0; i < HARNESS_MAX_PROCESSES; i++)
	{
		Runner *child = &processes[i];
		if (!child->active || child == parent) continue;
		if (child->parent_pid != parent->pid) continue;
		if (wanted > 0 && child->pid != wanted) continue;
		if (!child->exited) { parent->blocked = 1; return -LINUX_EAGAIN; }
	}
	return -LINUX_ECHILD;
}

/* Reload `path` into the calling process's own arena (execve keeps the pid and
 * the arena capability; the old image is simply overwritten). */
static int HarnessExecve(void *owner, const char *path, char *const argv[], char *const envp[])
{
	Runner *runner = (Runner *)owner;
	(void)envp;
	char full[768];
	HarnessHostPath(runner, path, full, sizeof(full));
	FILE *file = fopen(full, "rb");
	if (!file) return -LINUX_ENOENT;
	fseek(file, 0, SEEK_END);
	long size = ftell(file);
	fseek(file, 0, SEEK_SET);
	if (size <= 0 || size > (long)LEGACY_ELF_MAX_FILE) { fclose(file); return -LINUX_EINVAL; }
	uint8_t *image = (uint8_t *)malloc((size_t)size);
	if (!image || fread(image, 1, (size_t)size, file) != (size_t)size) { free(image); fclose(file); return -LINUX_EIO; }
	fclose(file);
	LegacyImage_t parsed;
	if (!LegacyElfParse(image, (size_t)size, &parsed)) { free(image); return -LINUX_EINVAL; }
	memset(runner->arena, 0, runner->arena_size);
	for (unsigned i = 0; i < parsed.segment_count; i++)
	{
		const LegacySegment_t *segment = &parsed.segments[i];
		memcpy(runner->arena + (segment->vaddr - LEGACY_BASE_ADDRESS),
			image + segment->offset, segment->filesz);
	}
	uint32_t phdr = LegacyElfPlacePhdrs(runner->arena, runner->arena_size, image, &parsed,
		&parsed.load_high);
	free(image);
	runner->heap_break = (parsed.load_high + 15u) & ~15u;
	runner->map_cursor = 0;
	memset(runner->mappings, 0, sizeof(runner->mappings));
	/* Rebuild the initial stack with the new argv/envp. */
	LegacyAuxv_t auxv = { 0 };
	auxv.phdr = phdr; auxv.phnum = parsed.phdr_count; auxv.phent = parsed.phdr_entry;
	auxv.pagesz = LEGACY_PAGE_SIZE; auxv.entry = parsed.entry;
	int argc = 0;
	while (argv && argv[argc] && argc < (int)LEGACY_MAX_ARGS) argc++;
	uint32_t sp = LegacySetupStack(runner->arena, runner->arena_size, LEGACY_PERSONALITY_LINUX,
		(uint32_t)argc, (const char *const *)argv, &auxv);
	if (!sp) return -LINUX_ENOMEM;
	memset(&runner->cpu, 0, sizeof(runner->cpu));
	runner->cpu.pc = parsed.entry;
	runner->cpu.personality = LEGACY_PERSONALITY_LINUX;
	runner->cpu.x[2] = sp;
	runner->exec_requested = 1;
	return 0;
}

static int HarnessFork(void *owner)
{
	Runner *parent = (Runner *)owner;
	Runner *child = NULL;
	for (unsigned i = 0; i < HARNESS_MAX_PROCESSES; i++)
		if (!processes[i].active) { child = &processes[i]; break; }
	if (!child) return -LINUX_EAGAIN;
	*child = *parent;
	child->pid = (int)next_pid++;
	child->parent_pid = parent->pid;
	child->exited = 0;
	child->exit_code = 0;
	child->active = 1;
	child->exec_requested = 0;
	/* The child gets its OWN arena: a private copy of the parent's memory. */
	child->arena = (uint8_t *)mmap(NULL, parent->arena_size, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (child->arena == MAP_FAILED) { child->arena = NULL; child->active = 0; return -LINUX_ENOMEM; }
	memcpy(child->arena, parent->arena, parent->arena_size);
	/* The child's registers: fork returns 0 in the child, parent pid in parent. */
	child->cpu.x[10] = 0;
	/* Pipe and dir references are shared; bump the pipe reference counts. */
	for (unsigned i = 0; i < HARNESS_MAX_FDS; i++)
	{
		HarnessFd_t *fd = &child->fds[i];
		if (fd->kind == FD_PIPE_READ) pipes[fd->host].readers++;
		if (fd->kind == FD_PIPE_WRITE) pipes[fd->host].writers++;
	}
	return child->pid;
}

static LegacyHostServices_t MakeHarness(Runner *runner)
{
	LegacyHostServices_t s = { 0 };
	s.open_file = HarnessOpen;
	s.read_file = HarnessRead;
	s.write_file = HarnessWrite;
	s.seek_file = HarnessSeek;
	s.close_file = HarnessClose;
	s.delete_file = HarnessDelete;
	s.create_dir = HarnessCreateDir;
	s.delete_dir = HarnessDeleteDir;
	s.open_dir = HarnessOpenDir;
	s.read_dir = HarnessReadDir;
	s.stat_path = HarnessStatPath;
	s.heap_end = HarnessHeapEnd;
	s.heap_set = HarnessHeapSet;
	s.mmap = HarnessMmap;
	s.munmap = HarnessMunmap;
	s.mprotect = HarnessMprotect;
	s.pipe = HarnessPipe;
	s.dup2 = HarnessDup2;
	s.fork = HarnessFork;
	s.wait4 = HarnessWait4;
	s.execve = HarnessExecve;
	s.getppid = HarnessGetPpid;
	s.exit = HarnessExit;
	s.owner = runner;
	return s;
}

/* --- process scheduler ------------------------------------------------- */

static int LoadIntoArena(Runner *runner, const char *path)
{
	FILE *file = fopen(path, "rb");
	if (!file) return 0;
	fseek(file, 0, SEEK_END);
	long file_size = ftell(file);
	fseek(file, 0, SEEK_SET);
	if (file_size <= 0 || file_size > (long)LEGACY_ELF_MAX_FILE) { fclose(file); return 0; }
	uint8_t *image = (uint8_t *)malloc((size_t)file_size);
	if (!image || fread(image, 1, (size_t)file_size, file) != (size_t)file_size) { free(image); fclose(file); return 0; }
	fclose(file);
	LegacyImage_t parsed;
	if (!LegacyElfParse(image, (size_t)file_size, &parsed)) { free(image); return 0; }
	runner->arena_size = (uint32_t)(LEGACY_STACK_TOP - LEGACY_BASE_ADDRESS);
	runner->arena = (uint8_t *)mmap(NULL, runner->arena_size, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (runner->arena == MAP_FAILED) { runner->arena = NULL; free(image); return 0; }
	for (unsigned i = 0; i < parsed.segment_count; i++)
	{
		const LegacySegment_t *segment = &parsed.segments[i];
		memcpy(runner->arena + (segment->vaddr - LEGACY_BASE_ADDRESS),
			image + segment->offset, segment->filesz);
	}
	uint32_t phdr = LegacyElfPlacePhdrs(runner->arena, runner->arena_size, image, &parsed,
		&parsed.load_high);
	free(image);
	runner->heap_break = (parsed.load_high + 15u) & ~15u;
	memset(&runner->cpu, 0, sizeof(runner->cpu));
	runner->cpu.pc = parsed.entry;
	runner->cpu.personality = LEGACY_PERSONALITY_LINUX;
	LegacyAuxv_t auxv = { 0 };
	auxv.phdr = phdr; auxv.phnum = parsed.phdr_count; auxv.phent = parsed.phdr_entry;
	auxv.pagesz = LEGACY_PAGE_SIZE; auxv.entry = parsed.entry;
	const char *argv0[] = { "sample" };
	runner->cpu.x[2] = LegacySetupStack(runner->arena, runner->arena_size,
		LEGACY_PERSONALITY_LINUX, 1, argv0, &auxv);
	return runner->cpu.x[2] != 0;
}

int main(int argc, char **argv)
{
	if (argc < 2)
	{
		fprintf(stderr, "usage: %s <sample.elf> [scratch-dir]\n", argv[0]);
		return 2;
	}
	Runner *root = &processes[0];
	memset(processes, 0, sizeof(processes));
	memset(pipes, 0, sizeof(pipes));
	memset(dir_table, 0, sizeof(dir_table));
	root->active = 1;
	root->pid = 1;
	root->parent_pid = 0;

	/* Prepare the scratch directory and files the samples can read. */
	if (argc >= 3)
		snprintf(root->scratch, sizeof(root->scratch), "%s", argv[2]);
	else
	{
		snprintf(root->scratch, sizeof(root->scratch), "/tmp/legacy-sample-XXXXXX");
		if (!mkdtemp(root->scratch)) { perror("mkdtemp"); return 2; }
	}
	char sample_path[768];
	snprintf(sample_path, sizeof(sample_path), "%s/linux-sample.txt", root->scratch);
	FILE *sample = fopen(sample_path, "w");
	if (sample) { fputs("hello from a file read through the Linux personality\n", sample); fclose(sample); }
	snprintf(sample_path, sizeof(sample_path), "%s/chat-config.txt", root->scratch);
	FILE *config = fopen(sample_path, "w");
	if (config) { fputs("ada\n", config); fclose(config); }

	if (!LoadIntoArena(root, argv[1]))
	{
		fprintf(stderr, "cannot load sample\n");
		return 2;
	}

	/* Run every live process to completion, round-robin, until only the root
	 * remains and it exits. Each process has its own arena and CPU state. */
	const uint64_t limit = 50u * 1000u * 1000u;
	uint64_t total_instructions = 0;
	for (;;)
	{
		int running = 0;
		for (unsigned p = 0; p < HARNESS_MAX_PROCESSES; p++)
		{
			Runner *runner = &processes[p];
			if (!runner->active || runner->exited) continue;
			running++;
			LegacyBus_t bus = { ArenaMap, runner };
			LegacyGuestMemory_t guest = { ArenaMap, runner };
			LegacyHostServices_t services = MakeHarness(runner);
			int step = LegacyCpuRun(&runner->cpu, &bus, 8192);
			total_instructions += 8192;
			if (step == LEGACY_STEP_YIELD)
			{
				if (getenv("TRACE_SYSCALLS"))
					fprintf(stderr, "[pid %d sys %u] a0=%x a1=%x a2=%x\n",
						runner->pid, runner->cpu.x[17], runner->cpu.x[10], runner->cpu.x[11], runner->cpu.x[12]);
				uint32_t saved_a0 = runner->cpu.x[10];
				runner->blocked = 0;
				LinuxDispatchSyscall(runner->cpu.x, &guest, &services);
				if (runner->blocked)
				{
					/* Undo the ecall: rewind PC to the ecall instruction and restore
					 * a0 so the same syscall is retried after other processes run. */
					runner->cpu.pc -= 4;
					runner->cpu.x[10] = saved_a0;
					runner->blocked = 0;
				}
				/* execve reloads the image and asks us to restart this process. */
				if (runner->exec_requested)
				{
					runner->exec_requested = 0;
					/* Its arena/CPU are already reset by HarnessExecve. */
				}
			}
			else if (step == LEGACY_STEP_ILLEGAL)
			{
				fprintf(stderr, "guest illegal instruction at pc=0x%x (pid %d)\n", runner->cpu.pc, runner->pid);
				runner->exited = 1; runner->exit_code = -10;
			}
			else if (step == LEGACY_STEP_FAULT)
			{
				fprintf(stderr, "guest memory fault at pc=0x%x (a0=0x%x a1=0x%x sp=0x%x)\n",
					runner->cpu.pc, runner->cpu.x[10], runner->cpu.x[11], runner->cpu.x[2]);
				runner->exited = 1; runner->exit_code = -11;
			}
			if (total_instructions > limit)
			{
				fprintf(stderr, "sample did not exit within %llu instructions\n", (unsigned long long)limit);
				return 1;
			}
		}
		/* A process is a zombie until wait4 reaps it; it is no longer runnable,
		 * but we stop when the root has exited and no child is runnable. */
		if (!running) break;
		if (root->exited)
		{
			int children_left = 0;
			for (unsigned p = 1; p < HARNESS_MAX_PROCESSES; p++)
				if (processes[p].active && !processes[p].exited) children_left++;
			if (!children_left) break;
		}
	}
	if (!root->exited)
	{
		fprintf(stderr, "sample did not exit\n");
		return 1;
	}
	printf("sample exited with status %d after ~%llu instructions\n",
		root->exit_code, (unsigned long long)total_instructions);
	return 0;
}
