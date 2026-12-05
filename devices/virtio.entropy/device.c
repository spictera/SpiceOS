#include "entropy.h"
#include <devices/driver.h>
static int Open(Device_t *d,const char *name,unsigned long unit,IORequest_t *r,unsigned long flags)
{ if(VirtioRNGInit())return DEVICE_ENODEV;return DeviceSimpleOpen(d,name,unit,r,flags); }
static int BeginIO(Device_t *d,IORequest_t *r)
{
	if(!r || r->driver!=d || r->command!=IO_CMD_READ || !r->length || r->length>VIRTIO_RNG_MAX_READ ||
		!DeviceBufferValid(r->data,r->length,__CHERI_CAP_PERMISSION_PERMIT_STORE__))return DEVICE_EINVAL;
	int bytes=VirtioRNGRead(r->data,r->length);if(bytes<0)return DEVICE_ENODEV;
	r->actual=bytes;return DEVICE_OK;
}
Device_t VirtioEntropyDevice={
	.library={
		.name=VIRTIO_RNG_DRIVER_NAME,
		.version=1
	},
	.Open=Open,
	.Close=DeviceSimpleClose,
	.BeginIO=BeginIO,
	.AbortIO=DeviceUnsupportedAbort
};
