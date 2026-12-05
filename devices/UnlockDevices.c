#include <devices/virtio.h>

void UnlockDevices(void)
{
	__asm__ volatile("cgetaddr t1, %0\n\tamoswap.w.rl zero, zero, (t1)"
		:: "C"(&device_lock) : "t1", "memory");
}

