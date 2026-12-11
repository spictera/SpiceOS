/* Task/image-owned DOS descriptors; upstream stdio calls the reentrant hooks. */
#include "exec_io.h"
#include <dirent.h>
#include <reent.h>
#include <errno.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <limits.h>
#include <stdlib.h>
#include <string.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include "libraries/dos_library.h"

#define FD_COUNT 11

enum ConsoleStream { CONSOLE_NONE, CONSOLE_INPUT, CONSOLE_OUTPUT, CONSOLE_ERROR };

struct SpiceOSDirectory {
	DIR *next;
	DOSDirectory_t *native;
	struct dirent entry;
};

struct Descriptors { 
	DOSLibrary_t *dos; 
	DIR *directories;
	DOSFile_t *files[FD_COUNT]; 
	uint32_t flags[FD_COUNT]; 
	enum ConsoleStream console[FD_COUNT];
};

static int Fail(struct _reent *r,int error)
{
	r->_errno = error;
	return -1;
}

static int BufferValid(const void *p,size_t n,unsigned permission)
{
	if(!n) return 1;
	if(!p||!__builtin_cheri_tag_get(p)|| !(__builtin_cheri_perms_get(p)&permission)) return 0;

	size_t offset = __builtin_cheri_offset_get(p),length=__builtin_cheri_length_get(p);
	return offset <= length && n <= length-offset;
}

static int PathValid(struct _reent *r,const char *path)
{
	if(!BufferValid(path,1,__CHERI_CAP_PERMISSION_PERMIT_LOAD__)) return Fail(r,EFAULT);

	size_t available = __builtin_cheri_length_get(path)-__builtin_cheri_offset_get(path);
	for(size_t i = 0;i < available && i <= 255;i++)
		if(!path[i]) return i ? 0 : Fail(r,ENOENT);

	return Fail(r,available > 255 ? ENAMETOOLONG : EFAULT);
}

static int Error(int error)
{
	switch(error)
	{
		case DOS_ENOENT:return ENOENT;
		case DOS_EEXIST:return EEXIST;
		case DOS_ENOSPC:return ENOSPC;
		case DOS_E2BIG:return EFBIG;
		case DOS_EACCES:return EACCES;
		case DOS_ENOTDIR:return ENOTDIR;
		case DOS_EISDIR:return EISDIR;
		case DOS_ENOTSUP:return ENOTSUP;
		case DOS_EINVAL:return EINVAL;
		default:return EIO;
	}
}

static struct Descriptors *Table(struct _reent *r)
{
	void **slot = SpiceOSNewlibResourceSlot();

	if(!*slot)
	{
		struct Descriptors *t = AllocVec(sizeof(*t),MEMF_CLEAR);
		if(!t)
		{
			Fail(r,ENOMEM);
			return NULL;
		}
		t->console[0] = CONSOLE_INPUT;
		t->console[1] = CONSOLE_OUTPUT;
		t->console[2] = CONSOLE_ERROR;
		*slot = t;
	}
	return *slot;
}

static int Valid(struct _reent *r,struct Descriptors *t,int fd)
{
	if(!t) return 0;
	if(fd < 0||fd >= FD_COUNT||(!t->files[fd]&&!t->console[fd]))
	{
		Fail(r,EBADF);return 0;
	}
	return 1;
}

static int CloseFileDescriptor(struct Descriptors *t,int fd)
{
	DOSFile_t *file = t->files[fd];
	for(int i = 0;i < FD_COUNT;i++)
		if(i != fd && t->files[i] == file) return 0;
	return t->dos->CloseFile(file);
}

void SpiceOSNewlibIOCleanup(void *value)
{
	struct Descriptors *t = value;

	if(!t) return;

	for(int i = 0;i < FD_COUNT;i++)
		if(t->files[i])
		{
			CloseFileDescriptor(t,i);
			t->files[i] = NULL;
		}

	while(t->directories)
	{
		DIR *directory = t->directories;
		t->directories = directory->next;
		t->dos->CloseDir(directory->native);
		FreeVec(directory);
	}
	if(t->dos) CloseLibrary(&t->dos->library);
	FreeVec(t);
}

int _open_r(struct _reent *r,const char *path,int flags,int mode)
{
	(void)mode;

	if(PathValid(r,path)) return -1;

	/* SpiceFS has no symlinks, and loaded images start with their own descriptors. */
	int supported = O_ACCMODE|O_CREAT|O_TRUNC|O_APPEND|O_EXCL|O_NOFOLLOW|O_CLOEXEC;

	if(flags&~supported) return Fail(r,ENOTSUP);

	unsigned access = flags&O_ACCMODE;
	uint32_t native = access == O_RDONLY ? DOS_OPEN_READ : access == O_WRONLY ? DOS_OPEN_WRITE:
		access == O_RDWR ? DOS_OPEN_READ|DOS_OPEN_WRITE : 0;

	if(!native) return Fail(r,EINVAL);
	if(flags&O_CREAT) native|=DOS_OPEN_CREATE;
	if(flags&O_TRUNC) native|=DOS_OPEN_TRUNC;
	if(flags&O_APPEND) native|=DOS_OPEN_APPEND;
	if(flags&O_EXCL)native|=DOS_OPEN_EXCL;

	struct Descriptors *t = Table(r);

	if(!t) return -1;

	int fd;
	for(fd = 3;fd < FD_COUNT;fd++)
		if(!t->files[fd]&&!t->console[fd]) break;

	if(fd == FD_COUNT) return Fail(r,EMFILE);
	if(!t->dos) t->dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_FLAGS_LIBRARY_VERSION);
	if(!t->dos) return Fail(r,ENOSYS);

	int error;
	t->files[fd] = t->dos->OpenFileFlags(path,native,&error);
	if(!t->files[fd]) return Fail(r,Error(error));

	t->flags[fd] = native;

	return fd;
}

int _close_r(struct _reent *r,int fd)
{
	struct Descriptors *t = Table(r);

	if(!Valid(r,t,fd)) return -1;
	if(t->console[fd])
	{
		t->console[fd] = CONSOLE_NONE;
		return 0;
	}

	int result = CloseFileDescriptor(t,fd);

	if(result) return Fail(r,Error(result));

	t->files[fd] = NULL;
	return 0;
}

_ssize_t _read_r(struct _reent *r,int fd,void *buffer,size_t count)
{
	struct Descriptors *t = Table(r);

	if(!Valid(r,t,fd)) return -1;
	if(count > INT64_MAX) return Fail(r,EINVAL);
	if(!BufferValid(buffer,count,__CHERI_CAP_PERMISSION_PERMIT_STORE__)) return Fail(r,EFAULT);
	if(t->console[fd]) return Fail(r,t->console[fd] == CONSOLE_INPUT ? ENOTSUP : EBADF);
	if(!(t->flags[fd]&DOS_OPEN_READ)) return Fail(r,EBADF);

	int64_t n = t->dos->ReadFile(t->files[fd],buffer,count);

	return n < 0 ? Fail(r,Error((int)n)) : n;
}

_ssize_t _write_r(struct _reent *r,int fd,const void *buffer,size_t count)
{
	struct Descriptors *t = Table(r);

	if(!Valid(r,t,fd)) return -1;
	if(count > INT64_MAX) return Fail(r,EINVAL);
	if(!BufferValid(buffer,count,__CHERI_CAP_PERMISSION_PERMIT_LOAD__)) return Fail(r,EFAULT);
	if(t->console[fd] == CONSOLE_INPUT) return Fail(r,EBADF);
	if(t->console[fd])
	{
		IORequest_t request = {0};
		if(OpenDevice("serial.device",0,&request,0)) return Fail(r,EIO);

		request.command = IO_CMD_WRITE;
		request.data    = (void *)buffer;
		request.length  = count;

		int result = DoIO(&request);
		CloseDevice(&request);
		return result ? Fail(r,EIO) : (_ssize_t)request.actual;
	}

	if(!(t->flags[fd]&DOS_OPEN_WRITE)) return Fail(r,EBADF);

	int64_t n = t->dos->WriteFile(t->files[fd],buffer,count);

	return n < 0 ? Fail(r,Error((int)n)) : n;
}

_off_t _lseek_r(struct _reent *r,int fd,_off_t offset,int origin)
{
	struct Descriptors *t = Table(r);

	if(!Valid(r,t,fd)) return -1;
	if(t->console[fd]) return Fail(r,ESPIPE);

	int64_t n = t->dos->SeekFile(t->files[fd],offset,origin);

	return n < 0 ? Fail(r,Error((int)n)) : n;
}

static int FillStat(struct _reent *r,struct stat *out,uint64_t size,mode_t type)
{
	if(size > INT64_MAX) return Fail(r,EOVERFLOW);
	memset(out,0,sizeof(*out));
	out->st_mode = type;
	out->st_nlink = 1;
	out->st_size = size;
	out->st_blksize = 512;
	return 0;
}

int _fstat_r(struct _reent *r,int fd,struct stat *out)
{
	struct Descriptors *t = Table(r);

	if(!Valid(r,t,fd)) return -1;
	if(!BufferValid(out,sizeof(*out),__CHERI_CAP_PERMISSION_PERMIT_STORE__)) return Fail(r,EFAULT);

	uint64_t size = 0;

	if(t->files[fd])
	{
		int result = t->dos->FileSize(t->files[fd],&size);

		if(result) return Fail(r,Error(result));
	}

	return FillStat(r,out,size,t->console[fd] ? S_IFCHR : S_IFREG);
}

int _stat_r(struct _reent *r,const char *path,struct stat *out)
{
	if(PathValid(r,path)) return -1;
	if(!BufferValid(out,sizeof(*out),__CHERI_CAP_PERMISSION_PERMIT_STORE__)) return Fail(r,EFAULT);

	DOSLibrary_t *dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_INFO_LIBRARY_VERSION);
	if(!dos) return Fail(r,ENOSYS);
	SpiceFSMetadata_t metadata;
	uint64_t size;
	bool directory;
	int result = dos->Inspect(path,&metadata,&size,&directory);
	/* The filesystem root is listable but has no metadata entry. */
	if(result == DOS_EINVAL)
	{
		DOSDirectory_t *root = dos->OpenDir(path);
		if(root)
		{
			result = dos->CloseDir(root);
			size = 0;
			directory = true;
		}
	}
	CloseLibrary(&dos->library);
	if(result) return Fail(r,Error(result));
	return FillStat(r,out,size,directory ? S_IFDIR : S_IFREG);
}

int _isatty_r(struct _reent *r,int fd)
{
	struct Descriptors *t = Table(r);

	if(!Valid(r,t,fd)) return 0;
	if(t->console[fd]) return 1;

	Fail(r,ENOTTY);
	return 0;
}

int _unlink_r(struct _reent *r,const char *path)
{
	if(PathValid(r,path)) return -1;

	DOSLibrary_t *dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);

	if(!dos) return Fail(r,ENOSYS);

	int result = dos->DeleteFile(path);
	CloseLibrary(&dos->library);

	return result ? Fail(r,Error(result)) : 0;
}

/* Ordinary descriptor APIs dispatch directly, avoiding upstream global errno. */
int open(const char *path,int flags,...)
{
	return _open_r(__getreent(),path,flags,0);
}

int close(int fd)
{
	return _close_r(__getreent(),fd);
}

ssize_t read(int fd,void *p,size_t n)
{
	return _read_r(__getreent(),fd,p,n);
}

ssize_t write(int fd,const void *p,size_t n)
{
	return _write_r(__getreent(),fd,p,n);
}

off_t lseek(int fd,off_t n,int origin)
{
	return _lseek_r(__getreent(),fd,n,origin);
}

int fstat(int fd,struct stat *s)
{
	return _fstat_r(__getreent(),fd,s);
}

int stat(const char *path,struct stat *s)
{
	return _stat_r(__getreent(),path,s);
}

int dup(int fd)
{
	struct _reent *r = __getreent();
	struct Descriptors *t = Table(r);
	if(!Valid(r,t,fd)) return -1;
	for(int alias = 0;alias < FD_COUNT;alias++)
		if(!t->files[alias]&&!t->console[alias])
		{
			t->files[alias] = t->files[fd];
			t->flags[alias] = t->flags[fd];
			t->console[alias] = t->console[fd];
			return alias;
		}
	return Fail(r,EMFILE);
}

int ftruncate(int fd,off_t length)
{
	struct _reent *r = __getreent();
	struct Descriptors *t = Table(r);
	if(!Valid(r,t,fd)) return -1;
	if(length < 0 || !t->files[fd] || !(t->flags[fd] & DOS_OPEN_WRITE)) return Fail(r,EINVAL);
	DOSLibrary_t *dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_FILE_SYNC_LIBRARY_VERSION);
	if(!dos) return Fail(r,ENOSYS);
	int result = dos->ResizeFile(t->files[fd],length);
	CloseLibrary(&dos->library);
	return result ? Fail(r,Error(result)) : 0;
}

int fsync(int fd)
{
	struct _reent *r = __getreent();
	struct Descriptors *t = Table(r);
	if(!Valid(r,t,fd)) return -1;
	if(!t->files[fd]) return Fail(r,EINVAL);
	DOSLibrary_t *dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_FILE_SYNC_LIBRARY_VERSION);
	if(!dos) return Fail(r,ENOSYS);
	int result = dos->SyncFile(t->files[fd]);
	CloseLibrary(&dos->library);
	return result ? Fail(r,Error(result)) : 0;
}

int isatty(int fd)
{
	return _isatty_r(__getreent(),fd);
}

int access(const char *path,int mode)
{
	struct _reent *r = __getreent();
	if(mode & ~(R_OK | W_OK | X_OK)) return Fail(r,EINVAL);
	if(PathValid(r,path)) return -1;
	uint8_t permissions = 0;
	if(mode & R_OK) permissions |= SPICE_FS_PERM_READ;
	if(mode & W_OK) permissions |= SPICE_FS_PERM_UPDATE;
	if(mode & X_OK) permissions |= SPICE_FS_PERM_EXECUTE;
	DOSLibrary_t *dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_ACCESS_LIBRARY_VERSION);
	if(!dos) return Fail(r,ENOSYS);
	int result = dos->CheckAccess(path,permissions);
	CloseLibrary(&dos->library);
	return result ? Fail(r,Error(result)) : 0;
}

int unlink(const char *path)
{
	return _unlink_r(__getreent(),path);
}

enum DirectoryOperation { DIRECTORY_CREATE, DIRECTORY_REMOVE, DIRECTORY_CHANGE };

static int DirectoryOperation(struct _reent *r,const char *path,enum DirectoryOperation operation)
{
	if(PathValid(r,path)) return -1;
	DOSLibrary_t *dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
	if(!dos) return Fail(r,ENOSYS);
	int result;
	switch(operation)
	{
		case DIRECTORY_CREATE: result = dos->CreateDir(path); break;
		case DIRECTORY_REMOVE: result = dos->DeleteDir(path); break;
		case DIRECTORY_CHANGE: result = dos->ChangeDir(path); break;
	}
	CloseLibrary(&dos->library);
	if(operation == DIRECTORY_REMOVE && result == DOS_EEXIST) return Fail(r,ENOTEMPTY);
	return result ? Fail(r,Error(result)) : 0;
}

int _mkdir_r(struct _reent *r,const char *path,int mode)
{
	/* New directories receive the native SpiceFS ownership and ACL policy. */
	(void)mode;
	return DirectoryOperation(r,path,DIRECTORY_CREATE);
}

int mkdir(const char *path,mode_t mode)
{
	return _mkdir_r(__getreent(),path,mode);
}

int rmdir(const char *path)
{
	return DirectoryOperation(__getreent(),path,DIRECTORY_REMOVE);
}

int chdir(const char *path)
{
	return DirectoryOperation(__getreent(),path,DIRECTORY_CHANGE);
}

DIR *opendir(const char *path)
{
	struct _reent *r = __getreent();
	if(PathValid(r,path)) return NULL;
	struct Descriptors *t = Table(r);
	if(!t) return NULL;
	if(!t->dos) t->dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_FLAGS_LIBRARY_VERSION);
	if(!t->dos)
	{
		Fail(r,ENOSYS);
		return NULL;
	}
	DIR *directory = AllocVec(sizeof(*directory),MEMF_CLEAR);
	if(!directory)
	{
		Fail(r,ENOMEM);
		return NULL;
	}
	directory->native = t->dos->OpenDir(path);
	if(!directory->native)
	{
		FreeVec(directory);
		struct stat status;
		if(!_stat_r(r,path,&status))
			Fail(r,S_ISDIR(status.st_mode) ? EIO : ENOTDIR);
		return NULL;
	}
	directory->next = t->directories;
	t->directories = directory;
	return directory;
}

static DIR **DirectorySlot(struct Descriptors *t,DIR *directory)
{
	DIR **slot = &t->directories;
	while(*slot && !__builtin_cheri_equal_exact(*slot,directory))
		slot = &(*slot)->next;
	return *slot ? slot : NULL;
}

struct dirent *readdir(DIR *directory)
{
	struct _reent *r = __getreent();
	struct Descriptors *t = *SpiceOSNewlibResourceSlot();
	if(!t || !DirectorySlot(t,directory))
	{
		Fail(r,EBADF);
		return NULL;
	}
	SpiceFSFileInfo_t entry;
	int result = t->dos->ReadDir(directory->native,&entry);
	if(result < 0) Fail(r,Error(result));
	if(result <= 0) return NULL;
	_Static_assert(sizeof(entry.name) == sizeof(directory->entry.d_name),"directory name capacity");
	memcpy(directory->entry.d_name,entry.name,sizeof(entry.name));
	directory->entry.d_type = entry.is_directory ? DT_DIR : DT_REG;
	return &directory->entry;
}

int closedir(DIR *directory)
{
	struct _reent *r = __getreent();
	struct Descriptors *t = *SpiceOSNewlibResourceSlot();
	DIR **slot = t ? DirectorySlot(t,directory) : NULL;
	if(!slot) return Fail(r,EBADF);
	int result = t->dos->CloseDir(directory->native);
	if(result) return Fail(r,Error(result));
	*slot = directory->next;
	FreeVec(directory);
	return 0;
}

char *getcwd(char *buffer,size_t size)
{
	struct _reent *r = __getreent();
	if(buffer && !size)
	{
		Fail(r,EINVAL);
		return NULL;
	}
	DOSLibrary_t *dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
	if(!dos)
	{
		Fail(r,ENOSYS);
		return NULL;
	}
	char relative[SPICE_FS_MAX_PATH + 1];
	int length = dos->GetCurrentDir(relative,sizeof(relative));
	CloseLibrary(&dos->library);
	if(length < 0)
	{
		Fail(r,Error(length));
		return NULL;
	}
	size_t required = (size_t)length + 2;
	if(size && size < required)
	{
		Fail(r,ERANGE);
		return NULL;
	}
	if(!buffer)
	{
		buffer = malloc(size ? size : required);
		if(!buffer) return NULL;
	}
	else if(!BufferValid(buffer,required,__CHERI_CAP_PERMISSION_PERMIT_STORE__))
	{
		Fail(r,EFAULT);
		return NULL;
	}
	buffer[0] = '/';
	memcpy(buffer + 1,relative,(size_t)length + 1);
	return buffer;
}

int _fcntl_r(struct _reent *r,int fd,int command,int argument)
{
	(void)argument;
	struct Descriptors *t = Table(r);

	if(!Valid(r,t,fd)) return -1;
	if(command != F_GETFL) return Fail(r,ENOTSUP);
	if(t->console[fd]) return t->console[fd] == CONSOLE_INPUT ? O_RDONLY : O_WRONLY;

	uint32_t flags = t->flags[fd];
	int access = (flags&(DOS_OPEN_READ|DOS_OPEN_WRITE)) == (DOS_OPEN_READ|DOS_OPEN_WRITE) ? O_RDWR :
		(flags&DOS_OPEN_WRITE) ? O_WRONLY : O_RDONLY;

	return access|((flags&DOS_OPEN_APPEND) ? O_APPEND : 0);
}

int fcntl(int fd,int command,...)
{
	return _fcntl_r(__getreent(),fd,command,0);
}
