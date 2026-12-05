#include "driver.h"
int DeviceSimpleOpen(Device_t *device,const char *name,unsigned long unit,IORequest_t *r,unsigned long flags)
{
	(void)name;(void)flags;
	if(unit) return DEVICE_ENODEV;
	if(!r || r->device || r->message.queued) return DEVICE_EINVAL;
	r->device=device;return DEVICE_OK;
}

int DeviceSimpleClose(Device_t *device,IORequest_t *r)
{
	if(!r || r->device!=device || r->message.queued) return DEVICE_EINVAL;
	r->device=NULL;return DEVICE_OK;
}
int DeviceUnsupportedAbort(Device_t *device,IORequest_t *r)
{ 
	(void)device;
	(void)r;
	return DEVICE_EINVAL; 
}
int DeviceBufferValid(const void *p,size_t bytes,size_t permissions)
{
	if(!p || !__builtin_cheri_tag_get(p) || __builtin_cheri_sealed_get(p) || (__builtin_cheri_perms_get(p)&permissions)!=permissions) return 0;
	uint64_t a=__builtin_cheri_address_get(p),b=__builtin_cheri_base_get(p);
	size_t n=__builtin_cheri_length_get(p);
	return a>=b && a-b<=n && bytes<=n-(a-b);
}
