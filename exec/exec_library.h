/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_LIBRARY_H
#define EXEC_LIBRARY_H

#include <exec/types.h>
#include "libraries/legacy/library.h"

typedef struct ExecLibrary {
	Library_t library;
	int            (*AddTask)       (Task_t *task, void (*entry)(void), uint8_t *stack, int stack_size, int8_t priority);
	Task_t        *(*FindTask)      (char *name);
	MessagePort_t *(*CreateMsgPort) (void);
	int            (*DeleteMsgPort) (MessagePort_t *port);
	MessagePort_t *(*WaitPort)      (MessagePort_t *port);
	int            (*PutMsg)        (MessagePort_t *port, Message_t *message);
	Message_t     *(*GetMsg)        (MessagePort_t *port);
	int            (*ReplyMsg)      (Message_t *message);
	IORequest_t   *(*CreateIORequest)(MessagePort_t *reply_port);
	int            (*DeleteIORequest)(IORequest_t *request);
} ExecLibrary_t;

_Static_assert(offsetof(ExecLibrary_t, library) == 0, "library header must be the first member");

extern ExecLibrary_t ExecLibrary;

#endif
