#include <exec/types.h>
#include <exec/internal.h>
#include <exec/execbase.h>

void ExecWakeTask(Task_t *task)
{
	if (!task || task->tc_Hart >= MAX_HARTS) 
	{
		return;
	}

	uint32_t hart = task->tc_Hart;
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&queue_locks[hart]);
	if (task->tc_State == TASK_WAITING) 
	{
		task->tc_State = TASK_READY;
	}
	Unlock(&queue_locks[hart]);
	RestoreTimerInterrupts(interrupts);
	SignalHart(hart);
}

