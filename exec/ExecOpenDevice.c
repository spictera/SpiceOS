/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/devices.h>
#include <exec/io.h>
#include <exec/execbase.h> 
#include <string.h>
#include <devices/driver.h>
#include <proto/exec.h>

int ExecOpenDevice(const char * __capability devName, unsigned long unit, struct IORequest * __capability ioreq, unsigned long flags) 
{
	if (!devName || !ioreq) return DEVICE_EINVAL;

	ioreq->device = NULL;
	ioreq->driver = NULL;
	ioreq->error  = 0;

	// search for the device name from the list of available devices
	Library_t * __capability lib = GetSysBase()->DeviceList;

	while (lib) 
	{
		if (!strcmp(devName, lib->name)) 
		{
			break;
		}
		lib = lib->next;
	}

	if (!lib) 
	{
		const DeviceDriver_t *binding=DeviceDriverForName(devName);
		if(binding) 
		{
			lib=GetSysBase()->DeviceList;
			while(lib && strcmp(binding->device->library.name,lib->name))lib=lib->next;
		}
	}
	if (!lib) return DEVICE_ENODEV;

	Device_t *dev = (Device_t *)lib;

	int result = dev->Open(dev, devName, unit, ioreq, flags);
	if (result == DEVICE_OK) {
		lib->open_count++;
		ioreq->driver = dev;
	} else {
		ioreq->device = NULL;
		ioreq->driver = NULL;
	}

	return result;
}

