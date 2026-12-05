#ifndef VIRTIO_DEVICE_H
#define VIRTIO_DEVICE_H

#define VIRTIO_BLOCK_DRIVER_NAME "virtio.block"

//#include "exec_library.h"
#include <exec/io.h>

#define VIRTIO_DEVICE_NAME    "virtio.device"
#define VIRTIO_DEVICE_VERSION  1
#define VIRTIO_DEVICE_REVISION 0

#define VIRTIO_BLK_CMD_READ  1
#define VIRTIO_BLK_CMD_WRITE 2
#define VIRTIO_BLK_CMD_FLUSH 3

#define VIRTIO_DEVICE_OK        0
#define VIRTIO_DEVICE_EINVAL   -1
#define VIRTIO_DEVICE_ENODEV   -2
#define VIRTIO_DEVICE_EIO      -3
#define VIRTIO_DEVICE_ETIMEOUT -4
#define VIRTIO_DEVICE_ENOTSUP  -5

typedef struct VirtioDeviceLibrary {
	Library_t library;
	int      (*OpenDevice) (const char *unit_name, IORequest_t *request);
	int      (*CloseDevice) (IORequest_t *request);
	int      (*DoIO)        (IORequest_t *request);
	uint64_t (*GetCapacity) (const IORequest_t *request);
	uint32_t (*GetBlockSize)(const IORequest_t *request);
} VirtioDeviceLibrary_t;

_Static_assert(offsetof(VirtioDeviceLibrary_t, library) == 0, "library header must be the first member");

extern VirtioDeviceLibrary_t VirtioDeviceLibrary;

int VirtioDeviceInit(void);

#endif
