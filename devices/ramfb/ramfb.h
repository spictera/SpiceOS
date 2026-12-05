#ifndef RAMFB_H
#define RAMFB_H

#include <stdint.h>

#define RAMFB_WIDTH 640
#define RAMFB_HEIGHT 480

int RamFBInit(void);
uint32_t *RamFBPixels(void);

#endif
