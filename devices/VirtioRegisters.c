#include <devices/virtio.h>

volatile uint32_t *__capability VirtioRegisters(uint64_t address)
{
	void *__capability registers = __builtin_cheri_address_set(__builtin_cheri_global_data_get(), address);
	registers = __builtin_cheri_bounds_set_exact(registers, VIRTIO_MMIO_SIZE);
	if (!__builtin_cheri_tag_get(registers)) 	
	{
		return 0;
	}

	registers = __builtin_cheri_perms_and(registers, __CHERI_CAP_PERMISSION_GLOBAL__ | __CHERI_CAP_PERMISSION_PERMIT_LOAD__);

	return (volatile uint32_t *__capability)registers;
}

