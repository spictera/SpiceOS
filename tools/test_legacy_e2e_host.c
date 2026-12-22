/* End-to-end host test for the hybrid legacy compartment loop:
 * - build a tiny ELF32 RISC-V image that issues a DOS write and exits,
 * - parse it with LegacyElfParse,
 * - run the RV32IM interpreter with the legacy dispatcher bound,
 * - check the recorded DOS output and the exit code.
 * This mirrors what libraries/legacy_library.c does in the kernel. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "exec/legacy_compat.h"
#include "exec/legacy_elf.h"
#include "exec/legacy_isa.h"
#include "libraries/legacy_dispatch.h"
#include "libraries/linux_syscall.h"

typedef struct Arena {
	uint8_t memory[8192];
	int written;
	char text[64];
	int exit_code;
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
	(void)owner; (void)path; (void)mode; return 9;
}
static int64_t WriteStub(void *owner, int handle, const void *buffer, uint64_t length)
{
	Arena *a = (Arena *)owner;
	(void)handle;
	uint64_t n = length < sizeof(a->text) - 2 ? length : sizeof(a->text) - 2;
	memcpy(a->text + a->written, buffer, (size_t)n);
	a->written += (int)n;
	a->text[a->written] = 0;
	return (int64_t)length;
}
static int CloseStub(void *owner, int handle) { (void)owner; (void)handle; return 0; }
static int ExitStub(void *owner, int code) { ((Arena *)owner)->exit_code = code; return 0; }

static LegacyHostServices_t MakeServices(Arena *arena)
{
	LegacyHostServices_t s = { 0 };
	s.open_file = OpenStub;
	s.write_file = WriteStub;
	s.close_file = CloseStub;
	s.exit = ExitStub;
	s.owner = arena;
	return s;
}

static uint32_t enc_i(uint32_t op, uint32_t rd, uint32_t f3, uint32_t rs1, uint32_t imm)
{
	return op | (rd << 7) | (f3 << 12) | (rs1 << 15) | ((uint32_t)(imm & 0xFFF) << 20);
}
static uint32_t enc_s(uint32_t op, uint32_t f3, uint32_t rs1, uint32_t rs2, uint32_t imm) __attribute__((unused));
static uint32_t enc_s(uint32_t op, uint32_t f3, uint32_t rs1, uint32_t rs2, uint32_t imm)
{
	return op | (((imm & 0xFE0) >> 5) << 25) | ((imm & 0x1F) << 7) | (f3 << 12) |
		(rs1 << 15) | (rs2 << 20);
}

/* Assemble a program that writes "hi" to file handle 9, then exits 42. */
static uint32_t Assemble(uint8_t *memory, uint32_t base)
{
	/* data string at base + 0x400 */
	memcpy(memory + 0x400, "hi", 2);
	uint32_t p = 0, count = 0;
	uint32_t a = base + 0x400;
#define EMI(insn) do { uint32_t v = (insn); memory[p] = (uint8_t)v; memory[p+1] = (uint8_t)(v>>8); memory[p+2] = (uint8_t)(v>>16); memory[p+3] = (uint8_t)(v>>24); p += 4; count++; } while (0)
	/* li a0, 9 (handle) */
	EMI(enc_i(0x13, 10, 0, 0, 9));
	/* load the absolute guest address of the data string into a1 */
	uint32_t hi = (a + 0x800) & 0xFFFFF000u;
	uint32_t lo = a - hi;
	if (lo >= 0x800) { lo -= 0x1000; hi += 0x1000; }
	EMI(0x37u | (11 << 7) | hi);             /* lui a1, hi */
	EMI(enc_i(0x13, 11, 0, 11, (uint32_t)(int32_t)lo)); /* addi a1,a1,lo */
	/* li a2, 2 (length) */
	EMI(enc_i(0x13, 12, 0, 0, 2));
	/* li a6, 16 (DOS_WRITE) */
	EMI(enc_i(0x13, 16, 0, 0, 16));
	/* li t6, 2 (LIB_DOS) */
	EMI(enc_i(0x13, 31, 0, 0, 2));
	/* ecall */
	EMI(0x00000073u);
	/* li a0, 42 */
	EMI(enc_i(0x13, 10, 0, 0, 42));
	/* li a6, 3 (COMPAT_EXIT) */
	EMI(enc_i(0x13, 16, 0, 0, 3));
	/* li t6, 5 (LIB_LEGACY) */
	EMI(enc_i(0x13, 31, 0, 0, 5));
	/* ecall */
	EMI(0x00000073u);
	/* infinite loop */
	EMI(0x0000006Fu);
#undef EMI
	return count;
}

static void EmitElf(uint8_t *file, uint32_t entry, uint32_t vaddr, uint32_t filesz, size_t *out_len)
{
	memset(file, 0, 4096);
	LegacyElf32_Ehdr eh = { 0 };
	eh.ident[0] = 0x7F; eh.ident[1] = 'E'; eh.ident[2] = 'L'; eh.ident[3] = 'F';
	eh.ident[4] = LEGACY_ELFCLASS32; eh.ident[5] = LEGACY_ELFDATA2LSB;
	eh.ident[6] = 1;
	eh.type = LEGACY_ET_EXEC; eh.machine = LEGACY_EM_RISCV; eh.version = 1;
	eh.entry = entry; eh.phoff = sizeof(LegacyElf32_Ehdr);
	eh.ehsize = sizeof(LegacyElf32_Ehdr); eh.phentsize = sizeof(LegacyElf32_Phdr);
	eh.phnum = 1;
	memcpy(file, &eh, sizeof(eh));
	LegacyElf32_Phdr ph = { 0 };
	ph.type = LEGACY_PT_LOAD; ph.offset = 0x100;
	ph.vaddr = vaddr; ph.filesz = filesz; ph.memsz = filesz;
	ph.flags = LEGACY_PF_R | LEGACY_PF_X;
	memcpy(file + sizeof(eh), &ph, sizeof(ph));
	*out_len = 0x100 + filesz;
}

int main(void)
{
	Arena arena;
	memset(&arena, 0, sizeof(arena));
	/* The interpreter sees guest memory starting at LEGACY_BASE_ADDRESS; the
	 * ELF text is loaded at that address. */
	uint32_t base = LEGACY_BASE_ADDRESS;
	uint32_t instructions = Assemble(arena.memory, base);

	uint8_t file[4096];
	size_t length = 0;
	EmitElf(file, base, base, instructions * 4, &length);
	memcpy(file + 0x100, arena.memory, instructions * 4);

	LegacyImage_t image;
	assert(LegacyElfParse(file, length, &image));
	assert(image.entry == base);

	LegacyCpu_t cpu = { 0 };
	cpu.pc = image.entry;
	cpu.x[2] = LEGACY_STACK_TOP;
	cpu.personality = LEGACY_PERSONALITY_AMIGA;
	LegacyBus_t bus = { ArenaMap, &arena };
	LegacyGuestMemory_t guest = { ArenaMap, &arena };
	LegacyHostServices_t services = MakeServices(&arena);

	int exited = 0;
	for (int iterations = 0; iterations < 100 && !exited; iterations++)
	{
		int step = LegacyCpuRun(&cpu, &bus, 1024);
		if (step == LEGACY_STEP_YIELD)
		{
			/* Amiga personality: family is in t6, function in a6. */
			LegacyDispatchSyscall(cpu.x, &guest, &services);
			if (arena.exit_code == 42)
				exited = 1;
		}
		else
			assert(step == LEGACY_STEP_OK || step == LEGACY_STEP_BUDGET);
	}
	assert(exited);
	assert(strcmp(arena.text, "hi") == 0);
	assert(arena.exit_code == 42);
	puts("PASS: E2E legacy guest issues DOS write and compat exit via ecall");

	/* Now run a Linux-personality guest in its own compartment/arena and check
	 * that the interpreter leaves a7 (= exit_group) intact for dispatch. */
	Arena linux_arena;
	memset(&linux_arena, 0, sizeof(linux_arena));
	uint32_t linux_instructions = 0;
	{
		/* li a0, 7; li a7, 94 (exit_group); ecall; j . */
		uint8_t *m = linux_arena.memory;
		uint32_t p = 0;
#define EMI_EL(insn) do { uint32_t v = (insn); m[p] = (uint8_t)v; m[p+1] = (uint8_t)(v>>8); m[p+2] = (uint8_t)(v>>16); m[p+3] = (uint8_t)(v>>24); p += 4; linux_instructions++; } while (0)
		EMI_EL(enc_i(0x13, 10, 0, 0, 7));      /* li a0, 7 */
		EMI_EL(enc_i(0x13, 17, 0, 0, 94));     /* li a7, 94 */
		EMI_EL(0x00000073u);                    /* ecall */
		EMI_EL(0x0000006Fu);                    /* j . */
#undef EMI_EL
	}
	uint8_t linux_file[4096];
	size_t linux_length = 0;
	EmitElf(linux_file, LEGACY_BASE_ADDRESS, LEGACY_BASE_ADDRESS, linux_instructions * 4, &linux_length);
	memcpy(linux_file + 0x100, linux_arena.memory, linux_instructions * 4);
	LegacyCpu_t linux_cpu = { 0 };
	linux_cpu.pc = LEGACY_BASE_ADDRESS;
	linux_cpu.x[2] = LEGACY_STACK_TOP;
	linux_cpu.personality = LEGACY_PERSONALITY_LINUX;
	LegacyBus_t linux_bus = { ArenaMap, &linux_arena };
	LegacyGuestMemory_t linux_guest = { ArenaMap, &linux_arena };
	LegacyHostServices_t linux_services = MakeServices(&linux_arena);
	int linux_exited = 0;
	for (int iterations = 0; iterations < 10 && !linux_exited; iterations++)
	{
		int step = LegacyCpuRun(&linux_cpu, &linux_bus, 1024);
		assert(step == LEGACY_STEP_YIELD || step == LEGACY_STEP_BUDGET);
		if (step == LEGACY_STEP_YIELD)
		{
			assert(linux_cpu.x[17] == 94);           /* a7 preserved for Linux */
			assert(linux_cpu.x[31] == 0);            /* Amiga t6 is unused here */
			LinuxDispatchSyscall(linux_cpu.x, &linux_guest, &linux_services);
			if (linux_arena.exit_code == 7)
				linux_exited = 1;
		}
	}
	assert(linux_exited);
	puts("PASS: E2E Linux-personality guest keeps a7 intact and exits via exit_group");
	return 0;
}
