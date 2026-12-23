/*
 * Copyright (c) 2026 Spictera
 * SPDX-License-Identifier: Apache-2.0
 *
 * SpiceOS - CHERI RISC-V Microkernel Operating System
 */
#include "libraries/display_library.h"
#include "devices/virtio.gpu/gpu.h"
#include <stddef.h>
static uint32_t *FrameBuffer(uint32_t *width, uint32_t *height)
{
	uint32_t *pixels = VirtioGPUPixels();
	if (!pixels || !__builtin_cheri_tag_get(pixels) ||
		__builtin_cheri_length_get(pixels) < VirtioGPUWidth() * VirtioGPUHeight() * sizeof(*pixels)) return 0;
	if (width) *width = VirtioGPUWidth();
	if (height) *height = VirtioGPUHeight();
	return pixels;
}
static int PresentRect(uint32_t x, uint32_t y, uint32_t width, uint32_t height)
{
	if (x >= VirtioGPUWidth() || y >= VirtioGPUHeight() || !width || !height ||
		width > VirtioGPUWidth() - x || height > VirtioGPUHeight() - y) return -1;
	__asm__ volatile("fence iorw, iorw" ::: "memory");
	return VirtioGPUPresentRect(x, y, width, height);
}
static int PollInput(VirtioInputEvent_t *event)
{
	if (!event || !__builtin_cheri_tag_get(event) ||
		__builtin_cheri_length_get(event) - __builtin_cheri_offset_get(event) < sizeof(*event)) return -1;
	return VirtioInputPoll(event);
}
DisplayLibrary_t DisplayLibrary = {
	.library = { 
		.name    = DISPLAY_LIBRARY_NAME, 
		.version = DISPLAY_CURSOR_LIBRARY_VERSION
	},
	.FrameBuffer      = FrameBuffer, 
	.PresentRect      = PresentRect, 
	.PollInput        = PollInput,
	.DrawBuffer       = VirtioGPUBuffer,
	.StageRect        = VirtioGPUStageRect,
	.Flip             = VirtioGPUFlip,
	.CursorInitialize = VirtioGPUCursorInitialize,
	.CursorMove       = VirtioGPUCursorMove
};
