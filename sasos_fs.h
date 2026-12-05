#ifndef SASOS_FS_H
#define SASOS_FS_H

#include "services/service.h"

#define SASOS_FS_SERVICE_NAME "filesystem.service"
#define SASOS_FS_FORMAT_NAME "SASOSFS"
#define SASOS_FS_VERSION 3
#define SASOS_FS_LEGACY_VERSION 2
#define SASOS_FS_MAX_PATH 255
#define SASOS_FS_MAX_NAME SASOS_FS_MAX_PATH
/* Legacy source compatibility constants; runtime catalog and I/O grow dynamically. */
#define SASOS_FS_MAX_FILES 64
#define SASOS_FS_MAX_FILE_SIZE (8U * 1024U * 1024U)
#define SASOS_FS_MAX_ACL_ENTRIES 4

#define SASOS_FS_OK 0
#define SASOS_FS_ENOENT -1
#define SASOS_FS_EINVAL -2
#define SASOS_FS_ENOSPC -3
#define SASOS_FS_EIO -4
#define SASOS_FS_ENOTSUP -5
#define SASOS_FS_EEXIST -6
#define SASOS_FS_E2BIG -7
#define SASOS_FS_EACCES -8

#define SASOS_FS_PERM_READ   0x01
#define SASOS_FS_PERM_CREATE 0x02
#define SASOS_FS_PERM_UPDATE 0x04
#define SASOS_FS_PERM_DELETE 0x08
#define SASOS_FS_PERM_ALL (SASOS_FS_PERM_READ | SASOS_FS_PERM_CREATE | \
	SASOS_FS_PERM_UPDATE | SASOS_FS_PERM_DELETE)

typedef enum SasosFSOperation {
	SASOS_FS_READ                = 1,
	SASOS_FS_WRITE               = 2,
	SASOS_FS_DELETE              = 3,
	SASOS_FS_LIST                = 4,
	SASOS_FS_MKDIR               = 5,
	SASOS_FS_RMDIR               = 6,
	SASOS_FS_CREATE              = 7,
	SASOS_FS_UPDATE              = 8,
	SASOS_FS_GET_METADATA        = 9,
	SASOS_FS_SET_METADATA        = 10,
	SASOS_FS_REQUEST_PERMISSIONS = 11,
	SASOS_FS_STAT                = 12,
	SASOS_FS_READ_RANGE          = 13,
	SASOS_FS_WRITE_RANGE         = 14,
	SASOS_FS_LIST_PAGE           = 15,
	SASOS_FS_MOVE_BATCH          = 16,
	SASOS_FS_SPACE               = 17, /* Replies with the live entry count in cursor. */
	SASOS_FS_CHANGE_ACCESS       = 18
} SasosFSOperation_t;

typedef enum {
	SASOS_FS_GRANT_USER,
	SASOS_FS_REVOKE_USER,
	SASOS_FS_PROTECT_GROUP
} SasosFSAccessChange_t;

typedef struct {
	uint64_t capacity, free_bytes;
} SasosFSSpace_t;

typedef struct SasosFSUserPermission {
	uint64_t user_id;
	uint8_t permissions;
	uint8_t reserved[7];
} SasosFSUserPermission_t;

typedef struct SasosFSAppRequest {
	uint64_t app_id;
	uint8_t requested_permissions;
	uint8_t reserved[7];
} SasosFSAppRequest_t;

typedef struct SasosFSApplicationPermission {
	uint64_t app_id;
	uint8_t permissions;
	uint8_t inherit_to_children;
	uint8_t reserved[6];
} SasosFSApplicationPermission_t;

typedef struct SasosFSMetadata {
	uint64_t object_id;
	uint64_t group_id;
	uint64_t owner_id;
	char name[SASOS_FS_MAX_PATH + 1];
	uint8_t allowed_user_count;
	uint8_t pending_app_request_count;
	uint8_t allowed_application_count;
	uint8_t denied_application_count;
	uint8_t group_permissions;
	uint8_t reserved[3];
	SasosFSUserPermission_t allowed_users[SASOS_FS_MAX_ACL_ENTRIES];
	SasosFSAppRequest_t pending_app_requests[SASOS_FS_MAX_ACL_ENTRIES];
	SasosFSApplicationPermission_t
		allowed_applications[SASOS_FS_MAX_ACL_ENTRIES];
	SasosFSApplicationPermission_t
		deny_applications[SASOS_FS_MAX_ACL_ENTRIES];
} SasosFSMetadata_t;

typedef struct SasosFSFileInfo {
	char name[SASOS_FS_MAX_PATH + 1];
	uint64_t size;
	uint8_t is_directory;
} SasosFSFileInfo_t;

typedef struct SasosFSMove {
	char source[SASOS_FS_MAX_PATH+1],destination[SASOS_FS_MAX_PATH+1];
} SasosFSMove_t;

typedef struct SasosFSRequest {
	Message_t message;
	SasosFSOperation_t operation;
	char name[SASOS_FS_MAX_PATH + 1];
	void *buffer;
	uint64_t length;
	uint64_t actual;
	int32_t result;
	uint64_t caller_user_id;
	uint64_t caller_group_id;
	uint64_t caller_application_id;
	uint64_t requested_application_id;
	uint8_t requested_permissions;
	SasosFSMetadata_t metadata;
	uint64_t offset, file_size, cursor;
} SasosFSRequest_t;

void SasosFilesystemService(void);
int SasosFSCall(Service_t *service, SasosFSRequest_t *request);

#endif
