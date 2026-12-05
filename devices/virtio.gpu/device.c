#include "gpu.h"
#include <devices/driver.h>
static int Open(Device_t *d,const char *name,unsigned long unit,IORequest_t *r,unsigned long flags)
{ if(VirtioGPUInit())return DEVICE_ENODEV;return DeviceSimpleOpen(d,name,unit,r,flags); }
static int BeginIO(Device_t *d,IORequest_t *r)
{
	if(!r || r->driver!=d || r->command!=IO_CMD_PRESENT)return DEVICE_EINVAL;
	r->actual=0;return VirtioGPUPresent()?DEVICE_ENODEV:DEVICE_OK;
}
Device_t VirtioGPUDevice={
	.library={
		.name=VIRTIO_GPU_DRIVER_NAME,
		.version=1
	},
	.Open=Open,
	.Close=DeviceSimpleClose,
	.BeginIO=BeginIO,
	.AbortIO=DeviceUnsupportedAbort
};
