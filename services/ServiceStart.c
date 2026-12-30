#include "service_internal.h"
#include <exec/execbase.h>
#include <exec/internal.h>
#include <proto/exec.h>

int ServiceStart(Service_t *service, const char *name, void (*entry)(void), uint8_t *stack, int stack_size, int8_t priority)
{
	if (!service || !name || !name[0] || !entry || !stack || stack_size <= 0) 
	{
		return SERVICE_EINVAL;
	}

	ExecLibrary_t *__capability exec = (ExecLibrary_t *__capability)OpenLibrary("exec.library", 1);
	if (!exec) 
	{
		return SERVICE_ESTART;
	}

	service->name = name;
	service->node.ln_Name = name;
	service->port = CreateMsgPort();
	if (!service->port) 
	{
		CloseLibrary((Library_t *)exec);
		return SERVICE_ENOSPC;
	}
	if (!ExecSetTaskServicePort(&service->task, service->port)) 
	{
		DeleteMsgPort(service->port);
		service->port = 0;
		CloseLibrary((Library_t *)exec);
		return SERVICE_ENOSPC;
	}

	int result = ServiceRegistryAdd(service);
	if (result != SERVICE_OK) 
	{
		DeleteMsgPort(service->port);
		service->port = 0;
		CloseLibrary((Library_t *)exec);
		return result;
	}

	if (!AddTask(&service->task, entry, stack, stack_size, priority)) 
	{
		ServiceRegistryRemove(service);
		DeleteMsgPort(service->port);
		service->port = 0;
		CloseLibrary((Library_t *)exec);
		return SERVICE_ESTART;
	}

	ServiceRegistryCommit(service);
	CloseLibrary((Library_t *)exec);
	return SERVICE_OK;
}
