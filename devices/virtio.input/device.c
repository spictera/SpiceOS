#include "input.h"
#include <devices/driver.h>
static int Open(Device_t *d,const char *name,unsigned long unit,IORequest_t *r,unsigned long flags)
{ if(VirtioInputInit()<0)return DEVICE_ENODEV;return DeviceSimpleOpen(d,name,unit,r,flags); }
static int BeginIO(Device_t *d,IORequest_t *r)
{
	if(!r || r->driver!=d || r->command!=IO_CMD_READ || r->length<sizeof(VirtioInputEvent_t) ||
		!DeviceBufferValid(r->data,sizeof(VirtioInputEvent_t),__CHERI_CAP_PERMISSION_PERMIT_STORE__))return DEVICE_EINVAL;
	int result=VirtioInputPoll(r->data);if(result<0)return DEVICE_EINVAL;
	r->actual=result?sizeof(VirtioInputEvent_t):0;return DEVICE_OK;
}
Device_t VirtioInputDevice={
	.library={
		.name   = VIRTIO_INPUT_DRIVER_NAME,
		.version= 1
	},
	.Open    = Open,
	.Close   = DeviceSimpleClose,
	.BeginIO = BeginIO,
	.AbortIO = DeviceUnsupportedAbort
};
