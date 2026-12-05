#include <dirent.h>
#include <errno.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include "libraries/dos_library.h"

struct ScummVMDirectory {
	DOSLibrary_t *dos;
	DOSDirectory_t *handle;
	struct dirent entry;
};

static DOSLibrary_t *OpenDOS(void)
{
	DOSLibrary_t *dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_INFO_LIBRARY_VERSION);

	if (!dos) errno = ENOSYS;

	return dos;
}

static int Check(int result)
{
	if (result >= 0) return 0;
	switch (result) {
		case DOS_ENOENT:  errno = ENOENT;  break;
		case DOS_ENOTDIR: errno = ENOTDIR; break;
		case DOS_EEXIST:  errno = EEXIST;  break;
		case DOS_ENOSPC:  errno = ENOSPC;  break;
		case DOS_EACCES:  errno = EACCES;  break;
		case DOS_EINVAL:  errno = EINVAL;  break;
		default:          errno = EIO;     break;
	}
	return -1;
}

DIR *opendir(const char *path)
{
	DOSLibrary_t *dos = OpenDOS();

	if (!dos) return NULL;

	DOSDirectory_t *handle = dos->OpenDir(path);

	if (!handle) 
	{
		CloseLibrary(&dos->library);
		errno = ENOENT;
		return NULL;
	}

	DIR *dir = malloc(sizeof(*dir));

	if (!dir) 
	{
		dos->CloseDir(handle);
		CloseLibrary(&dos->library);
		errno = ENOMEM;
		return NULL;
	}
	*dir = (DIR){ .dos = dos, .handle = handle };
	return dir;
}

struct dirent *readdir(DIR *dir)
{
	SpiceFSFileInfo_t info;
	int result = dir->dos->ReadDir(dir->handle,&info);

	if (result <= 0) 
	{
		Check(result);
		return NULL;
	}

	dir->entry.d_type = info.is_directory ? DT_DIR : DT_REG;
	memcpy(dir->entry.d_name,info.name,sizeof(info.name));
	return &dir->entry;
}

int closedir(DIR *dir)
{
	int result = dir->dos->CloseDir(dir->handle);
	CloseLibrary(&dir->dos->library);
	free(dir);
	return Check(result);
}

int stat(const char *path, struct stat *info)
{
	DOSLibrary_t *dos = OpenDOS();

	if (!dos) return -1;

	SpiceFSMetadata_t metadata;
	uint64_t length;
	bool directory;
	int result = dos->Inspect(path,&metadata,&length,&directory);

	if (result == DOS_ENOENT && !strcmp(path,"/")) 
	{
		DOSDirectory_t *root = dos->OpenDir("/");
		if (root) 
		{
			dos->CloseDir(root);
			length = 0;
			directory = true;
			result = DOS_OK;
		}
	}

	CloseLibrary(&dos->library);

	if (Check(result)) return -1;

	*info = (struct stat){ .st_mode = directory ? S_IFDIR : S_IFREG, .st_size = length };
	return 0;
}

int access(const char *path, int mode)
{
	struct stat info;

	if (stat(path,&info)) return -1;
	if (mode == F_OK || S_ISDIR(info.st_mode)) return 0;

	DOSLibrary_t *dos = OpenDOS();

	if (!dos) return -1;

	uint32_t flags = (mode & R_OK ? DOS_OPEN_READ : 0) | (mode & W_OK ? DOS_OPEN_WRITE : 0);
	int error = DOS_EACCES;

	if (flags && !(mode & X_OK)) 
	{
		DOSFile_t *file = dos->OpenFileFlags(path,flags,&error);
		if (file) error = dos->CloseFile(file);
	}
	CloseLibrary(&dos->library);
	return Check(error);
}

int mkdir(const char *path, mode_t mode)
{
	(void)mode;
	DOSLibrary_t *dos = OpenDOS();

	if (!dos) return -1;

	int result = dos->CreateDir(path);
	CloseLibrary(&dos->library);
	return Check(result);
}

/* newlib's generic rename fallback tries to create a hard link. */
int _link(const char *source, const char *destination)
{
	(void)source;
	(void)destination;
	errno = ENOSYS;
	return -1;
}

/* Commit ScummVM's completed temporary stream through SpiceFS. */
int scummvm_commit_file(const char *source, const char *destination)
{
	DOSLibrary_t *dos = OpenDOS();

	if (!dos) return -1;

	DOSFile_t *file = dos->OpenFile(source,DOS_MODE_READ);
	uint64_t size = 0;
	int result = file ? dos->FileSize(file,&size) : DOS_ENOENT;
	void *buffer = NULL;

	if (!result && size > SPICE_FS_MAX_FILE_SIZE) result = DOS_E2BIG;
	if (!result && !(buffer = malloc(size ? size : 1))) result = DOS_ENOSPC;

	for (uint64_t used = 0; !result && used < size;)
	{
		int64_t count = dos->ReadFile(file,(char *)buffer + used,size - used);

		if (count <= 0) result = count ? (int)count : DOS_EIO;
		else used += count;
	}
	if (file)
	{
		int closed = dos->CloseFile(file);
		if (!result) result = closed;
	}
	if (!result) result = dos->ReplaceFile(destination,buffer,size);
	if (!result) dos->DeleteFile(source);

	free(buffer);
	CloseLibrary(&dos->library);
	return Check(result);
}

char *getcwd(char *buffer, size_t capacity)
{
	if (!buffer || capacity < 2) 
	{
		errno = ERANGE;
		return NULL;
	}
	DOSLibrary_t *dos = OpenDOS();

	if (!dos) return NULL;

	int length = dos->GetCurrentDir(buffer + 1,capacity - 1);
	CloseLibrary(&dos->library);

	if (length < 0) 
	{
		errno = length == DOS_E2BIG ? ERANGE : EIO;
		return NULL;
	}
	buffer[0] = '/';
	return buffer;
}
