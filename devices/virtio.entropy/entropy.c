#include "entropy.h"
#include "libraries/device_library.h"
#include <proto/exec.h>
#include <exec/execbase.h>

#define VIRTIO_MMIO_MAGIC          0x74726976U
#define VIRTIO_RNG_DEVICE_ID       4
#define VIRTIO_VERSION_MODERN      2
#define VIRTIO_STATUS_ACKNOWLEDGE  1
#define VIRTIO_STATUS_DRIVER       2
#define VIRTIO_STATUS_DRIVER_OK    4
#define VIRTIO_STATUS_FEATURES_OK  8
#define VIRTIO_FEATURE_VERSION_1   32
#define VIRTIO_QUEUE_SIZE          8
#define VIRTIO_MMIO_SIZE           0x1000
#define VIRTIO_RNG_CHUNK_SIZE      64
#define VIRTIO_WAIT_LIMIT          100000000U

#define REG_MAGIC               0x000
#define REG_VERSION             0x004
#define REG_DEVICE_ID           0x008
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

#define DESC_F_WRITE            2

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

typedef struct VirtioRNGQueue {
	VirtioDescriptor_t descriptors[VIRTIO_QUEUE_SIZE];
	uint16_t available_flags;
	volatile uint16_t available_index;
	uint16_t available_ring[VIRTIO_QUEUE_SIZE];
	uint16_t used_flags __attribute__((aligned(4)));
	volatile uint16_t used_index;
	VirtioUsedElement_t used_ring[VIRTIO_QUEUE_SIZE];
} __attribute__((aligned(4096))) VirtioRNGQueue_t;

static VirtioRNGQueue_t random_queue __attribute__((aligned(4096)));
static uint8_t random_buffers[VIRTIO_QUEUE_SIZE][VIRTIO_RNG_CHUNK_SIZE]
	__attribute__((aligned(16)));
static volatile uint32_t *__capability registers;
static uint16_t last_used_index;
static volatile uint32_t random_lock;
static int initialization_result = -1;
static uint8_t initialization_attempted;

static uint64_t PhysicalAddress(const void *pointer)
{
	return __builtin_cheri_address_get(pointer);
}

static void WriteAddress(uint32_t offset, uint64_t address)
{
	registers[offset / 4]       = (uint32_t)address;
	registers[(offset + 4) / 4] = (uint32_t)(address >> 32);
}

static void LockRandom(void)
{
	uint32_t previous;
	do {
		__asm__ volatile("cgetaddr t1, %1\n\tamoswap.w.aq %0, %2, (t1)"
			: "=r"(previous)
			: "C"(&random_lock), "r"(1)
			: "t1", "memory");
	} while (previous);
}

static void UnlockRandom(void)
{
	__asm__ volatile("cgetaddr t1, %0\n\tamoswap.w.rl zero, zero, (t1)"
		:: "C"(&random_lock) : "t1", "memory");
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
		registers[REG_DEVICE_ID / 4] != VIRTIO_RNG_DEVICE_ID) 
	{
		return -1;
	}
	registers[REG_STATUS / 4]              = 0;
	registers[REG_STATUS / 4]              = VIRTIO_STATUS_ACKNOWLEDGE;
	registers[REG_STATUS / 4]              = VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER;
	registers[REG_DEVICE_FEATURES_SEL / 4] = 1;
	if (!(registers[0x010 / 4] & (1U << (VIRTIO_FEATURE_VERSION_1 - 32)))) 
	{
		return -1;
	}
	registers[REG_DRIVER_FEATURES_SEL / 4] = 0;
	registers[REG_DRIVER_FEATURES / 4] = 0;
	registers[REG_DRIVER_FEATURES_SEL / 4] = 1;
	registers[REG_DRIVER_FEATURES / 4] = 1U << (VIRTIO_FEATURE_VERSION_1 - 32);
	registers[REG_STATUS / 4] = VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK;
	if (!(registers[REG_STATUS / 4] & VIRTIO_STATUS_FEATURES_OK)) 
	{
		return -1;
	}

	registers[REG_QUEUE_SEL / 4] = 0;
	if (registers[REG_QUEUE_NUM_MAX / 4] < VIRTIO_QUEUE_SIZE) 
	{
		return -1;
	}
	for (size_t byte = 0; byte < sizeof(random_queue); byte++) 
	{
		((volatile uint8_t *)&random_queue)[byte] = 0;
	}
	registers[REG_QUEUE_NUM / 4] = VIRTIO_QUEUE_SIZE;
	WriteAddress(REG_QUEUE_DESC_LOW,   PhysicalAddress(random_queue.descriptors));
	WriteAddress(REG_QUEUE_DRIVER_LOW, PhysicalAddress(&random_queue.available_flags));
	WriteAddress(REG_QUEUE_DEVICE_LOW, PhysicalAddress(&random_queue.used_flags));
	for (uint32_t index = 0; index < VIRTIO_QUEUE_SIZE; index++) 
	{
		random_queue.descriptors[index] = (VirtioDescriptor_t) 
		{
			.address = PhysicalAddress(random_buffers[index]),
			.length  = VIRTIO_RNG_CHUNK_SIZE,
			.flags   = DESC_F_WRITE,
			.next    = 0
		};
		random_queue.available_ring[index] = (uint16_t)index;
	}
	random_queue.available_index = VIRTIO_QUEUE_SIZE;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_QUEUE_READY / 4] = 1;
	registers[REG_STATUS / 4] = VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK | VIRTIO_STATUS_DRIVER_OK;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_QUEUE_NOTIFY / 4] = 0;
	return 0;
}

int VirtioRNGInit(void)
{
	LockRandom();
	if (!initialization_attempted) 
	{
		initialization_attempted = 1;
		DeviceLibrary_t *devices = (DeviceLibrary_t *)OpenLibrary(DEVICE_LIBRARY_NAME, DEVICE_LIBRARY_VERSION);
		if (devices) 
		{
			const DeviceInfo_t *device = devices->FindDeviceByDriver(VIRTIO_RNG_DRIVER_NAME, 0);
			if (device)
				initialization_result = InitializeDevice(device);
			CloseLibrary(&devices->library);
		}
	}
	int result = initialization_result;
	UnlockRandom();
	return result;
}

int VirtioRNGRead(uint8_t *buffer, size_t length)
{
	if (!buffer || !length || !__builtin_cheri_tag_get(buffer))
	{
		return -1;
	}
	uint64_t base = __builtin_cheri_base_get(buffer);
	uint64_t current = __builtin_cheri_address_get(buffer);
	uint64_t bound = __builtin_cheri_length_get(buffer);
	if (current < base || current - base > bound || length > bound - (current - base)) 
	{
		return -1;
	}
	LockRandom();
	if (initialization_result != 0) {
		UnlockRandom();
		return -1;
	}
	size_t copied = 0;
	while (copied < length) 
	{
		uint32_t spins = 0;
		while (random_queue.used_index == last_used_index && spins++ < VIRTIO_WAIT_LIMIT) 
		{
		}
		if (random_queue.used_index == last_used_index) 
		{
			UnlockRandom();
			return -1;
		}
		__asm__ volatile("fence iorw, iorw" ::: "memory");
		uint16_t used_slot = last_used_index % VIRTIO_QUEUE_SIZE;
		uint32_t descriptor = random_queue.used_ring[used_slot].id;
		uint32_t used_length = random_queue.used_ring[used_slot].length;
		if (descriptor >= VIRTIO_QUEUE_SIZE || used_length > VIRTIO_RNG_CHUNK_SIZE) 
		{
			UnlockRandom();
			return -1;
		}
		size_t chunk = used_length;
		if (chunk > length - copied) 
		{
			chunk = length - copied;
		}
		for (size_t index = 0; index < chunk; index++) 
		{
			buffer[copied + index] = random_buffers[descriptor][index];
		}
		copied += chunk;
		last_used_index++;
		uint16_t available_index = random_queue.available_index;
		random_queue.available_ring[available_index % VIRTIO_QUEUE_SIZE] = (uint16_t)descriptor;
		__asm__ volatile("fence iorw, iorw" ::: "memory");
		random_queue.available_index = available_index + 1;
		__asm__ volatile("fence iorw, iorw" ::: "memory");
		registers[REG_QUEUE_NOTIFY / 4] = 0;
		if (!used_length) 
		{
			UnlockRandom();
			return -1;
		}
	}
	UnlockRandom();
	return (int)copied;
}
