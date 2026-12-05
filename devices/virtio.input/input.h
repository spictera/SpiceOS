#ifndef VIRTIO_INPUT_H
#define VIRTIO_INPUT_H

#define VIRTIO_INPUT_DRIVER_NAME "virtio.input"

#include <stdint.h>

#define VIRTIO_INPUT_MAX_DEVICES 4

typedef struct VirtioInputEvent {
	uint16_t type;
	uint16_t code;
	int32_t value;
	uint8_t device_index;
} __attribute__((packed)) VirtioInputEvent_t;

int VirtioInputInit(void);
/* Nonblocking, bounded collector; safe from scheduler/interrupt context. */
int VirtioInputPump(void);
void VirtioInputExternalInterrupt(void);
void VirtioInputDeferredWake(void);
int VirtioInputWorkerCurrent(void);
int VirtioInputDeadline(unsigned hart,uint64_t *deadline);
int VirtioInputPoll(VirtioInputEvent_t *event);

#endif
