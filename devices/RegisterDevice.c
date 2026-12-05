#include <devices/virtio.h>
#include <devices/driver.h>

int RegisterDevice(const DeviceInfo_t *device)
{
	if (!device || !device->name || !device->name[0] || !device->size) 
	{
		return DEVICE_EINVAL;
	}

	LockDevices();
	for (uint32_t i = 0; i < device_count; i++) 
	{
		if (!strcmp(devices[i].name, device->name)) 
		{
			UnlockDevices();
			return DEVICE_EBUSY;
		}
	}

	if (device_count == MAX_DEVICES) 
	{
		UnlockDevices();
		return DEVICE_ENOSPC;
	}

	devices[device_count] = *device;
	devices[device_count].open_count = 0;
	const DeviceDriver_t *driver=DeviceDriverForHardware(device->bus,device->hardware_id,device->name);
	devices[device_count].driver_name=driver?driver->name:NULL;
	devices[device_count].driver_directory=driver?driver->directory:NULL;
	device_count++;
	UnlockDevices();
	return DEVICE_OK;
}
