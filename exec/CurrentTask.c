#include <exec/types.h>
#include <exec/internal.h>

Task_t *CurrentTask(void)
{
	return CurrentTasks[ExecCurrentHart()];
}

