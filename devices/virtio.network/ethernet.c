#include "ethernet.h"
#include <devices/platform.rtc/rtc.h>
#include "network.h"
#include "devices/virtio.entropy/entropy.h"
#include <exec/internal.h>
#include "services/service.h"
#include "networking/service.h"
static Task_t *owner;
static int IsOwner(void) 
{ 
	return owner && CurrentTask()==owner; 
}
static int Can(const void *p, size_t n, size_t permissions)
{
	if (!p || !__builtin_cheri_tag_get(p) || __builtin_cheri_sealed_get(p) || (__builtin_cheri_perms_get(p) & permissions) != permissions) 
		return 0;
	uint64_t a = __builtin_cheri_address_get(p), b = __builtin_cheri_base_get(p);
	size_t size = __builtin_cheri_length_get(p);
	return a >= b && a-b <= size && n <= size-(a-b);
}
static int Initialize(void) 
{
	Service_t *service=FindService(NETWORKING_SERVICE_NAME);
	if(!service || CurrentTask()!=&service->task) return -1;
	if(VirtioNetInit() || VirtioRNGInit()) return -1;
	owner=CurrentTask();return 0;
}
static int Receive(void *p, size_t n)
{ 
	return IsOwner() && Can(p,n,__CHERI_CAP_PERMISSION_PERMIT_STORE__) ? VirtioNetReceive(p,n) : -1; 
}
static int Send(const void *p, size_t n)
{ 
	return IsOwner() && Can(p,n,__CHERI_CAP_PERMISSION_PERMIT_LOAD__) ? VirtioNetSend(p,n) : -1; 
}
static int Random(uint8_t *p, size_t n)
{ 
	return IsOwner() && n <= 256 && Can(p,n,__CHERI_CAP_PERMISSION_PERMIT_STORE__) ? VirtioRNGRead(p,n) : -1; 
}
static int GetMac(uint8_t *p, size_t n)
{ 
	return IsOwner() && Can(p,n,__CHERI_CAP_PERMISSION_PERMIT_STORE__) ? VirtioNetGetMac(p,n) : -1; 
}
static uint64_t UnixTime(void)
{
	if(!IsOwner()) return 0;
	return PlatformRTCUnixTime();
}
EthernetLibrary_t EthernetLibrary = {
	.library = {
		.name    = ETHERNET_LIBRARY_NAME,
		.version = 1
	},
	.Initialize = Initialize,
	.GetMac     = GetMac,
	.Receive    = Receive,
	.Send       = Send,
	.Random     = Random,
	.UnixTime   = UnixTime
};
