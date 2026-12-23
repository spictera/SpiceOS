/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef SPICEOS_LOCATION_LIBRARY_H
#define SPICEOS_LOCATION_LIBRARY_H
#include <exec/types.h>
#define LOCATION_LIBRARY_NAME "location.library"
#define LOCATION_LIBRARY_VERSION 1
#define LOCATION_OK 0
#define LOCATION_DISABLED -1
#define LOCATION_UNAVAILABLE -2
#define LOCATION_INVALID -3

/* Manual fixes are explicit user input, not a GPS/Wi-Fi estimate. */

typedef struct LocationSettings {
	int32_t enabled,has_manual_fix;
	int32_t latitude_microdegrees,longitude_microdegrees;
	uint32_t accuracy_meters;
} LocationSettings_t;

typedef struct LocationLibrary {
	Library_t library;
	int (*GetSettings)(LocationSettings_t *);
	int (*SetSettings)(const LocationSettings_t *);
	int (*GetFix)     (LocationSettings_t *);
} LocationLibrary_t;

extern LocationLibrary_t LocationLibrary;
#endif
