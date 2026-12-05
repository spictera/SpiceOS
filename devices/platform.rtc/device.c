#include "rtc.h"
#include <devices/driver.h>
static int BeginIO(Device_t *d,IORequest_t *r)
{
	if(!r || r->driver!=d || (r->command!=IO_CMD_READ && r->command!=RTC_CMD_READ_NANOSECONDS) || r->length<sizeof(uint64_t) ||
		!DeviceBufferValid(r->data,sizeof(uint64_t),__CHERI_CAP_PERMISSION_PERMIT_STORE__))return DEVICE_EINVAL;
	uint64_t time=r->command==RTC_CMD_READ_NANOSECONDS?PlatformRTCNanoseconds():PlatformRTCUnixTime();
	unsigned char *out=r->data;
	for(size_t i=0;i<sizeof(time);i++)out[i]=(uint8_t)(time>>(i*8));
	r->actual=sizeof(time);return DEVICE_OK;
}
Device_t RTCDevice={
	.library={
		.name="platform.rtc",
		.version=1
	},
	.Open=DeviceSimpleOpen,
	.Close=DeviceSimpleClose,
	.BeginIO=BeginIO,
	.AbortIO=DeviceUnsupportedAbort
};
