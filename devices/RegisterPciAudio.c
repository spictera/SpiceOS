#include <devices/virtio.h>
#include <devices/driver.h>

int RegisterPciAudio(void)
{
	void *__capability ecam = __builtin_cheri_address_set(__builtin_cheri_global_data_get(), 0x30000000ULL);
	ecam = __builtin_cheri_bounds_set_exact(ecam, 0x10000000ULL);
	if (!__builtin_cheri_tag_get(ecam))
	{
		return DEVICE_OK;
	}
	
	for (uint32_t dev = 0; dev < 32; dev++)
	{
		volatile uint8_t *__capability cfg = (volatile uint8_t *__capability)ecam + (dev << 15);
		uint16_t vendor = *(volatile uint16_t *__capability)(cfg + 0x00);
		if (vendor == 0xFFFF)
		{
			continue;
		}
		uint16_t device = *(volatile uint16_t *__capability)(cfg + 0x02);
		if (vendor == 0x8086u && device == 0x2415u)
		{
			return RegisterPlatformDevice("ac97", 0x30000000ULL + (dev << 15), 0x1000);
		}
	}
	return DEVICE_OK; /* Inget ljudkort i QEMU är inte ett fel */
}

