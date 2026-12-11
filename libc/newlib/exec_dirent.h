#ifndef SPICEOS_NEWLIB_DIRENT_H
#define SPICEOS_NEWLIB_DIRENT_H

#include <sys/cdefs.h>

typedef struct SpiceOSDirectory DIR;

#define DT_UNKNOWN 0
#define DT_DIR 4
#define DT_REG 8

struct dirent {
	unsigned char d_type;
	char d_name[256];
};

__BEGIN_DECLS
/* Streams belong to the calling task. The next readdir call replaces the entry. */
DIR *opendir(const char *path);
struct dirent *readdir(DIR *directory);
int closedir(DIR *directory);
__END_DECLS

#endif
