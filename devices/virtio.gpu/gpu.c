#include "gpu.h"
#include "libraries/device_library.h"
#include <stddef.h>
#include <proto/exec.h>
#include <exec/execbase.h>

extern void uart_puts(const char *text);

#define VIRTIO_MMIO_MAGIC	  0x74726976U
#define VIRTIO_GPU_DEVICE_ID	  16
#define VIRTIO_VERSION_MODERN	  2
#define VIRTIO_STATUS_ACKNOWLEDGE 1
#define VIRTIO_STATUS_DRIVER	  2
#define VIRTIO_STATUS_DRIVER_OK   4
#define VIRTIO_STATUS_FEATURES_OK 8
#define VIRTIO_FEATURE_VERSION_1  32
#define VIRTIO_QUEUE_SIZE	  8
#define VIRTIO_WAIT_LIMIT	  100000000U

#define REG_MAGIC		 0x000
#define REG_VERSION		 0x004
#define REG_DEVICE_ID		 0x008
#define REG_DEVICE_FEATURES	 0x010
#define REG_DEVICE_FEATURES_SEL  0x014
#define REG_DRIVER_FEATURES	 0x020
#define REG_DRIVER_FEATURES_SEL  0x024
#define REG_QUEUE_SEL		 0x030
#define REG_QUEUE_NUM_MAX	 0x034
#define REG_QUEUE_NUM		 0x038
#define REG_QUEUE_READY		 0x044
#define REG_QUEUE_NOTIFY	 0x050
#define REG_STATUS		 0x070
#define REG_QUEUE_DESC_LOW	 0x080
#define REG_QUEUE_DRIVER_LOW     0x090
#define REG_QUEUE_DEVICE_LOW     0x0a0

#define DESC_F_NEXT  1
#define DESC_F_WRITE 2

#define GPU_CMD_GET_DISPLAY_INFO	0x0100
#define GPU_RESP_OK_DISPLAY_INFO	0x1101
#define GPU_CMD_RESOURCE_CREATE_2D	0x0101
#define GPU_CMD_SET_SCANOUT		0x0103
#define GPU_CMD_RESOURCE_FLUSH		0x0104
#define GPU_CMD_TRANSFER_TO_HOST_2D	0x0105
#define GPU_CMD_RESOURCE_ATTACH_BACKING 0x0106
#define GPU_RESP_OK_NODATA		0x1100
#define GPU_FORMAT_B8G8R8X8_UNORM	2
#define GPU_RESOURCE_ID			1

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

typedef struct VirtioGPUQueue {
	VirtioDescriptor_t descriptors[VIRTIO_QUEUE_SIZE];
	uint16_t available_flags;
	volatile uint16_t available_index;
	uint16_t available_ring[VIRTIO_QUEUE_SIZE];
	uint16_t used_flags __attribute__((aligned(4)));
	volatile uint16_t used_index;
	VirtioUsedElement_t used_ring[VIRTIO_QUEUE_SIZE];
} __attribute__((aligned(4096))) VirtioGPUQueue_t;

typedef struct VirtioGPUHeader {
	uint32_t type;
	uint32_t flags;
	uint64_t fence_id;
	uint32_t context_id;
	uint32_t padding;
} VirtioGPUHeader_t;

typedef struct VirtioGPURect {
	uint32_t x;
	uint32_t y;
	uint32_t width;
	uint32_t height;
} VirtioGPURect_t;

typedef struct VirtioGPUResourceCreate2D {
	VirtioGPUHeader_t header;
	uint32_t resource_id;
	uint32_t format;
	uint32_t width;
	uint32_t height;
} VirtioGPUResourceCreate2D_t;

typedef struct VirtioGPUBackingEntry {
	uint64_t address;
	uint32_t length;
	uint32_t padding;
} VirtioGPUBackingEntry_t;

typedef struct VirtioGPUResourceAttachBacking {
	VirtioGPUHeader_t header;
	uint32_t resource_id;
	uint32_t entry_count;
	VirtioGPUBackingEntry_t entry;
} VirtioGPUResourceAttachBacking_t;

typedef struct VirtioGPUSetScanout {
	VirtioGPUHeader_t header;
	VirtioGPURect_t rectangle;
	uint32_t scanout_id;
	uint32_t resource_id;
} VirtioGPUSetScanout_t;

typedef struct VirtioGPUTransferToHost2D {
	VirtioGPUHeader_t header;
	VirtioGPURect_t rectangle;
	uint64_t offset;
	uint32_t resource_id;
	uint32_t padding;
} VirtioGPUTransferToHost2D_t;

typedef struct VirtioGPUResourceFlush {
	VirtioGPUHeader_t header;
	VirtioGPURect_t rectangle;
	uint32_t resource_id;
	uint32_t padding;
} VirtioGPUResourceFlush_t;

typedef struct VirtioGPUResponse {
	uint32_t type;
	uint32_t flags;
	uint64_t fence_id;
	uint32_t context_id;
	uint32_t padding;
} VirtioGPUResponse_t;

_Static_assert(sizeof(VirtioGPUHeader_t) == 24, "virtio-gpu control header size");
_Static_assert(sizeof(VirtioGPUBackingEntry_t) == 16,
	"virtio-gpu backing entry size");
_Static_assert(sizeof(VirtioGPUResponse_t) == 24,
	"virtio-gpu response header size");

static VirtioGPUQueue_t control_queue __attribute__((aligned(4096)));
static VirtioGPUQueue_t cursor_queue __attribute__((aligned(4096)));
static int cursor_queue_ready;

static uint32_t *framebuffer;
static uint32_t *framebuffers[2];
static unsigned scanout_resource;
static uint32_t frame_width=VIRTIO_GPU_WIDTH,frame_height=VIRTIO_GPU_HEIGHT;
static size_t framebuffer_bytes;
typedef struct GPUDisplayInfo {VirtioGPUHeader_t header;struct {VirtioGPURect_t rectangle;uint32_t enabled,flags;} modes[16];} GPUDisplayInfo;
static GPUDisplayInfo display_info __attribute__((aligned(16)));
static VirtioGPUResponse_t response __attribute__((aligned(16)));
static volatile uint32_t *__capability registers;
static volatile uint32_t queue_lock;
static uint16_t last_used_index;
static int initialization_result = -1;
static uint8_t initialized;
static uint8_t initialization_attempted;
volatile uint32_t gpu_locks = 0;

static uint64_t PhysicalAddress(const void *pointer)
{
	return __builtin_cheri_address_get(pointer);
}

static void WriteAddress(uint32_t offset, uint64_t address)
{
	registers[offset / sizeof(uint32_t)]			  = (uint32_t)address;
	registers[(offset + sizeof(uint32_t)) / sizeof(uint32_t)] = (uint32_t)(address >> 32);
}

/*
static void Lock(void)
{
	uint32_t previous;
	do {
		__asm__ volatile("cgetaddr t1, %1\n\tamoswap.w.aq %0, %2, (t1)"
			: "=r"(previous)
			: "C"(&queue_lock), "r"(1)
			: "t1", "memory");
	} while (previous);
}
*/

/*
static void Unlock(void)
{
	__asm__ volatile("cgetaddr t1, %0\n\tamoswap.w.rl zero, zero, (t1)"
		:: "C"(&queue_lock) : "t1", "memory");
}
*/

static int SubmitReply(const void *command,uint32_t command_size,void *reply,uint32_t reply_size,uint32_t expected_type)
{
	if (!initialized || !command || command_size < sizeof(VirtioGPUHeader_t)) 
	{
		return -1;
	}

	Lock(&gpu_locks);
	for(uint32_t i=0;i<reply_size;i++)((volatile uint8_t *)reply)[i]=0;
	VirtioDescriptor_t *descriptors = control_queue.descriptors;
	descriptors[0] = (VirtioDescriptor_t) {
		.address = PhysicalAddress(command),
		.length  = command_size,
		.flags   = DESC_F_NEXT,
		.next	 = 1
	};
	descriptors[1] = (VirtioDescriptor_t) {
		.address = PhysicalAddress(reply),
		.length  = reply_size,
		.flags   = DESC_F_WRITE,
		.next	 = 0
	};

	uint16_t available_index = control_queue.available_index;
	control_queue.available_ring[available_index % VIRTIO_QUEUE_SIZE] = 0;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	control_queue.available_index = available_index + 1;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_QUEUE_NOTIFY / sizeof(uint32_t)] = 0;

	uint16_t expected_index = last_used_index + 1;
	uint32_t spins = 0;
	while (control_queue.used_index != expected_index && spins < VIRTIO_WAIT_LIMIT) 
	{
		spins++;
	}
	if (control_queue.used_index != expected_index) 
	{
		/* The device may still complete this descriptor after our wait
		 * limit. Resync so later commands don't wait for an index that
		 * has already been consumed (this froze Workbench rendering). */
		last_used_index = control_queue.used_index;
		uart_puts("virtio-gpu: control queue timed out\r\n");
		Unlock(&gpu_locks);
		return -1;
	}
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	last_used_index = expected_index;

	uint16_t used_slot = (uint16_t)(((uint32_t)last_used_index + VIRTIO_QUEUE_SIZE - 1) % VIRTIO_QUEUE_SIZE);
	int result = control_queue.used_ring[used_slot].id == 0 && ((VirtioGPUResponse_t *)reply)->type == expected_type ? 0 : -1;
	Unlock(&gpu_locks);
	return result;
}

static int SetupQueue(VirtioGPUQueue_t *queue,unsigned index)
{
	registers[REG_QUEUE_SEL / sizeof(uint32_t)] = index;
	if (registers[REG_QUEUE_NUM_MAX / sizeof(uint32_t)] < VIRTIO_QUEUE_SIZE) 
	{
		return -1;
	}
	for (size_t byte = 0; byte < sizeof(*queue); byte++)
	{
		((volatile uint8_t *)queue)[byte] = 0;
	}

	queue->available_flags=index?1:0; /* Cursor completion is polled, no IRQ needed. */
	registers[REG_QUEUE_NUM / sizeof(uint32_t)] = VIRTIO_QUEUE_SIZE;
	WriteAddress(REG_QUEUE_DESC_LOW, PhysicalAddress(queue->descriptors));
	WriteAddress(REG_QUEUE_DRIVER_LOW, PhysicalAddress(&queue->available_flags));
	WriteAddress(REG_QUEUE_DEVICE_LOW, PhysicalAddress(&queue->used_flags));
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	registers[REG_QUEUE_READY / sizeof(uint32_t)] = 1;
	return 0;
}

static int InitializeDevice(const DeviceInfo_t *device)
{
	void *__capability mapped =
		__builtin_cheri_address_set(__builtin_cheri_global_data_get(),
			device->physical_address);
	mapped = __builtin_cheri_bounds_set_exact(mapped, device->size);
	if (!__builtin_cheri_tag_get(mapped)) 
	{
		uart_puts("virtio-gpu: invalid MMIO capability\r\n");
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
	if (registers[REG_MAGIC / sizeof(uint32_t)] != VIRTIO_MMIO_MAGIC ||
		registers[REG_VERSION / sizeof(uint32_t)] != VIRTIO_VERSION_MODERN ||
		registers[REG_DEVICE_ID / sizeof(uint32_t)] != VIRTIO_GPU_DEVICE_ID) 
	{
		uart_puts("virtio-gpu: invalid modern MMIO device\r\n");
		return -1;
	}

	registers[REG_STATUS / sizeof(uint32_t)] = 0;
	registers[REG_STATUS / sizeof(uint32_t)] = VIRTIO_STATUS_ACKNOWLEDGE;
	registers[REG_STATUS / sizeof(uint32_t)] = VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER;
	registers[REG_DEVICE_FEATURES_SEL / sizeof(uint32_t)] = 1;
	uint32_t high_features =
		registers[REG_DEVICE_FEATURES / sizeof(uint32_t)];
	if (!(high_features & (1U << (VIRTIO_FEATURE_VERSION_1 - 32)))) {
		uart_puts("virtio-gpu: modern transport feature missing\r\n");
		return -1;
	}
	registers[REG_DRIVER_FEATURES_SEL / sizeof(uint32_t)] = 0;
	registers[REG_DRIVER_FEATURES / sizeof(uint32_t)]     = 0;
	registers[REG_DRIVER_FEATURES_SEL / sizeof(uint32_t)] = 1;
	registers[REG_DRIVER_FEATURES / sizeof(uint32_t)]     = 1U << (VIRTIO_FEATURE_VERSION_1 - 32);
	registers[REG_STATUS / sizeof(uint32_t)]	      = VIRTIO_STATUS_ACKNOWLEDGE | 
								VIRTIO_STATUS_DRIVER |
								VIRTIO_STATUS_FEATURES_OK;
	if (!(registers[REG_STATUS / sizeof(uint32_t)] & VIRTIO_STATUS_FEATURES_OK)) 
	{
		uart_puts("virtio-gpu: device rejected negotiated features\r\n");
		return -1;
	}
	if (SetupQueue(&control_queue,0) != 0)
	{
		uart_puts("virtio-gpu: control queue setup failed\r\n");
		return -1;
	}
	cursor_queue_ready=SetupQueue(&cursor_queue,1)==0;
	registers[REG_STATUS / sizeof(uint32_t)] = VIRTIO_STATUS_ACKNOWLEDGE | 
						   VIRTIO_STATUS_DRIVER |
						   VIRTIO_STATUS_FEATURES_OK | 
						   VIRTIO_STATUS_DRIVER_OK;
	return 0;
}

static int SubmitCommand(const void *command,uint32_t size)
{return SubmitReply(command,size,&response,sizeof(response),GPU_RESP_OK_NODATA);}

static int CreateDisplayResource(void)
{
	VirtioGPUHeader_t query={.type=GPU_CMD_GET_DISPLAY_INFO};
	if(SubmitReply(&query,sizeof(query),&display_info,sizeof(display_info),GPU_RESP_OK_DISPLAY_INFO) == 0)
	{
		uint32_t w=display_info.modes[0].rectangle.width,h=display_info.modes[0].rectangle.height;
		if(display_info.modes[0].enabled && w >= 320 && h >= 240 && w<= 3840 && h <= 2160)
		{
			frame_width = w;
			frame_height = h;
		}
	}

	framebuffer_bytes = (size_t)frame_width * frame_height*sizeof(*framebuffer);
	for(unsigned i = 0;i < 2;i++)
	{
		/* Virtio 2D resources hold independent host snapshots. Both may
		 * transfer from the same persistent guest staging buffer. */

		framebuffers[i] = i ? framebuffers[0] : AllocVec(framebuffer_bytes,MEMF_ANY);

		if(!framebuffers[i])return -1;

		VirtioGPUResourceCreate2D_t create = {
			.header.type = GPU_CMD_RESOURCE_CREATE_2D,
			.resource_id = GPU_RESOURCE_ID+i,
			.format      = GPU_FORMAT_B8G8R8X8_UNORM,
			.width       = frame_width,
			.height      = frame_height
		};

		if(SubmitCommand(&create,sizeof(create)))return -1;

		VirtioGPUResourceAttachBacking_t attach = {
			.header.type = GPU_CMD_RESOURCE_ATTACH_BACKING,
			.resource_id = GPU_RESOURCE_ID+i,
			.entry_count = 1,
			.entry       = {
				.address = PhysicalAddress(framebuffers[i]),
				.length  = (uint32_t)framebuffer_bytes
			}
		};

		if(SubmitCommand(&attach,sizeof(attach)))return -1;
	}
	framebuffer=framebuffers[0];
	/* No scanout is exposed until the first completed frame is committed. */

	return 0;
}

int VirtioGPUInit(void)
{
	if (initialization_attempted) 
	{
		return initialization_result;
	}
	initialization_attempted = 1;

	DeviceLibrary_t *__capability device_library =
		(DeviceLibrary_t *__capability)OpenLibrary(DEVICE_LIBRARY_NAME, DEVICE_LIBRARY_VERSION);
	if (!device_library) 
	{
		uart_puts("virtio-gpu: device.library unavailable\r\n");
		return -1;
	}

	const DeviceInfo_t *device = device_library->FindDeviceByDriver(VIRTIO_GPU_DRIVER_NAME, 0);
	if (!device) 
	{
		uart_puts("virtio-gpu: device not found\r\n");
		CloseLibrary(&device_library->library);
		return -1;
	}

	if (InitializeDevice(device) == 0) 
	{
		initialized = 1;
		if (CreateDisplayResource() == 0) 
		{
			initialization_result = 0;
		} 
		else 
		{
			registers[REG_STATUS / sizeof(uint32_t)] |= 0x80;
			initialized = 0;
		}
	} 
	else if (registers) 
	{
		registers[REG_STATUS / sizeof(uint32_t)] |= 0x80;
	}
	CloseLibrary(&device_library->library);
	return initialization_result;
}

uint32_t *VirtioGPUPixels(void)
{
	return initialized ? framebuffer : 0;
}

uint32_t *VirtioGPUBuffer(unsigned index)
{
	return initialized && index < 2 ? framebuffers[index] : NULL;
}

int VirtioGPUStageRect(unsigned index,uint32_t x,uint32_t y,uint32_t width,uint32_t height)
{
	if(!initialized||index >= 2||!width||!height||x >= frame_width||y >= frame_height||width > frame_width - x||height > frame_height - y)
		return -1;

	__asm__ volatile("fence iorw,iorw":::"memory");
	VirtioGPUTransferToHost2D_t transfer = {
		.header.type = GPU_CMD_TRANSFER_TO_HOST_2D,
		.rectangle   = {
			.x      = x,
			.y      = y,
			.width  = width,
			.height = height
		},
		.offset      = (uint64_t)y * frame_width * 4 + (uint64_t)x * 4,
		.resource_id = GPU_RESOURCE_ID + index
	};

	return SubmitCommand(&transfer,sizeof(transfer));
}

int VirtioGPUFlip(unsigned index,uint32_t x,uint32_t y,uint32_t width,uint32_t height)
{
	if(!initialized||index >= 2||!width||!height||x >= frame_width||y >= frame_height||width > frame_width - x||height > frame_height - y)
		return -1;

	unsigned resource = GPU_RESOURCE_ID+index;
	if(scanout_resource != resource)
	{
		VirtioGPUSetScanout_t scanout = {
			.header.type = GPU_CMD_SET_SCANOUT,
			.rectangle   = {
				.width  = frame_width,
				.height = frame_height
			},
			.scanout_id  = 0,
			.resource_id = resource
		};

		if(SubmitCommand(&scanout,sizeof(scanout)))return -1;
		scanout_resource=resource;
	}
	VirtioGPUResourceFlush_t flush = {
		.header.type = GPU_CMD_RESOURCE_FLUSH,
		.rectangle   = {
			.x      = x,
			.y      = y,
			.width  = width,
			.height = height
		},
		.resource_id = resource
	};

	return SubmitCommand(&flush,sizeof(flush));
}

int VirtioGPUPresentRect(uint32_t x,uint32_t y,uint32_t width,uint32_t height)
{
	if(VirtioGPUStageRect(0,x,y,width,height))return -1;
	return VirtioGPUFlip(0,x,y,width,height);
}

int VirtioGPUPresent(void)
{
	return VirtioGPUPresentRect(0, 0, frame_width, frame_height);
}

uint32_t VirtioGPUWidth(void){return frame_width;}
uint32_t VirtioGPUHeight(void){return frame_height;}

/* Cursor resources are immutable after startup. Cursor movement/animation uses
 * queue 1 only: never the compositor's control queue lock or framebuffer. */

#define CURSOR_RESOURCE_BASE 16u
#define CURSOR_SHAPES 9u

static _Alignas(4096) uint32_t cursor_pixels[CURSOR_SHAPES][64*64];
typedef struct GPUCursorCommand {
	VirtioGPUHeader_t header;
	uint32_t scanout,x,y,pad;
	uint32_t resource,hot_x,hot_y,padding;
} GPUCursorCommand;

_Static_assert(sizeof(GPUCursorCommand)==56,"virtio cursor command ABI");
static _Alignas(16) GPUCursorCommand cursor_command;
static unsigned cursor_shape=~0u;
static int cursor_resources_ready;
/* Read-only diagnostics: x, y, shape, submitted, completed. */
volatile uint32_t gpu_cursor_diagnostics[5];
static void CursorArt(void)
{
	static const uint16_t outline[16]={0x8000,0xc000,0xa000,0x9000,0x8800,0x8400,0x8200,0x8100,0x8080,0x8040,0x8240,0x9240,0x8a40,0x0440,0x0240,0x0180};
	static const uint16_t fill[16]={0,0,0x4000,0x6000,0x7000,0x7800,0x7c00,0x7e00,0x7f00,0x7f80,0x7d80,0x6d80,0x7580,0x0380,0x0180,0};
	for(unsigned y = 0;y < 16;y++)for(unsigned x=0;x<16;x++)
	{
		unsigned bit = 1u<<(15-x);
		cursor_pixels[0][y * 64 + x] = outline[y]&bit ? 0xff000000 : fill[y]&bit ? 0xff50b8ff : 0;
	}
	static const int cosine[8]={256,181,0,-181,-256,-181,0,181};
	static const int sine[8]={0,181,256,181,0,-181,-256,-181};
	for(unsigned frame = 0;frame < 8;frame++)
		for(int y = -9;y <= 9;y++)
			for(int x = -7;x <= 7;x++)
			{
				int ax = x < 0 ? - x : x,ay = y < 0 ? -y : y;
				uint32_t color = 0;

				if(ay >= 8) color = 0xff000000;
				else if(ax <= ay - 1) 
				{
					if(ax == ay - 1) color = 0xff000000;
					else if((y < 0 && ay < 5)||(y > 0 && ay > 4)) color = 0xff50b8ff;
					else color = 0xffeeeeee;
				}
				if(!color)continue;

				int a = 12 + (x * cosine[frame]- y * sine[frame]) / 256;
				int b = 12 + (x * sine[frame] + y * cosine[frame]) / 256;
				if(a >= 0&& a < 64 && b >= 0 && b < 64) cursor_pixels[frame + 1][b * 64 + a] = color;
			}
}

int VirtioGPUCursorInitialize(void)
{
	if(cursor_resources_ready)return 0;
	if(!initialized||!cursor_queue_ready)return -1;

	CursorArt();
	for(unsigned i = 0;i < CURSOR_SHAPES;i++)
	{
		VirtioGPUResourceCreate2D_t create = {
			.header.type = GPU_CMD_RESOURCE_CREATE_2D,
			.resource_id = CURSOR_RESOURCE_BASE + i,
			.format      = 1,
			.width       = 64,
			.height      = 64
		};

		if(SubmitCommand(&create,sizeof(create)))return -1;

		VirtioGPUResourceAttachBacking_t attach = {
			.header.type = GPU_CMD_RESOURCE_ATTACH_BACKING,
			.resource_id = CURSOR_RESOURCE_BASE + i,
			.entry_count = 1,
			.entry       = {
				.address = PhysicalAddress(cursor_pixels[i]),
				.length  =  sizeof(cursor_pixels[i])
			}
		};

		if(SubmitCommand(&attach,sizeof(attach)))return -1;

		VirtioGPUTransferToHost2D_t transfer = {
			.header.type = GPU_CMD_TRANSFER_TO_HOST_2D,
			.rectangle   = {0,0,64,64},
			.resource_id = CURSOR_RESOURCE_BASE + i
		};

		if(SubmitCommand(&transfer,sizeof(transfer)))return -1;
	}
	cursor_resources_ready = 1;

	return 0;
}

int VirtioGPUCursorMove(int32_t x,int32_t y,unsigned shape)
{
	if(!cursor_resources_ready||shape > CURSOR_SHAPES||x < 0||y < 0||x >= (int32_t)frame_width||y >= (int32_t)frame_height)return -1;

	/* One producer, one in-flight command. Keep its DMA storage alive and
	 * unchanged until used advances. A busy device is retried next input poll. */

	__asm__ volatile("fence iorw,iorw":::"memory");

	if(cursor_queue.used_index != cursor_queue.available_index)return 1;

	gpu_cursor_diagnostics[4] = gpu_cursor_diagnostics[3];

	if(cursor_shape == shape && gpu_cursor_diagnostics[0] == (uint32_t)x && gpu_cursor_diagnostics[1] == (uint32_t)y)return 0;

	cursor_command = (GPUCursorCommand) {
		.header.type = cursor_shape == shape ? 0x0301 : 0x0300,
		.x           = x,
		.y           = y,
		.resource    = shape == CURSOR_SHAPES ? 0 : CURSOR_RESOURCE_BASE + shape,
		.hot_x       = shape && shape < CURSOR_SHAPES ? 12 : 0,
		.hot_y       = shape && shape < CURSOR_SHAPES ? 12 : 0
	};
	cursor_queue.descriptors[0] = (VirtioDescriptor_t) {
		.address = PhysicalAddress(&cursor_command),
		.length  = sizeof(cursor_command)
	};
	uint16_t index = cursor_queue.available_index;
	cursor_queue.available_ring[index%VIRTIO_QUEUE_SIZE] = 0;
	__asm__ volatile("fence iorw,iorw":::"memory");
	cursor_queue.available_index = index + 1;
	__asm__ volatile("fence iorw,iorw":::"memory");
	registers[REG_QUEUE_NOTIFY / 4] = 1;
	cursor_shape = shape;
	gpu_cursor_diagnostics[0] = x;
	gpu_cursor_diagnostics[1] = y;
	gpu_cursor_diagnostics[2] = shape;
	gpu_cursor_diagnostics[3]++;

	return 0;
}
