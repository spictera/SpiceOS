/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/devices.h>
#include <exec/io.h>

int ExecDoIO(IORequest_t *__capability request)
{
	if (!request || !request->driver) {
		return DEVICE_EINVAL;
	}
	Device_t *__capability device =
		(Device_t *__capability)request->driver;
	if (!device->BeginIO) {
		return DEVICE_EINVAL;
	}
	return device->BeginIO(device, request);
}
