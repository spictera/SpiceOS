#include "load.h"
#include "module.h"
#include "libraries/dos_library.h"
#include <exec/execbase.h>
#include <proto/exec.h>

extern void uart_puts(const char *text);
extern void *__capability KernelCodeRoot;

/* The retained DOM permits 256 levels. Purecap DOM/LVGL traversal plus
 * LibCSS selection and FreeType validation exceed the old 32 KiB budget. */
#define WORKBENCH_STACK_SIZE (256 * 1024)

/* Keep the desktop stack out of the fixed kernel/boot-module address slots. */
static void *workbench_stack_allocation;
static uint8_t *workbench_stack;
static Task_t workbench_task = { 
	.tc_Name = "Workbench" 
};

static void ClearModuleBytes(volatile uint8_t *__capability bytes, size_t length)
{
	for (size_t i = 0; i < length; i++) 
	{
		bytes[i] = 0;
	}
}

static void PauseMilliseconds(uint64_t milliseconds)
{
	uint64_t start;
	__asm__ volatile("rdtime %0" : "=r"(start));
	uint64_t ticks = milliseconds * 10000;

	for (;;) 
	{
		uint64_t now;
		__asm__ volatile("rdtime %0" : "=r"(now));
		if (now - start >= ticks) 
		{
			return;
		}
	}
}

static int RelocateWorkbench(const WorkbenchModuleHeader_t *header, uint64_t payload_size)
{
	uint64_t reserved = WORKBENCH_MODULE_RESERVED_SIZE;
	if (header->magic != WORKBENCH_MODULE_MAGIC ||
		header->version != WORKBENCH_MODULE_VERSION ||
		header->image_size < sizeof(WorkbenchModuleHeader_t) ||
		header->image_size > payload_size ||
		header->entry_offset >= header->image_size ||
		header->bss_offset > reserved ||
		header->bss_size > reserved - header->bss_offset ||
		header->cap_reloc_offset > payload_size ||
		header->cap_reloc_size > payload_size - header->cap_reloc_offset ||
		header->cap_reloc_size % sizeof(WorkbenchModuleCapReloc_t)) 
	{
		uart_puts("Workbench: module header rejected\r\n");
		return 0;
	}

	void *__capability data_root = __builtin_cheri_global_data_get();
	uint64_t module_address = WORKBENCH_MODULE_ADDRESS;
	size_t bss_length = header->bss_size;
	size_t representable = bss_length ? __builtin_cheri_round_representable_length(bss_length) : 0;
	size_t alignment_mask = bss_length ? __builtin_cheri_representable_alignment_mask(representable) : 0;
	uint64_t bss_address = module_address + header->bss_offset;

	if (bss_length && (bss_address & ~alignment_mask)) 
	{
		uart_puts("Workbench: bss address is not aligned\r\n");
		return 0;
	}
	if (bss_length && representable > reserved - header->bss_offset) 
	{
		uart_puts("Workbench: bss length does not fit the slot\r\n");
		return 0;
	}

	void *__capability bss = __builtin_cheri_address_set(data_root, bss_address);

	if (representable) 
	{
		bss = __builtin_cheri_bounds_set(bss, representable);
	}
	if (bss_length && !__builtin_cheri_tag_get(bss)) 
	{
		uart_puts("Workbench: bss bounds lost the tag\r\n");
		return 0;
	}
	if (header->bss_size) 
	{
		ClearModuleBytes((volatile uint8_t *__capability)bss, header->bss_size);
	}

	void *__capability relocations = __builtin_cheri_address_set(data_root, module_address + header->cap_reloc_offset);
	uint64_t relocation_count = header->cap_reloc_size / sizeof(WorkbenchModuleCapReloc_t);

	for (uint64_t i = 0; i < relocation_count; i++) 
	{
		const WorkbenchModuleCapReloc_t *relocation = &((const WorkbenchModuleCapReloc_t *__capability)relocations)[i];

		if (relocation->capability_location < module_address ||
			relocation->capability_location - module_address > reserved - sizeof(void *)) 
		{
			uart_puts("Workbench: relocation points outside the image\r\n");
			return 0;
		}

		void *__capability object_root = (relocation->permissions >> 62) ? KernelCodeRoot : data_root;
		void *__capability capability = __builtin_cheri_address_set( object_root, relocation->object_base);
		/* Workbench is trusted resident code. In the current non-capmode
		 * JALR ABI, cross-library calls retain PCC authority. A task starting
		 * with image-bounded PCC faults on its first call into Exec. Keep
		 * function capabilities on the code root, matching program.library
		 * and trap.S; continue bounding data capabilities to their objects. */

		if (relocation->size && !(relocation->permissions >> 63)) 
		{
			capability = __builtin_cheri_bounds_set(capability, relocation->size);
		}

		capability = __builtin_cheri_address_set(capability, __builtin_cheri_address_get(capability) + relocation->offset);
		if (!__builtin_cheri_tag_get(capability)) 
		{

			uart_puts("Workbench: relocated capability lost its tag\r\n");
			return 0;
		}

		void *__capability location = __builtin_cheri_address_set(data_root, relocation->capability_location);
		*((void *__capability *)location) = capability;
	}

	return 1;
}

void WorkbenchLoaderTask(void)
{
	DOSLibrary_t *dos = 0;
	DOSFile_t *file = 0;
	for (uint32_t attempt = 0; attempt < 200 && !file; attempt++) 
	{
		if (!dos) 
		{
			dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME, 1);
		}
		if (dos) 
		{
			file = dos->OpenFile(WORKBENCH_PROGRAM_PATH, DOS_MODE_READ);
		}
		if (!file) 
		{
			PauseMilliseconds(20);
		}
	}
	if (!dos || !file) {
		uart_puts("Workbench: cannot read Workbench from storage\r\n");
		return;
	}

	int64_t size = dos->SeekFile(file, 0, 2);
	if (size < (int64_t)sizeof(WorkbenchModuleHeader_t) ||
		(uint64_t)size > WORKBENCH_MODULE_RESERVED_SIZE ||
		dos->SeekFile(file, 0, 0) != 0) 
	{
		dos->CloseFile(file);
		CloseLibrary(&dos->library);
		uart_puts("Workbench: stored program has an invalid length\r\n");
		return;
	}

	void *__capability image = __builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), WORKBENCH_MODULE_ADDRESS);
	image = __builtin_cheri_bounds_set(image, WORKBENCH_MODULE_RESERVED_SIZE);
	int64_t received = __builtin_cheri_tag_get(image) ?
        dos->ReadFile(file, image, (uint64_t)size) : DOS_EINVAL;

	if (received != size) 
	{
		char number[32];
		unsigned at = sizeof(number)-1;
		number[at] = 0;
		uint64_t value = received<0?(uint64_t)(-(received+1))+1:(uint64_t)received;

		do
		{	
			number[--at] = '0' + value%10;
			value /= 10;
		} while(value);

		if(received<0) number[--at]='-';

		uart_puts("Workbench: program read returned ");
		uart_puts(number+at);
		uart_puts("\r\n");

		dos->CloseFile(file);
		CloseLibrary(&dos->library);

		uart_puts("Workbench: failed reading program from storage\r\n");

		return;
	}

	dos->CloseFile(file);
	CloseLibrary(&dos->library);

	const WorkbenchModuleHeader_t *header = (const WorkbenchModuleHeader_t *__capability)image;

	if (!RelocateWorkbench(header, (uint64_t)size)) 
	{
		uart_puts("Workbench: capability relocation failed\r\n");
		return;
	}

	void *__capability entry = __builtin_cheri_address_set(KernelCodeRoot,
		WORKBENCH_MODULE_ADDRESS + header->entry_offset);

	if (!__builtin_cheri_tag_get(entry)) 
	{
		uart_puts("Workbench: invalid program entry\r\n");
		return;
	}

	/* A page-aligned subrange is exactly representable by CHERI. Preserve the
	 * original AllocVec capability for cleanup if task creation fails. */

	workbench_stack_allocation = AllocVec(WORKBENCH_STACK_SIZE + 4095, MEMF_ANY);

	if (!workbench_stack_allocation) 
	{
		uart_puts("Workbench: failed allocating desktop stack\r\n");
		return;
	}
	uint64_t stack_address = (__builtin_cheri_address_get(workbench_stack_allocation) + 4095) & ~4095ULL;
	workbench_stack = __builtin_cheri_address_set(workbench_stack_allocation, stack_address);
	workbench_stack = __builtin_cheri_bounds_set_exact(workbench_stack, WORKBENCH_STACK_SIZE);

	if (!__builtin_cheri_tag_get(workbench_stack) ||
		!AddTask(&workbench_task, (void (*)(void))entry, workbench_stack,
			WORKBENCH_STACK_SIZE, 4)) 
	{
		FreeVec(workbench_stack_allocation);
		workbench_stack_allocation = NULL;
		workbench_stack = NULL;
		uart_puts("Workbench: failed to start loaded program\r\n");
		return;
	}

	uart_puts("Workbench: loaded Workbench from storage\r\n");
}
