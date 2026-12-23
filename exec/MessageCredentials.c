/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include <exec/internal.h>
#include <exec/execbase.h>

#define MAX_MESSAGE_CREDENTIALS 64
#define MAX_TASK_CREDENTIALS 64

typedef struct MessageCredentials {
	Message_t *message;
	Task_t *receiver;
	uint64_t user_id;
	uint64_t group_id;
	uint64_t application_id;
} MessageCredentials_t;

typedef struct TaskCredentials {
	Task_t *task;
	MessagePort_t *service_port;
	uint64_t user_id;
	uint64_t group_id;
	uint64_t application_id;
} TaskCredentials_t;

static MessageCredentials_t message_credentials[MAX_MESSAGE_CREDENTIALS];
static TaskCredentials_t task_credentials[MAX_TASK_CREDENTIALS];
static volatile uint32_t credentials_lock;

static TaskCredentials_t *FindTaskCredentials(Task_t *task, int create)
{
	TaskCredentials_t *free_entry = 0;
	for (uint32_t i = 0; i < MAX_TASK_CREDENTIALS; i++) 
	{
		if (task_credentials[i].task == task) 
		{
			return &task_credentials[i];
		}
		if (!task_credentials[i].task && !free_entry) 
		{
			free_entry = &task_credentials[i];
		}
	}
	if (create && free_entry) 
	{
		free_entry->task           = task;
		free_entry->service_port   = 0;
		free_entry->user_id        = 0;
		free_entry->group_id       = 0;
		free_entry->application_id = 0;
		return free_entry;
	}
	return 0;
}

int ExecSetTaskServicePort(Task_t *task, MessagePort_t *port)
{
	if (!task || !IsMessagePort(port))
		return 0;

	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&port->lock);
	if (!port->active) {
		Unlock(&port->lock);
		RestoreTimerInterrupts(interrupts);
		return 0;
	}
	Lock(&credentials_lock);
	TaskCredentials_t *entry = FindTaskCredentials(task, 1);
	if (entry) 
	{
		entry->service_port = port;
		port->capture_sender_credentials = 1;
	}
	Unlock(&credentials_lock);
	Unlock(&port->lock);
	RestoreTimerInterrupts(interrupts);
	return entry != 0;
}

MessagePort_t *ExecCurrentServicePort(void)
{
	Task_t *task = CurrentTask();
	if (!task) 
	{
		return 0;
	}
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&credentials_lock);
	TaskCredentials_t *entry = FindTaskCredentials(task, 0);
	MessagePort_t *port = entry ? entry->service_port : 0;
	Unlock(&credentials_lock);
	RestoreTimerInterrupts(interrupts);
	return port;
}

int ExecSetTaskCredentials(Task_t *task, uint64_t user_id, uint64_t group_id, uint64_t application_id)
{
	if (!task || (task->tc_State != TASK_READY &&
		task->tc_State != TASK_IDLE) || task->tc_Node.ln_Succ ||
		task->tc_Node.ln_Pred) 
	{
		return 0;
	}
	/* Only the kernel task (the hart's idle task, which runs the boot
	 * sequence) may assign credentials. Resident programs currently share
	 * the kernel code root and could otherwise rewrite their own
	 * application identity before sending a filesystem request. */
	Task_t *caller = CurrentTask();
	if (!caller || caller->tc_Hart >= MAX_HARTS ||
		caller != &IdleTasks[caller->tc_Hart])
	{
		return 0;
	}
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&credentials_lock);
	TaskCredentials_t *entry = FindTaskCredentials(task, 1);
	if (entry) 
	{
		entry->user_id        = user_id;
		entry->group_id       = group_id;
		entry->application_id = application_id;
	}
	Unlock(&credentials_lock);
	RestoreTimerInterrupts(interrupts);
	return entry != 0;
}

int ExecInheritTaskCredentials(Task_t *task, Task_t *creator)
{
	if (!task) 
	{
		return 0;
	}
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&credentials_lock);
	TaskCredentials_t *child = FindTaskCredentials(task, 0);
	if (child) 
	{
		Unlock(&credentials_lock);
		RestoreTimerInterrupts(interrupts);
		return 1;
	}
	child = FindTaskCredentials(task, 1);
	/* Do not create a zeroed entry for an unregistered creator; treat its
	 * children as unprivileged (0,0,0) instead of leaking a slot. */
	TaskCredentials_t *parent = creator ? FindTaskCredentials(creator, 0) : 0;
	if (child && parent) 
	{
		child->user_id        = parent->user_id;
		child->group_id       = parent->group_id;
		child->application_id = parent->application_id;
	}
	Unlock(&credentials_lock);
	RestoreTimerInterrupts(interrupts);
	return child != 0;
}

int ExecCaptureMessageCredentials(Message_t *message, Task_t *sender)
{
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&credentials_lock);
	uint32_t slot = MAX_MESSAGE_CREDENTIALS;
	for (uint32_t i = 0; i < MAX_MESSAGE_CREDENTIALS; i++) 
	{
		if (message_credentials[i].message == message) 
		{
			slot = i;
			break;
		}
		if (!message_credentials[i].message && slot == MAX_MESSAGE_CREDENTIALS) 
		{
			slot = i;
		}
	}
	if (slot == MAX_MESSAGE_CREDENTIALS) 
	{
		Unlock(&credentials_lock);
		RestoreTimerInterrupts(interrupts);
		return 0;
	}
	TaskCredentials_t *sender_credentials = FindTaskCredentials(sender, sender != 0);
	if (sender && !sender_credentials) 
	{
		Unlock(&credentials_lock);
		RestoreTimerInterrupts(interrupts);
		return 0;
	}
	message_credentials[slot].message        = message;
	message_credentials[slot].receiver       = 0;
	message_credentials[slot].user_id        = sender_credentials ? sender_credentials->user_id : 0;
	message_credentials[slot].group_id       = sender_credentials ? sender_credentials->group_id : 0;
	message_credentials[slot].application_id = sender_credentials ? sender_credentials->application_id : 0;
	Unlock(&credentials_lock);
	RestoreTimerInterrupts(interrupts);
	return 1;
}

void ExecConsumeMessageCredentials(Message_t *message, Task_t *receiver)
{
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&credentials_lock);
	for (uint32_t i = 0; i < MAX_MESSAGE_CREDENTIALS; i++) 
	{
		if (message_credentials[i].message != message) 
		{
			continue;
		}
		message_credentials[i].receiver = receiver;
		break;
	}
	Unlock(&credentials_lock);
	RestoreTimerInterrupts(interrupts);
}

int ExecGetMessageCredentials(const Message_t *message, uint64_t *user_id, uint64_t *group_id, uint64_t *application_id)
{
	Task_t *receiver = CurrentTask();
	if (!receiver || !message || !user_id || !group_id || !application_id) 
	{
		return 0;
	}
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&credentials_lock);
	for (uint32_t i = 0; i < MAX_MESSAGE_CREDENTIALS; i++) 
	{
		MessageCredentials_t *entry = &message_credentials[i];
		if (entry->message != message || entry->receiver != receiver) 
		{
			continue;
		}
		*user_id = entry->user_id;
		*group_id = entry->group_id;
		*application_id = entry->application_id;
		entry->message  = 0;
		entry->receiver = 0;
		Unlock(&credentials_lock);
		RestoreTimerInterrupts(interrupts);
		return 1;
	}
	Unlock(&credentials_lock);
	RestoreTimerInterrupts(interrupts);
	return 0;
}

/* Only after the task's last context/stack use; IDs on queued messages remain
 * snapshots, while stale receiver/task addresses must not survive task reuse. */

void ExecReleaseTaskCredentials(Task_t *task)
{
	uint64_t interrupts = DisableTimerInterrupts();
	Lock(&credentials_lock);
	TaskCredentials_t *entry=FindTaskCredentials(task,0);

	if(entry)
	{
		entry->task         = 0;
		entry->service_port = 0;
	}
	for (unsigned i = 0; i < MAX_MESSAGE_CREDENTIALS; ++i) 
	{
		if (message_credentials[i].receiver == task)
			message_credentials[i] = (MessageCredentials_t) { 0 };
	}
	Unlock(&credentials_lock);
	RestoreTimerInterrupts(interrupts);
}
