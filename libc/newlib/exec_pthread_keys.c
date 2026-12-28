#include "exec_pthread.h"
#include "exec_pthread_internal.h"
#include <errno.h>
#include <stdint.h>
#include <exec/execbase.h>
#include <proto/exec.h>

struct Key {
	struct Key *next;
	pthread_key_t id;
	void (*destructor)(void *);
	unsigned callbacks,deleted;
};

struct Value 
{
	struct Value *next;
	pthread_key_t key;
	void *value;
};

struct OnceOwner 
{
	struct OnceOwner *next;
	pthread_once_t *control;
	Task_t *task;
};

static struct Key *keys;
static struct OnceOwner *initializers;
static uint32_t gate,next_key;
/* IDs start at one and are never reused. Common TLS reads need only the
 * publication bit and the calling task's own list, never a shared Key. */
static uint64_t live_keys;

static void Gate(void)
{
	uint32_t expected = 0;
	if (__atomic_compare_exchange_n(&gate,&expected,1,0,__ATOMIC_ACQUIRE,__ATOMIC_RELAXED))
		return;
	/* A preempted owner may share our hart. Sleep until it releases
	 * the gate, preserving the contended state for other sleepers. */
	while (__atomic_exchange_n(&gate,2,__ATOMIC_ACQUIRE))
		WaitWord(&gate,2);
}

static void Ungate(void)
{
	if (__atomic_exchange_n(&gate,0,__ATOMIC_RELEASE) == 2)
		WakeWord(&gate,1);
}

static struct Key **FindKey(pthread_key_t id)
{
	struct Key **link = &keys;
	while(*link && (*link)->id != id) link = &(*link)->next;
	return link;
}

static struct Value *FindValue(struct Value *values,pthread_key_t key)
{
	while(values && values->key != key) values = values->next;
	return values;
}

int pthread_key_create(pthread_key_t *id,void (*destructor)(void *))
{
	if(!id)return EINVAL;
	if(GetSysBase()->library.version<EXEC_TASK_JOIN_LIBRARY_VERSION)return ENOSYS;

	struct Key *key = AllocVec(sizeof(*key),MEMF_CLEAR);

	if(!key)return EAGAIN;

	key->destructor = destructor;

	Gate();

	if(next_key == UINT32_MAX)
	{
		Ungate();
		FreeVec(key);
		return EAGAIN;
	}

	key->id   =++next_key;
	key->next = keys;
	keys = key;
	if (key->id <= 64)
		__atomic_fetch_or(&live_keys,UINT64_C(1) << (key->id - 1),__ATOMIC_RELEASE);
	*id = key->id;

	Ungate();

	return 0;
}

int pthread_key_delete(pthread_key_t id)
{
	Gate();

	struct Key **link = FindKey(id),*key = *link;

	if(!key)
	{
		Ungate();
		return EINVAL;
	}

	if (id <= 64)
		__atomic_fetch_and(&live_keys,~(UINT64_C(1) << (id - 1)),__ATOMIC_RELEASE);
	*link = key->next;
	key->deleted = 1;
	unsigned release =!key->callbacks;

	Ungate();

	if(release) FreeVec(key);

	return 0;
}

int pthread_setspecific(pthread_key_t id,const void *value)
{
	Gate();

	int valid = *FindKey(id) != NULL;

	Ungate();

	if(!valid)return EINVAL;

	void **slot = SpiceOSNewlibThreadValuesSlot();
	struct Value *candidate = NULL;
	for(;;)
	{
		Gate();

		if(!*FindKey(id))
		{
			Ungate();
			if(candidate) FreeVec(candidate);

			return EINVAL;
		}

		struct Value *entry = FindValue(*slot,id);

		if(entry)
		{
			entry->value = (void *)value;

			Ungate();

			if(candidate) FreeVec(candidate);

			return 0;
		}
		if(!value)
		{
			Ungate();

			if(candidate)FreeVec(candidate);

			return 0;
		}
		if(candidate)
		{
			candidate->key   = id;
			candidate->value = (void *)value;
			candidate->next  = *slot;
			*slot = candidate;

			Ungate();

			return 0;
		}

		Ungate();

		candidate = AllocVec(sizeof(*candidate),MEMF_CLEAR);

		if(!candidate)return ENOMEM;
	}
}

void *pthread_getspecific(pthread_key_t id)
{
	if (!id) return NULL;
	if (id <= 64)
	{
		if (!(__atomic_load_n(&live_keys,__ATOMIC_ACQUIRE) & (UINT64_C(1) << (id - 1))))
			return NULL;
	}
	else
	{
		Gate();
		int valid = *FindKey(id) != NULL;
		Ungate();
		if (!valid) return NULL;
	}
	struct Value *entry = FindValue(*SpiceOSNewlibThreadValuesSlot(),id);
	return entry ? entry->value : NULL;
}

/* Values are cleared before callbacks. Callbacks can set values on existing or
 * newly created keys without registering new Exec task storage during exit.
 * Deletion unlinks a key immediately; selected callbacks pin its typed record.
 * Value nodes stay stable during all passes and are reclaimed with the context. */
void SpiceOSNewlibThreadValuesCleanup(void **slot)
{
	for(unsigned pass = 0;pass < PTHREAD_DESTRUCTOR_ITERATIONS;pass++)
	{
		unsigned invoked = 0;
		for(struct Value *entry = *slot;entry;entry=entry->next)
		{
			Gate();

			void *value = entry->value;
			entry->value = NULL;
			struct Key *key = value ? *FindKey(entry->key) : NULL;
			void (*destructor)(void *) = key ? key->destructor : NULL;

			if(destructor)key->callbacks++;

			Ungate();

			if(!destructor)continue;

			invoked = 1;
			destructor(value);

			Gate();

			key->callbacks--;
			unsigned release = key->deleted && !key->callbacks;

			Ungate();

			if(release) FreeVec(key);
		}
		if(!invoked)break;
	}
	struct Value *entry = *slot;
	*slot = NULL;

	while(entry)
	{
		struct Value *next = entry->next;
		FreeVec(entry);
		entry = next;
	}
}

static struct OnceOwner **FindOnce(pthread_once_t *control)
{
	struct OnceOwner **link = &initializers;
	while(*link && (*link)->control != control) link = &(*link)->next;
	return link;
}

_Static_assert(sizeof(((pthread_once_t *)0)->init_executed)==sizeof(uint32_t),"Exec once wait word ABI");
int pthread_once(pthread_once_t *control,void (*initialize)(void))
{
	if(!control || !initialize || control->is_initialized!=1)return EINVAL;
	if(GetSysBase()->library.version<EXEC_TASK_JOIN_LIBRARY_VERSION)return ENOSYS;

	if (__atomic_load_n(&control->init_executed,__ATOMIC_ACQUIRE) == 2) return 0;

	Task_t *task = GetCurrentTask();
	struct OnceOwner *candidate = NULL;
	for(;;)
	{
		Gate();

		int state = __atomic_load_n(&control->init_executed,__ATOMIC_ACQUIRE);
		if(state == 2)
		{
			Ungate();

			if(candidate)FreeVec(candidate);

			return 0;
		}
		if(state == 0 && candidate)
		{
			candidate->control = control;
			candidate->task    = task;
			candidate->next    = initializers;
			initializers = candidate;
			__atomic_store_n(&control->init_executed,1,__ATOMIC_RELEASE);

			Ungate();

			initialize();

			Gate();

			struct OnceOwner **link = FindOnce(control);
			*link = candidate->next;
			__atomic_store_n(&control->init_executed,2,__ATOMIC_RELEASE);
			WakeWord((volatile uint32_t *)&control->init_executed,~0u);

			Ungate();

			FreeVec(candidate);

			return 0;
		}
		if(state == 0)
		{
			Ungate();

			candidate = AllocVec(sizeof(*candidate),MEMF_CLEAR);

			if(!candidate)return ENOMEM;
			continue;
		}
		if(state !=1 )
		{
			Ungate();

			if(candidate)FreeVec(candidate);

			return EINVAL;
		}

		struct OnceOwner *owner = *FindOnce(control);

		if(!owner || owner->task == task)
		{
			Ungate();

			if(candidate)FreeVec(candidate);

			return EDEADLK;
		}

		Ungate();

		if(candidate)
		{
			FreeVec(candidate);
			candidate = NULL;
		}
		if(WaitWord((volatile uint32_t *)&control->init_executed,1)<0) return EINVAL;
	}
}

/* Called before pthread_exit's longjmp and at context cleanup. Ownership lives
 * in Exec-allocated metadata, not in abandoned initializer stack frames. */
void SpiceOSNewlibOnceAbandon(void)
{
	Task_t *task = GetCurrentTask();
	for(;;)
	{
		Gate();

		struct OnceOwner **link = &initializers;
		while(*link && (*link)->task != task) link = &(*link)->next;
		struct OnceOwner *owner = *link;

		if(!owner)
		{
			Ungate();

			return;
		}
		*link = owner->next;
		__atomic_store_n(&owner->control->init_executed,0,__ATOMIC_RELEASE);
		WakeWord((volatile uint32_t *)&owner->control->init_executed,~0u);

		Ungate();

		FreeVec(owner);
	}
}
