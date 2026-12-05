#include "service_internal.h"

Service_t *FindService(const char *name)
{
	return ServiceRegistryFind(name);
}