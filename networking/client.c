#include "service.h"
#include <exec/execbase.h>
#include <proto/exec.h>
int NetworkingSubmit(MessagePort_t *port, NetworkingRequest_t *r, MessagePort_t *reply)
{
	if (!port || !r || !__builtin_cheri_tag_get(r) || __builtin_cheri_sealed_get(r)) return NET_EINVAL;
	uint64_t a=__builtin_cheri_address_get(r), b=__builtin_cheri_base_get(r);
	size_t size=__builtin_cheri_length_get(r);
	size_t perms=__CHERI_CAP_PERMISSION_PERMIT_LOAD__ | 
		__CHERI_CAP_PERMISSION_PERMIT_STORE__ |
		__CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__ | 
		__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__;
	if (a<b || a-b>size || sizeof(*r)>size-(a-b) || (__builtin_cheri_perms_get(r)&perms)!=perms || r->message.queued)
		return NET_EINVAL;

	if (!reply || reply == port) return NET_EINVAL;

	r->message.next=NULL; r->message.reply_port=reply; r->message.payload=r;
	r->version=NETWORKING_PROTOCOL_VERSION; r->result=NET_EIO;

	return PutMsg(port, &r->message) ? NET_OK : NET_EIO;
}

static int Call(MessagePort_t *port, NetworkingRequest_t *r, MessagePort_t *reply)
{
	int temporary = !reply;
	if (temporary) reply = CreateMsgPort();
	if (!reply) return NET_ENOSPC;
	int status = NetworkingSubmit(port, r, reply);
	if (status != NET_OK) {
		if (temporary) DeleteMsgPort(reply);
		return status;
	}

	/* A successful PutMsg transfers the request until a matching reply. Never
	 * abandon an in-flight stack request on a client-side timeout. */
	Message_t *message;
	do 
	{ 
		WaitPort(reply); 
		message=GetMsg(reply); 
	} while (message!=&r->message);

	int result=r->result;
	if (temporary) DeleteMsgPort(reply);

	return result;
}

int NetworkingCall(MessagePort_t *port, NetworkingRequest_t *r)
{
	return Call(port, r, NULL);
}

int NetworkingCallWithReply(MessagePort_t *port, NetworkingRequest_t *r, MessagePort_t *reply)
{
	if (!reply || reply == port) return NET_EINVAL;
	return Call(port, r, reply);
}
