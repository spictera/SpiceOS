#ifndef _SPICEOS_COMPAT_SYS_DIRENT_H
#define _SPICEOS_COMPAT_SYS_DIRENT_H

#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include <libraries/dos_library.h>

struct dirent {
	char d_name[SPICE_FS_MAX_NAME + 1];
};

typedef struct {
	DOSLibrary_t *__capability dos;
	DOSDirectory_t *dir;
	struct dirent entry;
} DIR;

static inline DIR *opendir(const char *name)
{
	if (!name)
		return NULL;

	DOSLibrary_t *__capability dos = (DOSLibrary_t *__capability)OpenLibrary(DOS_LIBRARY_NAME, 1);
	if (!dos)
		return NULL;

	DOSDirectory_t *d = dos->OpenDir(name);
	if (!d) 
	{
		CloseLibrary((Library_t *)dos);
		return NULL;
	}

	DIR *res = (DIR *)calloc(1, sizeof(DIR));
	if (!res) 
	{
		dos->CloseDir(d);
		CloseLibrary((Library_t *)dos);
		return NULL;
	}

	res->dos = dos;
	res->dir = d;
	return res;
}

static inline struct dirent *readdir(DIR *dirp)
{
	if (!dirp || !dirp->dos || !dirp->dir)
		return NULL;

	SpiceFSFileInfo_t info;
	int rc = dirp->dos->ReadDir(dirp->dir, &info);
	if (rc <= 0)
		return NULL;

	size_t len = strlen(info.name);
	if (len > SPICE_FS_MAX_NAME)
		len = SPICE_FS_MAX_NAME;
	memcpy(dirp->entry.d_name, info.name, len);
	dirp->entry.d_name[len] = '\0';
	return &dirp->entry;
}

static inline int closedir(DIR *dirp)
{
	if (!dirp)
		return -1;
	if (dirp->dos) 
	{
		if (dirp->dir)
			dirp->dos->CloseDir(dirp->dir);
		CloseLibrary((Library_t *)dirp->dos);
	}
	free(dirp);
	return 0;
}

#endif

