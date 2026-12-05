#include "exec/types.h"
#include "exec/execbase.h"
#include <exec/internal.h>
#include "exec/smp_config.h"
#include "kernel_services.h"
#include "services/filesystem_service.h"
#include <devices/platform.serial/uart.h>

/* --- 1. CHERI Relocation Support --- */
struct capreloc {
	uint64_t capability_location;
	uint64_t object_base;
	uint64_t offset;
	uint64_t size;
	uint64_t permissions;
};

extern struct capreloc __start___cap_relocs;
extern struct capreloc __stop___cap_relocs;
/* --- 2. UART / Konsol --- */
static volatile uint32_t uart_lock;

static void lock_uart(void)
{
	Lock(&uart_lock);
}

static void unlock_uart(void)
{
	Unlock(&uart_lock);
}

void uart_putc(char c) 
{
	SerialPutChar(c);
}

void uart_puts(const char* s) 
{
	uint64_t state = DisableTimerInterrupts();
	lock_uart();
	while(*s)uart_putc(*s++);
	unlock_uart();
	RestoreTimerInterrupts(state);
}

/* --- 3. RISC-V Timer (CLINT) --- */
#define CLINT_MTIME	0x200bff8
#define CLINT_MTIMECMP 0x2004000
#define TICK_INTERVAL  50000 /* 5 ms at the platform's 10 MHz timebase. */

void reset_timer(void) 
{
	uint64_t hart;
	__asm__ volatile("csrr %0, mhartid" : "=r"(hart));
	// Skapa kapabilitet för CLINT-registren
	volatile uint64_t * __capability mtime = (__builtin_cheri_address_set(__builtin_cheri_global_data_get(), CLINT_MTIME));
	volatile uint64_t * __capability mtimecmp = 	(__builtin_cheri_address_set(__builtin_cheri_global_data_get(), CLINT_MTIMECMP + hart * sizeof(uint64_t)));

	*mtimecmp = *mtime + TICK_INTERVAL;
}

/* Program an idle hart's exact deadline; for a running hart preserve the
 * existing preemption compare when it is earlier than the wait deadline. */
void ExecSetWaitTimer(uint64_t deadline,int idle)
{
	uint64_t hart,now;__asm__ volatile("csrr %0, mhartid":"=r"(hart));
	__asm__ volatile("rdtime %0":"=r"(now));
	volatile uint64_t *compare = __builtin_cheri_address_set(
		__builtin_cheri_global_data_get(),CLINT_MTIMECMP+hart*sizeof(uint64_t));
	uint64_t next = deadline;
	if(!idle)
	{
		uint64_t quantum = *compare;
		if(quantum <= now) quantum = UINT64_MAX-now < TICK_INTERVAL ? UINT64_MAX : now + TICK_INTERVAL;
		if(quantum < next) next = quantum;
	}
	*compare=next;
}

void clear_software_interrupt(void)
{
	uint64_t hart;
	__asm__ volatile("csrr %0, mhartid" : "=r"(hart));
	volatile uint32_t * __capability msip =
	(volatile uint32_t * __capability)__builtin_cheri_address_set(
	    __builtin_cheri_global_data_get(), CLINT_MSIP + hart * sizeof(uint32_t));
	*msip = 0;
}

/* --- 4. Task Stack Setup --- */
// Definiera stackar här så de får korrekt länkning och bounds
uint8_t stack1[4096] __attribute__((aligned(16)));
uint8_t stack2[4096] __attribute__((aligned(16)));
uint8_t stack3[SPICEOS_FILESYSTEM_STACK_SIZE] __attribute__((aligned(4096)));
uint8_t stack4[8192] __attribute__((aligned(16)));

// Hjälpfunktion för att preppa en tasks kontext för första körningen
void arch_init_task_context(Task_t *t, void (*entry)(void), uint8_t *stack_base, int stack_size)
{
	void * __capability pc = (void * __capability)entry;
	void * __capability gp;
	void * __capability tp;

	__asm__ volatile("cmove %0, cgp" : "=C"(gp));
	__asm__ volatile("cmove %0, ctp" : "=C"(tp));

	void * __capability stack = __builtin_cheri_address_set( __builtin_cheri_global_data_get(), (uintptr_t)stack_base);
	stack = __builtin_cheri_bounds_set(stack, (size_t)stack_size);

	t->tc_Context.pc = pc;
	t->tc_Context.ra = (void * __capability)task_exit;
	t->tc_Context.gp = gp;
	t->tc_Context.tp = tp;
	t->tc_Context.sp = (char * __capability)stack + stack_size;
	t->tc_Context.mepc = __builtin_cheri_address_get(pc);
	t->tc_Context.mstatus = 0x3880; /* FS=Initial; each task owns its FP state. */
	for(unsigned i = 0;i < 32;i++) t->tc_Context.fp[i] = 0;
	t->tc_Context.fcsr = 0;
}
