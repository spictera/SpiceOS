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
#define NETWORK_LIBRARY_VERSION 4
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
	/* v3. Caller owns an empty private port, one outstanding call at a time. */
	int  (*RequestWithReply)(NetworkingRequest_t *request, MessagePort_t *reply);
	/* v4. One private reply queue may carry multiple distinct requests.
	 * NET_OK means submitted. Read request->result after GetMsg. */
	int  (*Submit)(NetworkingRequest_t *request, MessagePort_t *reply);
} NetworkLibrary_t;
extern NetworkLibrary_t NetworkLibrary;
#endif
