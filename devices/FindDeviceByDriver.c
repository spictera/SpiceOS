#include <devices/virtio.h>
const DeviceInfo_t *FindDeviceByDriver(const char *name,uint32_t unit)
{
	if(!name) return NULL;
	const DeviceInfo_t *result=NULL;
	LockDevices();
	for(uint32_t i=0;i<device_count;i++) 
	{
		if(!devices[i].driver_name || strcmp(devices[i].driver_name,name)) continue;
		if(!unit--) {result=&devices[i];break;}
	}
	UnlockDevices();return result;
}
