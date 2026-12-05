#include <devices/virtio.h>

void LockDevices(void)
{
	uint32_t previous;
	do 
	{
		__asm__ volatile("cgetaddr t1, %1\n\tamoswap.w.aq %0, %2, (t1)"
			: "=r"(previous)
			: "C"(&device_lock), "r"(1)
			: "t1", "memory");
	} while (previous);
}
