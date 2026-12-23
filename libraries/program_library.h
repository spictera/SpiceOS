/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef SPICEOS_PROGRAM_LIBRARY_H
#define SPICEOS_PROGRAM_LIBRARY_H

#include <exec/types.h>

#define PROGRAM_LIBRARY_NAME    "program.library"
#define PROGRAM_LIBRARY_VERSION 1
#define PROGRAM_WEBCORE_PATH "/System/WebCore"

/* Loaded images remain resident while their tasks/widgets/callbacks are alive. */
typedef struct ProgramLibrary {
	Library_t library;
	void *(*Load)(const char *path,int *error);
} ProgramLibrary_t;

extern ProgramLibrary_t ProgramLibrary;
#endif
