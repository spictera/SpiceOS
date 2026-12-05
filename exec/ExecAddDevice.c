#include <exec/devices.h>
#include <proto/exec.h>
#include <exec/execbase.h>

void ExecAddDevice(Device_t *__capability device) 
{
	if (!device) return;

	Library_t *__capability devLib = (Library_t *__capability)device;
	devLib->next = ExecLibrary.DeviceList;
	ExecLibrary.DeviceList = devLib;
}

