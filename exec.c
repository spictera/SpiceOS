#include "string.h"
//#include "exec_library.h"
#include "libraries/device_library.h"
#include "devices/virtio.block/block.h"
#include "services/service.h"
#include "services/notification.h"
#include "services/filesystem_service.h"
#include "services/networking_service.h"
#include "filesystem/spice_fs.h"
#include "libraries/dos_library.h"
#include "libraries/program_library.h"
#include "libraries/display_library.h"
#include "workbench/load.h"
#include "devices/virtio.gpu/gpu.h"
#include "devices/virtio.input/input.h"
#include "devices/virtio.network/network.h"
#include "devices/virtio.entropy/entropy.h"
#include "networking/lwip_port.h"
#include "libraries/network_library.h"
#include "workbench/identity.h"
#include "kernel_services.h"
#include "installer/package.h"
#include <exec/execbase.h>
#include <exec/internal.h>
#include <exec/memory_internal.h>

#ifdef EXEC_MEMORY_SELF_TEST
	int ExecMemorySelfTest(void);
	int ExecMemoryStressTest(void);
#endif
#include <exec/ports.h>
#include <proto/exec.h>

extern void uart_puts(const char *s);
static void PrintDisplayDimension(uint32_t value)
{
	char text[11];
	unsigned at = sizeof(text) - 1;
	text[at] = 0;
	do
	{
		text[--at] = '0' + value%10;
		value /=10;
	} while(value);
	uart_puts(text+at);
}

extern const uint8_t _installer_package_start[], _installer_package_end[];
static Service_t filesystem_service;

static size_t InstallerPackageSize(void)
{
	return (uintptr_t)_installer_package_end - (uintptr_t)_installer_package_start;
}

/* The embedded payload is either a single native package or a bundle of
 * several (desktop first, then the separate application packages). The walk
 * below yields the byte offset and length of each package in turn. */
static bool InstallerIsBundle(void)
{
	return InstallerPackageSize() >= 12 &&
		!memcmp((const void *)__builtin_cheri_address_set(
			__builtin_cheri_global_data_get(), (uintptr_t)_installer_package_start),
			"SASBNDL\0", 8);
}

static uint32_t InstallerBundleCount(void)
{
	const uint8_t *start = (const uint8_t *)__builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), (uintptr_t)_installer_package_start);
	return (uint32_t)start[8] | ((uint32_t)start[9] << 8) |
		((uint32_t)start[10] << 16) | ((uint32_t)start[11] << 24);
}

static uint32_t InstallerBundleOffset(unsigned index)
{
	/* Index "count" is the end of the last package. */
	if (index >= InstallerBundleCount()) return (uint32_t)InstallerPackageSize();
	const uint8_t *start = (const uint8_t *)__builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), (uintptr_t)_installer_package_start);
	const uint8_t *entry = start + 12 + 8 * index;
	return (uint32_t)entry[0] | ((uint32_t)entry[1] << 8) |
		((uint32_t)entry[2] << 16) | ((uint32_t)entry[3] << 24);
}

/* Returns the offset of the first package, or 0 when the payload is empty. */
static size_t InstallerFirstOffset(void)
{
	if (!InstallerPackageSize()) return 0;
	if (!InstallerIsBundle()) return 0;
	if (!InstallerBundleCount() ||
	    InstallerBundleOffset(0) != 12 + 8 * InstallerBundleCount() ||
	    InstallerBundleOffset(0) > InstallerPackageSize()) return 0;
	return InstallerBundleOffset(0);
}

/* Yields the offset of the next package, or 0 after the last one. */
static size_t InstallerNextOffset(size_t offset)
{
	if (!InstallerIsBundle()) return 0;
	uint32_t count = InstallerBundleCount();
	for (uint32_t i = 0; i < count; i++)
		if (InstallerBundleOffset(i) == offset)
		{
			size_t next = InstallerBundleOffset(i + 1);
			return next > offset && next <= InstallerPackageSize() ? next : 0;
		}
	return 0;
}
{
	const uint8_t *start = (const uint8_t *)__builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), (uintptr_t)_installer_package_start);
	const uint8_t *end = start + InstallerPackageSize();
	if (cursor)
	{
		*size = (size_t)(end - cursor);
		return cursor;
	}
	if (InstallerPackageSize() >= 8 && !memcmp(start, "SASBNDL\0", 8) &&
	    InstallerPackageSize() >= 12)
	{
		uint32_t count = (uint32_t)start[8] | ((uint32_t)start[9] << 8) |
			((uint32_t)start[10] << 16) | ((uint32_t)start[11] << 24);
		const uint8_t *first = start + 12 + 8 * count;
		if (count && first <= end)
		{
			*size = (size_t)(end - first);
			return first;
		}
	}
	*size = InstallerPackageSize();
	return start;
}

static const uint8_t *InstallerPayloadNext(const uint8_t *cursor)
{
	const uint8_t *start = (const uint8_t *)__builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), (uintptr_t)_installer_package_start);
	if (cursor < start || cursor >= start + InstallerPackageSize()) return NULL;
	if (memcmp(start, "SASBNDL\0", 8)) return NULL;
	uint32_t count = (uint32_t)start[8] | ((uint32_t)start[9] << 8) |
		((uint32_t)start[10] << 16) | ((uint32_t)start[11] << 24);
	const uint8_t *table = start + 12;
	const uint8_t *end = start + InstallerPackageSize();
	for (uint32_t i = 0; i < count; i++)
	{
		uint32_t offset = (uint32_t)table[8 * i] | ((uint32_t)table[8 * i + 1] << 8) |
			((uint32_t)table[8 * i + 2] << 16) | ((uint32_t)table[8 * i + 3] << 24);
		const uint8_t *package = start + offset;
		if (package > end) return NULL;
		if (package == cursor)
		{
			uint32_t next_offset = i + 1 < count
				? (uint32_t)table[8 * (i + 1)] | ((uint32_t)table[8 * (i + 1) + 1] << 8) |
					((uint32_t)table[8 * (i + 1) + 2] << 16) | ((uint32_t)table[8 * (i + 1) + 3] << 24)
				: (uint32_t)InstallerPackageSize();
			const uint8_t *next = start + next_offset;
			if (next <= cursor || next > end) return NULL;
			return next;
		}
	}
	return NULL;
}

static int64_t ReadInstallerPackage(void *source, uint64_t offset, void *target, size_t length)
{
	(void)source;
	size_t size = InstallerPackageSize();
	if (offset > size || length > size - offset) return DOS_EIO;
	const void *bytes = __builtin_cheri_address_set(__builtin_cheri_global_data_get(),
		(uintptr_t)_installer_package_start + offset);
	memcpy(target, bytes, length);
	return length;
}

static void InstallerProgress(const char *name, unsigned done, unsigned total)
{
	unsigned filled = done * 20 / total;
	uart_puts("[");
	for (unsigned i = 0; i < 20; i++) uart_puts(i < filled ? "#" : "-");
	uart_puts("] ");
	uart_puts(name);
	uart_puts("\r\n");
}

static void FinishQemuInstaller(bool success)
{
	/* QEMU virt's SiFive test finisher. The setup kernel is QEMU-only. */
	volatile uint32_t *finisher = __builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), 0x100000);
	*finisher = success ? 0x5555 : 0x13333;
}

static void BootInstallerTask(void)
{
	DOSLibrary_t *dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME, DOS_INFO_LIBRARY_VERSION);
	if (!dos)
	{
		uart_puts("SpiceOS installer: cannot open dos.library\r\n");
		FinishQemuInstaller(false);
		return;
	}

	bool installed = false;
	SpiceFSRequest_t space = { .operation = SPICE_FS_SPACE, .cursor = UINT64_MAX };
	if (SpiceFSCall(&filesystem_service, &space) != SPICE_FS_OK || space.cursor != 0)
	{
		uart_puts("SpiceOS installer: an empty SpiceFS target is required\r\n");
	}
	else
	{
		size_t size;
		const uint8_t *cursor = InstallerPayloadAt(&size, NULL);
		int result = DOS_OK;
		unsigned packages = 0;
		while (cursor && result == DOS_OK)
		{
			packages++;
			result = SpiceOSPackageInstall(dos, ReadInstallerPackage, NULL,
				(size_t)(cursor - (const uint8_t *)0), InstallerProgress);
			if (result != DOS_OK) break;
			cursor = InstallerPayloadNext(cursor);
		}
		if (result == DOS_OK)
		{
			installed = true;
			uart_puts("SpiceOS installer: installation complete\r\n");
		}
		else
		{
			uart_puts("SpiceOS installer: package ");
			PrintDisplayDimension(packages);
			uart_puts(" failed with DOS error -");
			PrintDisplayDimension((uint32_t)-result);
			uart_puts("\r\n");
		}
	}
	CloseLibrary(&dos->library);
	FinishQemuInstaller(installed);
}

extern uint8_t stack1[4096];
extern uint8_t stack2[4096];
extern uint8_t stack3[SPICEOS_FILESYSTEM_STACK_SIZE];
extern uint8_t stack4[8192];

ExecLibrary_t *SysBase;
void * __capability KernelCodeRoot;

static _Alignas(16) uint8_t installer_stack[32768];
static Task_t desktop_task = {.tc_Name = "workbench_loader"};
static Task_t narrator_task = { .tc_Name = "narrator.device" };
static _Alignas(16) uint8_t narrator_stack[65536];
static MessagePort_t *request_port;
static MessagePort_t *reply_port;
static Message_t messages[3];
static IORequest_t *io_request;
static Service_t notification_service;
static _Alignas(16) uint8_t notification_stack[16384];
static Service_t networking_service;
static _Alignas(16) uint8_t networking_stack[65536];
#ifdef EXEC_DESKTOP_SETTINGS_SELF_TEST
extern void DesktopSettingsTest(void);
static Task_t desktop_settings_task={.tc_Name="desktop_settings_test"};
static _Alignas(16) uint8_t desktop_settings_stack[16384];
#endif
#ifdef EXEC_NETWORK_SELF_TEST
extern void NetworkSelfTestTask(void);
extern void NetworkOtherClientTask(void);
static Task_t network_test_task={.tc_Name="networking_test"};
static _Alignas(16) uint8_t network_test_stack[32768];
static Task_t network_other_task={.tc_Name="networking_other_client"};
static _Alignas(16) uint8_t network_other_stack[16384];
#endif
static char dos_readback[64];
static SpiceFSFileInfo_t dos_directory_entry;
static void NarratorTaskEntry(void)
{
	ProgramLibrary_t *program = (ProgramLibrary_t *)OpenLibrary(PROGRAM_LIBRARY_NAME,
		PROGRAM_LIBRARY_VERSION);
	if (!program)
	{
		uart_puts("ExecSG: cannot open program.library for Narrator\r\n");
		return;
	}

	int error;
	void *entry = program->Load("/System/narrator", &error);
	CloseLibrary(&program->library);
	if (!entry)
	{
		if (error != DOS_ENOENT)
			uart_puts("ExecSG: cannot load /System/narrator\r\n");
		return;
	}

	char *argv[] = { "narrator", "--greet", NULL };
	int (*run)(int, char **) = (int (*)(int, char **))entry;
	run(2, argv);
}

static void StartBootNarrator(void)
{
	/* Use the same filesystem credentials Narrator inherited from Workbench. */
	if (!ExecSetTaskCredentials(&narrator_task, WORKBENCH_USER_ID, WORKBENCH_GROUP_ID,
		WORKBENCH_APPLICATION_ID) ||
		!ExecAddTaskOnHart(&narrator_task, NarratorTaskEntry, narrator_stack,
			sizeof(narrator_stack), 4, (CurrentHart() + 1) % MAX_HARTS))
		uart_puts("ExecSG: cannot start Narrator\r\n");
}

static int TestCommand(int argc, const char *const argv[])
{
	if (argc != 2 || !argv[1][0]) 
	{
		return DOS_EINVAL;
	}
	uart_puts("ExecSG: DOS command executed\r\n");
	return DOS_OK;
}

void kmain_idle(void)
{
	for (;;) 
	{
		__asm__ volatile("wfi");
	}
}

void kmain(void)
{
	uart_puts("\r\n--- ExecSG library demo ---\r\n");

	if (!InitExecMemory()) 
	{
		uart_puts("ExecSG: physical memory initialization failed\r\n");
		kmain_idle();
	}
	InitExecLibrary(); 
	
	// Create write protected capability for the user programs
	unsigned int user_perms = __CHERI_CAP_PERMISSION_PERMIT_LOAD__ |
		__CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__;
	SysBase = (ExecLibrary_t*)__builtin_cheri_perms_and(&ExecLibrary, user_perms);
	SysBase = (ExecLibrary_t*)__builtin_cheri_bounds_set(SysBase, sizeof(ExecLibrary_t));

	ExecInitHart(0, kmain_idle);

	// set the capability pointer to the global register
	__asm__ volatile("cmove cgp, %0" : : "C"(SysBase) : "memory");

	ExecLibrary_t * __capability exec = (ExecLibrary_t *__capability)OpenLibrary("exec.library", 1);
	if (!exec) 
	{
		uart_puts("Failed to open exec.library version 1\r\n");
		kmain_idle();
	}

	if(!ExecStartTaskReaper())
	{
		uart_puts("ExecSG: failed to start task reaper\r\n");
		kmain_idle();
	}

#ifdef EXEC_DEADLINE_SELF_TEST
	extern int ExecDeadlineSelfTestStart(void);
	if(!ExecDeadlineSelfTestStart())
	{
		uart_puts("DEADLINE TEST FAILED: bootstrap\r\n");
		kmain_idle();
	}
#ifdef EXEC_DESKTOP_SETTINGS_SELF_TEST
	if(!ExecSetTaskCredentials(&desktop_settings_task,0,0,2001)||!AddTask(&desktop_settings_task,DesktopSettingsTest,desktop_settings_stack,sizeof(desktop_settings_stack),6))
		uart_puts("Desktop settings: FAILED test task start\r\n");
#endif
	ExecStartSecondaryHarts();
	ExecEnableHartInterrupts();
	kmain_idle();
#endif
#ifdef EXEC_DOS_LOCK_SELF_TEST
	extern int ExecDOSLockSelfTestStart(void);
	if(!ExecDOSLockSelfTestStart())
	{
		uart_puts("DOS LOCK TEST FAILED: bootstrap\r\n");kmain_idle();
	}
	ExecStartSecondaryHarts();ExecEnableHartInterrupts();kmain_idle();
#endif
#ifdef EXEC_MEMORY_SELF_TEST
	if (!ExecMemorySelfTest()) 
	{
		uart_puts("ExecSG: memory self-test FAILED\r\n");
		kmain_idle();
	}
	uart_puts("ExecSG: memory API and CHERI bounds tests passed\r\n");
#endif
	request_port = CreateMsgPort();
	reply_port = CreateMsgPort();
	if (!request_port || !reply_port) 
	{
		uart_puts("Failed to create message ports\r\n");
		kmain_idle();
	}

	if (DeviceManagerInit() != DEVICE_OK) 
	{
		uart_puts("Failed to initialize device manager\r\n");
		kmain_idle();
	}
	int gpu_ready = VirtioGPUInit() == 0;
	if (!gpu_ready) 
	{
		uart_puts("Display: virtio GPU initialization failed\r\n");
	} 
	else 
	{
		uart_puts("Display: ");PrintDisplayDimension(VirtioGPUWidth());uart_puts("x");PrintDisplayDimension(VirtioGPUHeight());uart_puts(" virtio GPU display configured\r\n");
	}
	int input_devices = VirtioInputInit();
	if (input_devices < 0) 
	{
		uart_puts("Display: virtio keyboard/mouse not found\r\n");
	} 
	else 
	{
		uart_puts("Display: virtio keyboard and mouse ready\r\n");
	}

	if (VirtioRNGInit() == 0) 
	{
		uart_puts("Entropy: virtio RNG ready\r\n");
		uint8_t entropy_probe[16];
		if (VirtioRNGRead(entropy_probe, sizeof(entropy_probe)) == (int)sizeof(entropy_probe)) 
		{
			uart_puts("Entropy: random read passed\r\n");
		} 
		else 
		{
			uart_puts("Entropy: random read failed\r\n");
		}
	} 
	else 
	{
		uart_puts("Entropy: virtio RNG unavailable\r\n");
	}

	DeviceLibrary_t * __capability device_library = (DeviceLibrary_t * __capability)OpenLibrary(DEVICE_LIBRARY_NAME, 1);
	if (!device_library) 
	{
		uart_puts("Failed to open device.library version 1\r\n");
		kmain_idle();
	}
	uart_puts("Discovered devices:\r\n");
	for (uint32_t i = 0; i < device_library->GetDeviceCount(); i++) 
	{
		const DeviceInfo_t *device = device_library->GetDeviceAt(i);
		if (device) 
		{
			uart_puts("  ");
			uart_puts(device->name);

			if(device->driver_name) 
			{
				uart_puts(" -> ");
				uart_puts(device->driver_name);
			}
			uart_puts("\r\n");
		}
	}
	CloseLibrary(&device_library->library);

	int virtio_result = VirtioDeviceInit();
	if (virtio_result != VIRTIO_DEVICE_OK) 
	{
		uart_puts("virtio.device initialization failed\r\n");
	}
	if (StartFilesystemService(&filesystem_service, stack3, sizeof(stack3), 8) != SERVICE_OK) 
	{
		uart_puts("Failed to start filesystem service\r\n");
		kmain_idle();
	}

	if (!InstallerPackageSize())
	{
		if (!ExecSetTaskCredentials(&notification_service.task, WORKBENCH_USER_ID, WORKBENCH_GROUP_ID,
		                            NOTIFICATION_SERVICE_ID) ||
		    ServiceStart(&notification_service, NOTIFICATION_SERVICE_NAME, NotificationService,
		                 notification_stack, sizeof(notification_stack), 5) != SERVICE_OK)
			uart_puts("Failed to start notification.service\r\n");
		StartBootNarrator();
		if (StartNetworkingService(&networking_service, networking_stack, sizeof(networking_stack), 3) != SERVICE_OK)
		{
			uart_puts("Failed to start networking.service\r\n");
			kmain_idle();
		}
	}

	io_request = CreateIORequest(reply_port);
	if (!io_request) 
	{
		uart_puts("Failed to create I/O request\r\n");
		kmain_idle();
	}
	if (!PutMsg(request_port, &io_request->message) ||
		DeleteIORequest(io_request) ||
		GetMsg(request_port) != &io_request->message ||
		!DeleteIORequest(io_request)) 
	{
		uart_puts("I/O request queue/lifetime check failed\r\n");
		kmain_idle();
	}
	io_request = CreateIORequest(reply_port);
	if (!io_request) 
	{
		uart_puts("Failed to recreate I/O request\r\n");
		kmain_idle();
	}

	if (!ExecSetTaskCredentials(&desktop_task, WORKBENCH_USER_ID, WORKBENCH_GROUP_ID,
		WORKBENCH_APPLICATION_ID) ||
		!AddTask(&desktop_task,
		         InstallerPackageSize() ? BootInstallerTask : WorkbenchLoaderTask,
		         InstallerPackageSize() ? installer_stack : stack4,
		         InstallerPackageSize() ? sizeof(installer_stack) : sizeof(stack4), 4))
	{
		uart_puts("Failed to create Workbench loader task\r\n");
		kmain_idle();
	}

	CloseLibrary((Library_t*)exec);

#ifdef EXEC_NETWORK_SELF_TEST
	if (!ExecSetTaskCredentials(&network_other_task,3001,100,3001) ||
		!AddTask(&network_other_task,NetworkOtherClientTask,network_other_stack,sizeof(network_other_stack),5)) 
	{
		uart_puts("NETWORK TEST FAILED: other client start\r\n");
	}
	if (!ExecSetTaskCredentials(&network_test_task,0,0,2001) ||
		!AddTask(&network_test_task,NetworkSelfTestTask,network_test_stack,sizeof(network_test_stack),6)) 
	{
		uart_puts("NETWORK TEST FAILED: task start\r\n");
	}
#endif

#ifdef EXEC_DESKTOP_SETTINGS_SELF_TEST
	if(!ExecSetTaskCredentials(&desktop_settings_task,0,0,2001)||!AddTask(&desktop_settings_task,DesktopSettingsTest,desktop_settings_stack,sizeof(desktop_settings_stack),6))
		uart_puts("Desktop settings: FAILED test task start\r\n");
#endif
	ExecStartSecondaryHarts();
	ExecEnableHartInterrupts();
	kmain_idle();
}
