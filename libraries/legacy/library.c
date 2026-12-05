#include "exec_library.h"
#include "libraries/device_library.h"
#include "devices/virtio.block/block.h"
#include "libraries/dos_library.h"
#include "libraries/display_library.h"
#include "libraries/network_library.h"
#include "devices/virtio.network/ethernet.h"
#include <stddef.h>

static volatile uint32_t library_lock;
static Library_t *const resident_libraries[] = {
	&ExecLibrary.library,
	&DeviceLibrary.library,
	&VirtioDeviceLibrary.library,
	&DOSLibrary.library,
	&DisplayLibrary.library,
	&NetworkLibrary.library,
    &EthernetLibrary.library
};

static int IsResidentLibrary(const Library_t *library)
{
	for (size_t i = 0; i < sizeof(resident_libraries) / sizeof(resident_libraries[0]); i++) 
	{
		if (library == resident_libraries[i]) 
		{
			return 1;
		}
	}
	return 0;
}

static void LockLibraryRegistry(void)
{
	uint32_t previous;
	do {
		__asm__ volatile("cgetaddr t1, %1\n\tamoswap.w.aq %0, %2, (t1)"
			: "=r"(previous)
			: "C"(&library_lock), "r"(1)
			: "t1", "memory");
	} while (previous);
}

static void UnlockLibraryRegistry(void)
{
	__asm__ volatile("cgetaddr t1, %0\n\tamoswap.w.rl zero, zero, (t1)"
		:: "C"(&library_lock) : "t1", "memory");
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

Library_t *OpenLibrary(const char *name, uint16_t minimum_version)
{
	Library_t *library = 0;
	for (size_t i = 0; i < sizeof(resident_libraries) / sizeof(resident_libraries[0]); i++) 
	{
		if (NamesMatch(name, resident_libraries[i]->name)) 	
		{
			library = resident_libraries[i];
			break;
		}
	}
	if (!library || library->version < minimum_version) 
	{
		return 0;
	}

	LockLibraryRegistry();
	if (library->open_count == UINT32_MAX) 
	{
		UnlockLibraryRegistry();
		return 0;
	}
	library->open_count++;
	UnlockLibraryRegistry();
	return library;
}

int CloseLibrary(Library_t *library)
{
	if (!IsResidentLibrary(library)) 
	{
		return 0;
	}

	LockLibraryRegistry();
	if (library->open_count == 0) 
	{
		UnlockLibraryRegistry();
		return 0;
	}
	library->open_count--;
	UnlockLibraryRegistry();
	return 1;
}
