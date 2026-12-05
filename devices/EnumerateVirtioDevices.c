#include <devices/virtio.h>

int EnumerateVirtioDevices(void)
{
	uint32_t found = 0;

	for (uint32_t slot = 0; slot < VIRTIO_SLOT_COUNT; slot++) 
	{
		uint64_t address = VIRTIO_MMIO_BASE + VIRTIO_MMIO_STRIDE * slot;
		volatile uint32_t *__capability registers = VirtioRegisters(address);
		if (!registers || registers[0] != VIRTIO_MAGIC) 
		{
			continue;
		}

		uint32_t id = registers[2];
		if (id == 0) 
		{
			continue;
		}

		const char *type = VirtioTypeName(id);
		char *name = virtio_names[slot];
		static const char prefix[] = "virtio.";
		uint32_t length = 0;
		while (prefix[length]) 
		{
			name[length] = prefix[length];
			length++;
		}
		uint32_t type_length = 0;
		while (type[type_length] && type_length < 7) 
		{
			name[length++] = type[type_length++];
		}
		name[length++] = (char)('0' + slot);
		name[length] = '\0';

		const DeviceInfo_t device = 
		{
			.name             = name,
			.bus              = DEVICE_BUS_VIRTIO_MMIO,
			.hardware_id      = id,
			.physical_address = address,
			.size             = VIRTIO_MMIO_SIZE,
			.open_count       = 0
		};
		int result = RegisterDevice(&device);
		if (result != DEVICE_OK) 
		{
			return result;
		}
		found++;
	}
	return (int)found;
}
