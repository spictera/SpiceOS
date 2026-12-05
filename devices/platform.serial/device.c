#include "uart.h"
#include <devices/driver.h>
static int BeginIO(Device_t *d,IORequest_t *r)
{
	if(!r || r->driver!=d || r->command!=IO_CMD_WRITE || !DeviceBufferValid(r->data,r->length,__CHERI_CAP_PERMISSION_PERMIT_LOAD__))
		return DEVICE_EINVAL;
	const char *text=r->data;for(size_t i=0;i<r->length;i++)SerialPutChar(text[i]);
	r->actual=r->length;return DEVICE_OK;
}
Device_t SerialDevice={
	.library = {
		.name    = "serial.device",
		.version = 1
	},
	.Open    = DeviceSimpleOpen,
	.Close   = DeviceSimpleClose,
	.BeginIO = BeginIO,
	.AbortIO = DeviceUnsupportedAbort
};
