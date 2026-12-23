/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef DEVICE_LIBRARY_H
#define DEVICE_LIBRARY_H

#include <stddef.h>
#include <stdint.h>
#include <exec/types.h>
#include <exec/devices.h>

#define DEVICE_LIBRARY_NAME "device.library"
#define DEVICE_LIBRARY_VERSION 2
#define DEVICE_LIBRARY_REVISION 0

typedef enum DeviceBus {
	DEVICE_BUS_PLATFORM    = 1,
	DEVICE_BUS_VIRTIO_MMIO = 2
} DeviceBus_t;

typedef struct DeviceInfo {
	const char *name; /* Must remain valid while the device is registered. */
	DeviceBus_t bus;
	uint32_t hardware_id;
	uint64_t physical_address;
	uint64_t size;
	uint32_t open_count;
    const char *driver_name;      /* Matched built-in driver family, or NULL. */
    const char *driver_directory; /* Source directory, not a runtime load path. */
} DeviceInfo_t;

typedef struct DeviceLibrary {
	Library_t library;
	int                 (*RegisterDevice)    (const DeviceInfo_t *device);
	uint32_t            (*GetDeviceCount)    (void);
	const DeviceInfo_t *(*GetDeviceAt)       (uint32_t index);
	const DeviceInfo_t *(*FindDevice)        (const char *name);
	int                 (*OpenDevice)        (const char *name, const DeviceInfo_t **device);
	int                 (*CloseDevice)       (const DeviceInfo_t *device);
	const DeviceInfo_t *(*FindDeviceByDriver)(const char *driver_name, uint32_t unit);
} DeviceLibrary_t;

_Static_assert(offsetof(DeviceLibrary_t, library) == 0, "library header must be the first member");

extern DeviceLibrary_t DeviceLibrary;

int DeviceManagerInit(void);

#endif
