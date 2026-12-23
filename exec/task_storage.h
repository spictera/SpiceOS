/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_TASK_STORAGE_H
#define EXEC_TASK_STORAGE_H

#define EXEC_TASK_STORAGE_LIBRARY_VERSION 3u

/* Keys identify an image's runtime instance. Storage belongs to the calling
 * task and is never inherited. Use only from task context, not interrupts.
 * A value remains discoverable while its cleanup callback runs. Callbacks run
 * before task removal, outside scheduler locks, with normal task preemption.
 * Cleanup order is reverse registration order. Initialize a runtime before
 * resources whose destructors depend on it. Loaded images must remain resident
 * until their callbacks have completed. */

void *ExecGetTaskStorage(const void *key);
int ExecSetTaskStorage(const void *key, void *value, void (*cleanup)(void *));
int ExecReleaseTaskStorage(const void *key);

#endif
