/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef NETWORK_LIBRARY_H
#define NETWORK_LIBRARY_H
#include <exec/types.h>
#include "networking/service.h"
#define NETWORK_LIBRARY_NAME "network.library"
#define NETWORK_LIBRARY_VERSION 2
#define NETWORK_LIBRARY_REVISION 0

typedef struct NetworkLibrary {
	Library_t library;
	/* Legacy offsets retained. Initialize/IsReady query the service. Poll is
	 * retained as a no-op: only the service owns polling and stack state. */
	int  (*Initialize)   (void);
	void (*Poll)         (void);
	int  (*IsReady)      (void);
	int  (*GetIPv4Config)(NetworkIPv4Config_t *config);
	int  (*Request)      (NetworkingRequest_t *request);
} NetworkLibrary_t;
extern NetworkLibrary_t NetworkLibrary;
#endif
