#include "filesystem_service.h"
#include "../filesystem/module.h"
extern void uart_puts(const char *text);

extern void * __capability KernelCodeRoot;

static void ClearModuleBytes(volatile uint8_t *__capability bytes,
	size_t length)
{
	for (size_t i = 0; i < length; i++) {
		bytes[i] = 0;
	}
}

static int RelocateFilesystemModule(const SpiceFSModuleHeader_t *header,
	uint64_t payload_size, uint64_t reserved_size)
{
	if (header->magic != SPICE_FS_MODULE_MAGIC ||
		header->version != SPICE_FS_MODULE_VERSION ||
		header->image_size < sizeof(SpiceFSModuleHeader_t) ||
		header->image_size > payload_size ||
		header->entry_offset >= header->image_size ||
		header->bss_offset > reserved_size ||
		header->bss_size > reserved_size - header->bss_offset ||
		header->cap_reloc_offset > payload_size ||
		header->cap_reloc_size > payload_size - header->cap_reloc_offset ||
		header->cap_reloc_size % sizeof(SpiceFSModuleCapReloc_t)) {
		return 0;
	}

	void *__capability data_root = __builtin_cheri_global_data_get();
	uint64_t module_address = SPICE_FS_MODULE_ADDRESS;
	void *__capability bss = __builtin_cheri_address_set(data_root,
		module_address + header->bss_offset);
	bss = __builtin_cheri_bounds_set(bss, header->bss_size);
	if (!__builtin_cheri_tag_get(bss)) {
		return 0;
	}
	ClearModuleBytes((volatile uint8_t *__capability)bss,
		header->bss_size);

	void *__capability relocations = __builtin_cheri_address_set(data_root,
		module_address + header->cap_reloc_offset);
	uint64_t relocation_count = header->cap_reloc_size /
		sizeof(SpiceFSModuleCapReloc_t);
	for (uint64_t i = 0; i < relocation_count; i++) {
		const SpiceFSModuleCapReloc_t *relocation =
			&((const SpiceFSModuleCapReloc_t *__capability)relocations)[i];
		if (relocation->capability_location < module_address ||
			relocation->capability_location - module_address > reserved_size -
				sizeof(void *)) {
			return 0;
		}
		void *__capability object_root =
			(relocation->permissions >> 62) ? KernelCodeRoot : data_root;
		void *__capability capability = __builtin_cheri_address_set(
			object_root, relocation->object_base);
		if (relocation->size) {
			capability = __builtin_cheri_bounds_set(capability,
				relocation->size);
		}
		capability = __builtin_cheri_address_set(capability,
			__builtin_cheri_address_get(capability) + relocation->offset);
		if (!__builtin_cheri_tag_get(capability)) {
			return 0;
		}
		void *__capability location = __builtin_cheri_address_set(data_root,
			relocation->capability_location);
		*((void *__capability *)location) = capability;
	}
	return 1;
}

int StartFilesystemService(Service_t *service, uint8_t *stack,
	int stack_size, int8_t priority)
{
	uint64_t module_address = SPICE_FS_MODULE_ADDRESS;
	uint64_t reserved_size = SPICE_FS_MODULE_RESERVED_SIZE;
	void *__capability data_root = __builtin_cheri_global_data_get();
	void *__capability image = __builtin_cheri_address_set(data_root,
		module_address);
	image = __builtin_cheri_bounds_set(image, reserved_size);
	if (!__builtin_cheri_tag_get(image)) {
		uart_puts("FS module: invalid embedded image bounds\r\n");
		return SERVICE_ESTART;
	}
	const SpiceFSModuleHeader_t *header =
		(const SpiceFSModuleHeader_t *__capability)image;
	if (!RelocateFilesystemModule(header, header->image_size, reserved_size)) {
		uart_puts("FS module: header or capability relocation failed\r\n");
		return SERVICE_ESTART;
	}

	void *__capability entry = __builtin_cheri_address_set(KernelCodeRoot,
		module_address + header->entry_offset);
	if (!__builtin_cheri_tag_get(entry)) {
		uart_puts("FS module: invalid executable entry capability\r\n");
		return SERVICE_ESTART;
	}
	void (*entry_point)(void) = (void (*)(void))entry;
	int result = ServiceStart(service, "filesystem.service", entry_point,
		stack, stack_size, priority);
	if (result != SERVICE_OK) {
		uart_puts("FS module: service registration or task start failed\r\n");
	}
	return result;
}