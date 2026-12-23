/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#ifndef _EXECBASE_H
#define _EXECBASE_H

#include <exec/ports.h>
#include <exec/types.h>
#include <exec/io.h>
#include <exec/devices.h>
#include <exec/lists.h>
#include <exec/memory.h>

#define EXEC_TASK_RUNTIME_LIBRARY_VERSION 10u
#define EXEC_TASK_AFFINITY_LIBRARY_VERSION 11u

typedef struct ExecInterface 
{
	int		(*AddTask)	          (Task_t *task, void (*entry)(void), uint8_t *stack, int stack_size, int8_t priority);
	Task_t		(*FindTask)	          (char *name);

	MessagePort_t  *(*CreateMsgPort)          (void);
	int 		(*DeleteMsgPort)          (MessagePort_t *port);
	MessagePort_t  *(*WaitPort)	          (MessagePort_t *port);
	int		(*PutMsg)	          (MessagePort_t *port, Message_t *message);
	Message_t      *(*GetMsg)	          (MessagePort_t *port);
	int 		(*ReplyMsg)	          (Message_t *message);

	IORequest_t    *(*CreateIORequest)        (MessagePort_t *reply_port);
	int		(*DeleteIORequest)        (IORequest_t *request);

	void           *(*OpenLibrary)            (const char *, uint32_t);
	void            (*CloseLibrary)           (Library_t *);
	void            (*AddLibrary)             (void *);
	int             (*RemLibrary)             (Library_t *);

	uint32_t	(*CurrentHart)            (void);

	void		(*AddDevice)              (Device_t *__capability); 
	int		(*DoIO)                   (IORequest_t *__capability);
	MessagePort_t  *(*CurrentServicePort)     (void);
	int		(*GetMessageCredentials)  (const Message_t *, uint64_t *, uint64_t *, uint64_t *);
	int		(*CloseDevice)            (IORequest_t * __capability); 
	int		(*OpenDevice)             (const char * __capability, unsigned long, IORequest_t * __capability, unsigned long ); 

	void            (*AddHead)                (List_t *, Node_t *);
	void            (*AddTail)                (List_t *, Node_t *);
	void            (*Enqueue)                (List_t *, Node_t *);
	void            (*Insert)                 (List_t *, Node_t *, Node_t *);
	void            (*NewList)                (List_t *);
	struct Node    *(*RemHead)                (List_t *);
	void            (*Remove)                 (Node_t *);
	struct Node    *(*RemTail)                (List_t *);
	ExecMemList_t  *(*CreateMemList)          (void *, size_t, uint32_t, int8_t, const char *);
	int             (*AddMemList)             (ExecMemList_t *);
	int             (*RemMemList)             (ExecMemList_t *);

	void           *(*AllocMem)               (size_t, uint32_t);
	int             (*FreeMem)                (void *, size_t);
	void           *(*AllocVec)               (size_t, uint32_t);
	int             (*FreeVec)                (void *);
	size_t          (*AvailMem)               (uint32_t);
	void           *(*AllocAbs)               (size_t, const void *);
	void           *(*AllocPooled)            (void *poolHeader, uint32_t memSize);
	void           *(*CreatePool)             (uint32_t requirements, uint32_t puddleSize, uint32_t threshSize);
	void		(*DeletePool)             (void *poolHeader);
	void		(*FreePooled)             (void *poolHeader, void *memory, uint32_t memSize); 

	void           *(*GetTaskStorage)         (const void *);
	int             (*SetTaskStorage)         (const void *, void *, void (*)(void *));
	int             (*ReleaseTaskStorage)     (const void *);
	int             (*WaitWord)               (volatile uint32_t *, uint32_t);
	unsigned        (*WakeWord)               (volatile uint32_t *, unsigned);
	Task_t         *(*GetCurrentTask)         (void);
	int             (*PrepareTaskJoin)        (Task_t *);
	int             (*CancelTaskJoin)         (Task_t *);
	int             (*JoinTask)               (Task_t *);
	int             (*WaitWordUntil)          (volatile uint32_t *,uint32_t,uint64_t);
	int             (*JoinTaskUntil)          (Task_t *,uint64_t);
	int             (*DetachTask)             (Task_t *,void *,void *);
	int             (*WaitWordInterruptible)  (volatile uint32_t *,uint32_t,volatile uint32_t *,uint64_t);
	int             (*JoinTaskInterruptible)  (Task_t *,volatile uint32_t *,uint64_t);
	uint64_t        (*CurrentTaskRuntimeTicks)(void);
	int             (*AddTaskOnHart)          (Task_t *,void (*)(void),uint8_t *,int,int8_t,unsigned);
} ExecInterface_t;

typedef struct ExecLibrary 
{
	Library_t        library;
	ExecInterface_t *ExecIface; 
	void            *LibList;
	Library_t	*DeviceList;
} ExecLibrary_t;

static inline ExecLibrary_t* GetSysBase(void) 
{
	ExecLibrary_t* sysbase;
	__asm__("cmove %0, cgp" : "=C"(sysbase));
	return sysbase;
}

static inline void *LibrarySuccessor(void *library)
{
	if (!library) {
		return 0;
	}
	void *slot = __builtin_cheri_address_set(library,
		__builtin_cheri_address_get(library) + offsetof(Library_t, next));
	return *(void **)slot;
}

static inline void SetLibrarySuccessor(void *library, void *next)
{
	void *slot = __builtin_cheri_address_set(library,
		__builtin_cheri_address_get(library) + offsetof(Library_t, next));
	*(void **)slot = next;
}

extern ExecLibrary_t ExecLibrary;
extern void secondary_main(void);
extern void Lock(volatile uint32_t *lock);
extern void Unlock(volatile uint32_t *lock);

#endif

