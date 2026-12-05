#include "block.h"
#include "libraries/device_library.h"
#include <stddef.h>
#include <proto/exec.h>
#include <exec/execbase.h>

extern void uart_puts(const char *text);

#define VIRTIO_MMIO_SIZE 0x1000
#define VIRTIO_MAGIC 0x74726976U
#define VIRTIO_DEVICE_BLOCK 2
#define VIRTIO_VERSION_MODERN 2
#define VIRTIO_STATUS_ACKNOWLEDGE 1
#define VIRTIO_STATUS_DRIVER 2
#define VIRTIO_STATUS_DRIVER_OK 4
#define VIRTIO_STATUS_FEATURES_OK 8
#define VIRTIO_FEATURE_BLK_FLUSH 9
#define VIRTIO_FEATURE_VERSION_1 32
#define VIRTIO_QUEUE_SIZE 8
#define VIRTIO_BLOCK_SIZE 512
#define VIRTIO_BLOCK_MAX_TRANSFER (1024U * 1024U)
/* QEMU virt uses the same 10 MHz timebase as the runtime clock adapter.
 * Bound elapsed time, not guest instruction throughput: asynchronous reads and
 * host flushes must not fail merely because a CPU exhausts a polling budget. */
#define VIRTIO_REQUEST_TIMEOUT_TICKS (30ULL * 10000000ULL)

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
#define REG_QUEUE_DESC_HIGH     0x084
#define REG_QUEUE_DRIVER_LOW    0x090
#define REG_QUEUE_DRIVER_HIGH   0x094
#define REG_QUEUE_DEVICE_LOW    0x0a0
#define REG_QUEUE_DEVICE_HIGH   0x0a4
#define REG_CONFIG              0x100

#define DESC_F_NEXT     1
#define DESC_F_WRITE    2
#define DESC_F_INDIRECT 4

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

typedef struct VirtioBlockHeader {
	uint32_t type;
	uint32_t reserved;
	uint64_t sector;
} VirtioBlockHeader_t;

typedef struct VirtioQueue {
	VirtioDescriptor_t descriptors[VIRTIO_QUEUE_SIZE];
	uint16_t available_flags;
	volatile uint16_t available_index;
	uint16_t available_ring[VIRTIO_QUEUE_SIZE];
	uint16_t used_flags __attribute__((aligned(4)));
	volatile uint16_t used_index;
	VirtioUsedElement_t used_ring[VIRTIO_QUEUE_SIZE];
} __attribute__((aligned(4096))) VirtioQueue_t;

typedef struct VirtioBlockState {
	volatile uint32_t *__capability registers;
	const DeviceInfo_t *device_info;
	uint64_t capacity_blocks;
	uint64_t features;
	volatile uint32_t lock;
	uint16_t last_used_index;
	uint8_t initialized;
	uint32_t open_count;
} VirtioBlockState_t;

static VirtioQueue_t request_queue __attribute__((aligned(4096)));
static VirtioBlockHeader_t request_header __attribute__((aligned(16)));
static volatile uint8_t request_status __attribute__((aligned(16)));
static VirtioBlockState_t block_state;
static int initialization_result = VIRTIO_DEVICE_ENODEV;

static int VirtioOpenDevice(const char *unit_name, IORequest_t *request);
static int VirtioCloseDevice(IORequest_t *request);
static int VirtioDoIO(IORequest_t *request);
static uint64_t VirtioGetCapacity(const IORequest_t *request);
static uint32_t VirtioGetBlockSize(const IORequest_t *request);

VirtioDeviceLibrary_t VirtioDeviceLibrary = {
	.library = {
		.name = VIRTIO_DEVICE_NAME,
		.version = VIRTIO_DEVICE_VERSION,
		.revision = VIRTIO_DEVICE_REVISION,
		.open_count = 0
	},
	.OpenDevice = VirtioOpenDevice,
	.CloseDevice = VirtioCloseDevice,
	.DoIO = VirtioDoIO,
	.GetCapacity = VirtioGetCapacity,
	.GetBlockSize = VirtioGetBlockSize
};

static void PrintDecimal(uint32_t value)
{
	char digits[10];
	uint32_t count = 0;
	do 
	{
		digits[count++] = (char)('0' + value % 10);
		value /= 10;
	} while (value);
	while (count) 
	{
		char text[2] = { digits[--count], '\0' };
		uart_puts(text);
	}
}

static int NamesMatch(const char *left, const char *right)
{
	if (!left || !right) 
	{
		return 0;
	}
	while (*left && *left == *right) 
	{
		left++;
		right++;
	}
	return *left == *right;
}

static uint64_t PhysicalAddress(const void *pointer)
{
	return __builtin_cheri_address_get(pointer);
}

static uint32_t ReadRegister(uint32_t offset)
{
	return block_state.registers[offset / sizeof(uint32_t)];
}

static void WriteRegister(uint32_t offset, uint32_t value)
{
	block_state.registers[offset / sizeof(uint32_t)] = value;
}

static void WriteAddress(uint32_t low_offset, uint64_t address)
{
	WriteRegister(low_offset, (uint32_t)address);
	WriteRegister(low_offset + sizeof(uint32_t), (uint32_t)(address >> 32));
}

static int SetupQueue(void)
{
	WriteRegister(REG_QUEUE_SEL, 0);
	uint32_t max_size = ReadRegister(REG_QUEUE_NUM_MAX);
	if (max_size < VIRTIO_QUEUE_SIZE) 
	{
		return VIRTIO_DEVICE_ENOTSUP;
	}

	for (size_t i = 0; i < sizeof(request_queue); i++) 
	{
		((volatile uint8_t *)&request_queue)[i] = 0;
	}

	WriteRegister(REG_QUEUE_NUM, VIRTIO_QUEUE_SIZE);
	WriteAddress(REG_QUEUE_DESC_LOW, PhysicalAddress(request_queue.descriptors));
	WriteAddress(REG_QUEUE_DRIVER_LOW, PhysicalAddress(&request_queue.available_flags));
	WriteAddress(REG_QUEUE_DEVICE_LOW, PhysicalAddress(&request_queue.used_flags));
	WriteRegister(REG_QUEUE_READY, 1);
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	return VIRTIO_DEVICE_OK;
}

static int NegotiateFeatures(void)
{
	uint64_t offered;
	WriteRegister(REG_DEVICE_FEATURES_SEL, 0);
	offered = ReadRegister(REG_DEVICE_FEATURES);
	WriteRegister(REG_DEVICE_FEATURES_SEL, 1);
	offered |= (uint64_t)ReadRegister(REG_DEVICE_FEATURES) << 32;

	if (!(offered & (1ULL << VIRTIO_FEATURE_VERSION_1))) 
	{
		return VIRTIO_DEVICE_ENOTSUP;
	}

	block_state.features = 1ULL << VIRTIO_FEATURE_VERSION_1;
	if (offered & (1ULL << VIRTIO_FEATURE_BLK_FLUSH)) 
	{
		block_state.features |= 1ULL << VIRTIO_FEATURE_BLK_FLUSH;
	}
	WriteRegister(REG_DRIVER_FEATURES_SEL, 0);
	WriteRegister(REG_DRIVER_FEATURES, (uint32_t)block_state.features);
	WriteRegister(REG_DRIVER_FEATURES_SEL, 1);
	WriteRegister(REG_DRIVER_FEATURES, (uint32_t)(block_state.features >> 32));
	return VIRTIO_DEVICE_OK;
}

static int ResetBlockQueue(void)
{
	WriteRegister(REG_STATUS, 0);
	block_state.initialized = 0;
	block_state.last_used_index = 0;
	WriteRegister(REG_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);
	WriteRegister(REG_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);
	int result = NegotiateFeatures();
	if (result != VIRTIO_DEVICE_OK) 
	{
		goto failed;
	}
	WriteRegister(REG_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK);
	if (!(ReadRegister(REG_STATUS) & VIRTIO_STATUS_FEATURES_OK)) 
	{
		result = VIRTIO_DEVICE_ENOTSUP;
		goto failed;
	}
	result = SetupQueue();
	if (result != VIRTIO_DEVICE_OK) 
	{
		goto failed;
	}
	WriteRegister(REG_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK | VIRTIO_STATUS_DRIVER_OK);
	block_state.initialized = 1;
	return VIRTIO_DEVICE_OK;

failed:
	WriteRegister(REG_STATUS, ReadRegister(REG_STATUS) | 0x80);
	return result;
}

static int ReadCapacity(void)
{
	uint32_t before;
	uint32_t after;
	uint32_t low;
	uint32_t high;
	do 
	{
		before = ReadRegister(REG_CONFIG - sizeof(uint32_t));
		low    = ReadRegister(REG_CONFIG);
		high   = ReadRegister(REG_CONFIG + sizeof(uint32_t));
		after  = ReadRegister(REG_CONFIG - sizeof(uint32_t));
	} while (before != after);

	block_state.capacity_blocks = ((uint64_t)high << 32) | low;
	return block_state.capacity_blocks ? VIRTIO_DEVICE_OK : VIRTIO_DEVICE_EIO;
}

int VirtioDeviceInit(void)
{
	if (block_state.initialized) 
	{
		return initialization_result;
	}

	DeviceLibrary_t *__capability device_library = (DeviceLibrary_t *__capability)OpenLibrary(DEVICE_LIBRARY_NAME, DEVICE_LIBRARY_VERSION);
	if (!device_library) 
	{
		uart_puts("virtio.device: device.library unavailable\r\n");
		initialization_result = VIRTIO_DEVICE_ENODEV;
		return initialization_result;
	}

	const DeviceInfo_t *device = device_library->FindDeviceByDriver(VIRTIO_BLOCK_DRIVER_NAME, 0);
	if (!device) 
	{
		uart_puts("virtio.device: virtio block unit not found\r\n");
		CloseLibrary(&device_library->library);
		initialization_result = VIRTIO_DEVICE_ENODEV;
		return initialization_result;
	}
	block_state.device_info = device;

	void *__capability registers = __builtin_cheri_address_set(__builtin_cheri_global_data_get(), device->physical_address);
	registers = __builtin_cheri_bounds_set_exact(registers, VIRTIO_MMIO_SIZE);
	if (!__builtin_cheri_tag_get(registers)) 
	{
		uart_puts("virtio.device: invalid MMIO capability\r\n");
		CloseLibrary(&device_library->library);
		initialization_result = VIRTIO_DEVICE_ENODEV;
		return initialization_result;
	}
#if defined(__CHERI_CAP_PERMISSION_GLOBAL__) && \
	defined(__CHERI_CAP_PERMISSION_PERMIT_LOAD__) && \
	defined(__CHERI_CAP_PERMISSION_PERMIT_STORE__)
	registers = __builtin_cheri_perms_and(registers,
		__CHERI_CAP_PERMISSION_GLOBAL__ |
		__CHERI_CAP_PERMISSION_PERMIT_LOAD__ |
		__CHERI_CAP_PERMISSION_PERMIT_STORE__);
#endif
	block_state.registers = (volatile uint32_t *__capability)registers;

	if (ReadRegister(REG_MAGIC) != VIRTIO_MAGIC) 
	{
		uart_puts("virtio.device: invalid MMIO magic\r\n");
		CloseLibrary(&device_library->library);
		initialization_result = VIRTIO_DEVICE_ENODEV;
		return initialization_result;
	}
	if (ReadRegister(REG_VERSION) != VIRTIO_VERSION_MODERN) 
	{
		uart_puts("virtio.device: modern MMIO transport required\r\n");
		CloseLibrary(&device_library->library);
		initialization_result = VIRTIO_DEVICE_ENOTSUP;
		return initialization_result;
	}
	if (ReadRegister(REG_DEVICE_ID) != VIRTIO_DEVICE_BLOCK) 
	{
		uart_puts("virtio.device: MMIO device is not block storage\r\n");
		CloseLibrary(&device_library->library);
		initialization_result = VIRTIO_DEVICE_ENODEV;
		return initialization_result;
	}

	WriteRegister(REG_STATUS, 0);
	WriteRegister(REG_STATUS, VIRTIO_STATUS_ACKNOWLEDGE);
	WriteRegister(REG_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER);
	initialization_result = NegotiateFeatures();
	if (initialization_result != VIRTIO_DEVICE_OK) 
	{
		uart_puts("virtio.device: required feature negotiation failed\r\n");
		goto failed;
	}

	WriteRegister(REG_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK);
	if (!(ReadRegister(REG_STATUS) & VIRTIO_STATUS_FEATURES_OK)) 
	{
		uart_puts("virtio.device: device rejected negotiated features\r\n");
		initialization_result = VIRTIO_DEVICE_ENOTSUP;
		goto failed;
	}
	initialization_result = SetupQueue();
	if (initialization_result != VIRTIO_DEVICE_OK) 
	{
		uart_puts("virtio.device: virtqueue setup failed\r\n");
		goto failed;
	}
	initialization_result = ReadCapacity();
	if (initialization_result != VIRTIO_DEVICE_OK) 
	{
		uart_puts("virtio.device: invalid capacity configuration\r\n");
		goto failed;
	}

	WriteRegister(REG_STATUS, VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER | VIRTIO_STATUS_FEATURES_OK | VIRTIO_STATUS_DRIVER_OK);
	block_state.initialized = 1;
	CloseLibrary(&device_library->library);
	return VIRTIO_DEVICE_OK;

failed:
	WriteRegister(REG_STATUS, ReadRegister(REG_STATUS) | 0x80);
	CloseLibrary(&device_library->library);
	return initialization_result;
}

static int VirtioOpenDevice(const char *unit_name, IORequest_t *request)
{
	if (!request || !block_state.device_info || !unit_name ||
		(!NamesMatch(unit_name, block_state.device_info->name) &&
		 !NamesMatch(unit_name, VIRTIO_BLOCK_DRIVER_NAME))) 
	{
		return VIRTIO_DEVICE_EINVAL;
	}
	if (!block_state.initialized) 
	{
		return initialization_result;
	}

	Lock(&block_state.lock);
	if (request->device || request->message.queued) 
	{
		Unlock(&block_state.lock);
		return VIRTIO_DEVICE_EINVAL;
	}
	request->device = &block_state;
	request->error  = VIRTIO_DEVICE_OK;
	request->actual = 0;
	block_state.open_count++;
	Unlock(&block_state.lock);
	return VIRTIO_DEVICE_OK;
}

static int VirtioCloseDevice(IORequest_t *request)
{
	if (!request) 
	{
		return VIRTIO_DEVICE_EINVAL;
	}

	Lock(&block_state.lock);
	if (request->device != &block_state || request->message.queued || block_state.open_count == 0) 
	{
		Unlock(&block_state.lock);
		return VIRTIO_DEVICE_EINVAL;
	}
	request->device = 0;
	block_state.open_count--;
	Unlock(&block_state.lock);
	return VIRTIO_DEVICE_OK;
}

static int ValidateBuffer(const IORequest_t *request)
{
	if (!request->data || !__builtin_cheri_tag_get(request->data)) 
	{
		return VIRTIO_DEVICE_EINVAL;
	}
	if (request->length == 0 || request->length > VIRTIO_BLOCK_MAX_TRANSFER || request->length > UINT32_MAX) 
	{
		return VIRTIO_DEVICE_EINVAL;
	}
	if ((request->length % VIRTIO_BLOCK_SIZE) != 0 || (request->offset % VIRTIO_BLOCK_SIZE) != 0) 
	{
		return VIRTIO_DEVICE_EINVAL;
	}

	uint64_t address = __builtin_cheri_address_get(request->data);
	uint64_t base = __builtin_cheri_base_get(request->data);
	uint64_t bound = __builtin_cheri_length_get(request->data);
	if (address < base || address - base > bound || request->length > bound - (address - base)) 
	{
		return VIRTIO_DEVICE_EINVAL;
	}
	return VIRTIO_DEVICE_OK;
}

static int VirtioDoIO(IORequest_t *request)
{
	if (!request || request->device != &block_state || !block_state.initialized) 
	{ 
		return VIRTIO_DEVICE_EINVAL;
	}

	uint32_t type;
	uint64_t sector = 0;
	if (request->command == VIRTIO_BLK_CMD_READ || request->command == VIRTIO_BLK_CMD_WRITE) 
	{
		int result = ValidateBuffer(request);
		if (result != VIRTIO_DEVICE_OK) 
		{
			request->error  = result;
			request->actual = 0;
			return result;
		}
		sector = request->offset / VIRTIO_BLOCK_SIZE;
		uint64_t sectors = request->length / VIRTIO_BLOCK_SIZE;
		if (sector > block_state.capacity_blocks || sectors > block_state.capacity_blocks - sector) 
		{
			request->error  = VIRTIO_DEVICE_EINVAL;
			request->actual = 0;
			return VIRTIO_DEVICE_EINVAL;
		}
		type = request->command == VIRTIO_BLK_CMD_READ ? 0 : 1;
	} 
	else if (request->command == VIRTIO_BLK_CMD_FLUSH) 
	{
		if (!(block_state.features & (1ULL << VIRTIO_FEATURE_BLK_FLUSH))) 
		{
			request->error  = VIRTIO_DEVICE_ENOTSUP;
			request->actual = 0;
			return VIRTIO_DEVICE_ENOTSUP;
		}
		type = 4;
	} 
	else 
	{
		request->error  = VIRTIO_DEVICE_ENOTSUP;
		request->actual = 0;
		return VIRTIO_DEVICE_ENOTSUP;
	}

	Lock(&block_state.lock);
	request_header.type     = type;
	request_header.reserved = 0;
	request_header.sector   = sector;
	request_status          = 0xff;

	VirtioDescriptor_t *descriptors = request_queue.descriptors;
	descriptors[0].address = PhysicalAddress(&request_header);
	descriptors[0].length = sizeof(request_header);
	descriptors[0].flags = DESC_F_NEXT;
	descriptors[0].next = 1;

	if (request->command != VIRTIO_BLK_CMD_FLUSH) 
	{
		descriptors[1].address = PhysicalAddress(request->data);
		descriptors[1].length  = (uint32_t)request->length;
		descriptors[1].flags   = DESC_F_NEXT | (request->command == VIRTIO_BLK_CMD_READ ? DESC_F_WRITE : 0);
		descriptors[1].next    = 2;
		descriptors[2].address = PhysicalAddress((const void *)&request_status);
		descriptors[2].length  = sizeof(request_status);
		descriptors[2].flags   = DESC_F_WRITE;
		descriptors[2].next    = 0;
	} 
	else 
	{
		descriptors[1].address = PhysicalAddress((const void *)&request_status);
		descriptors[1].length  = sizeof(request_status);
		descriptors[1].flags   = DESC_F_WRITE;
		descriptors[1].next    = 0;
	}

	uint16_t available_index = request_queue.available_index;
	request_queue.available_ring[available_index % VIRTIO_QUEUE_SIZE] = 0;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	request_queue.available_index = available_index + 1;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	WriteRegister(REG_QUEUE_NOTIFY, 0);

	uint16_t expected_index = block_state.last_used_index + 1;
	uint64_t started,now;
	__asm__ volatile("rdtime %0" : "=r"(started));
	while (request_queue.used_index != expected_index)
	{
		__asm__ volatile("rdtime %0" : "=r"(now));
		if (now-started >= VIRTIO_REQUEST_TIMEOUT_TICKS) break;
	}
	if (request_queue.used_index != expected_index) 
	{
		uart_puts("virtio.device: queue timeout, used index ");
		PrintDecimal(request_queue.used_index);
		uart_puts(", expected ");
		PrintDecimal(expected_index);
		uart_puts(", available ");
		PrintDecimal(request_queue.available_index);
		uart_puts(", command ");
		PrintDecimal(request->command);
		uart_puts(", sector ");
		PrintDecimal((uint32_t)sector);
		uart_puts(", length ");
		PrintDecimal((uint32_t)request->length);
		uart_puts(", status ");
		PrintDecimal(ReadRegister(REG_STATUS));
		uart_puts("\r\n");
		request->error = VIRTIO_DEVICE_ETIMEOUT;
		request->actual = 0;
		int reset_result = ResetBlockQueue();
		if (reset_result != VIRTIO_DEVICE_OK) 
		{
			uart_puts("virtio.device: queue reset failed\r\n");
		}
		Unlock(&block_state.lock);
		return VIRTIO_DEVICE_ETIMEOUT;
	}
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	block_state.last_used_index = expected_index;

	int result = request_status == 0 ? VIRTIO_DEVICE_OK : VIRTIO_DEVICE_EIO;
	if (result != VIRTIO_DEVICE_OK) 
	{
		uart_puts("virtio.device: block status error ");
		PrintDecimal(request_status);
		uart_puts(", command ");
		PrintDecimal(request->command);
		uart_puts(", sector ");
		PrintDecimal((uint32_t)sector);
		uart_puts("\r\n");
	}
	request->error = result;
	request->actual = result == VIRTIO_DEVICE_OK && request->command != VIRTIO_BLK_CMD_FLUSH ? request->length : 0;
	Unlock(&block_state.lock);
	return result;
}

static uint64_t VirtioGetCapacity(const IORequest_t *request)
{
	return request && request->device == &block_state ? block_state.capacity_blocks : 0;
}

static uint32_t VirtioGetBlockSize(const IORequest_t *request)
{
	return request && request->device == &block_state ? VIRTIO_BLOCK_SIZE : 0;
}
