#ifndef SPICEOS_WEBCORE_FRAME_H
#define SPICEOS_WEBCORE_FRAME_H

#include <stdint.h>

/* Fixed-size offline preview shared by the purecap probe and Workbench.
 * Cairo ARGB32 and LVGL ARGB8888 agree for opaque native-endian pixels. */
#define WEBCORE_FRAME_PATH "/WebCore.argb"
#define WEBCORE_FRAME_WIDTH 320
#define WEBCORE_FRAME_HEIGHT 180
typedef uint32_t WebCoreFrame[WEBCORE_FRAME_HEIGHT][WEBCORE_FRAME_WIDTH];

#endif
