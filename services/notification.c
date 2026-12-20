#include "notification.h"
#include "filesystem/spice_fs.h"
#include "workbench/identity.h"
#include <exec/execbase.h>
#include <proto/exec.h>

static int CanAccessRequest(const Message_t *message)
{
	uint64_t offset = __builtin_cheri_offset_get(message);
	uint64_t length = __builtin_cheri_length_get(message);
	uint64_t permissions = __CHERI_CAP_PERMISSION_PERMIT_LOAD__ |
	                       __CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__ |
	                       __CHERI_CAP_PERMISSION_PERMIT_STORE__;
	return __builtin_cheri_tag_get(message) && !__builtin_cheri_sealed_get(message) &&
	       __builtin_cheri_address_get(message) % _Alignof(SpiceFSRequest_t) == 0 &&
	       offset <= length && sizeof(SpiceFSRequest_t) <= length - offset &&
	       (__builtin_cheri_perms_get(message) & permissions) == permissions;
}

static int HandleNotification(const SpiceFSRequest_t *request)
{
	SpiceFSRequest_t forwarded = { .operation = request->operation };
	switch (forwarded.operation)
	{
		case SPICE_FS_CONSENT_NEXT:
			forwarded.buffer = request->buffer;
			forwarded.length = request->length;
			break;
		case SPICE_FS_CONSENT_DECIDE:
			forwarded.offset = request->offset;
			forwarded.cursor = request->cursor;
			forwarded.requested_permissions = request->requested_permissions;
			break;
		default:
			return SPICE_FS_EINVAL;
	}
	Service_t *filesystem = FindService(SPICE_FS_SERVICE_NAME);
	return filesystem ? SpiceFSCall(filesystem, &forwarded) : SPICE_FS_EIO;
}

void NotificationService(void)
{
	MessagePort_t *port = CurrentServicePort();
	for (;;)
	{
		if (!WaitPort(port)) continue;
		Message_t *message = GetMsg(port);
		if (!message) continue;

		/* Consume the kernel-captured credentials on every dequeued message so
		 * the Exec credential slot is freed even when the message is rejected
		 * as malformed; otherwise a sender can leak all 64 slots. */
		uint64_t user = 0, group = 0, app = 0;
		int credentials = GetMessageCredentials(message, &user, &group, &app);
		if (CanAccessRequest(message))
		{
			SpiceFSRequest_t *request = (SpiceFSRequest_t *)message;
			request->result = SPICE_FS_EACCES;
			if (credentials &&
			    user == WORKBENCH_USER_ID && group == WORKBENCH_GROUP_ID &&
			    app == WORKBENCH_APPLICATION_ID)
				request->result = HandleNotification(request);
		}
		ReplyMsg(message);
	}
}
