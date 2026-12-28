/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/types.h>
#include <exec/latency.h>
#include <exec/ticket_lock.h>

/* FIFO ticket lock in the existing 32-bit lock-word ABI: owner in low
 * 16 bits, next ticket in high 16 bits. Fewer than 65536 waiters per lock. */
extern volatile uint32_t SmpReady;
extern Task_t *CurrentTask(void);

/* Per-hart trap nesting. A contended ticket wait runs with the caller's timer
 * interrupts masked. Under single-threaded TCG that lets the waiting vCPU
 * hold the only host execution thread until the emulator's round-robin kick
 * (100 ms), while the lock owner is the other vCPU. A synchronous trap exits
 * the TCG block and switches to the owner immediately. A trap handler must
 * not trap again: the context pointer lives in a single mscratchc per hart. */
static volatile unsigned TrapDepth[MAX_HARTS];
ExecHartLatency ExecLatencyHarts[MAX_HARTS];
uint64_t ExecLatencyLockKeys[EXEC_LOCK_PROFILES];
ExecLockLatency ExecLatencyLocks[MAX_HARTS][EXEC_LOCK_PROFILES];

static uint64_t Ticks(void)
{
	uint64_t t;
	__asm__ volatile("rdtime %0":"=r"(t));
	return t;
}

static unsigned Hart(void)
{
	unsigned h;__asm__ volatile("csrr %0,mhartid":"=r"(h));
	return h;
}

static unsigned Profile(const volatile uint32_t *lock)
{
	uint64_t key = __builtin_cheri_address_get(lock);
	unsigned start = (key>>2)%EXEC_LOCK_PROFILES;

	for(unsigned n = 0;n < EXEC_LOCK_PROFILES;n++)
	{
		unsigned slot = (start + n)%EXEC_LOCK_PROFILES;
		uint64_t seen = __atomic_load_n(&ExecLatencyLockKeys[slot],__ATOMIC_RELAXED);
		if(seen == key) return slot;
		if(!seen && __atomic_compare_exchange_n(&ExecLatencyLockKeys[slot],&seen,key,0,__ATOMIC_RELAXED,__ATOMIC_RELAXED))
			return slot;
		if(seen == key) return slot;
	}
	return EXEC_LOCK_PROFILES;
}

static void HexLine(const char *label, unsigned long long value, unsigned hart)
{
	extern void uart_puts(const char *);
	char digits[20];
	unsigned n = 0;
	if (!value) digits[n++] = '0';
	while (value) 	
	{ 
		digits[n++] = "0123456789abcdef"[value & 15]; 
		value >>= 4; 
	}
	char line[96];
	unsigned out = 0;
	while (label[out]) 
	{ 
		line[out] = label[out]; 
		out++; 
	}
	line[out++] = '0'; line[out++] = 'x';
	while (n) 
		line[out++] = digits[--n];
	line[out++] = ' '; line[out++] = 'h';
	line[out++] = '0' + (hart % 10);
	line[out++] = '\r'; line[out++] = '\n';
	line[out] = 0;
	uart_puts(line);
}

void Lock(volatile uint32_t *lock)
{
	uint64_t began = Ticks();
	/* Instrumentation: spin count and first caller for long waits. */
	unsigned spins = 0;
	unsigned ticket = __atomic_fetch_add(lock, UINT32_C(0x10000), __ATOMIC_RELAXED) >> 16;
	while ((__atomic_load_n(lock, __ATOMIC_ACQUIRE) & 65535) != ticket)
	{
		if (SmpReady && (++spins & 0xFFFFF) == 0 && Ticks() - began > 100000 && spins < 0x1000000)
		{
			HexLine("execspin lock=", (unsigned long long)__builtin_cheri_address_get((void *)lock), Hart());
			HexLine("  caller=", (unsigned long long)__builtin_cheri_address_get(__builtin_return_address(0)), Hart());
		}
		if (SmpReady && spins >= 256 && !TrapDepth[Hart()] && CurrentTask())
		{
			spins = 0;
			/* Marks a yield: trap.S returns without scheduling. */
			register unsigned long a0 __asm__("a0") = 0x5959454cUL;
			__asm__ volatile("ecall" : "+r"(a0) :: "memory");
		}
	}
	if(!SmpReady)return;

	unsigned h = Hart(),slot = Profile(lock);
	if(h < MAX_HARTS && slot < EXEC_LOCK_PROFILES)
	{
		ExecLockLatency *p = &ExecLatencyLocks[h][slot];
		uint64_t now = Ticks(),wait = now - began;

		if(wait > p->wait_max) p->wait_max = wait;

		p->acquired = now;
		p->acquisitions++;
	}
}

void ExecLatencyLockReleased(volatile uint32_t *lock)
{
	if(!SmpReady)return;
	unsigned h = Hart(),slot = Profile(lock);
	if(h < MAX_HARTS && slot< EXEC_LOCK_PROFILES){
		ExecLockLatency *p = &ExecLatencyLocks[h][slot];
		uint64_t elapsed = p->acquired ? Ticks() - p->acquired : 0;
		if(elapsed > p->hold_max) p->hold_max = elapsed;
	}
}

void ExecLatencyDisable(uint64_t previous)
{
    unsigned h=Hart();if(h>=MAX_HARTS||!previous||!SmpReady)return;
    ExecHartLatency *p=&ExecLatencyHarts[h];p->preempt_start=Ticks();p->preempt_active=1;
}
void ExecLatencyRestore(uint64_t previous)
{
    unsigned h=Hart();if(h>=MAX_HARTS||!previous||!SmpReady)return;
    ExecHartLatency *p=&ExecLatencyHarts[h];
    if(p->preempt_active){uint64_t dt=Ticks()-p->preempt_start;if(dt>p->preempt_max)p->preempt_max=dt;p->preempt_active=0;}
}
extern Task_t *CurrentTask(void);
void ExecLatencyTrapEnter(void)
{
    unsigned h=Hart();if(h>=MAX_HARTS)return;
    TrapDepth[h]++;
    uint64_t enables;__asm__ volatile("csrr %0,mie":"=r"(enables));
    Task_t *task=CurrentTask();
    volatile uint32_t *threshold=__builtin_cheri_address_set(__builtin_cheri_global_data_get(),UINT64_C(0x0c200000)+(uint64_t)h*0x2000);
    if(task){task->tc_PreemptMask=enables&0x88;task->tc_PlicThreshold=*threshold;}
    ExecHartLatency *p=&ExecLatencyHarts[h];p->trap_start=Ticks();
    if(!p->irq_active){p->irq_start=p->trap_start;p->irq_active=1;}
}
void ExecLatencyTrapReturn(uint64_t status)
{
    unsigned h=Hart();if(h>=MAX_HARTS)return;
    if(TrapDepth[h])TrapDepth[h]--;
    ExecHartLatency *p=&ExecLatencyHarts[h];uint64_t now=Ticks(),dt=now-p->trap_start;
    if(dt>p->trap_max)p->trap_max=dt;
    if((status&128)&&p->irq_active){
        dt=now-p->irq_start;if(dt>p->irq_max)p->irq_max=dt;p->irq_count++;p->irq_active=0;
    }
    Task_t *task=CurrentTask();
    if(task){
        volatile uint32_t *threshold=__builtin_cheri_address_set(__builtin_cheri_global_data_get(),UINT64_C(0x0c200000)+(uint64_t)h*0x2000);
        *threshold=task->tc_PlicThreshold;
        __asm__ volatile("fence iorw,iorw":::"memory");
    }
    if(task&&!(task->tc_PreemptMask&0x88)){
        __asm__ volatile("csrc mie,%0"::"r"(0x88):"memory");
        if(!p->preempt_active){p->preempt_start=now;p->preempt_active=1;}
    }else{
        ExecLatencyRestore(0x88);
        /* The scheduler owns MTIE/deadline programming; normal tasks must
         * not inherit a parked task's masked software-IPI enable. */
        __asm__ volatile("csrs mie,%0"::"r"(8):"memory");
    }
}
