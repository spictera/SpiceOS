/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/wait_word.h>
#include <exec/memory_capability.h>
#include <exec/internal.h>
#include <exec/execbase.h>

/* Stack-resident records avoid allocation while libc locks are contended.
 * Lock order: wait_lock, then scheduler queue lock. Timer preemption is disabled
 * while holding wait_lock, including across the transition to TASK_WAITING. */
struct WordWaiter {
	struct WordWaiter *next;
	Task_t *task;
	volatile uint32_t *word;
	volatile uint32_t *interrupt;
	uint64_t deadline;
	unsigned timed;
	int result;
};

typedef struct __attribute__((aligned(64))){
	volatile uint32_t lock;
	uint64_t earliest;
	struct WordWaiter *head;
} WordWaitQueue;
static WordWaitQueue wait_queues[MAX_HARTS];

/* Only the local hart registers waits, with preemption disabled. A remote
 * removal can only make an observed deadline early. Keep stack-resident
 * waiter pointers private to the locked path. Zero cannot be a future
 * deadline, while UINT64_MAX is a valid WaitWordUntil deadline. */
static void RefreshDeadline(WordWaitQueue *queue)
{
	uint64_t next = 0;
	for (struct WordWaiter *w = queue->head; w; w = w->next)
		if (w->timed && (!next || w->deadline < next))
			next = w->deadline;
	__atomic_store_n(&queue->earliest, next, __ATOMIC_RELEASE);
}

static int Valid(const volatile uint32_t *word)
{
	return MemCovers((const void *)word,sizeof(*word),__CHERI_CAP_PERMISSION_PERMIT_LOAD__) &&
		!(__builtin_cheri_address_get(word) & 3);
}

static int Wait(volatile uint32_t *word,uint32_t expected,volatile uint32_t *interrupt, unsigned timed,uint64_t deadline)
{
	Task_t *task = CurrentTask();
	if (!Valid(word) || (interrupt && !Valid(interrupt)) ||
		!task || task == &IdleTasks[task->tc_Hart]) return EXEC_WAIT_INVALID;
	WordWaitQueue *queue=&wait_queues[task->tc_Hart];
	uint64_t previous = DisableTimerInterrupts();
	Lock(&queue->lock);

	if(interrupt && __atomic_load_n(interrupt,__ATOMIC_ACQUIRE))
	{
		Unlock(&queue->lock);
		RestoreTimerInterrupts(previous);
		return EXEC_WAIT_INTERRUPTED;
	}
	if (__atomic_load_n(word, __ATOMIC_ACQUIRE) != expected) 
	{
		Unlock(&queue->lock);
		RestoreTimerInterrupts(previous);
		return 0;
	}
	uint64_t now;
	__asm__ volatile("rdtime %0":"=r"(now));

	if(timed && now >= deadline)
	{
		Unlock(&queue->lock);
		RestoreTimerInterrupts(previous);
		return EXEC_WAIT_TIMEOUT;
	}

	struct WordWaiter waiter = { 
		.next      = queue->head,
		.task      = task,
		.word      = word,
		.interrupt = interrupt,
		.deadline  = deadline,
		.timed     = timed,
		.result    = EXEC_WAIT_WOKEN 
	};

	queue->head = &waiter;
	uint64_t next = __atomic_load_n(&queue->earliest, __ATOMIC_RELAXED);
	if (timed && (!next || deadline < next))
		__atomic_store_n(&queue->earliest, deadline, __ATOMIC_RELEASE);
	BlockCurrentTask();
	Unlock(&queue->lock);
	RestoreTimerInterrupts(previous);
	__asm__ volatile("ecall" ::: "memory");

	/* A different kernel wake source may resume us. Remove our record before
	 * this stack frame disappears, even when WakeWord did not select us. */
	previous = DisableTimerInterrupts();
	Lock(&queue->lock);
	struct WordWaiter **link = &queue->head;
	while (*link && *link != &waiter) link = &(*link)->next;

	if (*link) 
	{
		*link = waiter.next;
		if (timed && deadline == __atomic_load_n(&queue->earliest, __ATOMIC_RELAXED))
			RefreshDeadline(queue);
	}

	int result=waiter.result;

	if(interrupt && __atomic_load_n(interrupt,__ATOMIC_ACQUIRE))
		result = EXEC_WAIT_INTERRUPTED;
	Unlock(&queue->lock);
	RestoreTimerInterrupts(previous);
	return result;
}

int ExecWaitWord(volatile uint32_t *word,uint32_t expected)
{
	return Wait(word,expected,NULL,0,0);
}

int ExecWaitWordUntil(volatile uint32_t *word,uint32_t expected,uint64_t deadline)
{
	return Wait(word,expected,NULL,1,deadline);
}

int ExecWaitWordInterruptible(volatile uint32_t *word,uint32_t expected, volatile uint32_t *interrupt,uint64_t deadline)
{
	if(!interrupt)return EXEC_WAIT_INVALID;
	return Wait(word,expected,interrupt,deadline!=UINT64_MAX,deadline);
}
static void ExpireLocked(WordWaitQueue *queue,uint64_t now)
{
	uint64_t next = __atomic_load_n(&queue->earliest, __ATOMIC_RELAXED);
	if (!next || now < next) return;
	struct WordWaiter **link = &queue->head;
	while(*link)
	{
		struct WordWaiter *waiter = *link;
		if(!waiter->timed || waiter->deadline>now)
		{
			link = &waiter->next;
			continue;
		}
		*link = waiter->next;
		waiter->result = EXEC_WAIT_TIMEOUT;
		ExecWakeTask(waiter->task);
	}
	RefreshDeadline(queue);
}

void ExecExpireWaitWords(void)
{
	uint64_t previous = DisableTimerInterrupts(),now;
	__asm__ volatile("rdtime %0":"=r"(now));
	WordWaitQueue *queue = &wait_queues[ExecCurrentHart()];
	uint64_t next = __atomic_load_n(&queue->earliest, __ATOMIC_ACQUIRE);
	if (next && now >= next) {
		Lock(&queue->lock);
		ExpireLocked(queue,now);
		Unlock(&queue->lock);
	}
	RestoreTimerInterrupts(previous);
}

int ExecNextWaitDeadline(unsigned hart,uint64_t *deadline)
{
	if(hart >= MAX_HARTS)return 0;

	uint64_t next = __atomic_load_n(&wait_queues[hart].earliest, __ATOMIC_ACQUIRE);
	*deadline = next ? next : UINT64_MAX;
	return next != 0;
}

unsigned ExecWakeWord(volatile uint32_t *word,unsigned count)
{
	if(!Valid(word)||!count)return 0;

	unsigned woke = 0,start = ExecCurrentHart();

	/* Never nest two hart wait locks. Timer expiration and registration only
	 * use their local queue; explicit cross-hart notifications visit each. */

	for(unsigned n = 0;n < MAX_HARTS;n++)
	{
		WordWaitQueue *queue = &wait_queues[(start + n)%MAX_HARTS];
		uint64_t previous = DisableTimerInterrupts(),now;
		__asm__ volatile("rdtime %0":"=r"(now));
		Lock(&queue->lock);
		ExpireLocked(queue,now);
		struct WordWaiter **link = &queue->head;

		int refresh = 0;
		while(*link && woke < count)
		{
			struct WordWaiter *waiter = *link;
			if(waiter->word != word && waiter->interrupt != word)
			{
				link = &waiter->next;
				continue;
			}
			*link = waiter->next;
			if (waiter->timed && waiter->deadline == __atomic_load_n(&queue->earliest, __ATOMIC_RELAXED))
				refresh = 1;
			ExecWakeTask(waiter->task);
			woke++;
		}
		if (refresh) RefreshDeadline(queue);
		Unlock(&queue->lock);
		RestoreTimerInterrupts(previous);
	}
	return woke;
}
