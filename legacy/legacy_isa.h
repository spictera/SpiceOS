#ifndef SPICEOS_LEGACY_ISA_H
#define SPICEOS_LEGACY_ISA_H

#include <stdint.h>
#include "exec/legacy_compat.h"

/* Compact RV32IM interpreter state for the hybrid legacy compartment.
 *
 * The guest is a plain 32-bit RISC-V program (ELF32, EM_RISCV, no CHERI flag).
 * It executes on a host task in a bounded capability window; the interpreter
 * never installs a guest pointer as a host capability. Each guest load/store
 * is resolved against the compartment arena with an explicit bounds check, so
 * a buggy or hostile legacy image can only touch the arena it was given.
 *
 * Registers x0..x31 are 32-bit. PC is a 32-bit guest address. The machine is
 * deliberately small: RV32I plus M and the A-extension subset the classic
 * Amiga/AROS compilers emit, with trap on illegal encodings rather than
 * undocumented behaviour. Floating point is not part of this first cut and is
 * reported as an illegal instruction (the guest may implement it in software).
 *
 * The `personality` field selects what a guest `ecall` means (see
 * LEGACY_PERSONALITY_* in exec/legacy_compat.h). The interpreter never
 * synthesizes a magic value in any guest register; the host reads the
 * registers the personality defines.
 */

#define LEGACY_XLEN 32
#define LEGACY_REG_COUNT 32

typedef uint32_t LegacyGuestAddr;

typedef struct LegacyCpu {
	uint32_t x[LEGACY_REG_COUNT];
	uint32_t pc;
	uint64_t instructions;   /* retired instruction count (budget accounting) */
	uint32_t personality;    /* LEGACY_PERSONALITY_*: what an ecall means */
} LegacyCpu_t;

/* Result of one interpreter step. */
#define LEGACY_STEP_OK        0
#define LEGACY_STEP_YIELD     1  /* service call / halt requested via ecall */
#define LEGACY_STEP_ILLEGAL   2
#define LEGACY_STEP_FAULT     3  /* guest memory access outside the arena */
#define LEGACY_STEP_BUDGET    4  /* instruction budget exhausted */

/* Host callbacks that resolve a guest access. A returned NULL means the access
 * falls outside the compartment and the interpreter reports a fault. */
typedef struct LegacyBus {
	/* Returns a host pointer for [address, address+size), or NULL. */
	void *(*map)(void *owner, uint32_t address, uint32_t size, int write);
	void *owner;
} LegacyBus_t;

/* Execute up to max_instructions instructions starting from the CPU state.
 * Returns a LEGACY_STEP_* code. On LEGACY_STEP_YIELD the guest executed
 * `ecall`; the host must service it using cpu->personality and the guest
 * registers, then resume at the already-advanced PC. The interpreter leaves
 * the registers untouched, so a Linux guest's a7 (syscall number) is intact.*/
int LegacyCpuRun(LegacyCpu_t *cpu, const LegacyBus_t *bus, uint64_t max_instructions);

#endif /* SPICEOS_LEGACY_ISA_H */
