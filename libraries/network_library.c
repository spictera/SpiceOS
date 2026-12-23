/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "libraries/network_library.h"
#include "services/service.h"
static int Request(NetworkingRequest_t *r)
{
	Service_t *s = FindService(NETWORKING_SERVICE_NAME);
	return s ? NetworkingCall(s->port,r) : NET_ENOTREADY;
}

static int Initialize(void)
{ 
	NetworkingRequest_t r = {
		.operation = NET_OP_STATUS
	}; 
	return Request(&r); 
}

static void Poll(void) { }

static int IsReady(void) 
{ 
	return Initialize()==NET_OK; 
}

static int Config(NetworkIPv4Config_t *out)
{
	if (!out || !__builtin_cheri_tag_get(out) || __builtin_cheri_sealed_get(out)) return NET_EINVAL;
	uint64_t a = __builtin_cheri_address_get(out), b=__builtin_cheri_base_get(out);
	size_t n = __builtin_cheri_length_get(out);

	if (a<b || a-b>n || sizeof(*out)>n-(a-b) || !(__builtin_cheri_perms_get(out)&__CHERI_CAP_PERMISSION_PERMIT_STORE__)) return NET_EINVAL;

	NetworkingRequest_t r = {.operation = NET_OP_STATUS};
	int result = Request(&r);
	if (!result) *out = r.config;
	return result;
}
NetworkLibrary_t NetworkLibrary = {
	.library = {
		.name    = NETWORK_LIBRARY_NAME,
		.version = NETWORK_LIBRARY_VERSION
	},
	.Initialize    = Initialize,
	.Poll          = Poll,
	.IsReady       = IsReady,
	.GetIPv4Config = Config,
	.Request       = Request
};
