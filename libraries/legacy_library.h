/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef SPICEOS_LEGACY_LIBRARY_H
#define SPICEOS_LEGACY_LIBRARY_H

#include <exec/types.h>
#include "exec/legacy_compat.h"

#define LEGACY_LIBRARY_NAME    "legacy.library"
#define LEGACY_LIBRARY_VERSION 1

/* A hybrid compartment that runs one legacy (non-CHERI) RISC-V program.
 *
 * The compartment owns a single, bounded host capability ("arena") into which
 * the ELF32 image, its BSS, stack and a small service-call table are laid
 * out. Guest addresses are 32-bit offsets from the compartment base; the host
 * translates them back into bounded capabilities only for the duration of a
 * validated service call. The legacy code is executed by the RV32IM
 * interpreter, so it never holds a capability it could forge or widen.
 *
 * A compartment runs under one personality (LEGACY_PERSONALITY_AMIGA for
 * AmigaOS/MorphOS/AROS, or LEGACY_PERSONALITY_LINUX for RV32 Linux user
 * binaries). The personality is chosen at Run() time and fixes the syscall
 * register convention; it is never inferred from a guest register.
 *
 * Lifetime: Compartments are created with Run(), which spawns a host task
 * executing the legacy entry point and returns a handle. The task runs until
 * the program returns/exits or the handle is stopped; the caller may Release()
 * the handle to free the arena after the task has finished.
 */
typedef struct LegacyCompartment LegacyCompartment_t;

/* Result codes for Run(), distinct from the guest-facing LEGACY_E_* values. */
#define LEGACY_STATUS_OK        0
#define LEGACY_STATUS_EINVAL   -1
#define LEGACY_STATUS_ENOENT   -2
#define LEGACY_STATUS_ENOMEM   -3
#define LEGACY_STATUS_EFORMAT  -4
#define LEGACY_STATUS_EIO      -5
#define LEGACY_STATUS_EBUSY    -6

typedef struct LegacyRunOptions {
	uint32_t argument_count;
	const char *const *arguments;   /* Host pointers; copied into guest memory. */
	uint32_t wait_ms;               /* 0 = return immediately; >0 = wait for exit */
	uint32_t flags;                 /* LEGACY_RUN_* */
	uint32_t personality;           /* LEGACY_PERSONALITY_*; 0/AUTO = sniff ELF */
} LegacyRunOptions_t;

#define LEGACY_RUN_DETACHED  1u  /* No host wait; handle reports run state. */

typedef struct LegacyLibrary {
	Library_t library;

	/* Load and start a legacy ELF32 RISC-V program from the SpiceOS
	 * filesystem. Returns a compartment handle, or NULL with *status set.
	 * The handle is owned by the caller and must be passed to Release() once
	 * the compartment has finished. */

	LegacyCompartment_t *(*Run)(const char *path, const LegacyRunOptions_t *options, int *status);

	/* Returns 1 while the compartment's task is still running, 0 after it
	 * has exited, and a negative LEGACY_STATUS_* value for a bad handle. */

	int (*Running)(LegacyCompartment_t *compartment);

	/* Returns the legacy program's exit status (or 0 while running). */

	int (*ExitCode)(LegacyCompartment_t *compartment);

	/* Ask the compartment to stop at the next service call. */

	int (*Stop)(LegacyCompartment_t *compartment);

	/* Wait up to wait_ms for the compartment to exit; returns 1 if it did. */

	int (*Wait)(LegacyCompartment_t *compartment, uint32_t wait_ms);

	/* Free the handle and arena after the task has exited. */

	int (*Release)(LegacyCompartment_t *compartment);
} LegacyLibrary_t;

extern LegacyLibrary_t LegacyLibrary;

#endif /* SPICEOS_LEGACY_LIBRARY_H */
