#include "network.h"
#include "ethernet.h"
#include <devices/driver.h>
static int Open(Device_t *d,const char *name,unsigned long unit,IORequest_t *r,unsigned long flags)
{
	/* The networking service exclusively owns the raw NIC, including Exec I/O. */
	if(EthernetLibrary.Initialize())return DEVICE_ENODEV;
	return DeviceSimpleOpen(d,name,unit,r,flags);
}
static int BeginIO(Device_t *d,IORequest_t *r)
{
	if(!r || r->driver!=d || r->length>VIRTIO_NET_MAX_FRAME)return DEVICE_EINVAL;
	int result;
	if(r->command==IO_CMD_READ)result=EthernetLibrary.Receive(r->data,r->length);
	else if(r->command==IO_CMD_WRITE) {result=EthernetLibrary.Send(r->data,r->length);if(!result)result=r->length;}
	else return DEVICE_EINVAL;
	if(result<0)return DEVICE_ENODEV;r->actual=result;return DEVICE_OK;
}
Device_t VirtioNetworkDevice={
	.library={
		.name    = VIRTIO_NET_DRIVER_NAME,
		.version = 1
	},
	.Open    = Open,
	.Close   = DeviceSimpleClose,
	.BeginIO = BeginIO,
	.AbortIO = DeviceUnsupportedAbort
};
