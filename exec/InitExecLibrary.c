/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/internal.h>
#include <exec/task_storage.h>
#include <exec/task_join.h>
#include <exec/wait_word.h>
#include <exec/execbase.h>
#include "memory.h"
#include <libraries/device_library.h>
#include <devices/virtio.block/block.h>
#include <libraries/dos_library.h>
#include <libraries/display_library.h>
#include <libraries/network_library.h>
#include <libraries/location_library.h>
#include <libraries/program_library.h>
#include <libraries/legacy_library.h>
#include <devices/virtio.network/ethernet.h>

#define EXEC_LIBRARY_NAME     "exec.library"
#define EXEC_LIBRARY_VERSION  EXEC_TASK_AFFINITY_LIBRARY_VERSION
#define EXEC_LIBRARY_REVISION 0

volatile uint32_t assignment_lock        = 0;
volatile uint32_t queue_locks[MAX_HARTS] = { 0 };
List_t ReadyQueues[MAX_HARTS]            = { 0 };
volatile uint32_t io_request_pool_lock   = 0;
IORequest_t io_requests[MAX_IO_REQ]      = { 0 };
uint8_t io_request_allocated[MAX_IO_REQ] = { 0 };
MessagePort_t message_ports[16]          = { 0 };
volatile uint32_t message_port_pool_lock = 0;
volatile uint32_t message_state_lock     = 0;
Task_t *CurrentTasks[MAX_HARTS]          = { 0 };
Task_t IdleTasks[MAX_HARTS]              = { 0 };

static ExecInterface_t ExecMainInterface = { 0 };

ExecLibrary_t ExecLibrary = 
{
	.library = 
	{
		.name	    = EXEC_LIBRARY_NAME,
		.version    = EXEC_LIBRARY_VERSION,
		.revision   = EXEC_LIBRARY_REVISION,
		.open_count = 0
	},
	.ExecIface = &ExecMainInterface
};

void InitExecLibrary(void) 
{
	for (uint32_t hart = 0; hart < MAX_HARTS; hart++)
	{
		ExecNewList(&ReadyQueues[hart]);
	}

	ExecMainInterface.AddTask	          = SENTRY(ExecAddTask);
	ExecMainInterface.FindTask	          = SENTRY(ExecFindTask);

	ExecMainInterface.CreateMsgPort	          = SENTRY(ExecCreateMsgPort);
	ExecMainInterface.DeleteMsgPort	          = SENTRY(ExecDeleteMsgPort);
	ExecMainInterface.WaitPort	          = SENTRY(ExecWaitPort);
	ExecMainInterface.PutMsg	          = SENTRY(ExecPutMsg);
	ExecMainInterface.GetMsg	          = SENTRY(ExecGetMsg);
	ExecMainInterface.ReplyMsg	          = SENTRY(ExecReplyMsg);

	ExecMainInterface.CreateIORequest         = SENTRY(ExecCreateIORequest);
	ExecMainInterface.DeleteIORequest         = SENTRY(ExecDeleteIORequest);

	ExecMainInterface.OpenLibrary             = SENTRY(ExecOpenLibrary);
	ExecMainInterface.CloseLibrary            = SENTRY(ExecCloseLibrary);
	ExecMainInterface.AddLibrary              = SENTRY(ExecAddLibrary);
	ExecMainInterface.RemLibrary              = SENTRY(ExecRemLibrary);

	ExecMainInterface.CurrentHart             = SENTRY(ExecCurrentHart);

	ExecMainInterface.AddDevice               = SENTRY(ExecAddDevice);
	ExecMainInterface.DoIO                    = SENTRY(ExecDoIO);
	ExecMainInterface.CurrentServicePort      = SENTRY(ExecCurrentServicePort);
	ExecMainInterface.GetMessageCredentials   = SENTRY(ExecGetMessageCredentials);
	ExecMainInterface.CloseDevice             = SENTRY(ExecCloseDevice);
	ExecMainInterface.OpenDevice              = SENTRY(ExecOpenDevice);

	ExecMainInterface.AddHead                 = SENTRY(ExecAddHead);
	ExecMainInterface.AddTail                 = SENTRY(ExecAddTail);
	ExecMainInterface.Enqueue                 = SENTRY(ExecEnqueue);
	ExecMainInterface.Insert                  = SENTRY(ExecInsert);
	ExecMainInterface.NewList                 = SENTRY(ExecNewList);
	ExecMainInterface.RemHead                 = SENTRY(ExecRemHead);
	ExecMainInterface.Remove                  = SENTRY(ExecRemove);
	ExecMainInterface.RemTail                 = SENTRY(ExecRemTail);
	ExecMainInterface.CreateMemList           = SENTRY(ExecCreateMemList);
	ExecMainInterface.AddMemList              = SENTRY(ExecAddMemList);
	ExecMainInterface.RemMemList              = SENTRY(ExecRemMemList);

	ExecMainInterface.AllocMem                = SENTRY(ExecAllocMem);
	ExecMainInterface.FreeMem                 = SENTRY(ExecFreeMem);
	ExecMainInterface.AllocVec                = SENTRY(ExecAllocVec);
	ExecMainInterface.FreeVec                 = SENTRY(ExecFreeVec);
	ExecMainInterface.AvailMem                = SENTRY(ExecAvailMem);
	ExecMainInterface.AllocAbs                = SENTRY(ExecAllocAbs);
	ExecMainInterface.AllocPooled             = SENTRY(ExecAllocPooled);
	ExecMainInterface.CreatePool              = SENTRY(ExecCreatePool);
	ExecMainInterface.DeletePool              = SENTRY(ExecDeletePool);
	ExecMainInterface.FreePooled              = SENTRY(ExecFreePooled);

	ExecMainInterface.GetTaskStorage          = SENTRY(ExecGetTaskStorage);
	ExecMainInterface.SetTaskStorage          = SENTRY(ExecSetTaskStorage);
	ExecMainInterface.ReleaseTaskStorage      = SENTRY(ExecReleaseTaskStorage);

	ExecMainInterface.WaitWord                = SENTRY(ExecWaitWord);
	ExecMainInterface.WakeWord                = SENTRY(ExecWakeWord);

	ExecMainInterface.GetCurrentTask          = SENTRY(CurrentTask);
	ExecMainInterface.PrepareTaskJoin         = SENTRY(ExecPrepareTaskJoin);
	ExecMainInterface.CancelTaskJoin          = SENTRY(ExecCancelTaskJoin);
	ExecMainInterface.JoinTask                = SENTRY(ExecJoinTask);

	ExecMainInterface.WaitWordUntil           = SENTRY(ExecWaitWordUntil);
	ExecMainInterface.JoinTaskUntil           = SENTRY(ExecJoinTaskUntil);
	ExecMainInterface.DetachTask              = SENTRY(ExecDetachTask);
	ExecMainInterface.WaitWordInterruptible   = SENTRY(ExecWaitWordInterruptible);
	ExecMainInterface.JoinTaskInterruptible   = SENTRY(ExecJoinTaskInterruptible);

	ExecMainInterface.CurrentTaskRuntimeTicks = SENTRY(ExecCurrentTaskRuntimeTicks);
	ExecMainInterface.AddTaskOnHart           = SENTRY(ExecAddTaskOnHart);

	ExecAddLibrary(&ExecLibrary);
	ExecAddLibrary(&DeviceLibrary);
	ExecAddLibrary(&VirtioDeviceLibrary);
	ExecAddLibrary(&DOSLibrary);
	ExecAddLibrary(&DisplayLibrary);
	ExecAddLibrary(&NetworkLibrary);
	ExecAddLibrary(&LocationLibrary);
	ExecAddLibrary(&ProgramLibrary);
	ExecAddLibrary(&LegacyLibrary);
	ExecAddLibrary(&EthernetLibrary);
}
