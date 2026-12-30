#include "service_internal.h"
#include <exec/execbase.h>
#include <exec/internal.h>
#include <proto/exec.h>

static List_t services;
static volatile uint32_t service_lock;
static int services_initialized;

// A successful ServiceStart keeps its service, name and port for the
// kernel lifetime. Only failed starts roll back. Publish complete entries
// once, never modifying a capability that a lock-free reader can see.
static Service_t *published[sizeof(message_ports) / sizeof(message_ports[0])];
static unsigned published_count;

static uint64_t LockServices(void)
{
	uint64_t token = DisableTimerInterrupts();
	Lock(&service_lock);
	return token;
}

static void UnlockServices(uint64_t token)
{
	Unlock(&service_lock);
	RestoreTimerInterrupts(token);
}

void ServiceRegistryCommit(Service_t *service)
{
	uint64_t token = LockServices();
	unsigned count = __atomic_load_n(&published_count, __ATOMIC_RELAXED);
	if (count < sizeof(published) / sizeof(published[0])) 
	{
		published[count] = service;
		__atomic_store_n(&published_count, count + 1, __ATOMIC_RELEASE);
	}
	UnlockServices(token);
}

static void EnsureServicesInitialized(void)
{
	if (!services_initialized) 
	{
		NewList(&services);
		services_initialized = 1;
	}
}

static int NamesMatch(const char *left, const char *right)
{
	if (!left || !right) 
	{
		return 0;
	}
	while (*left && *left == *right) 
	{
		left++;
		right++;
	}
	return *left == *right;
}

Service_t *ServiceRegistryFind(const char *name)
{
	if (!name) 
	{
		return 0;
	}
	unsigned count = __atomic_load_n(&published_count, __ATOMIC_ACQUIRE);
	for (unsigned i = 0; i < count; ++i) 
	{
		Service_t *service = published[i];
		if (NamesMatch(service->name, name))
			return service;
	}
	// A service may be visible during startup before AddTask returns.
	uint64_t token = LockServices();
	EnsureServicesInitialized();
	Node_t *node = services.lh_Head;
	while (node && node->ln_Succ) 
	{
		Service_t *service = (Service_t *)node;
		if (NamesMatch(service->name, name)) 
		{
			UnlockServices(token);
			return service;
		}
		node = node->ln_Succ;
	}
	UnlockServices(token);
	return 0;
}

int ServiceRegistryAdd(Service_t *service)
{
	if (!service || !service->name) 
	{
		return SERVICE_EINVAL;
	}
	uint64_t token = LockServices();
	EnsureServicesInitialized();
	for (Node_t *node = services.lh_Head; node && node->ln_Succ; node = node->ln_Succ) 
	{
		Service_t *current = (Service_t *)node;
		if (NamesMatch(current->name, service->name)) 
		{
			UnlockServices(token);
			return SERVICE_EEXIST;
		}
	}
	AddTail(&services, &service->node);
	UnlockServices(token);
	return SERVICE_OK;
}

void ServiceRegistryRemove(Service_t *service)
{
	if (!service) 
	{
		return;
	}
	uint64_t token = LockServices();
	if (services_initialized && service->node.ln_Pred && service->node.ln_Succ) 
	{
		Remove(&service->node);
	}
	UnlockServices(token);
}
