#include "block.h"
#include <devices/driver.h>
#include <string.h>
static int Open(Device_t *d,const char *name,unsigned long unit,IORequest_t *r,unsigned long flags)
{
	(void)d;(void)flags;
	if(unit) return DEVICE_ENODEV;
	if(VirtioDeviceInit()!=VIRTIO_DEVICE_OK) return DEVICE_ENODEV;
	if(!strcmp(name,"virtioblock.device"))name=VIRTIO_BLOCK_DRIVER_NAME;
	return (VirtioDeviceLibrary.OpenDevice)(name,r);
}
static int Close(Device_t *d,IORequest_t *r) { (void)d;return (VirtioDeviceLibrary.CloseDevice)(r); }
static int BeginIO(Device_t *d,IORequest_t *r) { (void)d;return (VirtioDeviceLibrary.DoIO)(r); }
Device_t VirtioBlockDevice={
	.library={
		.name=VIRTIO_BLOCK_DRIVER_NAME,
		.version=1
	},
	.Open=Open,
	.Close=Close,
	.BeginIO=BeginIO,
	.AbortIO=DeviceUnsupportedAbort
};
