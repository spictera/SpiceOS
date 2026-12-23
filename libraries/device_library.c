/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "libraries/device_library.h"
#include <string.h>
#include <devices/virtio.h>

static int OpenDevice(const char *name, const DeviceInfo_t **out_device)
{
	if (!name || !out_device) 
	{
		return DEVICE_EINVAL;
	}
	*out_device = 0;

	LockDevices();
	for (uint32_t i = 0; i < device_count; i++) 
	{
		DeviceInfo_t *device = &devices[i];
		if (strcmp(device->name, name) != 0)
		{
			continue;
		}
		if (device->open_count == UINT32_MAX) 
		{
			UnlockDevices();
			return DEVICE_EBUSY;
		}
		device->open_count++;
		*out_device = device;
		UnlockDevices();
		return DEVICE_OK;
	}
	UnlockDevices();
	return DEVICE_ENODEV;
}

static int CloseDevice(const DeviceInfo_t *device)
{
	if (!device) 
	{
		return DEVICE_EINVAL;
	}

	LockDevices();
	for (uint32_t i = 0; i < device_count; i++) 
	{
		if (&devices[i] != device) 
		{
			continue;
		}
		if (devices[i].open_count == 0) 
		{
			UnlockDevices();
			return DEVICE_EINVAL;
		}
		devices[i].open_count--;
		UnlockDevices();
		return DEVICE_OK;
	}
	UnlockDevices();
	return DEVICE_EINVAL;
}



DeviceLibrary_t DeviceLibrary = {
	.library = {
		.name       = DEVICE_LIBRARY_NAME,
		.version    = DEVICE_LIBRARY_VERSION,
		.revision   = DEVICE_LIBRARY_REVISION,
		.open_count = 0
	},
	.RegisterDevice = RegisterDevice,
	.GetDeviceCount = GetDeviceCount,
	.GetDeviceAt    = GetDeviceAt,
	.FindDevice     = FindDevice,
	.OpenDevice     = OpenDevice,
	.CloseDevice    = CloseDevice,
    .FindDeviceByDriver = FindDeviceByDriver
};
