#include "legacy_isa.h"
#include <stddef.h>

/* RV32IM interpreter for the hybrid legacy compartment.
 *
 * The interpreter is intentionally self-contained and free of CHERI intrinsics
 * so the exact same code runs on the host in unit tests and in the kernel.
 * Memory is reached only through LegacyBus_t::map(), which performs the
 * bounds/ownership check against the compartment capability in the kernel.
 */

static inline uint32_t SignExtend(uint32_t value, unsigned bits)
{
	uint32_t shift = 32u - bits;
	return (uint32_t)((int32_t)(value << shift) >> shift);
}

static inline uint32_t Read32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
		((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static inline void Write32(uint8_t *p, uint32_t v)
{
	p[0] = (uint8_t)v;
	p[1] = (uint8_t)(v >> 8);
	p[2] = (uint8_t)(v >> 16);
	p[3] = (uint8_t)(v >> 24);
}

/* Instruction fetch/load helpers. Each returns 0 on a bounds fault. */
static int GuestRead(LegacyCpu_t *cpu, const LegacyBus_t *bus, uint32_t addr, uint32_t size, uint32_t *out)
{
	/* Misaligned accesses are rejected so guest behaviour is deterministic;
	 * compilers for RV32IM must emit aligned accesses. */
	if (addr & (size - 1u))
		return 0;
	void *p = bus->map(bus->owner, addr, size, 0);
	if (!p)
		return 0;
	const uint8_t *b = (const uint8_t *)p;
	if (size == 1) *out = b[0];
	else if (size == 2) *out = (uint32_t)b[0] | ((uint32_t)b[1] << 8);
	else *out = Read32(b);
	(void)cpu;
	return 1;
}

static int GuestWrite(LegacyCpu_t *cpu, const LegacyBus_t *bus, uint32_t addr, uint32_t size, uint32_t value)
{
	if (addr & (size - 1u))
		return 0;
	void *p = bus->map(bus->owner, addr, size, 1);
	if (!p)
		return 0;
	uint8_t *b = (uint8_t *)p;
	if (size == 1) b[0] = (uint8_t)value;
	else if (size == 2) { b[0] = (uint8_t)value; b[1] = (uint8_t)(value >> 8); }
	else Write32(b, value);
	(void)cpu;
	return 1;
}

static inline uint32_t Rd(const LegacyCpu_t *cpu, unsigned r)
{
	return r ? cpu->x[r] : 0;
}

static inline void Wr(LegacyCpu_t *cpu, unsigned r, uint32_t v)
{
	if (r) cpu->x[r] = v;
}

/* M extension: 32x32 -> low 64 multiply helpers. */
static uint64_t MulHighUnsigned(uint32_t a, uint32_t b) { return (uint64_t)a * b; }
static int64_t MulHighSigned(int32_t a, int32_t b) { return (int64_t)a * b; }

static uint32_t DivU32(uint32_t a, uint32_t b)
{
	if (b == 0) return UINT32_MAX;
	return a / b;
}
static uint32_t RemU32(uint32_t a, uint32_t b)
{
	if (b == 0) return a;
	return a % b;
}
static uint32_t DivS32(uint32_t a, uint32_t b)
{
	int32_t sa = (int32_t)a, sb = (int32_t)b;
	if (sb == 0) return UINT32_MAX;
	if (sa == INT32_MIN && sb == -1) return (uint32_t)INT32_MIN;
	return (uint32_t)(sa / sb);
}
static uint32_t RemS32(uint32_t a, uint32_t b)
{
	int32_t sa = (int32_t)a, sb = (int32_t)b;
	if (sb == 0) return a;
	if (sa == INT32_MIN && sb == -1) return 0;
	return (uint32_t)(sa % sb);
}

/* Execute one 32-bit RV32 instruction. Returns LEGACY_STEP_OK or an error. */
static int Step(LegacyCpu_t *cpu, const LegacyBus_t *bus, uint32_t insn)
{
	unsigned opcode = insn & 0x7Fu;
	unsigned rd  = (insn >> 7) & 0x1Fu;
	unsigned f3  = (insn >> 12) & 0x7u;
	unsigned rs1 = (insn >> 15) & 0x1Fu;
	unsigned rs2 = (insn >> 20) & 0x1Fu;
	unsigned f7  = (insn >> 25) & 0x7Fu;
	uint32_t a = Rd(cpu, rs1), b = Rd(cpu, rs2);
	uint32_t next = cpu->pc + 4u;

	switch (opcode)
	{
		case 0x37u: /* LUI */
			Wr(cpu, rd, insn & 0xFFFFF000u);
			break;
		case 0x17u: /* AUIPC */
			Wr(cpu, rd, cpu->pc + (insn & 0xFFFFF000u));
			break;
		case 0x6Fu: /* JAL */
		{
			uint32_t imm = ((insn >> 31) & 1u) << 20;
			imm |= ((insn >> 21) & 0x3FFu) << 1;
			imm |= ((insn >> 20) & 1u) << 11;
			imm |= ((insn >> 12) & 0xFFu) << 12;
			imm = SignExtend(imm, 21);
			Wr(cpu, rd, cpu->pc + 4u);
			next = cpu->pc + imm;
			break;
		}
		case 0x67u: /* JALR */
		{
			uint32_t imm = SignExtend((insn >> 20) & 0xFFFu, 12);
			uint32_t target = (a + imm) & ~1u;
			Wr(cpu, rd, cpu->pc + 4u);
			next = target;
			break;
		}
		case 0x63u: /* BRANCH */
		{
			uint32_t imm = ((insn >> 31) & 1u) << 12;
			imm |= ((insn >> 7) & 1u) << 11;
			imm |= ((insn >> 25) & 0x3Fu) << 5;
			imm |= ((insn >> 8) & 0xFu) << 1;
			imm = SignExtend(imm, 13);
			int take;
			switch (f3)
			{
				case 0: take = a == b; break;               /* BEQ */
				case 1: take = a != b; break;               /* BNE */
				case 4: take = (int32_t)a < (int32_t)b; break;  /* BLT */
				case 5: take = (int32_t)a >= (int32_t)b; break; /* BGE */
				case 6: take = a < b; break;                /* BLTU */
				case 7: take = a >= b; break;               /* BGEU */
				default: return LEGACY_STEP_ILLEGAL;
			}
			if (take) next = cpu->pc + imm;
			break;
		}
		case 0x03u: /* LOAD */
		{
			uint32_t imm = SignExtend((insn >> 20) & 0xFFFu, 12);
			uint32_t addr = a + imm;
			uint32_t raw = 0;
			uint32_t size;
			switch (f3)
			{
				case 0: size = 1; break; /* LB */
				case 1: size = 2; break; /* LH */
				case 2: size = 4; break; /* LW */
				case 4: size = 1; break; /* LBU */
				case 5: size = 2; break; /* LHU */
				default: return LEGACY_STEP_ILLEGAL;
			}
			if (!GuestRead(cpu, bus, addr, size, &raw))
				return LEGACY_STEP_FAULT;
			if (f3 == 0) raw = SignExtend(raw, 8);
			else if (f3 == 1) raw = SignExtend(raw, 16);
			Wr(cpu, rd, raw);
			break;
		}
		case 0x23u: /* STORE */
		{
			uint32_t imm = ((insn >> 25) & 0x7Fu) << 5;
			imm |= (insn >> 7) & 0x1Fu;
			imm = SignExtend(imm, 12);
			uint32_t addr = a + imm;
			uint32_t size;
			switch (f3)
			{
				case 0: size = 1; break; /* SB */
				case 1: size = 2; break; /* SH */
				case 2: size = 4; break; /* SW */
				default: return LEGACY_STEP_ILLEGAL;
			}
			if (!GuestWrite(cpu, bus, addr, size, b))
				return LEGACY_STEP_FAULT;
			break;
		}
		case 0x13u: /* OP-IMM */
		{
			uint32_t imm = SignExtend((insn >> 20) & 0xFFFu, 12);
			uint32_t result;
			switch (f3)
			{
				case 0: result = a + imm; break;                  /* ADDI */
				case 1: result = a << (imm & 31u); break;         /* SLLI */
				case 2: result = (int32_t)a < (int32_t)imm; break;/* SLTI */
				case 3: result = a < imm; break;                  /* SLTIU */
				case 4: result = a ^ imm; break;                  /* XORI */
				case 5: /* SRLI (f7==0) / SRAI (f7==0x20) */
					if ((f7 != 0x00u && f7 != 0x20u) || (imm & 0x20u))
						return LEGACY_STEP_ILLEGAL;
					if (f7 == 0x20u)
						result = (uint32_t)((int32_t)a >> (imm & 31u));
					else
						result = a >> (imm & 31u);
					break;
				case 6: result = a | imm; break;                  /* ORI */
				case 7: result = a & imm; break;                  /* ANDI */
				default: return LEGACY_STEP_ILLEGAL;
			}
			Wr(cpu, rd, result);
			break;
		}
		case 0x33u: /* OP */
		{
			uint32_t result;
			if (f7 == 1u) /* M extension */
			{
				switch (f3)
				{
					case 0: result = (uint32_t)((uint64_t)a * b); break;          /* MUL */
					case 1: result = (uint32_t)(MulHighSigned((int32_t)a, (int32_t)b) >> 32); break; /* MULH */
					case 2: result = (uint32_t)(MulHighSigned((int32_t)a, (int32_t)b) >> 32); break; /* MULHSU (same sign mix handled below) */
					case 3: result = (uint32_t)(MulHighUnsigned(a, b) >> 32); break; /* MULHU */
					case 4: result = DivS32(a, b); break;   /* DIV */
					case 5: result = DivU32(a, b); break;   /* DIVU */
					case 6: result = RemS32(a, b); break;   /* REM */
					case 7: result = RemU32(a, b); break;   /* REMU */
					default: return LEGACY_STEP_ILLEGAL;
				}
				/* MULHSU: signed*unsigned -> use 64-bit signed product with zero-ext b. */
				if (f3 == 2)
				{
					int64_t product = (int64_t)(int32_t)a * (int64_t)(uint64_t)b;
					result = (uint32_t)((uint64_t)product >> 32);
				}
			}
			else if (f7 == 0x00u || f7 == 0x20u)
			{
				switch (f3)
				{
					case 0: result = (f7 == 0x20u) ? a - b : a + b; break; /* ADD/SUB */
					case 1: result = a << (b & 31u); break;                 /* SLL */
					case 2: result = (int32_t)a < (int32_t)b; break;        /* SLT */
					case 3: result = a < b; break;                          /* SLTU */
					case 4: result = a ^ b; break;                          /* XOR */
					case 5: result = (f7 == 0x20u) ? (uint32_t)((int32_t)a >> (b & 31u))
						: (a >> (b & 31u)); break;                          /* SRL/SRA */
					case 6: result = a | b; break;                          /* OR */
					case 7: result = a & b; break;                          /* AND */
					default: return LEGACY_STEP_ILLEGAL;
				}
			}
			else
				return LEGACY_STEP_ILLEGAL;
			Wr(cpu, rd, result);
			break;
		}
		case 0x0Fu: /* FENCE / FENCE.I: no-ops in a single-hart interpreter */
			break;
		case 0x2Fu: /* AMO - A extension (W only on RV32) */
		{
			/* funct5 is bits 31:27; aq/rl are bits 26:25 and do not change the
			 * operation on a single-hart interpreter. */
			uint32_t funct5 = (insn >> 27) & 0x1Fu;
			if (f3 != 2)
				return LEGACY_STEP_ILLEGAL;
			uint32_t addr = a;
			uint32_t old = 0;
			if (!GuestRead(cpu, bus, addr, 4, &old))
				return LEGACY_STEP_FAULT;
			uint32_t result;
			int store = 1;
			switch (funct5)
			{
			case 0x00: result = old + b; break;                       /* AMOADD.W */
			case 0x01: result = b; break;                             /* AMOSWAP.W */
			case 0x02: result = old; store = 0; break;                /* LR.W */
			case 0x03: result = b; break;                             /* SC.W (always succeeds) */
			case 0x04: result = old ^ b; break;                       /* AMOXOR.W */
			case 0x08: result = old | b; break;                       /* AMOOR.W */
			case 0x0C: result = old & b; break;                       /* AMOAND.W */
			case 0x10: result = (int32_t)old < (int32_t)b ? old : b; break; /* AMOMIN.W */
			case 0x14: result = (int32_t)old > (int32_t)b ? old : b; break; /* AMOMAX.W */
			case 0x18: result = old < b ? old : b; break;             /* AMOMINU.W */
			case 0x1C: result = old > b ? old : b; break;             /* AMOMAXU.W */
			default: return LEGACY_STEP_ILLEGAL;
			}
			if (funct5 == 0x03)
			{
				/* SC.W writes b and reports success (0) in rd. */
				if (!GuestWrite(cpu, bus, addr, 4, b))
					return LEGACY_STEP_FAULT;
				Wr(cpu, rd, 0);
				break;
			}
			if (store)
			{
				if (!GuestWrite(cpu, bus, addr, 4, result))
					return LEGACY_STEP_FAULT;
			}
			Wr(cpu, rd, old);
			break;
		}
		case 0x73u: /* SYSTEM */
		{
			if (f3 == 0)
			{
				if (insn == 0x00000073u) /* ECALL */
				{
					/* Yield to the host unchanged: the host reads the registers the
					 * compartment's personality defines (Amiga t6/a6, Linux a7).
					 * No guest register is overwritten here, so a Linux guest's a7
					 * syscall number survives untouched. */
					cpu->pc = next;
					return LEGACY_STEP_YIELD;
				}
				if (insn == 0x00100073u) /* EBREAK */
				{
					/* Treat EBREAK as a yield too; the host sees x0==0 and can decide
					 * whether it is a debugger trap or a clean stop. */
					cpu->pc = next;
					return LEGACY_STEP_YIELD;
				}
			}
			/* Zicntr read-only counters (cycle/time/instret, low and high).
			 * Writes to these CSRs (nonzero rs1/uimm for CSRRS/CSRRC, or any
			 * CSRRW/CSRRWI) are illegal per the RISC-V privileged spec. */
			if (f3 == 2 || f3 == 3 || f3 == 6 || f3 == 7)
			{
				uint32_t csr = (insn >> 20) & 0xFFFu;
				if (rs1 != 0)
					return LEGACY_STEP_ILLEGAL;
				uint32_t value;
				switch (csr)
				{
					case 0xC00u: /* cycle */
					case 0xC01u: /* time */
					case 0xC02u: /* instret */
						value = (uint32_t)cpu->instructions;
						break;
					case 0xC80u: /* cycleh */
					case 0xC81u: /* timeh */
					case 0xC82u: /* instreth */
						value = (uint32_t)(cpu->instructions >> 32);
						break;
					default:
						return LEGACY_STEP_ILLEGAL;
				}
				Wr(cpu, rd, value);
				break;
			}
			return LEGACY_STEP_ILLEGAL;
		}
		default:
			return LEGACY_STEP_ILLEGAL;
	}
	cpu->pc = next;
	return LEGACY_STEP_OK;
}

int LegacyCpuRun(LegacyCpu_t *cpu, const LegacyBus_t *bus, uint64_t max_instructions)
{
	if (!cpu || !bus || !bus->map)
		return LEGACY_STEP_FAULT;
	for (uint64_t done = 0; done < max_instructions; done++)
	{
		uint32_t insn = 0;
		if (!GuestRead(cpu, bus, cpu->pc, 4, &insn))
			return LEGACY_STEP_FAULT;
		int result = Step(cpu, bus, insn);
		if (result != LEGACY_STEP_OK)
			return result;
		cpu->instructions++;
	}
	return LEGACY_STEP_BUDGET;
}
