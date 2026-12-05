#include "service_internal.h"
#include <exec/execbase.h>
#include <proto/exec.h>

static List_t services;
static volatile uint32_t service_lock;
static int services_initialized;

static void LockServices(void)
{
	uint32_t previous;
	do {
		__asm__ volatile("cgetaddr t1, %1\n\tamoswap.w.aq %0, %2, (t1)"
			: "=r"(previous)
			: "C"(&service_lock), "r"(1)
			: "t1", "memory");
	} while (previous);
}

static void UnlockServices(void)
{
	__asm__ volatile("cgetaddr t1, %0\n\tamoswap.w.rl zero, zero, (t1)"
		:: "C"(&service_lock) : "t1", "memory");
}

static void EnsureServicesInitialized(void)
{
	if (!services_initialized) {
		NewList(&services);
		services_initialized = 1;
	}
}

static int NamesMatch(const char *left, const char *right)
{
	if (!left || !right) {
		return 0;
	}
	while (*left && *left == *right) {
		left++;
		right++;
	}
	return *left == *right;
}

Service_t *ServiceRegistryFind(const char *name)
{
	if (!name) {
		return 0;
	}
	LockServices();
	EnsureServicesInitialized();
	Node_t *node = services.lh_Head;
	while (node && node->ln_Succ) {
		Service_t *service = (Service_t *)node;
		if (NamesMatch(service->name, name)) {
			UnlockServices();
			return service;
		}
		node = node->ln_Succ;
	}
	UnlockServices();
	return 0;
}

int ServiceRegistryAdd(Service_t *service)
{
	if (!service || !service->name) {
		return SERVICE_EINVAL;
	}
	LockServices();
	EnsureServicesInitialized();
	for (Node_t *node = services.lh_Head; node && node->ln_Succ;
		node = node->ln_Succ) {
		Service_t *current = (Service_t *)node;
		if (NamesMatch(current->name, service->name)) {
			UnlockServices();
			return SERVICE_EEXIST;
		}
	}
	AddTail(&services, &service->node);
	UnlockServices();
	return SERVICE_OK;
}

void ServiceRegistryRemove(Service_t *service)
{
	if (!service) {
		return;
	}
	LockServices();
	if (services_initialized && service->node.ln_Pred &&
		service->node.ln_Succ) {
		Remove(&service->node);
	}
	UnlockServices();
}