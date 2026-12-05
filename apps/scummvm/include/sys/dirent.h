#ifndef SASOS_SCUMMVM_SYS_DIRENT_H
#define SASOS_SCUMMVM_SYS_DIRENT_H
#include <sys/types.h>
#include "sasos_fs.h"

typedef struct ScummVMDirectory DIR;

enum {
	DT_UNKNOWN = 0, 
	DT_DIR     = 4, 
	DT_REG     = 8, 
	DT_LNK     = 10 
};

struct dirent {
	unsigned char d_type;
	char d_name[SASOS_FS_MAX_NAME + 1];
};
#endif
