/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef SPICE_FS_H
#define SPICE_FS_H

#include "services/service.h"

#define SPICE_FS_SERVICE_NAME "filesystem.service"
#define SPICE_FS_FORMAT_NAME "SpiceFS"
#define SPICE_FS_VERSION 3
#define SPICE_FS_LEGACY_VERSION 2
#define SPICE_FS_MAX_PATH 255
#define SPICE_FS_MAX_NAME SPICE_FS_MAX_PATH
/* Legacy source compatibility constants; runtime catalog and I/O grow dynamically. */
#define SPICE_FS_MAX_FILES 64
#define SPICE_FS_MAX_FILE_SIZE (8U * 1024U * 1024U)
#define SPICE_FS_MAX_ACL_ENTRIES 4

#define SPICE_FS_OK 0
#define SPICE_FS_ENOENT -1
#define SPICE_FS_EINVAL -2
#define SPICE_FS_ENOSPC -3
#define SPICE_FS_EIO -4
#define SPICE_FS_ENOTSUP -5
#define SPICE_FS_EEXIST -6
#define SPICE_FS_E2BIG -7
#define SPICE_FS_EACCES -8
#define SPICE_FS_ECONSENT -9
#define SPICE_FS_ENOTDIR -10

#define SPICE_FS_PERM_READ   0x01
#define SPICE_FS_PERM_CREATE 0x02
#define SPICE_FS_PERM_UPDATE 0x04
#define SPICE_FS_PERM_DELETE 0x08
#define SPICE_FS_PERM_EXECUTE 0x10
#define SPICE_FS_PERM_ALL (SPICE_FS_PERM_READ | SPICE_FS_PERM_CREATE | \
	SPICE_FS_PERM_UPDATE | SPICE_FS_PERM_DELETE)

typedef enum SpiceFSOperation {
	SPICE_FS_READ                = 1,
	SPICE_FS_WRITE               = 2,
	SPICE_FS_DELETE              = 3,
	SPICE_FS_LIST                = 4,
	SPICE_FS_MKDIR               = 5,
	SPICE_FS_RMDIR               = 6,
	SPICE_FS_CREATE              = 7,
	SPICE_FS_UPDATE              = 8,
	SPICE_FS_GET_METADATA        = 9,
	SPICE_FS_SET_METADATA        = 10,
	SPICE_FS_REQUEST_PERMISSIONS = 11,
	SPICE_FS_STAT                = 12,
	SPICE_FS_READ_RANGE          = 13,
	SPICE_FS_WRITE_RANGE         = 14,
	SPICE_FS_LIST_PAGE           = 15,
	SPICE_FS_MOVE_BATCH          = 16,
	SPICE_FS_SPACE               = 17, /* Replies with the live entry count in cursor. */
	SPICE_FS_CHANGE_ACCESS       = 18,
	SPICE_FS_CONSENT_NEXT        = 19,
	SPICE_FS_CONSENT_DECIDE      = 20,
	SPICE_FS_CHECK_EXECUTE       = 21,
	SPICE_FS_RESIZE              = 22,
	SPICE_FS_SYNC_FILE           = 23,
	SPICE_FS_CHECK_ACCESS        = 24
} SpiceFSOperation_t;

typedef enum {
	SPICE_FS_GRANT_USER,
	SPICE_FS_REVOKE_USER,
	SPICE_FS_PROTECT_GROUP
} SpiceFSAccessChange_t;

typedef struct {
	uint64_t capacity, free_bytes;
} SpiceFSSpace_t;

typedef struct SpiceFSUserPermission {
	uint64_t user_id;
	uint8_t permissions;
	uint8_t reserved[7];
} SpiceFSUserPermission_t;

typedef struct SpiceFSAppRequest {
	uint64_t app_id;
	uint8_t requested_permissions;
	uint8_t reserved[7];
} SpiceFSAppRequest_t;

typedef struct SpiceFSApplicationPermission {
	uint64_t app_id;
	uint8_t permissions;
	uint8_t inherit_to_children;
	uint8_t execute; /* Stored separately to preserve the legacy rwcd mask. */
	uint8_t reserved[5];
} SpiceFSApplicationPermission_t;

typedef struct SpiceFSMetadata {
	uint64_t object_id;
	uint64_t group_id;
	uint64_t owner_id;
	char name[SPICE_FS_MAX_PATH + 1];
	uint8_t allowed_user_count;
	uint8_t pending_app_request_count;
	uint8_t allowed_application_count;
	uint8_t denied_application_count;
	uint8_t group_permissions;
	uint8_t reserved[3];
	SpiceFSUserPermission_t allowed_users[SPICE_FS_MAX_ACL_ENTRIES];
	SpiceFSAppRequest_t pending_app_requests[SPICE_FS_MAX_ACL_ENTRIES];
	SpiceFSApplicationPermission_t
		allowed_applications[SPICE_FS_MAX_ACL_ENTRIES];
	SpiceFSApplicationPermission_t
		deny_applications[SPICE_FS_MAX_ACL_ENTRIES];
} SpiceFSMetadata_t;

typedef struct SpiceFSFileInfo {
	char name[SPICE_FS_MAX_PATH + 1];
	uint64_t size;
	uint8_t is_directory;
} SpiceFSFileInfo_t;

typedef struct SpiceFSMove {
	char source[SPICE_FS_MAX_PATH+1],destination[SPICE_FS_MAX_PATH+1];
} SpiceFSMove_t;

typedef struct SpiceFSRequest {
	Message_t message;
	SpiceFSOperation_t operation;
	char name[SPICE_FS_MAX_PATH + 1];
	void *buffer;
	uint64_t length;
	uint64_t actual;
	int32_t result;
	/* Caller identity is never carried in the request; SpiceFS reads it from
	 * Exec's kernel-captured message credentials (GetMessageCredentials). */
	uint64_t requested_application_id;
	uint8_t requested_permissions;
	SpiceFSMetadata_t metadata;
	uint64_t offset, file_size, cursor;
} SpiceFSRequest_t;

void SpiceOSFilesystemService(void);
int SpiceFSCall(Service_t *service, SpiceFSRequest_t *request);

#endif
