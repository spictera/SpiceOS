#ifndef DEVICE_DRIVER_REGISTRY_H
#define DEVICE_DRIVER_REGISTRY_H

#include <libraries/device_library.h>
#include <exec/devices.h>

typedef struct DeviceDriver 
{
	const char *name;
	const char *directory;
	DeviceBus_t bus;
	uint32_t hardware_id;
	const char *platform_name;
	Device_t *device;
	const char *legacy_name;
} DeviceDriver_t;

const DeviceDriver_t *DeviceDriverForHardware(DeviceBus_t bus, uint32_t id, const char *platform_name);
const DeviceDriver_t *DeviceDriverForName(const char *name);
const DeviceInfo_t *FindDeviceByDriver(const char *driver_name, uint32_t unit);
int DeviceSimpleOpen(Device_t *device, const char *name, unsigned long unit, IORequest_t *request, unsigned long flags);
int DeviceSimpleClose(Device_t *device, IORequest_t *request);
int DeviceUnsupportedAbort(Device_t *device, IORequest_t *request);
int DeviceBufferValid(const void *buffer, size_t bytes, size_t permissions);
extern Device_t VirtioBlockDevice, VirtioGPUDevice, VirtioInputDevice;
extern Device_t VirtioNetworkDevice, VirtioEntropyDevice, SerialDevice, RTCDevice;
extern Device_t AudioDevice;
extern Device_t CameraDevice;

#endif
