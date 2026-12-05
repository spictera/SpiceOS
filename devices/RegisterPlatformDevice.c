#include <devices/virtio.h>

int RegisterPlatformDevice(const char *name, uint64_t address, uint64_t size)
{
	const DeviceInfo_t device = 
	{
		.name             = name,
		.bus              = DEVICE_BUS_PLATFORM,
		.hardware_id      = 0,
		.physical_address = address,
		.size             = size,
		.open_count       = 0
	};
	return RegisterDevice(&device);
}

