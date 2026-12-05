#include <devices/virtio.h>

const char *VirtioTypeName(uint32_t id)
{
	switch (id) 
	{
		case  1: return "network";
		case  2: return "block";
		case  3: return "console";
		case  4: return "entropy";
		case  5: return "balloon";
		case  6: return "scsi";
		case  7: return "9p";
		case  8: return "wlan";
		case  9: return "rproc";
		case 16: return "gpu";
		case 18: return "input";
		default: return "unknown";
	}
}

