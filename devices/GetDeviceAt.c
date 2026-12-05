#include <devices/virtio.h>

const DeviceInfo_t *GetDeviceAt(uint32_t index)
{
	const DeviceInfo_t *device = 0;
	LockDevices();
	if (index < device_count) 
	{
		device = &devices[index];
	}
	UnlockDevices();
	return device;
}
