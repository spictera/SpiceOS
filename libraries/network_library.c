/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "libraries/network_library.h"
#include "services/service.h"
#include <exec/internal.h>
static int Request(NetworkingRequest_t *r)
{
	Service_t *s = FindService(NETWORKING_SERVICE_NAME);
	return s ? NetworkingCall(s->port,r) : NET_ENOTREADY;
}

static int DispatchRequest(NetworkingRequest_t *r, MessagePort_t *reply, int async)
{
	if (!IsMessagePort(reply) || __builtin_cheri_sealed_get(reply))
		return NET_EINVAL;
	size_t offset = __builtin_cheri_offset_get(reply);
	size_t length = __builtin_cheri_length_get(reply);
	size_t perms = __CHERI_CAP_PERMISSION_PERMIT_LOAD__ | __CHERI_CAP_PERMISSION_PERMIT_STORE__
		| __CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__ | __CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__;
	if (offset > length || length - offset < sizeof(*reply)
		|| (__builtin_cheri_perms_get(reply) & perms) != perms
		|| !reply->active || reply->capture_sender_credentials
		|| (!async && (reply->message_head || reply->waiter_head)))
		return NET_EINVAL;
	Service_t *s = FindService(NETWORKING_SERVICE_NAME);
	if (!s) return NET_ENOTREADY;
	return async ? NetworkingSubmit(s->port, r, reply) : NetworkingCallWithReply(s->port, r, reply);
}

static int RequestWithReply(NetworkingRequest_t *r, MessagePort_t *reply)
{
	return DispatchRequest(r, reply, 0);
}

static int Submit(NetworkingRequest_t *r, MessagePort_t *reply)
{
	return DispatchRequest(r, reply, 1);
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
	.Request       = Request,
	.RequestWithReply = RequestWithReply,
	.Submit = Submit
};
