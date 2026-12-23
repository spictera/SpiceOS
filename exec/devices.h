/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef EXEC_DEVICES_H
#define EXEC_DEVICES_H

#include <exec/ports.h>
#include <exec/io.h>

typedef struct Device 
{
	Library_t library;
	int (*Open)   (struct Device * __capability dev, const char * __capability unitName, unsigned long unit, struct IORequest * __capability ioreq, unsigned long flags);
	int (*Close)  (struct Device * __capability dev, struct IORequest * __capability ioreq);
	int (*BeginIO)(struct Device * __capability dev, struct IORequest * __capability ioreq);
	int (*AbortIO)(struct Device * __capability dev, struct IORequest * __capability ioreq);
} Device_t;

#define DEVICE_OK       0
#define DEVICE_EINVAL  -1
#define DEVICE_ENOTSUP -2
#define DEVICE_ENOSPC  -3
#define DEVICE_ENODEV  -4
#define DEVICE_EBUSY   -6

void DeviceDriversInit(void);

#endif

