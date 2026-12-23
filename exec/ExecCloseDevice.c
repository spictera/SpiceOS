/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/devices.h>
#include <exec/io.h>
#include <exec/execbase.h> 

int ExecCloseDevice(struct IORequest * __capability ioreq) 
{
	if (!ioreq || !ioreq->driver) return DEVICE_EINVAL;

	Device_t * __capability dev = (Device_t * __capability)ioreq->driver;

	// Call the device own close function
	int result = dev->Close(dev, ioreq);

	if (result == DEVICE_OK) 
	{
		Library_t *lib = (Library_t *)dev;
		if (lib->open_count > 0) lib->open_count--;
		ioreq->device = NULL;
		ioreq->driver = NULL;
	}
	return result;
}

