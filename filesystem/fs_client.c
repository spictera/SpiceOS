#include "../sasos_fs.h"
#include <exec/execbase.h>
#include <proto/exec.h>

int SasosFSCall(Service_t *service, SasosFSRequest_t *request)
{
	if (!service || !service->port || !request || request->message.queued) 
	{
		return SASOS_FS_EINVAL;
	}

	ExecLibrary_t *__capability exec = (ExecLibrary_t *__capability)OpenLibrary("exec.library", 1);

	if (!exec) 
	{
		return SASOS_FS_EIO;
	}

	MessagePort_t *reply_port = CreateMsgPort();

	if (!reply_port) 
	{
		CloseLibrary((Library_t *)exec);
		return SASOS_FS_ENOSPC;
	}

	request->message.next = 0;
	request->message.reply_port = reply_port;
	request->message.payload = request;
	request->message.queued = 0;
	request->result = SASOS_FS_EIO;
	if (!PutMsg(service->port, &request->message) ||
		!WaitPort(reply_port) || GetMsg(reply_port) != &request->message) 
	{
		DeleteMsgPort(reply_port);
		CloseLibrary((Library_t *)exec);
		return SASOS_FS_EIO;
	}

	int result = request->result;

	if (!DeleteMsgPort(reply_port)) 
	{
		CloseLibrary((Library_t *)exec);
		return SASOS_FS_EIO;
	}

	CloseLibrary((Library_t *)exec);
	return result;
}
