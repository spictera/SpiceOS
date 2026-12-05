#ifndef SASOS_SERVICES_FILESYSTEM_SERVICE_H
#define SASOS_SERVICES_FILESYSTEM_SERVICE_H

#include "service.h"

/* Write/metadata call chains exceed 8 KiB before interrupt/scheduler frames. */
#define SASOS_FILESYSTEM_STACK_SIZE 32768

int StartFilesystemService(Service_t *service, uint8_t *stack,
	int stack_size, int8_t priority);

#endif