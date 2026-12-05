#ifndef VIRTIO_NET_H
#define VIRTIO_NET_H

#define VIRTIO_NET_DRIVER_NAME "virtio.network"

#include <stddef.h>
#include <stdint.h>

#define VIRTIO_NET_MAX_FRAME 1514

int VirtioNetInit(void);
int VirtioNetGetMac(uint8_t *address, size_t capacity);
int VirtioNetReceive(void *frame, size_t capacity);
int VirtioNetSend(const void *frame, size_t length);

#endif