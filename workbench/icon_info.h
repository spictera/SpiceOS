#ifndef WORKBENCH_ICON_INFO_H
#define WORKBENCH_ICON_INFO_H

#include "libraries/dos_library.h"
#include "mui/mui.h"

void WorkbenchIconWarm(DOSLibrary_t *dos);
const uint32_t *WorkbenchIconFor(DOSLibrary_t *dos, const char *path, uint8_t kind, int has_info);

#endif
