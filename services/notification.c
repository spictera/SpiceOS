#include "notification.h"
#include "filesystem/spice_fs.h"
#include "workbench/identity.h"
#include <exec/execbase.h>
#include <proto/exec.h>

void NotificationService(void)
{
	MessagePort_t *port = CurrentServicePort();
	for (;;)
	{
		if (!WaitPort(port)) continue;
		Message_t *message = GetMsg(port);
		if (!message) continue;

		SpiceFSRequest_t *request = (SpiceFSRequest_t *)message;
		uint64_t user, group, app;
		request->result = SPICE_FS_EACCES;
		if (GetMessageCredentials(message, &user, &group, &app) &&
			user == WORKBENCH_USER_ID && app == WORKBENCH_APPLICATION_ID &&
			(request->operation == SPICE_FS_CONSENT_NEXT ||
			 request->operation == SPICE_FS_CONSENT_DECIDE))
		{
			SpiceFSRequest_t forwarded = {
				.operation             = request->operation,
				.buffer                = request->buffer,
				.length                = request->length,
				.offset                = request->offset,
				.cursor                = request->cursor,
				.requested_permissions = request->requested_permissions,
			};
			request->result = SpiceFSCall(FindService(SPICE_FS_SERVICE_NAME), &forwarded);
		}
		ReplyMsg(message);
	}
}
