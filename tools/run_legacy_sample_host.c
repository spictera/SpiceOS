/* Host runner for a Linux-personality legacy ELF32 sample.
 *
 * This mirrors libraries/legacy_library.c's Linux compartment loop on the
 * build host so the sample can be run and asserted without QEMU:
 *   - parse the ELF32 image with LegacyElfParse,
 *   - copy its PT_LOAD segments into an arena at LEGACY_BASE_ADDRESS,
 *   - run the RV32IM interpreter (exec/legacy_isa.c) with the Linux syscall
 *     dispatcher (libraries/linux_syscall.c) bound to real host files,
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
#include <sys/stat.h>
#include <unistd.h>

#include "exec/legacy_compat.h"
#include "exec/legacy_elf.h"
#include "exec/legacy_isa.h"
#include "libraries/legacy_dispatch.h"
#include "libraries/linux_syscall.h"

typedef struct Runner {
	uint8_t *arena;         /* [LEGACY_BASE_ADDRESS, LEGACY_STACK_TOP) */
	uint32_t arena_size;
	uint32_t heap_break;    /* guest program break (brk) */
	char scratch[512];
	int exit_code;
	int exited;
	uint64_t instructions;
} Runner;

static void *ArenaMap(void *owner, uint32_t address, uint32_t size, int write)
{
	Runner *runner = (Runner *)owner;
	(void)write;
	if (address < LEGACY_BASE_ADDRESS || address >= LEGACY_BASE_ADDRESS + runner->arena_size)
		return NULL;
	uint32_t offset = address - LEGACY_BASE_ADDRESS;
	if (size > runner->arena_size - offset)
		return NULL;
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

static int HarnessClose(void *owner, int handle)
{
	(void)owner;
	if (handle <= 2)
		return 0; /* Do not close the harness's own stdio. */
	return close(handle) == 0 ? 0 : -LINUX_EBADF;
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
	/* The heap lives below the guest stack, above the loaded image. */
	uint32_t limit = LEGACY_STACK_TOP - LEGACY_STACK_SIZE;
	if (address < runner->heap_break || address > limit)
		return runner->heap_break;
	runner->heap_break = address;
	return address;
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
	s.heap_end = HarnessHeapEnd;
	s.heap_set = HarnessHeapSet;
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
	cpu.x[2] = (uint32_t)LEGACY_STACK_TOP; /* sp */
	cpu.personality = personality;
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
			fprintf(stderr, "guest memory fault at pc=0x%x\n", cpu.pc);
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
