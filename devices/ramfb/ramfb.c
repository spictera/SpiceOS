#include "ramfb.h"
#include <stddef.h>

#define FW_CFG_BASE 0x10100000ULL
#define FW_CFG_SELECTOR_OFFSET 0x08
#define FW_CFG_DATA_OFFSET 0x00
#define FW_CFG_DMA_OFFSET 0x10
#define FW_CFG_FILE_DIR 0x19
#define FW_CFG_FILE_ENTRY_SIZE 64
#define RAMFB_FILE_NAME "etc/ramfb"
#define RAMFB_FOURCC_XRGB8888 0x34325258U
#define FW_CFG_DMA_SELECT 0x08
#define FW_CFG_DMA_WRITE 0x10

typedef struct RamFBConfig {
	uint64_t address;
	uint32_t fourcc;
	uint32_t flags;
	uint32_t width;
	uint32_t height;
	uint32_t stride;
} __attribute__((packed)) RamFBConfig_t;

typedef struct FWCfgDmaAccess {
	uint32_t control;
	uint32_t length;
	uint64_t address;
} __attribute__((packed, aligned(16))) FWCfgDmaAccess_t;

_Static_assert(sizeof(RamFBConfig_t) == 28, "ramfb config size");
_Static_assert(sizeof(FWCfgDmaAccess_t) == 16, "fw_cfg dma descriptor size");

static uint32_t framebuffer[RAMFB_WIDTH * RAMFB_HEIGHT]
	__attribute__((aligned(4096)));
static FWCfgDmaAccess_t dma_access;
static uint8_t config_buffer[sizeof(RamFBConfig_t)]
	__attribute__((aligned(16)));

static void WriteBE32(uint8_t *destination, uint32_t value);
static void WriteBE64(uint8_t *destination, uint64_t value);

static volatile uint8_t *__capability FWCfgData(void)
{
	void *__capability registers =
		__builtin_cheri_address_set(__builtin_cheri_global_data_get(),
			FW_CFG_BASE);
	registers = __builtin_cheri_bounds_set(registers, 0x18);
	if (!__builtin_cheri_tag_get(registers)) 
	{
		return 0;
	}
	return (volatile uint8_t *__capability)registers;
}

static void SelectFile(uint16_t selector)
{
	volatile uint16_t *__capability register_address =
		(volatile uint16_t *__capability)__builtin_cheri_address_set(
			__builtin_cheri_global_data_get(),
			FW_CFG_BASE + FW_CFG_SELECTOR_OFFSET);
	*register_address = (uint16_t)((selector << 8) | (selector >> 8));
}

static uint32_t ReadBE32(volatile uint8_t *__capability data)
{
	uint32_t byte0 = data[FW_CFG_DATA_OFFSET];
	uint32_t byte1 = data[FW_CFG_DATA_OFFSET];
	uint32_t byte2 = data[FW_CFG_DATA_OFFSET];
	uint32_t byte3 = data[FW_CFG_DATA_OFFSET];
	return (byte0 << 24) | (byte1 << 16) | (byte2 << 8) | byte3;
}

static uint32_t ReadBE32Buffer(const uint8_t *data)
{
	return ((uint32_t)data[0] << 24) | ((uint32_t)data[1] << 16) | ((uint32_t)data[2] << 8) | data[3];
}

static uint16_t FindRamFBSelector(void)
{
	volatile uint8_t *__capability data = FWCfgData();
	if (!data) 
	{
		return 0;
	}
	SelectFile(FW_CFG_FILE_DIR);
	uint32_t count = ReadBE32(data);
	if (count > 1024) 
	{
		return 0;
	}
	for (uint32_t i = 0; i < count; i++) 
	{
		uint8_t entry[FW_CFG_FILE_ENTRY_SIZE];
		for (size_t byte = 0; byte < sizeof(entry); byte++) 
		{
			entry[byte] = data[0];
		}
		uint16_t selector = (uint16_t)((uint16_t)entry[4] << 8) |
			entry[5];
		int matches = 1;
		for (size_t byte = 0; byte < sizeof(RAMFB_FILE_NAME); byte++) 
		{
			if (entry[8 + byte] != RAMFB_FILE_NAME[byte]) 
			{
				matches = 0;
				break;
			}
		}
		if (matches) 
		{
			return selector;
		}
	}
	return 0;
}

static int WriteRamFBConfig(uint16_t selector, const uint8_t *config, size_t length)
{
	uint8_t *dma_bytes = (uint8_t *)&dma_access;
	WriteBE32(dma_bytes, ((uint32_t)selector << 16) | FW_CFG_DMA_SELECT | FW_CFG_DMA_WRITE);
	WriteBE32(dma_bytes + 4, (uint32_t)length);
	uint64_t config_address = __builtin_cheri_address_get(config);
	WriteBE64(dma_bytes + 8, config_address);
	__asm__ volatile("fence iorw, iorw" ::: "memory");

	volatile uint64_t *__capability dma_register =
		(volatile uint64_t *__capability)__builtin_cheri_address_set(
			__builtin_cheri_global_data_get(),
			FW_CFG_BASE + FW_CFG_DMA_OFFSET);
	*dma_register = __builtin_bswap64(
		__builtin_cheri_address_get(&dma_access));
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	return ReadBE32Buffer((const uint8_t *)&dma_access.control) == 0 ? 0 : -1;
}

static void WriteBE32(uint8_t *destination, uint32_t value)
{
	destination[0] = (uint8_t)(value >> 24);
	destination[1] = (uint8_t)(value >> 16);
	destination[2] = (uint8_t)(value >> 8);
	destination[3] = (uint8_t)value;
}

static void WriteBE64(uint8_t *destination, uint64_t value)
{
	WriteBE32(destination, (uint32_t)(value >> 32));
	WriteBE32(destination + 4, (uint32_t)value);
}

int RamFBInit(void)
{
	uint16_t selector = FindRamFBSelector();
	if (!selector || selector > 0x3fff) 
	{
		return -1;
	}
	RamFBConfig_t config = {
		.address = __builtin_cheri_address_get(framebuffer),
		.fourcc  = RAMFB_FOURCC_XRGB8888,
		.flags   = 0,
		.width   = RAMFB_WIDTH,
		.height  = RAMFB_HEIGHT,
		.stride  = RAMFB_WIDTH * sizeof(uint32_t)
	};
	WriteBE64(config_buffer, config.address);
	WriteBE32(config_buffer + 8, config.fourcc);
	WriteBE32(config_buffer + 12, config.flags);
	WriteBE32(config_buffer + 16, config.width);
	WriteBE32(config_buffer + 20, config.height);
	WriteBE32(config_buffer + 24, config.stride);
	return WriteRamFBConfig(selector, config_buffer, sizeof(config_buffer));
}

uint32_t *RamFBPixels(void)
{
	return framebuffer;
}
