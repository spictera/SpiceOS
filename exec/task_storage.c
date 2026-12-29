/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */

#include "task_storage.h"
#include "internal.h"
#include "types.h"
#include "execbase.h"

/* Keep storage out of Task_t: existing loaded programs allocate that public ABI. */

typedef struct TaskStorage {
	struct TaskStorage *next;
	const void *key;
	void *value;
	void (*cleanup)(void *);
	unsigned releasing;
} TaskStorage;

typedef struct TaskStorageOwner {
	struct TaskStorageOwner *next;
	Task_t *task;
	TaskStorage *entries;
	unsigned closing;
} TaskStorageOwner;

/* Tasks are hart-pinned. Each hart alone reads and writes its last
 * successful lookup with preemption disabled. A release evicts the
 * entry after its callback, before the entry or task can be reused. */
typedef struct {
	Task_t *task;
	TaskStorage *entry;
} StorageLookup;
static StorageLookup recent[MAX_HARTS];

static TaskStorageOwner *owners;
static volatile uint32_t storage_lock;
static uint64_t Enter(void)
{ 
	uint64_t state = DisableTimerInterrupts();
	Lock(&storage_lock);
	return state; 
}

static void Leave(uint64_t state)
{ 
	Unlock(&storage_lock);
	RestoreTimerInterrupts(state); 
}

static TaskStorageOwner *Owner(Task_t *task)
{
	for (TaskStorageOwner *owner=owners;owner;owner=owner->next)
		if (owner->task == task) return owner;
	return NULL;
}

static TaskStorage *Find(TaskStorageOwner *owner,const void *key)
{
	for (TaskStorage *entry=owner ? owner->entries : NULL;entry;entry=entry->next)
		if (entry->key==key) return entry;
	return NULL;
}

static void UnlinkOwner(TaskStorageOwner *owner)
{
	TaskStorageOwner **link = &owners;
	while (*link != owner) link = &(*link)->next;
	*link = owner->next;
	ExecFreeVec(owner);
}

void *ExecGetTaskStorage(const void *key)
{
	if (!key) return NULL;
	uint64_t state = DisableTimerInterrupts();
	StorageLookup *cache = &recent[ExecCurrentHart()];
	Task_t *task = CurrentTask();
	TaskStorage *entry = cache->entry;
	if (!entry || cache->task != task || entry->key != key)
	{
		Lock(&storage_lock);
		entry = Find(Owner(task),key);
		if (entry) *cache = (StorageLookup){task,entry};
		Unlock(&storage_lock);
	}
	void *value = entry ? entry->value : NULL;
	RestoreTimerInterrupts(state);
	return value;
}

int ExecSetTaskStorage(const void *key,void *value,void (*cleanup)(void *))
{
	if (!key||!value) return 0;

	uint64_t state = Enter();
	Task_t *task = CurrentTask();
	TaskStorageOwner *owner = Owner(task);

	if (!task||(owner && owner->closing)||Find(owner,key)) 
	{ 
		Leave(state);
		return 0; 
	}
	if (!owner) 
	{
		owner = ExecAllocVec(sizeof(*owner),MEMF_CLEAR);
		if (!owner) 
		{ 
			Leave(state);
			return 0; 
		}
		owner->task = task;
		owner->next = owners;
		owners = owner;
	}

	TaskStorage *entry = ExecAllocVec(sizeof(*entry),MEMF_CLEAR);

	if (!entry) 
	{ 
		if (!owner->entries) UnlinkOwner(owner);

		Leave(state);
		return 0; 
	}

	entry->key     = key;
	entry->value   = value;
	entry->cleanup = cleanup;
	entry->next    = owner->entries;
	owner->entries = entry;

	Leave(state);

	return 1;
}

int ExecReleaseTaskStorage(const void *key)
{
	uint64_t state = Enter();
	TaskStorageOwner *owner = Owner(CurrentTask());
	TaskStorage *entry = key ? Find(owner,key) : NULL;

	if (!entry||entry->releasing) 
	{ 
		Leave(state);
		return 0; 
	}

	entry->releasing = 1;
	Leave(state);

	if (entry->cleanup) entry->cleanup(entry->value);

	state = Enter();

	/* Callbacks can release other keys; locate the predecessor afresh. */

	TaskStorage **link = &owner->entries;
	while (*link != entry) link = &(*link)->next;
	*link=entry->next;
	StorageLookup *cache = &recent[ExecCurrentHart()];
	if (cache->entry == entry) *cache = (StorageLookup){0};
	ExecFreeVec(entry);

	if (!owner->entries && !owner->closing) UnlinkOwner(owner);

	Leave(state);

	return 1;
}

void ExecReleaseAllTaskStorage(void)
{
	uint64_t state = Enter();
	TaskStorageOwner *owner = Owner(CurrentTask());

	if (!owner) 
	{ 
		Leave(state);
		return; 
	}

	owner->closing = 1;
	Leave(state);

	for (;;) 
	{
		state = Enter();
		const void *key = owner->entries ? owner->entries->key : NULL;
		Leave(state);
		if (!key) break;
		ExecReleaseTaskStorage(key);
	}

	state = Enter();
	UnlinkOwner(owner);
	Leave(state);
}
