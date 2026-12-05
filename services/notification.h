#ifndef SPICEOS_NOTIFICATION_H
#define SPICEOS_NOTIFICATION_H

#include <stdint.h>

#define NOTIFICATION_SERVICE_NAME "notification.service"
#define NOTIFICATION_SERVICE_ID UINT64_C(0x4e4f54494659)
#define NOTIFICATION_MANAGED_BIT (UINT64_C(1) << 63)

typedef enum {
	NOTIFICATION_ALLOW_ONCE = 1,
	NOTIFICATION_ALLOW_ALWAYS,
	NOTIFICATION_REVOKE_ONCE,
	NOTIFICATION_REVOKE_ALWAYS
} NotificationDecision;

typedef struct {
	uint64_t id;
	uint64_t application_id;
	uint8_t permission;
	uint8_t is_directory;
	char path[256];
} NotificationPrompt;

void NotificationService(void);

#endif
