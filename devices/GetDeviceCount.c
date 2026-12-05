#include <devices/virtio.h>

uint32_t GetDeviceCount(void)
{
	uint32_t count;
	LockDevices();
	count = device_count;
	UnlockDevices();
	return count;
}

