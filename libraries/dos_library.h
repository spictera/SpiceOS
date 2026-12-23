/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef DOS_LIBRARY_H
#define DOS_LIBRARY_H

#include "filesystem/spice_fs.h"
#include "services/notification.h"
#include <stdbool.h>

#define DOS_LIBRARY_NAME     "dos.library"
#define DOS_LIBRARY_VERSION  1
#define DOS_LIBRARY_REVISION 0
#define DOS_FLAGS_LIBRARY_VERSION 2
#define DOS_REPLACE_LIBRARY_VERSION 3
#define DOS_MOVE_LIBRARY_VERSION 4
#define DOS_INFO_LIBRARY_VERSION 5
#define DOS_CONSENT_LIBRARY_VERSION 6
#define DOS_FILE_SYNC_LIBRARY_VERSION 7
#define DOS_ACCESS_LIBRARY_VERSION 8

#define DOS_OPEN_READ   0x01u
#define DOS_OPEN_WRITE  0x02u
#define DOS_OPEN_CREATE 0x04u
#define DOS_OPEN_TRUNC  0x08u
#define DOS_OPEN_APPEND 0x10u
#define DOS_OPEN_EXCL   0x20u

#define DOS_OK          0
#define DOS_EINVAL     -1
#define DOS_ENOENT     -2
#define DOS_ENOSPC     -3
#define DOS_EIO        -4
#define DOS_EEXIST     -5
#define DOS_E2BIG      -6
#define DOS_ENOTDIR    -7
#define DOS_EISDIR     -8
#define DOS_ENOTSUP    -9
#define DOS_EACCES    -10
#define DOS_ECONSENT  -11
#define DOS_MODE_READ   1
#define DOS_MODE_WRITE  2
#define DOS_MODE_APPEND 3

#define DOS_MAX_COMMAND_LENGTH 255
#define DOS_MAX_ARGUMENTS      16

typedef struct DOSFile DOSFile_t;
typedef struct DOSDirectory DOSDirectory_t;
typedef int (*DOSCommandEntry_t)(int argc, const char *const argv[]);

typedef struct DOSLibrary {
	Library_t library;
	DOSFile_t      *(*OpenFile)       (const char *path, uint32_t mode);
	int64_t         (*ReadFile)       (DOSFile_t *file, void *buffer, uint64_t length);
	int64_t         (*WriteFile)      (DOSFile_t *file, const void *buffer, uint64_t length);
	int64_t         (*SeekFile)       (DOSFile_t *file, int64_t offset, int origin);
	int             (*CloseFile)      (DOSFile_t *file);
	int             (*DeleteFile)     (const char *path);
	int             (*CreateDir)      (const char *path);
	int             (*DeleteDir)      (const char *path);
	int             (*ChangeDir)      (const char *path);
	int             (*GetCurrentDir)  (char *buffer, size_t capacity);
	DOSDirectory_t *(*OpenDir)        (const char *path);
	int             (*ReadDir)        (DOSDirectory_t *directory, SpiceFSFileInfo_t *entry);
	int             (*CloseDir)       (DOSDirectory_t *directory);
	int             (*RegisterCommand)(const char *name, DOSCommandEntry_t entry);
	int             (*RunCommand)     (const char *command_line);
	DOSFile_t      *(*OpenFileFlags)  (const char *path, uint32_t flags, int *error);
	int             (*FileSize)       (DOSFile_t *file, uint64_t *size);
	int             (*ReplaceFile)    (const char *path,const void *buffer,uint64_t length);
	int		(*MovePaths)      (const SpiceFSMove_t *moves,size_t count);
	int		(*Inspect)        (const char *path, SpiceFSMetadata_t *metadata, uint64_t *size, bool *directory);
	int		(*GetSpace)       (SpiceFSSpace_t *space);
	int		(*ChangeAccess)   (const char *path, SpiceFSAccessChange_t change, uint64_t user, uint8_t permissions);
	int             (*NextConsent)    (NotificationPrompt *prompt);
	int             (*DecideConsent)  (uint64_t id, NotificationDecision decision, bool inherit);
	int             (*CheckExecute)   (const char *path);
	int             (*ResizeFile)     (DOSFile_t *file, uint64_t size);
	int             (*SyncFile)       (DOSFile_t *file);
	int             (*CheckAccess)    (const char *path, uint8_t permissions);
} DOSLibrary_t;

_Static_assert(offsetof(DOSLibrary_t, library) == 0, "library header must be the first member");

extern DOSLibrary_t DOSLibrary;

#endif
