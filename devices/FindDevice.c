#include <devices/virtio.h>

const DeviceInfo_t *FindDevice(const char *name)
{
	const DeviceInfo_t *device = 0;
	if (!name) 
	{
		return 0;
	}

	LockDevices();
	for (uint32_t i = 0; i < device_count; i++) 
	{
		if (!strcmp(devices[i].name, name)) 
		{
			device = &devices[i];
			break;
		}
	}
	UnlockDevices();
	return device;
}

