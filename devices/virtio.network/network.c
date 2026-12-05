#include "network.h"
#include "libraries/device_library.h"
#include <proto/exec.h>
#include <exec/execbase.h>

#define VIRTIO_MMIO_MAGIC         0x74726976U
#define VIRTIO_NET_DEVICE_ID      1
#define VIRTIO_VERSION_MODERN     2
#define VIRTIO_STATUS_ACKNOWLEDGE 1
#define VIRTIO_STATUS_DRIVER      2
#define VIRTIO_STATUS_DRIVER_OK   4
#define VIRTIO_STATUS_FEATURES_OK 8
#define VIRTIO_NET_FEATURE_MAC    5
#define VIRTIO_FEATURE_VERSION_1  32
#define VIRTIO_QUEUE_SIZE         8
#define VIRTIO_MMIO_SIZE          0x1000
/* Modern (VIRTIO_F_VERSION_1) headers include num_buffers, even without
 * VIRTIO_NET_F_MRG_RXBUF. A 10-byte legacy header truncates Ethernet frames. */
#define VIRTIO_NET_HEADER_SIZE    12
#define VIRTIO_NET_BUFFER_SIZE    (VIRTIO_NET_HEADER_SIZE + VIRTIO_NET_MAX_FRAME)
#define VIRTIO_WAIT_LIMIT         100000000U

#define REG_MAGIC               0x000
#define REG_VERSION             0x004
#define REG_DEVICE_ID           0x008
#define REG_DEVICE_FEATURES     0x010
#define REG_DEVICE_FEATURES_SEL 0x014
#define REG_DRIVER_FEATURES     0x020
#define REG_DRIVER_FEATURES_SEL 0x024
#define REG_QUEUE_SEL           0x030
#define REG_QUEUE_NUM_MAX       0x034
#define REG_QUEUE_NUM           0x038
#define REG_QUEUE_READY         0x044
#define REG_QUEUE_NOTIFY        0x050
#define REG_STATUS              0x070
#define REG_QUEUE_DESC_LOW      0x080
#define REG_QUEUE_DRIVER_LOW    0x090
#define REG_QUEUE_DEVICE_LOW    0x0a0
#define REG_CONFIG_GENERATION   0x0fc
#define REG_CONFIG              0x100

#define DESC_F_WRITE 2

typedef struct VirtioDescriptor {
	uint64_t address;
	uint32_t length;
	uint16_t flags;
	uint16_t next;
} VirtioDescriptor_t;

typedef struct VirtioUsedElement {
	uint32_t id;
	uint32_t length;
} VirtioUsedElement_t;

typedef struct VirtioNetQueue {
	VirtioDescriptor_t descriptors[VIRTIO_QUEUE_SIZE];
	uint16_t available_flags;
	volatile uint16_t available_index;
	uint16_t available_ring[VIRTIO_QUEUE_SIZE];
	uint16_t used_flags __attribute__((aligned(4)));
	volatile uint16_t used_index;
	VirtioUsedElement_t used_ring[VIRTIO_QUEUE_SIZE];
} __attribute__((aligned(4096))) VirtioNetQueue_t;

static VirtioNetQueue_t receive_queue __attribute__((aligned(4096)));
static VirtioNetQueue_t transmit_queue __attribute__((aligned(4096)));
static uint8_t receive_buffers[VIRTIO_QUEUE_SIZE][VIRTIO_NET_BUFFER_SIZE]
	__attribute__((aligned(16)));
static uint8_t transmit_buffer[VIRTIO_NET_BUFFER_SIZE]
	__attribute__((aligned(16)));
static volatile uint32_t *__capability registers;
static uint8_t mac_address[6];
static uint16_t receive_last_used;
static uint16_t transmit_last_used;
static volatile uint32_t transmit_lock;
static int initialization_result = -1;
static uint8_t initialization_attempted;

static uint64_t PhysicalAddress(const void *pointer)
{
	return __builtin_cheri_address_get(pointer);
}

static void WriteAddress(uint32_t offset, uint64_t address)
{
	registers[offset / sizeof(uint32_t)] = (uint32_t)address;
	registers[(offset + sizeof(uint32_t)) / sizeof(uint32_t)] =
		(uint32_t)(address >> 32);
}

static void LockTransmit(void)
{
	uint32_t previous;
	do {
		__asm__ volatile("cgetaddr t1, %1\n\tamoswap.w.aq %0, %2, (t1)"
			: "=r"(previous)
			: "C"(&transmit_lock), "r"(1)
			: "t1", "memory");
	} while (previous);
}

static void UnlockTransmit(void)
{
	__asm__ volatile("cgetaddr t1, %0\n\tamoswap.w.rl zero, zero, (t1)"
		:: "C"(&transmit_lock) : "t1", "memory");
}

static void ClearQueue(VirtioNetQueue_t *queue)
{
	for (size_t byte = 0; byte < sizeof(*queue); byte++) {
		((volatile uint8_t *)queue)[byte] = 0;
	}
}

static int SetupQueue(uint32_t index, VirtioNetQueue_t *queue)
{
	registers[REG_QUEUE_SEL / sizeof(uint32_t)] = index;
	if (registers[REG_QUEUE_NUM_MAX / sizeof(uint32_t)] <
		VIRTIO_QUEUE_SIZE) {
		return -1;
	}
	ClearQueue(queue);
	registers[REG_QUEUE_NUM / sizeof(uint32_t)] = VIRTIO_QUEUE_SIZE;
	WriteAddress(REG_QUEUE_DESC_LOW, PhysicalAddress(queue->descriptors));
	WriteAddress(REG_QUEUE_DRIVER_LOW,
		PhysicalAddress(&queue->available_flags));
	WriteAddress(REG_QUEUE_DEVICE_LOW,
		PhysicalAddress(&queue->used_flags));
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_QUEUE_READY / sizeof(uint32_t)] = 1;
	return 0;
}

static int ReadMacAddress(void)
{
	uint32_t generation_before;
	uint32_t generation_after;
	uint32_t low;
	uint32_t high;
	do {
		generation_before = registers[REG_CONFIG_GENERATION / 4];
		low = registers[REG_CONFIG / 4];
		high = registers[(REG_CONFIG + 4) / 4];
		generation_after = registers[REG_CONFIG_GENERATION / 4];
	} while (generation_before != generation_after);
	for (uint32_t index = 0; index < 4; index++) {
		mac_address[index] = (uint8_t)(low >> (index * 8));
	}
	for (uint32_t index = 0; index < 2; index++) {
		mac_address[index + 4] = (uint8_t)(high >> (index * 8));
	}
	return 0;
}

static int InitializeDevice(const DeviceInfo_t *device)
{
	void *__capability mapped =
		__builtin_cheri_address_set(__builtin_cheri_global_data_get(),
			device->physical_address);
	mapped = __builtin_cheri_bounds_set_exact(mapped, VIRTIO_MMIO_SIZE);
	if (!__builtin_cheri_tag_get(mapped)) {
		return -1;
	}
#if defined(__CHERI_CAP_PERMISSION_GLOBAL__) && \
	defined(__CHERI_CAP_PERMISSION_PERMIT_LOAD__) && \
	defined(__CHERI_CAP_PERMISSION_PERMIT_STORE__)
	mapped = __builtin_cheri_perms_and(mapped,
		__CHERI_CAP_PERMISSION_GLOBAL__ |
		__CHERI_CAP_PERMISSION_PERMIT_LOAD__ |
		__CHERI_CAP_PERMISSION_PERMIT_STORE__);
#endif
	registers = (volatile uint32_t *__capability)mapped;
	if (registers[REG_MAGIC / 4] != VIRTIO_MMIO_MAGIC ||
		registers[REG_VERSION / 4] != VIRTIO_VERSION_MODERN ||
		registers[REG_DEVICE_ID / 4] != VIRTIO_NET_DEVICE_ID) {
		return -1;
	}

	registers[REG_STATUS / 4] = 0;
	registers[REG_STATUS / 4] = VIRTIO_STATUS_ACKNOWLEDGE;
	registers[REG_STATUS / 4] = VIRTIO_STATUS_ACKNOWLEDGE |
		VIRTIO_STATUS_DRIVER;
	registers[REG_DEVICE_FEATURES_SEL / 4] = 0;
	uint32_t offered_low = registers[REG_DEVICE_FEATURES / 4];
	registers[REG_DEVICE_FEATURES_SEL / 4] = 1;
	uint32_t offered_high = registers[REG_DEVICE_FEATURES / 4];
	if (!(offered_high & (1U << (VIRTIO_FEATURE_VERSION_1 - 32))) ||
		!(offered_low & (1U << VIRTIO_NET_FEATURE_MAC))) {
		return -1;
	}
	registers[REG_DRIVER_FEATURES_SEL / 4] = 0;
	registers[REG_DRIVER_FEATURES / 4]     = 1U << VIRTIO_NET_FEATURE_MAC;
	registers[REG_DRIVER_FEATURES_SEL / 4] = 1;
	registers[REG_DRIVER_FEATURES / 4]     = 1U << (VIRTIO_FEATURE_VERSION_1 - 32);
	registers[REG_STATUS / 4]              = VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK;
	if (!(registers[REG_STATUS / 4] & VIRTIO_STATUS_FEATURES_OK)) 
	{
		return -1;
	}

	if (SetupQueue(0, &receive_queue) != 0 || SetupQueue(1, &transmit_queue) != 0) 
	{
		return -1;
	}
	for (uint32_t index = 0; index < VIRTIO_QUEUE_SIZE; index++) 
	{
		receive_queue.descriptors[index] = (VirtioDescriptor_t) 
		{
			.address = PhysicalAddress(receive_buffers[index]),
			.length  = VIRTIO_NET_BUFFER_SIZE,
			.flags   = DESC_F_WRITE,
			.next    = 0
		};
		receive_queue.available_ring[index] = (uint16_t)index;
	}
	receive_queue.available_index = VIRTIO_QUEUE_SIZE;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_STATUS / 4] = VIRTIO_STATUS_ACKNOWLEDGE |
		VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK |
		VIRTIO_STATUS_DRIVER_OK;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_QUEUE_NOTIFY / 4] = 0;
	return ReadMacAddress();
}

int VirtioNetInit(void)
{
	if (initialization_attempted) {
		return initialization_result;
	}
	initialization_attempted = 1;
	DeviceLibrary_t *__capability devices =
		(DeviceLibrary_t *__capability)OpenLibrary(DEVICE_LIBRARY_NAME, DEVICE_LIBRARY_VERSION);
	if (!devices) {
		return initialization_result;
	}
	const DeviceInfo_t *network_device = devices->FindDeviceByDriver(VIRTIO_NET_DRIVER_NAME, 0);
	if (network_device) {
		initialization_result = InitializeDevice(network_device);
	}
	CloseLibrary(&devices->library);
	return initialization_result;
}

int VirtioNetGetMac(uint8_t *address, size_t capacity)
{
	if (!address || capacity < sizeof(mac_address) ||
		initialization_result != 0 || !__builtin_cheri_tag_get(address)) {
		return -1;
	}
	uint64_t base = __builtin_cheri_base_get(address);
	uint64_t current = __builtin_cheri_address_get(address);
	uint64_t bound = __builtin_cheri_length_get(address);
	if (current < base || current - base > bound ||
		sizeof(mac_address) > bound - (current - base)) {
		return -1;
	}
	for (size_t index = 0; index < sizeof(mac_address); index++) {
		address[index] = mac_address[index];
	}
	return 0;
}

int VirtioNetReceive(void *frame, size_t capacity)
{
	if (!frame || !capacity || !__builtin_cheri_tag_get(frame) || initialization_result != 0) 
	{
		return -1;
	}
	uint64_t base = __builtin_cheri_base_get(frame);
	uint64_t current = __builtin_cheri_address_get(frame);
	uint64_t bound = __builtin_cheri_length_get(frame);
	if (current < base || current - base > bound || capacity > bound - (current - base)) 
	{
		return -1;
	}
	if (receive_queue.used_index == receive_last_used) 
	{
		return 0;
	}
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	uint16_t used_slot = receive_last_used % VIRTIO_QUEUE_SIZE;
	uint32_t descriptor = receive_queue.used_ring[used_slot].id;
	uint32_t used_length = receive_queue.used_ring[used_slot].length;
	if (descriptor >= VIRTIO_QUEUE_SIZE || used_length < VIRTIO_NET_HEADER_SIZE) 
	{
		return -1;
	}
	size_t frame_length = used_length - VIRTIO_NET_HEADER_SIZE;
	if (frame_length > capacity || frame_length > VIRTIO_NET_MAX_FRAME) 
	{
		frame_length = 0;
	}
	for (size_t index = 0; index < frame_length; index++) 
	{
		((uint8_t *)frame)[index] = receive_buffers[descriptor][VIRTIO_NET_HEADER_SIZE + index];
	}
	receive_last_used++;
	uint16_t available_index = receive_queue.available_index;
	receive_queue.available_ring[available_index % VIRTIO_QUEUE_SIZE] = (uint16_t)descriptor;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	receive_queue.available_index = available_index + 1;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_QUEUE_NOTIFY / 4] = 0;
	return frame_length ? (int)frame_length : -1;
}

int VirtioNetSend(const void *frame, size_t length)
{
	if (!frame || !__builtin_cheri_tag_get(frame) || initialization_result != 0 || length < 14 || length > VIRTIO_NET_MAX_FRAME) 
	{
		return -1;
	}
	uint64_t base = __builtin_cheri_base_get(frame);
	uint64_t current = __builtin_cheri_address_get(frame);
	uint64_t bound = __builtin_cheri_length_get(frame);
	if (current < base || current - base > bound || length > bound - (current - base)) 
	{
		return -1;
	}
	LockTransmit();
	uint32_t spins = 0;
	while (transmit_queue.used_index != transmit_last_used && spins++ < VIRTIO_WAIT_LIMIT) 
	{
	}
	if (transmit_queue.used_index != transmit_last_used) 
	{
		UnlockTransmit();
		return -1;
	}
	for (size_t index = 0; index < VIRTIO_NET_HEADER_SIZE; index++) 
	{
		transmit_buffer[index] = 0;
	}
	for (size_t index = 0; index < length; index++) 
	{
		transmit_buffer[VIRTIO_NET_HEADER_SIZE + index] = ((const uint8_t *)frame)[index];
	}
	transmit_queue.descriptors[0] = (VirtioDescriptor_t) {
		.address = PhysicalAddress(transmit_buffer),
		.length  = (uint32_t)(VIRTIO_NET_HEADER_SIZE + length),
		.flags   = 0,
		.next    = 0
	};
	uint16_t available_index = transmit_queue.available_index;
	transmit_queue.available_ring[available_index % VIRTIO_QUEUE_SIZE] = 0;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	transmit_queue.available_index = available_index + 1;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_QUEUE_NOTIFY / 4] = 1;
	spins = 0;
	while (transmit_queue.used_index == transmit_last_used && spins++ < VIRTIO_WAIT_LIMIT) 
	{
	}
	if (transmit_queue.used_index == transmit_last_used) 
	{
		UnlockTransmit();
		return -1;
	}
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	transmit_last_used++;
	int result = transmit_queue.used_ring[ (transmit_last_used - 1) % VIRTIO_QUEUE_SIZE].id == 0 ? 0 : -1;
	UnlockTransmit();
	return result;
}
