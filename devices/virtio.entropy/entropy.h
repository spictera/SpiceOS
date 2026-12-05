#ifndef VIRTIO_RNG_H
#define VIRTIO_RNG_H

#define VIRTIO_RNG_DRIVER_NAME "virtio.entropy"
#define VIRTIO_RNG_MAX_READ 256

#include <stddef.h>
#include <stdint.h>

int VirtioRNGInit(void);
int VirtioRNGRead(uint8_t *buffer, size_t length);

#endif