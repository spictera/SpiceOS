#include "input.h"
#include "event_queue.h"
#include "libraries/device_library.h"
#include <stddef.h>
#include <exec/internal.h>
#include <proto/exec.h>
#include <exec/execbase.h>
#include <exec/wait_word.h>

#define VIRTIO_MMIO_MAGIC      0x74726976U
#define VIRTIO_INPUT_DEVICE_ID 18
#define VIRTIO_MMIO_SIZE       0x1000
/* Preserve key edges while the GUI is parsing/layouting a styled page. */
#define VIRTIO_QUEUE_SIZE         64
#define VIRTIO_STATUS_ACKNOWLEDGE 1
#define VIRTIO_STATUS_DRIVER      2
#define VIRTIO_STATUS_DRIVER_OK   4
#define VIRTIO_STATUS_FEATURES_OK 8
#define DESC_F_WRITE              2
#define AVAIL_F_NO_INTERRUPT       1

#define REG_MAGIC               0x000
#define REG_VERSION             0x004
#define REG_DEVICE_ID           0x008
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
#define REG_QUEUE_DRIVER_LOW    0x090
#define REG_QUEUE_DEVICE_LOW    0x0a0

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

typedef struct VirtioInputQueue {
	VirtioDescriptor_t descriptors[VIRTIO_QUEUE_SIZE];
	volatile uint16_t available_flags;
	volatile uint16_t available_index;
	uint16_t available_ring[VIRTIO_QUEUE_SIZE];
	uint16_t used_flags __attribute__((aligned(4)));
	volatile uint16_t used_index;
	VirtioUsedElement_t used_ring[VIRTIO_QUEUE_SIZE];
} __attribute__((aligned(4096))) VirtioInputQueue_t;

typedef struct VirtioInputState {
	volatile uint32_t *__capability registers;
	uint16_t last_used_index;
	uint8_t active;
	uint8_t slot;
	uint8_t irq;
} VirtioInputState_t;

static VirtioInputQueue_t queues[VIRTIO_INPUT_MAX_DEVICES]
	__attribute__((aligned(4096)));
static VirtioInputEvent_t event_buffers[VIRTIO_INPUT_MAX_DEVICES]
	[VIRTIO_QUEUE_SIZE] __attribute__((aligned(16)));
static VirtioInputState_t inputs[VIRTIO_INPUT_MAX_DEVICES];
static uint32_t input_count;
static uint32_t next_input;
static InputEventQueue pending_events;
static uint32_t pump_ready,pump_gate;
static uint64_t input_collected[VIRTIO_INPUT_MAX_DEVICES];
static uint64_t input_gui_polls,input_gui_events;


static uint64_t PhysicalAddress(const volatile void *pointer)
{
	return __builtin_cheri_address_get(pointer);
}

static void WriteAddress(volatile uint32_t *__capability registers, uint32_t offset, uint64_t address)
{
	registers[offset / sizeof(uint32_t)] = (uint32_t)address;
	registers[(offset + 4) / sizeof(uint32_t)] = (uint32_t)(address >> 32);
}

static Task_t input_task={
	.tc_Name="input.collect"
};

static _Alignas(4096) uint8_t input_stack[8192];
static volatile uint32_t input_wake_word,input_irq_pending;
static uint64_t input_watchdog;

typedef struct __attribute__((aligned(64))){
	uint64_t claims,completions,unknown,last_source,critical_claims;
} InputIRQStats;

InputIRQStats VirtioInputIRQStats[MAX_HARTS];

static volatile uint32_t *Plic(uint64_t address)
{
	void *p =__builtin_cheri_address_set(__builtin_cheri_global_data_get(),address);
	return __builtin_cheri_bounds_set_exact(p,4);
}

static void RouteInputIRQ(unsigned source)
{
	*Plic(0x0c000000 + 4 * source) = 4;
	for(unsigned context = 0;context < MAX_HARTS * 2;context++)
	{
		volatile uint32_t *enable = Plic(0x0c002000 + context * 0x80 + (source / 32) * 4);
		uint32_t bits = *enable,mask = 1u<<(source%32);
		*enable = context == 0 ? bits|mask : bits&~mask;
	}
	*Plic(0x0c200000)= 0;
	__asm__ volatile("fence iorw,iorw":::"memory");
}

void VirtioInputExternalInterrupt(void)
{
	unsigned hart;
	__asm__ volatile("csrr %0,mhartid":"=r"(hart));

	if(hart >= MAX_HARTS)return;

	/* QEMU virt has M,S contexts per hart. Claim and complete through the
	 * exact same context capability; the handler never takes a lock. */

	volatile uint32_t *claim = Plic(0x0c200004 + (uint64_t)hart * 0x2000);
	unsigned source = *claim;

	if(!source)return;

	InputIRQStats *stats = &VirtioInputIRQStats[hart];
	stats->claims++;
	stats->last_source = source;
	uint64_t enables;
	__asm__ volatile("csrr %0,mie":"=r"(enables));

	if(!(enables&0x88)) stats->critical_claims++;

	int handled = 0;
	for(unsigned i = 0;i < input_count;i++)
		if(inputs[i].irq == source)
		{
			/* One notification is enough until the worker drains this ring.
			 * Suppress new used-ring IRQs before acknowledging the old one. */

			queues[i].available_flags = AVAIL_F_NO_INTERRUPT;
			__asm__ volatile("fence iorw,iorw" ::: "memory");
			uint32_t status = inputs[i].registers[0x60 / 4];
			inputs[i].registers[0x64 / 4] = status;
			__atomic_fetch_add(&input_wake_word,1,__ATOMIC_RELEASE);
			__atomic_store_n(&input_irq_pending,1,__ATOMIC_RELEASE);
			handled = 1;
			break;
		}
	if(!handled)
	{
		stats->unknown++;
		volatile uint32_t *enable = Plic(0x0c002000 + hart * 0x100 + (source / 32) * 4);
		*enable &= ~(1u<<(source%32));
	}
	__asm__ volatile("fence iorw,iorw":::"memory");
	*claim = source;
	stats->completions++;
	VirtioInputDeferredWake();
}

void VirtioInputDeferredWake(void)
{
	unsigned hart;
	__asm__ volatile("csrr %0,mhartid":"=r"(hart));

	if(hart)return;

	int notified = __atomic_exchange_n(&input_irq_pending,0,__ATOMIC_ACQUIRE);
	uint64_t now;
	__asm__ volatile("rdtime %0":"=r"(now));

	/* This permanently resident task is pinned to hart 0. Its private wait
	 * state is changed only on that hart with MIE clear: no remote wait-list
	 * lock or synchronous compositor call exists on the interrupt path. */

	if(input_task.tc_State == TASK_WAITING && (notified||now >= input_watchdog))
		input_task.tc_State = TASK_READY;
}

int VirtioInputWorkerCurrent(void)
{
	return CurrentTask() == &input_task;
}

int VirtioInputDeadline(unsigned hart,uint64_t *deadline)
{
	if(hart||input_task.tc_State != TASK_WAITING) return 0;
	*deadline = input_watchdog;

	return 1;
}
static void InputWorker(void)
{
	for(;;)
	{
		uint32_t sequence = __atomic_load_n(&input_wake_word,__ATOMIC_ACQUIRE);
		int collected = VirtioInputPump();
		uint64_t previous = DisableTimerInterrupts(),now;
		__asm__ volatile("rdtime %0":"=r"(now));

		if(sequence == __atomic_load_n(&input_wake_word,__ATOMIC_ACQUIRE))
		{
			input_watchdog = now + (collected ? 500000 : 50000);
			input_task.tc_State = TASK_WAITING;
			if(sequence != __atomic_load_n(&input_wake_word,__ATOMIC_ACQUIRE))
				input_task.tc_State = TASK_READY;
		}
		RestoreTimerInterrupts(previous);
		__asm__ volatile("ecall":::"memory");
	}
}

static int InitializeInput(const DeviceInfo_t *device, uint32_t index)
{
	void *__capability registers =
		__builtin_cheri_address_set(__builtin_cheri_global_data_get(),
			device->physical_address);
	registers = __builtin_cheri_bounds_set_exact(registers, VIRTIO_MMIO_SIZE);
	if (!__builtin_cheri_tag_get(registers)) 
	{
		return -1;
	}
#if defined(__CHERI_CAP_PERMISSION_GLOBAL__) && \
	defined(__CHERI_CAP_PERMISSION_PERMIT_LOAD__) && \
	defined(__CHERI_CAP_PERMISSION_PERMIT_STORE__)
	registers = __builtin_cheri_perms_and(registers,
		__CHERI_CAP_PERMISSION_GLOBAL__ |
		__CHERI_CAP_PERMISSION_PERMIT_LOAD__ |
		__CHERI_CAP_PERMISSION_PERMIT_STORE__);
#endif
	volatile uint32_t *__capability mmio =
		(volatile uint32_t *__capability)registers;
	if (mmio[REG_MAGIC / 4] != VIRTIO_MMIO_MAGIC ||
		mmio[REG_VERSION / 4] != 2 ||
		mmio[REG_DEVICE_ID / 4] != VIRTIO_INPUT_DEVICE_ID) {
		return -1;
	}

	mmio[REG_STATUS / 4]              = 0;
	mmio[REG_STATUS / 4]              = VIRTIO_STATUS_ACKNOWLEDGE;
	mmio[REG_STATUS / 4]              = VIRTIO_STATUS_ACKNOWLEDGE | VIRTIO_STATUS_DRIVER;
	mmio[REG_DEVICE_FEATURES_SEL / 4] = 0;
	mmio[REG_DRIVER_FEATURES_SEL / 4] = 0;
	mmio[REG_DRIVER_FEATURES / 4]     = 0;
	mmio[REG_DEVICE_FEATURES_SEL / 4] = 1;
	mmio[REG_DRIVER_FEATURES_SEL / 4] = 1;
	mmio[REG_DRIVER_FEATURES / 4]     = 0;
	mmio[REG_STATUS / 4]             |= VIRTIO_STATUS_FEATURES_OK;
	if (!(mmio[REG_STATUS / 4] & VIRTIO_STATUS_FEATURES_OK)) 
	{
		return -1;
	}

	for (size_t byte = 0; byte < sizeof(queues[index]); byte++) 
	{
		((volatile uint8_t *)&queues[index])[byte] = 0;
	}
	mmio[REG_QUEUE_SEL / 4] = 0;
	if (mmio[REG_QUEUE_NUM_MAX / 4] < VIRTIO_QUEUE_SIZE) 
	{
		return -1;
	}
	mmio[REG_QUEUE_NUM / 4] = VIRTIO_QUEUE_SIZE;
	WriteAddress(mmio, REG_QUEUE_DESC_LOW, PhysicalAddress(queues[index].descriptors));
	WriteAddress(mmio, REG_QUEUE_DRIVER_LOW, PhysicalAddress(&queues[index].available_flags));
	WriteAddress(mmio, REG_QUEUE_DEVICE_LOW, PhysicalAddress(&queues[index].used_flags));

	for (uint32_t event = 0; event < VIRTIO_QUEUE_SIZE; event++) 
	{
		queues[index].descriptors[event] = (VirtioDescriptor_t) 
		{
			.address = PhysicalAddress(&event_buffers[index][event]),
			.length  = offsetof(VirtioInputEvent_t, device_index),
			.flags   = DESC_F_WRITE,
			.next    = 0
		};
		queues[index].available_ring[event] = event;
	}
	queues[index].available_index = VIRTIO_QUEUE_SIZE;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	mmio[REG_QUEUE_READY / 4] = 1;
	mmio[REG_STATUS / 4] |= VIRTIO_STATUS_DRIVER_OK;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	mmio[REG_QUEUE_NOTIFY / 4] = 0;

	inputs[index].registers       = mmio;
	inputs[index].slot            = (uint8_t)index;
	inputs[index].last_used_index = 0;
	inputs[index].active          = 1;
	inputs[index].irq             = (device->physical_address-0x10001000)/0x1000+1;
	(void)device;
	return 0;
}

int VirtioInputInit(void)
{
	if(input_count) return (int)input_count;
	DeviceLibrary_t *__capability device_library = (DeviceLibrary_t *__capability)OpenLibrary(DEVICE_LIBRARY_NAME, DEVICE_LIBRARY_VERSION);
	if (!device_library) 
	{
		return -1;
	}
	input_count = 0;
	for(uint32_t unit=0;input_count<VIRTIO_INPUT_MAX_DEVICES;unit++) 
	{
		const DeviceInfo_t *device=device_library->FindDeviceByDriver(VIRTIO_INPUT_DRIVER_NAME,unit);
		if(!device) break;
		if(InitializeInput(device,input_count)==0)input_count++;
	}
	CloseLibrary(&device_library->library);
	__atomic_store_n(&pump_ready,1,__ATOMIC_RELEASE);
	if(input_count && !ExecAddTaskOnHart(&input_task,InputWorker,input_stack,sizeof(input_stack),20,0))
		return -1;
	for(unsigned i = 0;i < input_count;i++)
		RouteInputIRQ(inputs[i].irq);
	return input_count ? (int)input_count : -1;
}

static int PollHardware(VirtioInputEvent_t *event)
{
	if (!event || !__builtin_cheri_tag_get(event)) 
	{
		return -1;
	}
	uint64_t base = __builtin_cheri_base_get(event);
	uint64_t address = __builtin_cheri_address_get(event);
	uint64_t bound = __builtin_cheri_length_get(event);
	if (address < base || address - base > bound || sizeof(*event) > bound - (address - base)) 
	{
		return -1;
	}
	for (uint32_t checked = 0; checked < input_count; checked++) 
	{
		uint32_t index = (next_input + checked) % input_count;
		VirtioInputState_t *input = &inputs[index];
		VirtioInputQueue_t *queue = &queues[index];
		if (!input->active || queue->used_index == input->last_used_index) 
		{
			continue;
		}
		__asm__ volatile("fence iorw, iorw" ::: "memory");
		uint16_t used_slot = input->last_used_index % VIRTIO_QUEUE_SIZE;
		uint32_t descriptor = queue->used_ring[used_slot].id;
		if (descriptor >= VIRTIO_QUEUE_SIZE) 
		{
			return -1;
		}
		*event = event_buffers[index][descriptor];
		event->device_index = (uint8_t)index;
		input->last_used_index++;
		uint16_t available_index = queue->available_index;
		queue->available_ring[available_index % VIRTIO_QUEUE_SIZE] =
			(uint16_t)descriptor;
		__asm__ volatile("fence iorw, iorw" ::: "memory");
		queue->available_index = available_index + 1;
		__asm__ volatile("fence iorw, iorw" ::: "memory");
		input->registers[REG_QUEUE_NOTIFY / 4] = 0;
		next_input = (index + 1) % input_count;
		return 1;
	}
	return 0;
}

/* F12 diagnostics run in the worker, never in the hardware IRQ or with the
 * pump gate held. Counters distinguish host/device loss from GUI starvation. */
extern void uart_puts(const char *text);
static char *InputDebugField(char *out,const char *label,uint64_t value)
{
	static const char hex[] = "0123456789abcdef";
	while(*label)*out++ = *label++;
	for(unsigned n = 0;n < 16;n++) *out++ = hex[(value>>(60 - n * 4))&15];
	return out;
}

static void InputDebug(void)
{
	char line[256],*out = line;
	out = InputDebugField(out,"Input debug: irq=",VirtioInputIRQStats[0].claims);
	out = InputDebugField(out," complete=",VirtioInputIRQStats[0].completions);
	out = InputDebugField(out," polls=",__atomic_load_n(&input_gui_polls,__ATOMIC_RELAXED));
	out = InputDebugField(out," delivered=",__atomic_load_n(&input_gui_events,__ATOMIC_RELAXED));

	for(unsigned i = 0;i < input_count;i++)
		out = InputDebugField(out,i==0?" dev0=":i==1?" dev1=":i==2?" dev2=":" dev3=",input_collected[i]);
	*out++ = '\r';
	*out++ = '\n';
	*out = 0;

	uart_puts(line);
}

/* The high-priority worker drains hardware queues into the GUI's event queue.
 * Do not spin if the GUI holds the gate: retry after its short critical section.
 * IRQ suppression covers draining only; rearm then recheck prevents a lost wake
 * when the device appends an event between the final poll and rearming. */

int VirtioInputPump(void)
{
	if(!__atomic_load_n(&pump_ready,__ATOMIC_ACQUIRE) ||
		__atomic_exchange_n(&pump_gate,1,__ATOMIC_ACQUIRE))return 0;

	for(unsigned i = 0;i < input_count;i++)
		queues[i].available_flags = AVAIL_F_NO_INTERRUPT;
	__asm__ volatile("fence iorw,iorw" ::: "memory");
	unsigned debug = 0;

	for(unsigned n = 0;n < VIRTIO_INPUT_MAX_DEVICES * VIRTIO_QUEUE_SIZE;n++)
	{
		VirtioInputEvent_t event;

		if(PollHardware(&event) <= 0)break;

		input_collected[event.device_index]++;

		if(event.type == 1 && event.code==88 && event.value == 1) debug = 1; /* F12 */
		InputEventPush(&pending_events,event);
	}
 
	for(unsigned i = 0;i < input_count;i++) queues[i].available_flags = 0;

	__asm__ volatile("fence iorw,iorw" ::: "memory");
	unsigned pending = 0;
	for(unsigned i = 0;i < input_count;i++)
		if(queues[i].used_index != inputs[i].last_used_index)
		{
			queues[i].available_flags=AVAIL_F_NO_INTERRUPT;
			pending=1;
		}
	__asm__ volatile("fence iorw,iorw" ::: "memory");

	if(pending)__atomic_fetch_add(&input_wake_word,1,__ATOMIC_RELEASE);

	__atomic_store_n(&pump_gate,0,__ATOMIC_RELEASE);

	if(debug)InputDebug();

	return 1;
}

int VirtioInputPoll(VirtioInputEvent_t *event)
{
    __atomic_fetch_add(&input_gui_polls,1,__ATOMIC_RELAXED);
	if(!event||!__builtin_cheri_tag_get(event))return -1;

	size_t length = __builtin_cheri_length_get(event),offset = __builtin_cheri_offset_get(event);

	if(offset > length||sizeof(*event) > length-offset) return -1;

	/* Let the next poll retry if the collector owns the queue. A reader
	 * must yield so a preempted owner can release the gate. */
	if(__atomic_exchange_n(&pump_gate,1,__ATOMIC_ACQUIRE))return 0;
	int result = InputEventPop(&pending_events,event);

	if(result>0) __atomic_fetch_add(&input_gui_events,1,__ATOMIC_RELAXED);

	__atomic_store_n(&pump_gate,0,__ATOMIC_RELEASE);

	return result;
}
