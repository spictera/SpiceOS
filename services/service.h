#ifndef SPICEOS_SERVICES_SERVICE_H
#define SPICEOS_SERVICES_SERVICE_H

#include <exec/lists.h>
#include <exec/ports.h>
#include <exec/types.h>

#define SERVICE_OK 0
#define SERVICE_EINVAL -1
#define SERVICE_ENOSPC -2
#define SERVICE_EEXIST -3
#define SERVICE_ESTART -4

typedef struct Service {
	Node_t node;
	const char *name;
	Task_t task;
	MessagePort_t *port;
} Service_t;

int ServiceStart(Service_t *service, const char *name,
	void (*entry)(void), uint8_t *stack, int stack_size, int8_t priority);
Service_t *FindService(const char *name);

#endif