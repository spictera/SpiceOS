#include <devices/virtio.h>

DeviceInfo_t devices[MAX_DEVICES];
char virtio_names[VIRTIO_SLOT_COUNT][16];
uint32_t device_count;
volatile uint32_t device_lock;
int initialization_result = DEVICE_EBUSY;
int initialized;
