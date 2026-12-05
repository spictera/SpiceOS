#ifndef VIRTIO_GPU_H
#define VIRTIO_GPU_H

#define VIRTIO_GPU_DRIVER_NAME "virtio.gpu"

#include <stdint.h>

#define VIRTIO_GPU_WIDTH 640
#define VIRTIO_GPU_HEIGHT 480

int VirtioGPUInit(void);
int VirtioGPUCursorInitialize(void);
int VirtioGPUCursorMove(int32_t x,int32_t y,unsigned shape);
uint32_t *VirtioGPUPixels(void);
uint32_t VirtioGPUWidth(void);
uint32_t VirtioGPUHeight(void);
uint32_t *VirtioGPUBuffer(unsigned index);
int VirtioGPUStageRect(unsigned index,uint32_t x,uint32_t y,uint32_t width,uint32_t height);
int VirtioGPUFlip(unsigned index,uint32_t x,uint32_t y,uint32_t width,uint32_t height);
int VirtioGPUPresent(void);
int VirtioGPUPresentRect(uint32_t x, uint32_t y, uint32_t width, uint32_t height);

#endif
