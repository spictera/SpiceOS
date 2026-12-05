#include <devices/virtio.h>
#include <devices/platform.camera/camera.h>
#include <devices/driver.h>
#include <proto/exec.h>
#include <exec/execbase.h>

int DeviceManagerInit(void)
{
	if (initialized) 
	{
		return initialization_result;
	}

	int result = RegisterPlatformDevice("uart0", 0x10000000ULL, 0x100);
	if (result == DEVICE_OK) 
	{
		result = RegisterPlatformDevice("clint", 0x02000000ULL, 0x10000);
	}
	if (result == DEVICE_OK) 
	{
		result = RegisterPlatformDevice("plic", 0x0c000000ULL, 0x04000000);
	}
	if (result == DEVICE_OK) 
	{
		result=RegisterPlatformDevice("rtc0",0x00101000ULL,0x1000);
	}
	if (result == DEVICE_OK)
	{
		result = RegisterPciAudio();
	}
	if (result == DEVICE_OK) 
	{
		result = RegisterPciCamera();
	}
	if (result == DEVICE_OK)
	{
		result = EnumerateVirtioDevices();
		if (result >= 0) 
		{
			result = DEVICE_OK;
		}
	}

	if(result==DEVICE_OK)DeviceDriversInit();
	initialization_result = result;
	initialized = 1;
	return result;
}
