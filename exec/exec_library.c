/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/exec_library.h>
#include <exec/kernel_services.h>
#include <exec/smp_config.h>
#include <exec/string.h>

extern void reset_timer(void);
extern void clear_software_interrupt(void);
extern void trap_handler(void);
extern void uart_puts(const char *text);

List_t ReadyQueues[MAX_HARTS];
Task_t inputService = {.tc_Name = "input.service"};
volatile uint32_t SmpReady;
void * __capability KernelCodeRoot;

static volatile uint32_t queue_locks[MAX_HARTS];
static volatile uint32_t assignment_lock;
static uint32_t next_hart;

static IORequest_t io_requests[16];

static MessagePort_t *CreateMsgPort(void);
static int            DeleteMsgPort(MessagePort_t *port);
static int            PutMsg(MessagePort_t *port, Message_t *message);
static Message_t     *GetMsg(MessagePort_t *port);
static int            ReplyMsg(Message_t *message);
static MessagePort_t *WaitPort(MessagePort_t *port);
static IORequest_t   *CreateIORequest(MessagePort_t *reply_port);
static int            DeleteIORequest(IORequest_t *request);
int                   AddTask(Task_t *task, void (*entry)(void), uint8_t *stack, int stack_size, int8_t priority);
Task_t               *FindTask(char *name);

ExecLibrary_t ExecLibrary = {
	.library = {
		.name = EXEC_LIBRARY_NAME,
		.version = EXEC_LIBRARY_VERSION,
		.revision = EXEC_LIBRARY_REVISION,
		.open_count = 0
	},
	.AddTask         = AddTask,
	.FindTask        = FindTask,
	.CreateMsgPort   = CreateMsgPort,
	.DeleteMsgPort   = DeleteMsgPort,
	.WaitPort        = WaitPort,
	.PutMsg          = PutMsg,
	.GetMsg          = GetMsg,
	.ReplyMsg        = ReplyMsg,
	.CreateIORequest = CreateIORequest,
	.DeleteIORequest = DeleteIORequest
};

static Task_t *NextRunnableTask(List_t *queue, Task_t *current, Task_t *idle)
{
	Task_t *candidate = current == idle || !current->tc_Next ? queue->lh_Head : current->tc_Next;
	Task_t *first = candidate;
	while (candidate) 
	{
		if (candidate->tc_State == TASK_READY || candidate->tc_State == TASK_RUNNING) 
		{
			return candidate;
		}
		candidate = candidate->tc_Next ? candidate->tc_Next : queue->lh_Head;
		if (candidate == first) 
		{
			break;
		}
	}
	return idle;
}

void task_exit(void)
{
	DisableTimerInterrupts();
	uint32_t hart = CurrentHart();
	Task_t *finished = CurrentTasks[hart];
	List_t *queue = &ReadyQueues[hart];
	Lock(&queue_locks[hart]);

	if (finished->tc_Prev) 
	{
		finished->tc_Prev->tc_Next = finished->tc_Next;
	} 
	else 
	{
		queue->lh_Head = finished->tc_Next;
	}
	if (finished->tc_Next) 
	{
		finished->tc_Next->tc_Prev = finished->tc_Prev;
	} 
	else 
	{
		queue->lh_Tail = finished->tc_Prev;
	}

	finished->tc_Next       = 0;
	finished->tc_Prev       = 0;
	finished->tc_State      = TASK_FINISHED;
	finished->tc_WaitNext   = 0;
	finished->tc_WaitObject = 0;

	CurrentTasks[hart] = finished;
	Unlock(&queue_locks[hart]);

	__asm__ volatile("ecall" ::: "memory");
	for (;;) 
	{
		__asm__ volatile("wfi");
	}
}

/* Denna funktion anropas direkt från trap.S vid externa avbrott */
void irq_handler(void)
{
	// Skapa en CHERI-kapabilitet till PLIC Claim/Complete-registret för Machine Mode (Hart 0)
	void *__capability plic_claim_cap = __builtin_cheri_address_set(
		__builtin_cheri_global_data_get(), 
		PLIC_MCLAIM_BASE
	);
	plic_claim_cap = __builtin_cheri_bounds_set_exact(plic_claim_cap, 4);
	
	volatile uint32_t *__capability plic_claim = (volatile uint32_t *__capability)plic_claim_cap;

	// 1. Läs av vilket IRQ-ID som utlöste avbrottet (Claim)
	uint32_t irq_id = *plic_claim;

	if (irq_id == 0) 
	{
		// Spuriöst avbrott, inget att göra
		return;
	}

	// 2. Sortera avbrottet baserat på ID.
	// I QEMU Virt brukar VirtIO-enheterna ligga på IRQ 1 till 8 (motsvarande slots)
	// Kontrollera mot de adresser/avbrottslinjer du fick i din PCIe/VirtIO-skanning.
	if (irq_id >= 1 && irq_id <= 8) 
	{
		// Det var en VirtIO-enhet! 
		// Väck din input.service genom att skicka ett asynkront IPC-meddelande eller en signal.
		ExecWakeTask(&inputService);
	}
	else 
	{
		uart_puts("irq_handler: Unhandled external IRQ ID: ");
		// (Här kan du skriva ut hex-värdet på irq_id vid felsökning)
		uart_puts("\r\n");
	}

	// 3. Signalera till PLIC att vi är klara med detta avbrott (Complete)
	// Detta görs genom att skriva tillbaka samma IRQ-ID till samma register.
	*plic_claim = irq_id;
}

void Schedule(void)
{
	uint32_t hart = CurrentHart();
	List_t *queue = &ReadyQueues[hart];
	Task_t *current = CurrentTasks[hart];

	Lock(&queue_locks[hart]);
	if (current != &IdleTasks[hart] && current->tc_State == TASK_RUNNING) 
	{
		current->tc_State = TASK_READY;
	}
	Task_t *next = NextRunnableTask(queue, current, &IdleTasks[hart]);
	if (next == &IdleTasks[hart]) 
	{
		__asm__ volatile("csrc mie, %0" :: "r"(1 << 7) : "memory");
	} 
	else 
	{
		__asm__ volatile("csrs mie, %0" :: "r"(1 << 7) : "memory");
		next->tc_State = TASK_RUNNING;
	}
	CurrentTasks[hart] = next;
	Unlock(&queue_locks[hart]);
}

Task_t *ExecCurrentTask(void)
{
	return CurrentTasks[CurrentHart()];
}

void * __capability CurrentTaskContext(void)
{
	return &CurrentTasks[CurrentHart()]->tc_Context;
}

void ExecInitHart(unsigned int hart, void (*idle_entry)(void))
{
	Task_t *idle = &IdleTasks[hart];
	void * __capability sp;
	void * __capability gp;
	void * __capability tp;
	void * __capability pc = (void * __capability)idle_entry;

	__asm__ volatile("cmove %0, csp" : "=C"(sp));
	__asm__ volatile("cmove %0, cgp" : "=C"(gp));
	__asm__ volatile("cmove %0, ctp" : "=C"(tp));
	idle->tc_State = TASK_IDLE;
	idle->tc_Hart = hart;
	idle->tc_Context.pc = pc;
	idle->tc_Context.sp = sp;
	idle->tc_Context.gp = gp;
	idle->tc_Context.tp = tp;
	idle->tc_Context.mstatus = 0x1880;
	idle->tc_Context.mepc = __builtin_cheri_address_get(pc);
	CurrentTasks[hart] = idle;
}

void ExecStartSecondaryHarts(void)
{
	__asm__ volatile("fence rw, w" ::: "memory");
	SmpReady = 1;
}

void secondary_main(void)
{
	while (!SmpReady) 
	{
		__asm__ volatile("nop");
	}
	__asm__ volatile("fence r, rw" ::: "memory");

	unsigned int hart = CurrentHart();
	extern void kmain_idle(void);
	ExecInitHart(hart, kmain_idle);
	ExecEnableHartInterrupts();
	kmain_idle();
}
