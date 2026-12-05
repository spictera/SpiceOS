#ifndef _VIRTIO_H
#define _VIRTIO_H

#include <stdint.h>
#include <string.h>
#include <libraries/device_library.h>

#define MAX_DEVICES        16
#define VIRTIO_SLOT_COUNT  8
#define VIRTIO_MMIO_BASE   0x10001000ULL
#define VIRTIO_MMIO_STRIDE 0x1000ULL
#define VIRTIO_MMIO_SIZE   0x1000ULL
#define VIRTIO_MAGIC       0x74726976U

extern DeviceInfo_t devices[MAX_DEVICES];
extern char virtio_names[VIRTIO_SLOT_COUNT][16];
extern uint32_t device_count;
extern volatile uint32_t device_lock;
extern int initialization_result;
extern int initialized;

void LockDevices(void);
void UnlockDevices(void);
int RegisterDevice(const DeviceInfo_t *device);
int RegisterPlatformDevice(const char *name, uint64_t address, uint64_t size);
int RegisterPciAudio(void);
int EnumerateVirtioDevices(void);
uint32_t GetDeviceCount(void);
const DeviceInfo_t *GetDeviceAt(uint32_t index);
const DeviceInfo_t *FindDevice(const char *name);
const DeviceInfo_t *FindDeviceByDriver(const char *name, uint32_t unit);
volatile uint32_t *__capability VirtioRegisters(uint64_t address);
const char *VirtioTypeName(uint32_t id);
int DeviceManagerInit(void);

#endif
