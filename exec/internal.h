/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef _INTERNAL_H
#define _INTERNAL_H

#include <exec/smp_config.h>
#include <exec/memory.h>
#include <exec/io.h>
#include <exec/devices.h>
#include <exec/lists.h>

extern void RestoreTimerInterrupts(uint64_t was_enabled);
extern void arch_init_task_context(Task_t *task, void (*entry)(void), uint8_t *stack_base, int stack_size);
extern void SignalHart(uint32_t hart);
extern uint64_t DisableTimerInterrupts(void);
extern void EnableHartInterrupts(void);
extern int IsMessagePort(const MessagePort_t *port);
extern void trap_handler(void);
extern void reset_timer(void);
void ExecSetWaitTimer(uint64_t deadline,int idle);
void ExecWakeTask(Task_t *task);
extern Task_t *CurrentTask(void);
void BlockCurrentTask(void);
void ExecReleaseAllTaskStorage(void);
void ExecReleaseTaskCredentials(Task_t *task);

extern volatile uint32_t assignment_lock;
extern uint32_t CurrentHart(void);
extern volatile uint32_t queue_locks[MAX_HARTS];
extern List_t ReadyQueues[MAX_HARTS];
extern volatile uint32_t io_request_pool_lock;
extern IORequest_t io_requests[MAX_IO_REQ];
extern uint8_t io_request_allocated[MAX_IO_REQ];
extern MessagePort_t message_ports[16];
extern volatile uint32_t message_port_pool_lock;
extern volatile uint32_t message_state_lock;
extern Task_t *CurrentTasks[MAX_HARTS];
extern Task_t IdleTasks[MAX_HARTS];

extern int            ExecAddTask(Task_t *task, void (*entry)(void), uint8_t *stack, int stack_size, int8_t priority);
int ExecAddTaskOnHart(Task_t *,void (*)(void),uint8_t *,int,int8_t,unsigned);
extern Task_t        *ExecFindTask(char *name);
extern void           ExecWakeTask(Task_t *task);

extern IORequest_t   *ExecCreateIORequest(MessagePort_t *reply_port);
extern int            ExecDeleteIORequest(IORequest_t *request);
extern int            ExecDeleteMsgPort(MessagePort_t *port);

extern MessagePort_t *ExecCreateMsgPort(void);
extern Message_t     *ExecGetMsg(MessagePort_t *port);
extern int            ExecPutMsg(MessagePort_t *port, Message_t *message);
extern int            ExecReplyMsg(Message_t *message);
extern int            ExecGetMessageCredentials(const Message_t *message, uint64_t *user_id, uint64_t *group_id, uint64_t *application_id);
extern int            ExecCaptureMessageCredentials(Message_t *message, Task_t *sender);
extern void           ExecConsumeMessageCredentials(Message_t *message, Task_t *receiver);
extern int            ExecInheritTaskCredentials(Task_t *task, Task_t *creator);

extern MessagePort_t *ExecWaitPort(MessagePort_t *port);

extern void           ExecAddLibrary(void *library);
extern void           ExecCloseLibrary(Library_t *library);
extern void           InitExecLibrary(void);
extern void          *ExecOpenLibrary(const char *name, uint32_t version); 
extern int            ExecRemLibrary(Library_t *library); 
extern void           ExecSumLibrary(Library_t *library);

extern uint32_t       ExecCurrentHart(void);
extern uint64_t       ExecCurrentTaskRuntimeTicks(void);

extern void           ExecAddDevice(Device_t *__capability device);
extern int            ExecDoIO(IORequest_t *__capability request);
extern MessagePort_t *ExecCurrentServicePort(void);
extern int            ExecSetTaskServicePort(Task_t *task, MessagePort_t *port);
extern int            ExecCloseDevice(struct IORequest * __capability ioreq);
extern int 	      ExecOpenDevice(const char * __capability devName, unsigned long unit, struct IORequest * __capability ioreq, unsigned long flags);

extern void           ExecAddHead(List_t *list, Node_t *node);
extern void           ExecAddTail(List_t *list, Node_t *node);
extern void           ExecEnqueue(List_t *list, Node_t *node);
extern void           ExecInsert(List_t *list, Node_t *node, Node_t *listNode);
extern void           ExecNewList(List_t *list);
extern struct Node   *ExecRemHead(List_t *list);
extern void           ExecRemove(Node_t *node);
extern struct Node   *ExecRemTail(List_t *list);

#endif
