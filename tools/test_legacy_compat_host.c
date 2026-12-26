/* Host tests for the hybrid legacy RISC-V compartment pieces:
 * the ELF32 reader and the RV32IM interpreter. These run on the build host,
 * so they exercise the exact logic the kernel uses without QEMU. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "exec/legacy_compat.h"
#include "legacy/legacy_elf.h"
#include "legacy/legacy_isa.h"

/* --- tiny guest memory bus over a flat array ---------------------------- */
typedef struct Flat {
	uint8_t *base;
	uint32_t size;
} Flat;
static void *FlatMap(void *owner, uint32_t addr, uint32_t size, int write)
{
	Flat *f = (Flat *)owner;
	if (addr < LEGACY_BASE_ADDRESS || addr >= LEGACY_BASE_ADDRESS + f->size)
		return NULL;
	uint32_t offset = addr - LEGACY_BASE_ADDRESS;
	if (size > f->size - offset)
		return NULL;
	(void)write;
	return f->base + offset;
}

static uint32_t enc_i(uint32_t opcode, uint32_t rd, uint32_t f3, uint32_t rs1, uint32_t imm)
{
	return opcode | (rd << 7) | (f3 << 12) | (rs1 << 15) | ((uint32_t)(imm & 0xFFF) << 20);
}
static uint32_t enc_u(uint32_t opcode, uint32_t rd, uint32_t imm20) __attribute__((unused));
static uint32_t enc_u(uint32_t opcode, uint32_t rd, uint32_t imm20)
{
	return opcode | (rd << 7) | (imm20 & 0xFFFFF000u);
}
static uint32_t enc_r(uint32_t opcode, uint32_t rd, uint32_t f3, uint32_t rs1, uint32_t rs2, uint32_t f7)
{
	return opcode | (rd << 7) | (f3 << 12) | (rs1 << 15) | (rs2 << 20) | (f7 << 25);
}
static uint32_t enc_s(uint32_t opcode, uint32_t f3, uint32_t rs1, uint32_t rs2, uint32_t imm)
{
	uint32_t v = (imm & 0xFE0) >> 5 << 25;
	v |= (imm & 0x1F) << 7;
	return opcode | (v) | (f3 << 12) | (rs1 << 15) | (rs2 << 20);
}
static uint32_t enc_ecall(void) { return 0x00000073u; }

static void Emit(uint8_t *mem, uint32_t guest_addr, uint32_t insn)
{
	uint32_t off = guest_addr - LEGACY_BASE_ADDRESS;
	mem[off + 0] = (uint8_t)insn;
	mem[off + 1] = (uint8_t)(insn >> 8);
	mem[off + 2] = (uint8_t)(insn >> 16);
	mem[off + 3] = (uint8_t)(insn >> 24);
}

static void TestArithmetic(void)
{
	static _Alignas(16) uint8_t mem[4096];
	memset(mem, 0, sizeof(mem));
	Flat flat = { mem, sizeof(mem) };
	LegacyBus_t bus = { FlatMap, &flat };
	LegacyCpu_t cpu = { 0 };

	uint32_t p = LEGACY_BASE_ADDRESS;
	/* x1 = 7 ; x2 = 3 ; x3 = x1 + x2 ; x4 = x1 - x2 ; x5 = x3 * x1 */
	Emit(mem, p + 0,  enc_i(0x13, 1, 0, 0, 7));
	Emit(mem, p + 4,  enc_i(0x13, 2, 0, 0, 3));
	Emit(mem, p + 8,  enc_r(0x33, 3, 0, 1, 2, 0));
	Emit(mem, p + 12, enc_r(0x33, 4, 0, 1, 2, 0x20));
	Emit(mem, p + 16, enc_r(0x33, 5, 0, 3, 1, 1)); /* MUL */
	Emit(mem, p + 20, enc_i(0x13, 6, 2, 3, 10));   /* SLTI x6, x3, 10 -> 0 */
	Emit(mem, p + 24, enc_ecall());
	cpu.pc = p;

	int r = LegacyCpuRun(&cpu, &bus, 100);
	assert(r == LEGACY_STEP_YIELD);
	assert(cpu.x[1] == 7 && cpu.x[2] == 3 && cpu.x[3] == 10 && cpu.x[4] == 4);
	assert(cpu.x[5] == 70 && cpu.x[6] == 0);
	/* The interpreter must not synthesise any sentinel in a7 or elsewhere. */
	assert(cpu.x[17] == 0);
	assert(cpu.pc == p + 28);
	printf("PASS: RV32 arithmetic, multiply, branch-free compare, ecall yield\n");
}

static void TestMemoryAndStack(void)
{
	static _Alignas(16) uint8_t mem[4096];
	memset(mem, 0, sizeof(mem));
	Flat flat = { mem, sizeof(mem) };
	LegacyBus_t bus = { FlatMap, &flat };
	LegacyCpu_t cpu = { 0 };

	uint32_t p = LEGACY_BASE_ADDRESS;
	uint32_t data = LEGACY_BASE_ADDRESS + 0x800;
	/* addi x10, x0, 0x55 ; sw x10, 0(x11) ; lw x12, 0(x11) ; ecall */
	cpu.x[11] = data;
	Emit(mem, p + 0, enc_i(0x13, 10, 0, 0, 0x55));
	Emit(mem, p + 4, enc_s(0x23, 2, 11, 10, 0));
	Emit(mem, p + 8, enc_i(0x03, 12, 2, 11, 0));
	Emit(mem, p + 12, enc_ecall());
	/* store to out-of-range address must fault */
	cpu.pc = p;
	assert(LegacyCpuRun(&cpu, &bus, 100) == LEGACY_STEP_YIELD);
	assert(cpu.x[12] == 0x55);

	/* prepare a faulting load: x11 = size of arena (out of bounds) */
	uint32_t q = LEGACY_BASE_ADDRESS + 0x100;
	cpu.pc = q;
	cpu.x[5] = 0;
	Emit(mem, q + 0, enc_i(0x13, 11, 0, 0, (int)sizeof(mem))); /* x11 = 4096 */
	Emit(mem, q + 4, enc_i(0x03, 12, 2, 11, 0));               /* lw x12,0(x11) */
	Emit(mem, q + 8, enc_ecall());
	assert(LegacyCpuRun(&cpu, &bus, 10) == LEGACY_STEP_FAULT);
	printf("PASS: guest store/load within arena and bounds fault outside it\n");
}

static void TestIllegalAndJump(void)
{
	static _Alignas(16) uint8_t mem[4096];
	memset(mem, 0, sizeof(mem));
	Flat flat = { mem, sizeof(mem) };
	LegacyBus_t bus = { FlatMap, &flat };
	LegacyCpu_t cpu = { 0 };
	uint32_t p = LEGACY_BASE_ADDRESS;

	/* jal x1, +8 skips the illegal word at p+4: imm[10:1] lives in bits 30:21 */
	uint32_t jal = 0x6Fu | (1 << 7) | ((8u >> 1) << 21);
	Emit(mem, p + 0, jal);
	Emit(mem, p + 4, 0xFFFFFFFFu); /* would be illegal */
	Emit(mem, p + 8, enc_ecall());
	cpu.pc = p;
	assert(LegacyCpuRun(&cpu, &bus, 10) == LEGACY_STEP_YIELD);
	assert(cpu.x[1] == p + 4);
	assert(cpu.pc == p + 12);

	/* executing the illegal word halts with ILLEGAL */
	cpu.pc = p + 4;
	assert(LegacyCpuRun(&cpu, &bus, 4) == LEGACY_STEP_ILLEGAL);
	printf("PASS: JAL jumps over an illegal word; illegal encoding reported\n");
}

static uint8_t *BuildElf(uint32_t entry, uint32_t vaddr, uint32_t filesz, size_t *out_len)
{
	static uint8_t file[4096];
	memset(file, 0, sizeof(file));
	LegacyElf32_Ehdr eh = { 0 };
	eh.ident[0] = LEGACY_ELF_MAGIC0; eh.ident[1] = LEGACY_ELF_MAGIC1;
	eh.ident[2] = LEGACY_ELF_MAGIC2; eh.ident[3] = LEGACY_ELF_MAGIC3;
	eh.ident[4] = LEGACY_ELFCLASS32; eh.ident[5] = LEGACY_ELFDATA2LSB;
	eh.ident[6] = 1; eh.ident[7] = 0;
	eh.type = LEGACY_ET_EXEC; eh.machine = LEGACY_EM_RISCV; eh.version = 1;
	eh.entry = entry; eh.phoff = sizeof(LegacyElf32_Ehdr);
	eh.ehsize = sizeof(LegacyElf32_Ehdr); eh.phentsize = sizeof(LegacyElf32_Phdr);
	eh.phnum = 1;
	memcpy(file, &eh, sizeof(eh));
	LegacyElf32_Phdr ph = { 0 };
	ph.type = LEGACY_PT_LOAD; ph.offset = 0x100;
	ph.vaddr = vaddr; ph.filesz = filesz; ph.memsz = filesz + 0x20;
	ph.flags = LEGACY_PF_R | LEGACY_PF_X;
	memcpy(file + sizeof(eh), &ph, sizeof(ph));
	memset(file + 0x100, 0x13, filesz);
	*out_len = 0x100 + filesz;
	return file;
}

static void TestElf(void)
{
	size_t len = 0;
	uint8_t *file = BuildElf(LEGACY_BASE_ADDRESS + 0x100, LEGACY_BASE_ADDRESS, 0x200, &len);
	assert(LegacyElfHeaderValid(file, len));
	assert(LegacyImageRecognised(file, len));
	LegacyImage_t image;
	assert(LegacyElfParse(file, len, &image));
	assert(image.entry == LEGACY_BASE_ADDRESS + 0x100);
	assert(image.segment_count == 1);
	assert(image.load_low == LEGACY_BASE_ADDRESS);
	assert(image.load_high == LEGACY_BASE_ADDRESS + 0x220);

	/* CHERI-flagged images are owned by program.library, not legacy.library. */
	uint8_t *cheri = BuildElf(LEGACY_BASE_ADDRESS + 0x100, LEGACY_BASE_ADDRESS, 0x200, &len);
	cheri[36] = 0; cheri[37] = 0; cheri[38] = 0x01; /* flags = 0x00010000 */
	assert(!LegacyElfHeaderValid(cheri, len));
	assert(!LegacyImageRecognised(cheri, len));

	/* Truncated file and an entry outside the image are rejected. */
	file = BuildElf(LEGACY_BASE_ADDRESS + 0x100, LEGACY_BASE_ADDRESS, 0x200, &len);
	assert(!LegacyElfParse(file, 0x10, &image));
	file = BuildElf(LEGACY_BASE_ADDRESS + 0x9000, LEGACY_BASE_ADDRESS, 0x200, &len);
	assert(!LegacyElfParse(file, len, &image));
	printf("PASS: ELF32 identification, parsing, CHERI exclusion and malformed rejection\n");
}

static void TestZicntrCsrs(void)
{
	uint8_t memory[256];
	memset(memory, 0, sizeof(memory));
	Flat bus = { memory, sizeof(memory) };
	LegacyBus_t lbus = { FlatMap, &bus };
	/* csrrs a0, cycle (0xC00), x0  -> 0xC0002573
	 * csrrs a1, time  (0xC01), x0  -> 0xC01025F3
	 * csrrs a2, instreth (0xC82), x0 -> 0xC8202673
	 * ecall -> 0x00000073 */
	uint32_t program[] = {
		0xC0002573u,
		0xC01025F3u,
		0xC8202673u,
		0x00000073u,
	};
	memcpy(memory, program, sizeof(program));
	LegacyCpu_t cpu = { 0 };
	cpu.pc = LEGACY_BASE_ADDRESS;
	cpu.instructions = UINT64_C(0x0000000200000010);
	assert(LegacyCpuRun(&cpu, &lbus, 16) == LEGACY_STEP_YIELD);
	assert(cpu.x[10] == 0x00000010u); /* cycle */
	assert(cpu.x[11] == 0x00000011u); /* time after 1 retired instruction */
	assert(cpu.x[12] == 0x00000002u); /* instreth */

	/* Attempt to write a read-only counter via csrrs with nonzero rs1 -> illegal. */
	uint32_t bad = 0xC0052573u; /* csrrs a0, cycle, a0 */
	memcpy(memory, &bad, sizeof(bad));
	cpu.pc = LEGACY_BASE_ADDRESS;
	cpu.x[10] = 1;
	assert(LegacyCpuRun(&cpu, &lbus, 4) == LEGACY_STEP_ILLEGAL);
	puts("PASS: Zicntr read-only CSR reads and write rejection");
}

int main(void)
{
	TestArithmetic();
	TestMemoryAndStack();
	TestIllegalAndJump();
	TestElf();
	TestZicntrCsrs();
	puts("PASS: hybrid legacy RISC-V compartment host tests");
	return 0;
}
