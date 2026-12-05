#ifndef SPICEOS_SERVICES_SERVICE_INTERNAL_H
#define SPICEOS_SERVICES_SERVICE_INTERNAL_H

#include "service.h"

int ServiceRegistryAdd(Service_t *service);
void ServiceRegistryRemove(Service_t *service);
Service_t *ServiceRegistryFind(const char *name);

#endif