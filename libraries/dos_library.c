/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "libraries/dos_library.h"
#include "kernel_services.h"
#include "services/service.h"
#include <stddef.h>
#include <string.h>
#include <proto/exec.h>
#include <exec/execbase.h>
#include <exec/wait_word.h>
#include <devices/narrator.h> 

#define DOS_COMMAND_COUNT 16

typedef struct DOSFile {
	uint32_t active;
	uint32_t is_speak;
	uint32_t mode;
	uint64_t position;
	uint64_t size;
	char path[SPICE_FS_MAX_PATH + 1];
} DOSFile_t_impl;

typedef struct DOSDirectory {
	uint32_t active;
	uint32_t index;
	uint32_t count;
	SpiceFSFileInfo_t entries[16];
	uint64_t cursor;
	char path[SPICE_FS_MAX_PATH+1];
} DOSDirectory_t_impl;

typedef struct DOSCommand {
	char name[32];
	DOSCommandEntry_t entry;
} DOSCommand_t;

static DOSFile_t_impl **file_handles;
static size_t file_handle_count;
static DOSDirectory_t_impl **directory_handles;
static size_t directory_handle_count;

static void CopyString(char *destination,const char *source,size_t length);
static void ForgetDirectories(void) {} /* No cross-user directory snapshot cache. */
static size_t FileSlot(void)
{
	for(size_t i = 0;i < file_handle_count;i++)
		if(!file_handles[i])
		{
			file_handles[i] = AllocVec(sizeof(**file_handles),MEMF_CLEAR);
			return file_handles[i] ? i : SIZE_MAX;
		}

	size_t n = file_handle_count ? file_handle_count * 2 : 8;

	if(n < file_handle_count||n > SIZE_MAX / sizeof(*file_handles)) return SIZE_MAX;

	DOSFile_t_impl **table=AllocVec(n*sizeof(*table),MEMF_CLEAR);

	if(!table)return SIZE_MAX;

	for(size_t i = 0;i < file_handle_count;i++) table[i] = file_handles[i];

	if(file_handles) FreeVec(file_handles);

	file_handles = table;
	size_t i = file_handle_count;
	file_handle_count = n;
	file_handles[i] = AllocVec(sizeof(**file_handles),MEMF_CLEAR);

	return file_handles[i] ? i : SIZE_MAX;
}

static int IsSpeakDevicePath(const char *path)
{
	if (!path) return 0;
	/* Match "SPEAK:" or "speak:" (with optional trailing slash) */
	char c0 = path[0], c1 = path[1], c2 = path[2], c3 = path[3], c4 = path[4];
	if ((c0 == 'S' || c0 == 's') && (c1 == 'P' || c1 == 'p') &&
	    (c2 == 'E' || c2 == 'e') && (c3 == 'A' || c3 == 'a') &&
	    (c4 == 'K' || c4 == 'k') && path[5] == ':' &&
	    (path[6] == '\0' || (path[6] == '/' && path[7] == '\0'))) 
	{
		return 1;
	}
	return 0;
}

static size_t DirectorySlot(void)
{
	for(size_t i = 0;i < directory_handle_count;i++)
		if(!directory_handles[i])
		{
			directory_handles[i] = AllocVec(sizeof(**directory_handles),MEMF_CLEAR);
			return directory_handles[i] ? i : SIZE_MAX;
		}

	size_t n = directory_handle_count ? directory_handle_count * 2 : 4;

	if(n < directory_handle_count||n > SIZE_MAX / sizeof(*directory_handles))return SIZE_MAX;

	DOSDirectory_t_impl **table = AllocVec(n*sizeof(*table),MEMF_CLEAR);

	if(!table)return SIZE_MAX;

	for(size_t i = 0;i < directory_handle_count;i++) table[i] = directory_handles[i];

	if(directory_handles) FreeVec(directory_handles);

	directory_handles = table;
	size_t i = directory_handle_count;
	directory_handle_count = n;
	directory_handles[i] = AllocVec(sizeof(**directory_handles),MEMF_CLEAR);
	return directory_handles[i] ? i : SIZE_MAX;
}

static DOSCommand_t commands[DOS_COMMAND_COUNT];
static uint32_t command_count;
static volatile uint32_t dos_lock;

static DOSFile_t *DOSOpenFile(const char *path, uint32_t mode);
static int64_t DOSReadFile(DOSFile_t *file, void *buffer, uint64_t length);
static int64_t DOSWriteFile(DOSFile_t *file, const void *buffer, uint64_t length);
static int64_t DOSSeekFile(DOSFile_t *file, int64_t offset, int origin);
static int DOSCloseFile(DOSFile_t *file);
static int DOSDeleteFile(const char *path);
static int DOSCreateDir(const char *path);
static int DOSDeleteDir(const char *path);
static int DOSChangeDir(const char *path);
static int DOSGetCurrentDir(char *buffer, size_t capacity);
static DOSDirectory_t *DOSOpenDir(const char *path);
static int DOSReadDir(DOSDirectory_t *directory, SpiceFSFileInfo_t *entry);
static int DOSCloseDir(DOSDirectory_t *directory);
static int DOSRegisterCommand(const char *name, DOSCommandEntry_t entry);
static int DOSRunCommand(const char *command_line);

static DOSFile_t *DOSOpenFileFlags(const char *,uint32_t,int *);
static int DOSFileSize(DOSFile_t *,uint64_t *);
static int DOSReplaceFile(const char *,const void *,uint64_t);
static int DOSMovePaths(const SpiceFSMove_t *,size_t);

static int DOSInspect(const char *, SpiceFSMetadata_t *, uint64_t *, bool *);
static int DOSGetSpace(SpiceFSSpace_t *);
static int DOSChangeAccess(const char *, SpiceFSAccessChange_t, uint64_t, uint8_t);

static int DOSNextConsent(NotificationPrompt *prompt);
static int DOSDecideConsent(uint64_t id, NotificationDecision decision, bool inherit);
static int DOSCheckExecute(const char *path);
static int DOSResizeFile(DOSFile_t *file,uint64_t size);
static int DOSSyncFile(DOSFile_t *file);
static int DOSCheckAccess(const char *path,uint8_t permissions);

DOSLibrary_t DOSLibrary = {
	.library = {
		.name       = DOS_LIBRARY_NAME,
		.version    = DOS_ACCESS_LIBRARY_VERSION,
		.revision   = DOS_LIBRARY_REVISION,
		.open_count = 0
	},
	.OpenFile        = DOSOpenFile,
	.ReadFile        = DOSReadFile,
	.WriteFile       = DOSWriteFile,
	.SeekFile        = DOSSeekFile,
	.CloseFile       = DOSCloseFile,
	.DeleteFile      = DOSDeleteFile,
	.CreateDir       = DOSCreateDir,
	.DeleteDir       = DOSDeleteDir,
	.ChangeDir       = DOSChangeDir,
	.GetCurrentDir   = DOSGetCurrentDir,
	.OpenDir         = DOSOpenDir,
	.ReadDir         = DOSReadDir,
	.CloseDir        = DOSCloseDir,
	.RegisterCommand = DOSRegisterCommand,
	.RunCommand      = DOSRunCommand,
	.OpenFileFlags   = DOSOpenFileFlags,
	.FileSize        = DOSFileSize,
	.ReplaceFile     = DOSReplaceFile,
	.MovePaths       = DOSMovePaths,
	.Inspect         = DOSInspect,
	.GetSpace        = DOSGetSpace,
	.ChangeAccess    = DOSChangeAccess,
	.NextConsent     = DOSNextConsent,
	.DecideConsent   = DOSDecideConsent,
	.CheckExecute    = DOSCheckExecute,
	.ResizeFile      = DOSResizeFile,
	.SyncFile        = DOSSyncFile,
	.CheckAccess     = DOSCheckAccess
};

/* DOS operations retain this mutex across filesystem IPC. A contending
 * task must sleep: spinning at a higher priority can prevent the owner from
 * resuming on the same hart. WaitWord checks/enqueues atomically with WakeWord. */
static void LockDOS(void)
{
	while(__atomic_exchange_n(&dos_lock,1,__ATOMIC_ACQUIRE))
		ExecWaitWord(&dos_lock,1);
}

static void UnlockDOS(void)
{
	__atomic_store_n(&dos_lock,0,__ATOMIC_RELEASE);
	ExecWakeWord(&dos_lock,1);
}

#ifdef EXEC_DOS_LOCK_SELF_TEST
void DOSLockTestAcquire(void) { LockDOS(); }
void DOSLockTestRelease(void) { UnlockDOS(); }
#endif

static int NamesMatch(const char *left, const char *right)
{
	if (!left || !right) 
	{
		return 0;
	}
	while (*left && *left == *right) 
	{
		left++;
		right++;
	}
	return *left == *right;
}

static size_t StringLength(const char *text, size_t maximum)
{
	size_t length = 0;
	if (!text) 
	{
		return maximum + 1;
	}
	while (length <= maximum && text[length]) 
	{
		length++;
	}
	return length;
}

static int BufferHasCapacity(const void *buffer, uint64_t length)
{
	if (!buffer || !__builtin_cheri_tag_get(buffer)) 
	{
		return 0;
	}
	uint64_t base = __builtin_cheri_base_get(buffer);
	uint64_t address = __builtin_cheri_address_get(buffer);
	uint64_t bound = __builtin_cheri_length_get(buffer);
	return address >= base && address - base <= bound && length <= bound - (address - base);
}

static void CopyString(char *destination, const char *source, size_t length)
{
	for (size_t i = 0; i < length; i++) 
	{
		destination[i] = source[i];
	}
}

static int ResolvePath(const char *path, char *resolved)
{
	size_t input_length = StringLength(path, 255);
	if (input_length == 0 || input_length > 255) 
	{
		return DOS_EINVAL;
	}
	Task_t *task = ExecCurrentTask();
	if (!task) 
	{
		return DOS_EIO;
	}

	size_t output_length = 0;
	if (path[0] != '/') 
	{
		output_length = StringLength(task->tc_CurrentDirectory,
			SPICE_FS_MAX_PATH);
		if (output_length > SPICE_FS_MAX_PATH)
		{
			return DOS_EIO;
		}
		CopyString(resolved, task->tc_CurrentDirectory, output_length + 1);
	}

	size_t position = path[0] == '/' ? 1 : 0;
	while (position <= input_length) 
	{
		size_t start = position;
		while (position < input_length && path[position] != '/') 
		{
			position++;
		}
		size_t component_length = position - start;
		while (position < input_length && path[position] == '/') 
		{
			position++;
		}
		if (component_length == 0) 
		{
			if (position >= input_length) 
			{
				break;
			}
			continue;
		}
		if (component_length == 1 && path[start] == '.') 
		{
			continue;
		}
		if (component_length == 2 && path[start] == '.' && path[start + 1] == '.') 
		{
			if (output_length) 
			{
				while (output_length && resolved[output_length - 1] != '/') 
				{
					output_length--;
				}
				if (output_length) 
				{
					output_length--;
				}
				resolved[output_length] = '\0';
			}
			continue;
		}
		if (component_length > SPICE_FS_MAX_NAME)
		{
			return DOS_EINVAL;
		}
		size_t needed = component_length + (output_length ? 1 : 0);
		if (output_length + needed > SPICE_FS_MAX_PATH)
		{
			return DOS_E2BIG;
		}
		if (output_length) 
		{
			resolved[output_length++] = '/';
		}
		CopyString(resolved + output_length, path + start, component_length);
		output_length += component_length;
		resolved[output_length] = '\0';
	}
	resolved[output_length] = '\0';
	return DOS_OK;
}

static int MapFilesystemResult(int result)
{
	switch (result) 
	{
		case SPICE_FS_OK:      return DOS_OK;
		case SPICE_FS_ENOENT:  return DOS_ENOENT;
		case SPICE_FS_ENOSPC:  return DOS_ENOSPC;
		case SPICE_FS_EEXIST:  return DOS_EEXIST;
		case SPICE_FS_E2BIG:   return DOS_E2BIG;
		case SPICE_FS_EINVAL:  return DOS_EINVAL;
		case SPICE_FS_ENOTSUP: return DOS_ENOTSUP;
		case SPICE_FS_EACCES:  return DOS_EACCES;
		case SPICE_FS_ECONSENT:return DOS_ECONSENT;
		case SPICE_FS_ENOTDIR: return DOS_ENOTDIR;
		default:               return DOS_EIO;
	}
}

static int FilesystemRequest(SpiceFSRequest_t *request)
{
	Service_t *service = FindService(SPICE_FS_SERVICE_NAME);
	if (!service) 
	{
		return DOS_EIO;
	}
	return MapFilesystemResult(SpiceFSCall(service, request));
}

static int MakeFSRequest(SpiceFSRequest_t *request, SpiceFSOperation_t operation, const char *path)
{
	request->message.next       = 0;
	request->message.reply_port = 0;
	request->message.payload    = request;
	request->message.queued     = 0;
	request->operation          = operation;
	size_t length = StringLength(path, SPICE_FS_MAX_PATH);
	if (length > SPICE_FS_MAX_PATH)
	{
		return DOS_E2BIG;
	}
	CopyString(request->name, path, length + 1);
	request->buffer = 0;
	request->length = 0;
	request->actual = 0;
	request->result = SPICE_FS_EIO;
	return DOS_OK;
}

static int ReadWholeFile(const char *path, uint64_t *size)
{
	SpiceFSRequest_t request = { 0 };
	int result = MakeFSRequest(&request, SPICE_FS_STAT, path);
	if (result != DOS_OK) 
	{
		return result;
	}
	request.buffer = NULL;
	request.length = 0;
	result = FilesystemRequest(&request);
	if (result == DOS_OK) 
	{
		*size = request.actual;
	}
	return result;
}

static int WriteWholeFile(const char *path, uint64_t size)
{
	SpiceFSRequest_t request = { 0 };
	int result = MakeFSRequest(&request, SPICE_FS_WRITE, path);
	if (result != DOS_OK) 
	{
		return result;
	}
	request.buffer = NULL;
	request.length = size;
	return FilesystemRequest(&request);
}

static int IsValidFileHandle(const DOSFile_t *file, size_t *index)
{
	if (!file || !__builtin_cheri_tag_get(file)) 
	{
		return 0;
	}
	uint64_t address = __builtin_cheri_address_get(file);
	for (size_t i = 0; i < file_handle_count; i++) 
	{
		if (file_handles[i] && address == __builtin_cheri_address_get(file_handles[i]) && file_handles[i]->active) 
		{
			*index = i;
			return 1;
		}
	}
	return 0;
}

static int IsValidDirectoryHandle(const DOSDirectory_t *directory, size_t *index)
{
	if (!directory || !__builtin_cheri_tag_get(directory)) 
	{
		return 0;
	}
	uint64_t address = __builtin_cheri_address_get(directory);
	for (size_t i = 0; i < directory_handle_count; i++) 
	{
		if (directory_handles[i] && address == __builtin_cheri_address_get(directory_handles[i]) && directory_handles[i]->active) 
		{
			*index = i;
			return 1;
		}
	}
	return 0;
}

static DOSFile_t *DOSOpenFile(const char *path, uint32_t mode)
{
	uint32_t flags;
	if(mode == DOS_MODE_READ) flags = DOS_OPEN_READ;
	else if(mode == DOS_MODE_WRITE) flags = DOS_OPEN_WRITE|DOS_OPEN_CREATE|DOS_OPEN_TRUNC;
	else if(mode == DOS_MODE_APPEND) flags = DOS_OPEN_READ|DOS_OPEN_WRITE|DOS_OPEN_CREATE|DOS_OPEN_APPEND;
	else return NULL;
	return DOSOpenFileFlags(path,flags,NULL);
}

static DOSFile_t *DOSOpenFileFlags(const char *path,uint32_t flags,int *error)
{
	int result = DOS_EINVAL;
	DOSFile_t *file = NULL;
	const uint32_t supported = DOS_OPEN_READ|DOS_OPEN_WRITE|DOS_OPEN_CREATE|DOS_OPEN_TRUNC|DOS_OPEN_APPEND|DOS_OPEN_EXCL;

	if((flags&~supported)||
		!(flags&(DOS_OPEN_READ|DOS_OPEN_WRITE))||
		((flags&(DOS_OPEN_TRUNC|DOS_OPEN_APPEND)) && !(flags&DOS_OPEN_WRITE))||
		((flags&DOS_OPEN_EXCL) && !(flags&DOS_OPEN_CREATE)))
		goto done;

	if (IsSpeakDevicePath(path)) 
	{
		if (!(flags & DOS_OPEN_WRITE)) 
		{
			result = DOS_EINVAL;
			goto done;
		}
		LockDOS();
		size_t slot = FileSlot();
		if (slot == SIZE_MAX) 
		{
			result = DOS_ENOSPC;
			UnlockDOS();
			goto done;
		}
		file_handles[slot]->active   = 1;
		file_handles[slot]->is_speak = 1;
		file_handles[slot]->mode     = flags;
		CopyString(file_handles[slot]->path, "SPEAK:", 7);
		file = (DOSFile_t *)file_handles[slot];
		result = DOS_OK;
		UnlockDOS();
		goto done;
	}

	char resolved[SPICE_FS_MAX_PATH+1]={0};
	result = ResolvePath(path,resolved);

	if(result != DOS_OK||!resolved[0])
	{
		if(!result) result = DOS_EINVAL;
		goto done;
	}

	LockDOS();

	size_t slot=FileSlot();
	if(slot==SIZE_MAX)
	{
		result = DOS_ENOSPC;
		goto unlock;
	}

	uint64_t size = 0;
	result = ReadWholeFile(resolved,&size);

	if(result == DOS_OK && (flags&DOS_OPEN_EXCL))
	{
		result = DOS_EEXIST;
		goto unlock;
	}

	if(result != DOS_OK && !(result == DOS_ENOENT && (flags&DOS_OPEN_CREATE)))
		goto unlock;
	if(result == DOS_ENOENT||(flags&DOS_OPEN_TRUNC))
	{
		size = 0;
		result = WriteWholeFile(resolved,0);
		if(result != DOS_OK) goto unlock;
	}

	file_handles[slot]->active   = 1;
	file_handles[slot]->mode     = flags;
	file_handles[slot]->size     = size;
	file_handles[slot]->position = (flags&DOS_OPEN_APPEND) ? size : 0;

	CopyString(file_handles[slot]->path,resolved,sizeof(resolved));

	file = (DOSFile_t *)file_handles[slot];
	ForgetDirectories();
	result = DOS_OK;
unlock:
	if(!file && slot != SIZE_MAX && file_handles[slot])
	{
		FreeVec(file_handles[slot]);
		file_handles[slot] = NULL;
	}
	UnlockDOS();
done:
	if(error) *error = result;
	return file;
}

static int DOSFileSize(DOSFile_t *file,uint64_t *size)
{
	if(!BufferHasCapacity(size,sizeof(*size))) return DOS_EINVAL;

	LockDOS();
	size_t index;
	int result = DOS_EINVAL;

	if(IsValidFileHandle(file,&index)) result = ReadWholeFile(file_handles[index]->path,size);

	UnlockDOS();
	return result;
}

static int DOSResizeFile(DOSFile_t *file,uint64_t size)
{
	LockDOS();
	size_t index;
	int result = DOS_EINVAL;
	if(IsValidFileHandle(file,&index))
	{
		DOSFile_t_impl *handle = file_handles[index];
		if(handle->is_speak) result = DOS_ENOTSUP;
		else if(handle->mode & DOS_OPEN_WRITE)
		{
			SpiceFSRequest_t request = {0};
			result = MakeFSRequest(&request,SPICE_FS_RESIZE,handle->path);
			request.length = size;
			if(!result) result = FilesystemRequest(&request);
			if(!result) handle->size = request.file_size;
		}
	}
	UnlockDOS();
	return result;
}

static int DOSSyncFile(DOSFile_t *file)
{
	LockDOS();
	size_t index;
	int result = DOS_EINVAL;
	if(IsValidFileHandle(file,&index))
	{
		DOSFile_t_impl *handle = file_handles[index];
		if(handle->is_speak) result = DOS_ENOTSUP;
		else
		{
			SpiceFSRequest_t request = {0};
			result = MakeFSRequest(&request,SPICE_FS_SYNC_FILE,handle->path);
			request.requested_permissions = handle->mode & DOS_OPEN_WRITE ? SPICE_FS_PERM_UPDATE : SPICE_FS_PERM_READ;
			if(!result) result = FilesystemRequest(&request);
		}
	}
	UnlockDOS();
	return result;
}

static int64_t DOSReadFile(DOSFile_t *file,void *buffer,uint64_t length)
{
	if(length && (!BufferHasCapacity(buffer,length)||!(__builtin_cheri_perms_get(buffer)&__CHERI_CAP_PERMISSION_PERMIT_STORE__)))return DOS_EINVAL;

	LockDOS();
	size_t index;

	if(!IsValidFileHandle(file,&index)||!(file_handles[index]->mode&DOS_OPEN_READ))
	{
		UnlockDOS();
		return DOS_EINVAL;
	}

	DOSFile_t_impl *handle = file_handles[index];
	SpiceFSRequest_t request = {0};
	int result = MakeFSRequest(&request,SPICE_FS_READ_RANGE,handle->path);

	if(result == DOS_OK)
	{
		request.offset = handle->position;
		request.buffer = buffer;
		request.length = length;
		result = FilesystemRequest(&request);
	}
	if(result == DOS_OK)
	{
		handle->position += request.actual;
		handle->size      = request.file_size;
	}
	UnlockDOS();

	return result == DOS_OK ? (int64_t)request.actual : result;
}

static int64_t DOSWriteFile(DOSFile_t *file,const void *buffer,uint64_t length)
{
	if(length && (!BufferHasCapacity(buffer,length)||!(__builtin_cheri_perms_get(buffer)&__CHERI_CAP_PERMISSION_PERMIT_LOAD__)))return DOS_EINVAL;

	LockDOS();
	size_t index;

	if(!IsValidFileHandle(file,&index)||!(file_handles[index]->mode&DOS_OPEN_WRITE))
	{
		UnlockDOS();
		return DOS_EINVAL;
	}

	if (file_handles[index]->is_speak) 
	{
		UnlockDOS();
		if (length == 0)
			return 0;
		MessagePort_t *reply = CreateMsgPort();
		if (!reply)
			return DOS_ENOSPC;
		IORequest_t *req = CreateIORequest(reply);
		if (!req) 
		{
			DeleteMsgPort(reply);
			return DOS_ENOSPC;
		}
		if (OpenDevice(NARRATOR_DEVICE_NAME, 0, req, 0) != DEVICE_OK) 
		{
			DeleteIORequest(req);
			DeleteMsgPort(reply);
			return DOS_ENOENT;
		}
		req->command = NARRATOR_CMD_WRITE;
		req->data    = (void *)buffer;
		req->length  = length;
		int err = DoIO(req);
		int64_t written = (err == 0) ? (int64_t)req->actual : DOS_EIO;
		CloseDevice(req);
		DeleteIORequest(req);
		DeleteMsgPort(reply);
		return written;
	}
	
	DOSFile_t_impl *handle = file_handles[index];
	int result = DOS_OK;

	if(handle->mode&DOS_OPEN_APPEND)
	{
		result = ReadWholeFile(handle->path,&handle->size);

		if(!result)handle->position = handle->size;
	}

	if(!result && (length > INT64_MAX||handle->position > INT64_MAX - length)) result = DOS_E2BIG;

	SpiceFSRequest_t request = {0};

	if(!result)result = MakeFSRequest(&request,SPICE_FS_WRITE_RANGE,handle->path);
	if(!result)
	{
		request.offset = handle->position;
		request.buffer = (void *)buffer;
		request.length = length;
		result = FilesystemRequest(&request);
	}
	if(!result)
	{
		handle->position += request.actual;
		handle->size      = request.file_size;
		ForgetDirectories();
	}
	UnlockDOS();

	return !result ? (int64_t)request.actual : result;
}

static int64_t DOSSeekFile(DOSFile_t *file, int64_t offset, int origin)
{
	LockDOS();
	size_t index;
	if (!IsValidFileHandle(file, &index)) 
	{
		UnlockDOS();
		return DOS_EINVAL;
	}
	DOSFile_t_impl *handle = file_handles[index];
	int64_t base;
	switch (origin) 
	{
		case 0: base = 0; break;
		case 1:
			if (handle->position > INT64_MAX) 
			{
				UnlockDOS();
				return DOS_EINVAL;
			}
			base = (int64_t)handle->position;
			break;
		case 2:
			{
				int result = ReadWholeFile(handle->path,&handle->size);
				if(result != DOS_OK)
				{
					UnlockDOS();
					return result;
				}
			}
			if (handle->size > INT64_MAX) 
			{
				UnlockDOS();
				return DOS_EINVAL;
			}
			base = (int64_t)handle->size;
			break;
		default:
			UnlockDOS();
			return DOS_EINVAL;
	}
	if (offset == INT64_MIN) 
	{
		UnlockDOS();
		return DOS_EINVAL;
	}
	if ((offset > 0 && base > INT64_MAX - offset) ||
		(offset < 0 && base < -offset) || base + offset < 0) 
	{
		UnlockDOS();
		return DOS_EINVAL;
	}
	handle->position = (uint64_t)(base + offset);
	UnlockDOS();
	return (int64_t)handle->position;
}

static int DOSCloseFile(DOSFile_t *file)
{
	LockDOS();
	size_t index;
	if (!IsValidFileHandle(file, &index)) 
	{
		UnlockDOS();
		return DOS_EINVAL;
	}
	FreeVec(file_handles[index]);file_handles[index]=NULL;
	UnlockDOS();
	return DOS_OK;
}

static int DOSDeleteFile(const char *path)
{
	char resolved[SPICE_FS_MAX_PATH + 1] = { 0 };
	int result = ResolvePath(path, resolved);
	if (result != DOS_OK || !resolved[0]) 
	{
		return result == DOS_OK ? DOS_EINVAL : result;
	}
	SpiceFSRequest_t request = { 0 };
	result = MakeFSRequest(&request, SPICE_FS_DELETE, resolved);
	result = result == DOS_OK ? FilesystemRequest(&request) : result;
	if (result == DOS_OK) 
	{
		ForgetDirectories();
	}
	return result;
}

static int DOSCreateDir(const char *path)
{
	char resolved[SPICE_FS_MAX_PATH + 1] = { 0 };
	int result = ResolvePath(path, resolved);
	if (result != DOS_OK || !resolved[0]) 
	{
		return result == DOS_OK ? DOS_EINVAL : result;
	}
	SpiceFSRequest_t request = { 0 };
	result = MakeFSRequest(&request, SPICE_FS_MKDIR, resolved);
	result = result == DOS_OK ? FilesystemRequest(&request) : result;
	if (result == DOS_OK) 
	{
		ForgetDirectories();
	}
	return result;
}

static int DOSDeleteDir(const char *path)
{
	char resolved[SPICE_FS_MAX_PATH + 1] = { 0 };
	int result = ResolvePath(path, resolved);
	if (result != DOS_OK || !resolved[0]) 
	{
		return result == DOS_OK ? DOS_EINVAL : result;
	}
	SpiceFSRequest_t request = { 0 };
	result = MakeFSRequest(&request, SPICE_FS_RMDIR, resolved);
	result = result == DOS_OK ? FilesystemRequest(&request) : result;
	if (result == DOS_OK) 
	{
		ForgetDirectories();
	}
	return result;
}

static int DOSChangeDir(const char *path)
{
	if (!path) 
	{
		return DOS_EINVAL;
	}
	char resolved[SPICE_FS_MAX_PATH + 1] = { 0 };
	int result = ResolvePath(path, resolved);
	if (result != DOS_OK) 
	{
		return result;
	}

	/* Only validate the directory; do not put a full listing on the
	 * caller's potentially small task stack. */

	SpiceFSFileInfo_t entry;
	SpiceFSRequest_t request = { 0 };
	result = MakeFSRequest(&request, SPICE_FS_LIST, resolved);
	if (result != DOS_OK) 
	{
		return result;
	}
	request.buffer = &entry;
	request.length = sizeof(entry);
	result = FilesystemRequest(&request);
	if (result != DOS_OK && result != DOS_ENOSPC)
	{
		return result;
	}
	Task_t *task = ExecCurrentTask();
	if (!task) 
	{
		return DOS_EIO;
	}
	size_t length = StringLength(resolved, SPICE_FS_MAX_PATH);
	if (length >= sizeof(task->tc_CurrentDirectory)) return DOS_E2BIG;
	CopyString(task->tc_CurrentDirectory, resolved, length + 1);
	return DOS_OK;
}

static int DOSGetCurrentDir(char *buffer, size_t capacity)
{
	Task_t *task = ExecCurrentTask();
	if (!task || !buffer || capacity == 0) 
	{
		return DOS_EINVAL;
	}
	size_t length = StringLength(task->tc_CurrentDirectory, SPICE_FS_MAX_PATH);
	if (length >= capacity) 
	{
		return DOS_E2BIG;
	}
	if (!BufferHasCapacity(buffer, length + 1)) 
	{
		return DOS_EINVAL;
	}
	CopyString(buffer, task->tc_CurrentDirectory, length + 1);
	return (int)length;
}

static int DirectoryPage(DOSDirectory_t_impl *handle)
{
	SpiceFSRequest_t request = {0};
	int result = MakeFSRequest(&request,SPICE_FS_LIST_PAGE,handle->path);

	if(result)return result;

	request.cursor = handle->cursor;
	request.buffer = handle->entries;
	request.length = sizeof(handle->entries);
	result = FilesystemRequest(&request);

	if(result)return result;

	handle->cursor = request.cursor;
	handle->count  = request.actual;
	handle->index  = 0;

	return DOS_OK;
}

static DOSDirectory_t *DOSOpenDir(const char *path)
{
	char resolved[SPICE_FS_MAX_PATH + 1] = {0};

	if(ResolvePath(path ? path : "/",resolved) != DOS_OK)return NULL;

	LockDOS();
	size_t slot = DirectorySlot();

	if(slot == SIZE_MAX)
	{
		UnlockDOS();
		return NULL;
	}

	DOSDirectory_t_impl *handle = directory_handles[slot];
	CopyString(handle->path,resolved,sizeof(resolved));
	handle->cursor = 0;
	int result = DirectoryPage(handle);

	if(result)
	{
		FreeVec(handle);
		directory_handles[slot] = NULL;
		UnlockDOS();
		return NULL;
	}
	handle->active = 1;
	UnlockDOS();

	return (DOSDirectory_t *)handle;
}

static int DOSReadDir(DOSDirectory_t *directory, SpiceFSFileInfo_t *entry)
{
	if (!BufferHasCapacity(entry, sizeof(*entry))) 
	{
		return DOS_EINVAL;
	}
	LockDOS();
	size_t index;
	if (!IsValidDirectoryHandle(directory, &index)) 
	{
		UnlockDOS();
		return DOS_EINVAL;
	}
	DOSDirectory_t_impl *handle = directory_handles[index];

	if(handle->index >= handle->count && handle->cursor != UINT64_MAX)
	{
		int result = DirectoryPage(handle);

		if(result)
		{
			UnlockDOS();
			return result;
		}
	}
	if(handle->index >= handle->count)
	{
		UnlockDOS();
		return 0;
	}
	*entry = handle->entries[handle->index++];
	UnlockDOS();

	return 1;
}

static int DOSCloseDir(DOSDirectory_t *directory)
{
	LockDOS();
	size_t index;
	if (!IsValidDirectoryHandle(directory, &index)) 
	{
		UnlockDOS();
		return DOS_EINVAL;
	}
	FreeVec(directory_handles[index]);directory_handles[index]=NULL;
	UnlockDOS();
	return DOS_OK;
}

static int DOSRegisterCommand(const char *name, DOSCommandEntry_t entry)
{
	size_t length = StringLength(name, 31);
	if (!name || !name[0] || length > 31 || !entry) 
	{
		return DOS_EINVAL;
	}
	LockDOS();
	for (uint32_t i = 0; i < command_count; i++) 
	{
		if (NamesMatch(commands[i].name, name)) 
		{
			UnlockDOS();
			return DOS_EEXIST;
		}
	}
	if (command_count == DOS_COMMAND_COUNT) 
	{
		UnlockDOS();
		return DOS_ENOSPC;
	}
	DOSCommand_t *command = &commands[command_count++];
	CopyString(command->name, name, length + 1);
	command->entry = entry;
	UnlockDOS();
	return DOS_OK;
}

static int DOSRunCommand(const char *command_line)
{
	size_t length = StringLength(command_line, DOS_MAX_COMMAND_LENGTH);
	if (!length || length > DOS_MAX_COMMAND_LENGTH) 
	{
		return DOS_EINVAL;
	}
	char parsed[DOS_MAX_COMMAND_LENGTH + 1];
	CopyString(parsed, command_line, length + 1);
	const char *argv[DOS_MAX_ARGUMENTS];
	int argc = 0;
	size_t input = 0;
	while (input < length) 
	{
		while (parsed[input] == ' ' || parsed[input] == '\t') 
		{
			parsed[input++] = '\0';
		}
		if (input >= length) 
		{
			break;
		}
		if (argc == DOS_MAX_ARGUMENTS) 
		{
			return DOS_E2BIG;
		}
		char quote = 0;
		if (parsed[input] == '"' || parsed[input] == '\'') 
		{
			quote = parsed[input];
			parsed[input++] = '\0';
		}
		argv[argc++] = &parsed[input];
		while (input < length) 
		{
			char ch = parsed[input];
			if (quote ? ch == quote : (ch == ' ' || ch == '\t')) 
			{
				parsed[input++] = '\0';
				if (quote) 
				{
					quote = 0;
				}
				break;
			}
			input++;
		}
		if (quote) 
		{
			return DOS_EINVAL;
		}
	}
	if (argc == 0) 
	{
		return DOS_EINVAL;
	}

	DOSCommandEntry_t command = 0;
	LockDOS();
	for (uint32_t i = 0; i < command_count; i++) 
	{
		if (NamesMatch(commands[i].name, argv[0])) 
		{
			command = commands[i].entry;
			break;
		}
	}
	UnlockDOS();
	if (!command) 
	{
		return DOS_ENOENT;
	}
	return command(argc, argv);
}

static int DOSReplaceFile(const char *path,const void *buffer,uint64_t length)
{
	if(length && (!BufferHasCapacity(buffer,length)||!(__builtin_cheri_perms_get(buffer)&__CHERI_CAP_PERMISSION_PERMIT_LOAD__)))return DOS_EINVAL;

	char resolved[SPICE_FS_MAX_PATH + 1] = {0};
	int result = ResolvePath(path,resolved);

	if(result)return result;

	LockDOS();
	SpiceFSRequest_t request = {0};
	result = MakeFSRequest(&request,SPICE_FS_WRITE,resolved);

	if(!result)
	{
		request.buffer = (void *)buffer;
		request.length = length;
		result = FilesystemRequest(&request);
	}
	UnlockDOS();

	return result;
}

static void RebaseOpenPath(char path[64],const SpiceFSMove_t *moves,size_t count)
{
	for(size_t i = 0;i < count;i++)
	{
		size_t old = strlen(moves[i].source),n = strlen(moves[i].destination);

		if(!strncmp(path,moves[i].source,old) && (path[old]==0||path[old]=='/'))
		{
			char updated[64];
			size_t tail = strlen(path+old);
	
			if(n + tail < 64)
			{
				memcpy(updated,moves[i].destination,n);
				memcpy(updated + n,path + old,tail + 1);
				memcpy(path,updated,n + tail + 1);
			}

			return;
		}
	}
}

static int DOSMovePaths(const SpiceFSMove_t *moves,size_t count)
{
	if(!count||count>SIZE_MAX/sizeof(*moves)||!BufferHasCapacity(moves,count*sizeof(*moves))||
		!(__builtin_cheri_perms_get(moves)&__CHERI_CAP_PERMISSION_PERMIT_LOAD__))
		return DOS_EINVAL;

	SpiceFSMove_t *resolved = AllocVec(count*sizeof(*resolved),MEMF_CLEAR);

	if(!resolved)return DOS_ENOSPC;

	LockDOS();
	int result = DOS_OK;
	for(size_t i = 0;i < count;i++)
	{
		/* Reject unterminated strings before the path resolver sees them. */

		SpiceFSMove_t input = moves[i];

		if(!memchr(input.source,0,sizeof(input.source))||!memchr(input.destination,0,sizeof(input.destination)))
		{
			result = DOS_EINVAL;
			break;
		}

		result = ResolvePath(input.source,resolved[i].source);

		if(result)break;

		result = ResolvePath(input.destination,resolved[i].destination);

		if(result)break;
		if(!resolved[i].source[0]||!resolved[i].destination[0])
		{
			result = DOS_EINVAL;
			break;
		}
	}
	if(!result)
	{
		SpiceFSRequest_t request = {0};
		result = MakeFSRequest(&request,SPICE_FS_MOVE_BATCH,"");
		request.buffer = resolved;
		request.length = count * sizeof(*resolved);

		if(!result) result = FilesystemRequest(&request);
		if(!result)
		{
			for(size_t i = 0;i < file_handle_count;i++)
				if(file_handles[i] && file_handles[i]->active)
					RebaseOpenPath(file_handles[i]->path,resolved,count);
			for(size_t i = 0;i < directory_handle_count;i++)
				if(directory_handles[i] && directory_handles[i]->active)
					RebaseOpenPath(directory_handles[i]->path,resolved,count);
			ForgetDirectories();
		}
	}

	UnlockDOS();
	FreeVec(resolved);

	return result;
}


static int DOSPathRequest(SpiceFSRequest_t *request, SpiceFSOperation_t operation, const char *path)
{
	char resolved[SPICE_FS_MAX_PATH + 1] = {0};
	int result = ResolvePath(path, resolved);
	return result == DOS_OK ? MakeFSRequest(request, operation, resolved) : result;
}

static int DOSCheckAccess(const char *path,uint8_t permissions)
{
	SpiceFSRequest_t request = {0};
	int result = DOSPathRequest(&request,SPICE_FS_CHECK_ACCESS,path);
	request.requested_permissions = permissions;
	return result ? result : FilesystemRequest(&request);
}

static int DOSInspect(const char *path, SpiceFSMetadata_t *metadata, uint64_t *size, bool *directory)
{
	if (!BufferHasCapacity(metadata, sizeof(*metadata)) ||
		!BufferHasCapacity(size, sizeof(*size)) || !BufferHasCapacity(directory, sizeof(*directory)) ||
		!(__builtin_cheri_perms_get(metadata) & __CHERI_CAP_PERMISSION_PERMIT_STORE__) ||
		!(__builtin_cheri_perms_get(size) & __CHERI_CAP_PERMISSION_PERMIT_STORE__) ||
		!(__builtin_cheri_perms_get(directory) & __CHERI_CAP_PERMISSION_PERMIT_STORE__))
		return DOS_EINVAL;
	SpiceFSRequest_t request = {0};
	int result = DOSPathRequest(&request, SPICE_FS_GET_METADATA, path);
	if (!result) result = FilesystemRequest(&request);
	if (!result)
	{
		*metadata = request.metadata;
		*size = request.file_size;
		*directory = request.offset != 0;
	}
	return result;
}

static int DOSGetSpace(SpiceFSSpace_t *space)
{
	if (!BufferHasCapacity(space, sizeof(*space)) ||
		!(__builtin_cheri_perms_get(space) & __CHERI_CAP_PERMISSION_PERMIT_STORE__))
		return DOS_EINVAL;
	SpiceFSRequest_t request = { .operation = SPICE_FS_SPACE };
	int result = FilesystemRequest(&request);
	if (!result)
	{
		space->capacity = request.file_size;
		space->free_bytes = request.actual;
	}
	return result;
}

static int DOSChangeAccess(const char *path, SpiceFSAccessChange_t change,
	uint64_t user, uint8_t permissions)
{
	SpiceFSRequest_t request = {0};
	int result = DOSPathRequest(&request, SPICE_FS_CHANGE_ACCESS, path);
	if (result) return result;
	request.offset = change;
	request.requested_application_id = user;
	request.requested_permissions = permissions;
	return FilesystemRequest(&request);
}

static int DOSNextConsent(NotificationPrompt *prompt)
{
	SpiceFSRequest_t request = {
		.operation = SPICE_FS_CONSENT_NEXT, .buffer = prompt, .length = sizeof(*prompt),
	};
	return MapFilesystemResult(SpiceFSCall(FindService(NOTIFICATION_SERVICE_NAME), &request));
}

static int DOSDecideConsent(uint64_t id, NotificationDecision decision, bool inherit)
{
	SpiceFSRequest_t request = {
		.operation = SPICE_FS_CONSENT_DECIDE, .offset = id, .cursor = decision,
		.requested_permissions = inherit,
	};
	return MapFilesystemResult(SpiceFSCall(FindService(NOTIFICATION_SERVICE_NAME), &request));
}

static int DOSCheckExecute(const char *path)
{
	SpiceFSRequest_t request = {0};
	int result = DOSPathRequest(&request, SPICE_FS_CHECK_EXECUTE, path);
	return result ? result : FilesystemRequest(&request);
}
