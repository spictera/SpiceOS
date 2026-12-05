/* One built-in manifest maps discovery IDs to the driver directory and Exec
 * device entry. Registration does not initialize hardware owned by a service. */
#include "driver.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>
static const DeviceDriver_t drivers[]={
	{"camera.device",  "devices/platform.camera",DEVICE_BUS_PLATFORM,    0,"camera0",&CameraDevice,       NULL},
	{"virtio.network", "devices/virtio.network", DEVICE_BUS_VIRTIO_MMIO, 1,NULL,     &VirtioNetworkDevice,"virtionet.device"},
	{"virtio.block",   "devices/virtio.block",   DEVICE_BUS_VIRTIO_MMIO, 2,NULL,     &VirtioBlockDevice,  "virtioblock.device"},
	{"virtio.entropy", "devices/virtio.entropy", DEVICE_BUS_VIRTIO_MMIO, 4,NULL,     &VirtioEntropyDevice,"virtiorng.device"},
	{"virtio.gpu",     "devices/virtio.gpu",     DEVICE_BUS_VIRTIO_MMIO,16,NULL,     &VirtioGPUDevice,    "virtiogpu.device"},
	{"virtio.input",   "devices/virtio.input",   DEVICE_BUS_VIRTIO_MMIO,18,NULL,     &VirtioInputDevice,  "input.device"},
	{"platform.serial","devices/platform.serial",DEVICE_BUS_PLATFORM,    0,"uart0",  &SerialDevice,       NULL},
	{"platform.rtc",   "devices/platform.rtc",   DEVICE_BUS_PLATFORM,    0,"rtc0",   &RTCDevice,          NULL},
	{"platform.audio", "devices/platform.audio", DEVICE_BUS_PLATFORM,    0,"ac97",   &AudioDevice, "ahi.device"},
};
const DeviceDriver_t *DeviceDriverForHardware(DeviceBus_t bus,uint32_t id,const char *name)
{
	for(size_t i=0;i<sizeof(drivers)/sizeof(drivers[0]);i++) 
	{
		const DeviceDriver_t *d=&drivers[i];
		if(d->bus==bus && (bus==DEVICE_BUS_VIRTIO_MMIO?d->hardware_id==id:
			name && d->platform_name && !strcmp(name,d->platform_name))) return d;
	}
	return NULL;
}
const DeviceDriver_t *DeviceDriverForName(const char *name)
{
	if(!name) return NULL;
	for(size_t i=0;i<sizeof(drivers)/sizeof(drivers[0]);i++) 
	{
		const DeviceDriver_t *d=&drivers[i];
		if(!strcmp(name,d->name) || (d->legacy_name&&!strcmp(name,d->legacy_name))) return d;
	}
	/* Physical discovery names (for example virtio.block2) resolve to the same
	 * family. The device Open method still validates its supported unit. */
	extern const DeviceInfo_t *FindDevice(const char *);
	const DeviceInfo_t *physical=FindDevice(name);
	return physical?DeviceDriverForHardware(physical->bus,physical->hardware_id,physical->name):NULL;
}
void DeviceDriversInit(void)
{
	static int registered;
	if(registered) return;
	for(size_t i=0;i<sizeof(drivers)/sizeof(drivers[0]);i++)
		if(FindDeviceByDriver(drivers[i].name,0)) AddDevice(drivers[i].device);
	registered=1;
}
