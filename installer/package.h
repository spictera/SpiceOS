#ifndef SASOS_INSTALLER_PACKAGE_H
#define SASOS_INSTALLER_PACKAGE_H

#include "libraries/dos_library.h"

typedef int64_t (*SasosPackageRead)(void *source, uint64_t offset, void *target, size_t length);
typedef void (*SasosPackageProgress)(const char *name, unsigned done, unsigned total);

int SasosPackageInstall(DOSLibrary_t *dos, SasosPackageRead read, void *source,
                       uint64_t size, SasosPackageProgress progress);
int SasosPackageInstallFile(DOSLibrary_t *dos, const char *path, SasosPackageProgress progress);

int SasosPackageUninstall(DOSLibrary_t *dos, const char *id, SasosPackageProgress progress);

#endif
