/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#ifndef DISPLAY_LIBRARY_H
#define DISPLAY_LIBRARY_H

#include <exec/types.h>
#include "devices/virtio.input/input.h"

#define DISPLAY_LIBRARY_NAME           "display.library"
#define DISPLAY_LIBRARY_VERSION        2
#define DISPLAY_CURSOR_LIBRARY_VERSION 3
#define DISPLAY_CURSOR_HIDDEN          9u

/* Hardware transport; LVGL owns widgets/composition, cursor queue is independent. */
typedef struct DisplayLibrary {
	Library_t library;
	uint32_t *(*FrameBuffer)     (uint32_t *width, uint32_t *height);
	int       (*PresentRect)     (uint32_t x, uint32_t y, uint32_t width, uint32_t height);
	int       (*PollInput)       (VirtioInputEvent_t *event);
	uint32_t *(*DrawBuffer)      (unsigned index);
	int       (*StageRect)       (unsigned index,uint32_t x,uint32_t y,uint32_t width,uint32_t height);
	int       (*Flip)            (unsigned index,uint32_t x,uint32_t y,uint32_t width,uint32_t height);
	int       (*CursorInitialize)(void);
	int       (*CursorMove)      (int32_t x,int32_t y,unsigned shape);
} DisplayLibrary_t;
extern DisplayLibrary_t DisplayLibrary;

#endif
