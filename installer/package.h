/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef SPICEOS_INSTALLER_PACKAGE_H
#define SPICEOS_INSTALLER_PACKAGE_H

#include "libraries/dos_library.h"

typedef int64_t (*SpiceOSPackageRead)(void *source, uint64_t offset, void *target, size_t length);
typedef void (*SpiceOSPackageProgress)(const char *name, unsigned done, unsigned total);

int SpiceOSPackageInstall(DOSLibrary_t *dos, SpiceOSPackageRead read, void *source,
                       uint64_t size, SpiceOSPackageProgress progress);
int SpiceOSPackageInstallFile(DOSLibrary_t *dos, const char *path, SpiceOSPackageProgress progress);

int SpiceOSPackageUninstall(DOSLibrary_t *dos, const char *id, SpiceOSPackageProgress progress);

#endif
