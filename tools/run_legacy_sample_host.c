/* Host runner for a Linux-personality legacy ELF32 sample.
 *
 * This mirrors legacy/library.c's Linux compartment loop on the
 * build host so the sample can be run and asserted without QEMU:
 *   - parse the ELF32 image with LegacyElfParse,
 *   - copy its PT_LOAD segments into an arena at LEGACY_BASE_ADDRESS,
 *   - run the RV32IM interpreter (legacy/legacy_isa.c) with the Linux syscall
 *     dispatcher (legacy/linux_syscall.c) bound to real host files,
 *   - report the guest's stdout and exit status.
 *
 * Usage: run-legacy-sample <sample.elf> [scratch-directory]
 * The guest's openat() paths are mapped under the scratch directory; a file
 * named "linux-sample.txt" is created there beforehand to exercise file reads.
 */
#define _DEFAULT_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#include "exec/legacy_compat.h"
#include "legacy/legacy_elf.h"
#include "legacy/stack.h"
#include "legacy/legacy_isa.h"
#include "legacy/dispatch.h"
#include "legacy/linux_syscall.h"

typedef struct HarnessMapping {
	uint32_t address;
	uint32_t length;
	uint32_t protection;
	int active;
} HarnessMapping_t;

#define HARNESS_MAX_MAPPINGS 32u

/* The runner splits the arena the same way legacy/library.c does: the
 * heap grows up to LEGACY_HEAP_LIMIT, mmap regions occupy the space between
 * LEGACY_MMAP_BASE and the stack. */
#define LEGACY_HEAP_LIMIT (LEGACY_MMAP_BASE - 1u)

typedef struct Runner {
	uint8_t *arena;         /* [LEGACY_BASE_ADDRESS, LEGACY_STACK_TOP) */
	uint32_t arena_size;
	uint32_t heap_break;    /* guest program break (brk) */
	uint32_t map_cursor;    /* next free address for mmap */
	HarnessMapping_t mappings[HARNESS_MAX_MAPPINGS];
	char scratch[512];
	int exit_code;
	int exited;
	uint64_t instructions;
} Runner;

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
	/* Enforce mmap region bounds/protection exactly as the kernel does: a
	 * mapping is only reachable inside its own capability, and the arena's
	 * plain range does not extend into a mapping. */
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

static int HarnessOpen(void *owner, const char *path, uint32_t mode)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	if (path[0] == '/')
		snprintf(full, sizeof(full), "%s%s", runner->scratch, path);
	else
		snprintf(full, sizeof(full), "%s/%s", runner->scratch, path);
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
	return fd;
}

static int64_t HarnessRead(void *owner, int handle, void *buffer, uint64_t length)
{
	(void)owner;
	ssize_t n = read(handle, buffer, length);
	return n < 0 ? -LINUX_EIO : n;
}

static int64_t HarnessWrite(void *owner, int handle, const void *buffer, uint64_t length)
{
	(void)owner;
	/* fd 1 and 2 are the guest's stdout/stderr: replay to the host. */
	if (handle == 1 || handle == 2)
	{
		ssize_t n = write(handle == 1 ? STDOUT_FILENO : STDERR_FILENO, buffer, length);
		return n < 0 ? -LINUX_EIO : n;
	}
	ssize_t n = write(handle, buffer, length);
	return n < 0 ? -LINUX_EIO : n;
}

static int64_t HarnessSeek(void *owner, int handle, int64_t offset, int origin)
{
	(void)owner;
	off_t r = lseek(handle, offset, origin);
	return r < 0 ? -LINUX_EIO : r;
}

static int HarnessDirClose(int handle);

static int HarnessClose(void *owner, int handle)
{
	(void)owner;
	if (handle <= 2)
		return 0; /* Do not close the harness's own stdio. */
	if (handle >= 0x1000)
		return HarnessDirClose(handle);
	return close(handle) == 0 ? 0 : -LINUX_EBADF;
}

/* Directory handles live in a small table addressed by a handle >= 0x1000 so
 * they cannot collide with host file descriptors. */
#define HARNESS_DIR_BASE 0x1000
#define HARNESS_MAX_DIRS 32u
static DIR *HarnessDirTable[HARNESS_MAX_DIRS];

static int HarnessDirClose(int handle)
{
	if (handle < HARNESS_DIR_BASE || handle >= HARNESS_DIR_BASE + (int)HARNESS_MAX_DIRS)
		return -LINUX_EBADF;
	DIR *directory = HarnessDirTable[handle - HARNESS_DIR_BASE];
	if (!directory)
		return -LINUX_EBADF;
	HarnessDirTable[handle - HARNESS_DIR_BASE] = NULL;
	return closedir(directory) == 0 ? 0 : -LINUX_EBADF;
}

static int HarnessDeleteDir(void *owner, const char *path)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	snprintf(full, sizeof(full), "%s%s", runner->scratch, path);
	return rmdir(full) == 0 ? 0 : -LINUX_EIO;
}

static int HarnessOpenDir(void *owner, const char *path)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	snprintf(full, sizeof(full), "%s%s", runner->scratch, path);
	DIR *directory = opendir(full);
	if (!directory)
		return errno == ENOENT ? -LINUX_ENOENT : -LINUX_EIO;
	for (unsigned i = 0; i < HARNESS_MAX_DIRS; i++)
	{
		if (!HarnessDirTable[i])
		{
			HarnessDirTable[i] = directory;
			return (int)(HARNESS_DIR_BASE + i);
		}
	}
	closedir(directory);
	return -LINUX_EMFILE;
}

static int HarnessReadDir(void *owner, int handle, char *name, size_t capacity)
{
	(void)owner;
	if (handle < HARNESS_DIR_BASE || handle >= HARNESS_DIR_BASE + (int)HARNESS_MAX_DIRS)
		return -LINUX_ENOTDIR;
	DIR *directory = HarnessDirTable[handle - HARNESS_DIR_BASE];
	if (!directory)
		return -LINUX_EBADF;
	struct dirent *entry = readdir(directory);
	if (!entry)
		return 0;
	snprintf(name, capacity, "%s", entry->d_name);
	return 1;
}

static int HarnessDelete(void *owner, const char *path)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	snprintf(full, sizeof(full), "%s%s", runner->scratch, path);
	return unlink(full) == 0 ? 0 : -LINUX_ENOENT;
}

static int HarnessCreateDir(void *owner, const char *path)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	snprintf(full, sizeof(full), "%s%s", runner->scratch, path);
	return mkdir(full, 0755) == 0 ? 0 : -LINUX_EIO;
}

static int HarnessStatPath(void *owner, const char *path, uint32_t *mode, uint64_t *size)
{
	Runner *runner = (Runner *)owner;
	char full[768];
	snprintf(full, sizeof(full), "%s%s", runner->scratch, path);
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

static uint32_t HarnessHeapEnd(void *owner)
{
	return ((Runner *)owner)->heap_break;
}

static uint32_t HarnessHeapSet(void *owner, uint32_t address)
{
	Runner *runner = (Runner *)owner;
	/* The heap lives below the mmap region (LEGACY_HEAP_LIMIT), above the image. */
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
	s.exit = HarnessExit;
	s.owner = runner;
	return s;
}

int main(int argc, char **argv)
{
	if (argc < 2)
	{
		fprintf(stderr, "usage: %s <sample.elf> [scratch-dir]\n", argv[0]);
		return 2;
	}
	FILE *file = fopen(argv[1], "rb");
	if (!file)
	{
		perror("open sample");
		return 2;
	}
	fseek(file, 0, SEEK_END);
	long file_size = ftell(file);
	fseek(file, 0, SEEK_SET);
	if (file_size <= 0 || file_size > (long)LEGACY_ELF_MAX_FILE)
	{
		fprintf(stderr, "sample size out of range: %ld\n", file_size);
		return 2;
	}
	uint8_t *image = (uint8_t *)malloc((size_t)file_size);
	if (!image || fread(image, 1, (size_t)file_size, file) != (size_t)file_size)
	{
		fprintf(stderr, "cannot read sample\n");
		return 2;
	}
	fclose(file);

	LegacyImage_t parsed;
	if (!LegacyElfParse(image, (size_t)file_size, &parsed))
	{
		fprintf(stderr, "sample is not a valid legacy ELF32 RISC-V image\n");
		return 2;
	}
	uint32_t personality = LEGACY_PERSONALITY_LINUX;
	printf("sample: entry=0x%x segments=%u personality=%s\n", parsed.entry,
		parsed.segment_count, "LINUX");
	/* A static Linux binary has no PT_INTERP/PT_DYNAMIC, so auto-sniff cannot
	 * tell it from an Amiga image. This runner is specifically for Linux
	 * samples; a launcher passes the personality explicitly too. */

	Runner runner;
	memset(&runner, 0, sizeof(runner));
	runner.arena_size = (uint32_t)(LEGACY_STACK_TOP - LEGACY_BASE_ADDRESS);
	/* Reserve the address space without committing it; guest pages are
	 * faulted in on first touch. */
	runner.arena = (uint8_t *)mmap(NULL, runner.arena_size, PROT_READ | PROT_WRITE,
		MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
	if (runner.arena == MAP_FAILED)
	{
		perror("mmap arena");
		return 2;
	}
	memset(runner.arena, 0, 0x1000); /* touch the first page only */

	for (unsigned i = 0; i < parsed.segment_count; i++)
	{
		const LegacySegment_t *segment = &parsed.segments[i];
		uint32_t offset = segment->vaddr - LEGACY_BASE_ADDRESS;
		if (offset + segment->filesz > runner.arena_size)
		{
			fprintf(stderr, "segment outside arena\n");
			return 2;
		}
		memcpy(runner.arena + offset, image + segment->offset, segment->filesz);
		/* BSS beyond filesz is already zeroed by mmap. */
	}
	/* Place the program header table in the arena for AT_PHDR (musl reads
	 * PT_TLS from it to initialise its thread pointer). */
	uint32_t phdr_address = LegacyElfPlacePhdrs(runner.arena, runner.arena_size,
		image, &parsed, &parsed.load_high);
	free(image);

	/* The initial program break sits just above the loaded image, aligned. */
	runner.heap_break = (parsed.load_high + 15u) & ~15u;

	/* Prepare the scratch directory and a file the sample can read. */
	if (argc >= 3)
		snprintf(runner.scratch, sizeof(runner.scratch), "%s", argv[2]);
	else
	{
		snprintf(runner.scratch, sizeof(runner.scratch), "/tmp/legacy-sample-XXXXXX");
		if (!mkdtemp(runner.scratch))
		{
			perror("mkdtemp");
			return 2;
		}
	}
	char sample_path[768];
	snprintf(sample_path, sizeof(sample_path), "%s/linux-sample.txt", runner.scratch);
	FILE *sample = fopen(sample_path, "w");
	if (sample)
	{
		fputs("hello from a file read through the Linux personality\n", sample);
		fclose(sample);
	}
	/* Also prepare the chat sample's configuration file. */
	snprintf(sample_path, sizeof(sample_path), "%s/chat-config.txt", runner.scratch);
	FILE *config = fopen(sample_path, "w");
	if (config)
	{
		fputs("ada\n", config);
		fclose(config);
	}

	LegacyCpu_t cpu;
	memset(&cpu, 0, sizeof(cpu));
	cpu.pc = parsed.entry;
	cpu.personality = personality;
	/* Lay out the Linux initial stack (argc/argv/auxv) inside the arena. */
	{
		static const char program_name[] = "sample";
		const char *argv0[] = { program_name };
		LegacyAuxv_t auxv = { 0 };
		auxv.phdr = phdr_address;
		auxv.phnum = parsed.phdr_count;
		auxv.phent = parsed.phdr_entry;
		auxv.pagesz = LEGACY_PAGE_SIZE;
		auxv.entry = parsed.entry;
		cpu.x[2] = LegacySetupStack(runner.arena, runner.arena_size, personality, 1, argv0, &auxv);
		if (!cpu.x[2])
		{
			fprintf(stderr, "cannot lay out the guest stack\n");
			return 2;
		}
	}
	LegacyBus_t bus = { ArenaMap, &runner };
	LegacyGuestMemory_t guest = { ArenaMap, &runner };
	LegacyHostServices_t services = MakeHarness(&runner);

	/* Run up to a generous instruction budget; the sample should exit quickly. */
	const uint64_t limit = 20u * 1000u * 1000u;
	int step = LEGACY_STEP_OK;
	for (uint64_t done = 0; done < limit && !runner.exited; done += 8192)
	{
		step = LegacyCpuRun(&cpu, &bus, 8192);
		if (step == LEGACY_STEP_YIELD)
		{
			if (getenv("TRACE_SYSCALLS")) fprintf(stderr, "[sys %u] a0=%x a1=%x a2=%x tp=%x\n", cpu.x[17], cpu.x[10], cpu.x[11], cpu.x[12], cpu.x[4]);
			if (cpu.personality == LEGACY_PERSONALITY_LINUX)
				LinuxDispatchSyscall(cpu.x, &guest, &services);
			else
				LegacyDispatchSyscall(cpu.x, &guest, &services);
		}
		else if (step == LEGACY_STEP_ILLEGAL)
		{
			fprintf(stderr, "guest illegal instruction at pc=0x%x\n", cpu.pc);
			return 1;
		}
		else if (step == LEGACY_STEP_FAULT)
		{
			fprintf(stderr, "guest memory fault at pc=0x%x (a0=0x%x a1=0x%x a2=0x%x a3=0x%x sp=0x%x)\n",
				cpu.pc, cpu.x[10], cpu.x[11], cpu.x[12], cpu.x[13], cpu.x[2]);
			return 1;
		}
		runner.instructions += 8192;
	}
	if (!runner.exited)
	{
		fprintf(stderr, "sample did not exit within %llu instructions (pc=0x%x)\n",
			(unsigned long long)limit, cpu.pc);
		return 1;
	}
	printf("sample exited with status %d after ~%llu instructions\n",
		runner.exit_code, (unsigned long long)runner.instructions);
	munmap(runner.arena, runner.arena_size);
	return 0;
}
