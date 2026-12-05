#ifndef SPICEOS_VIDEO_DECODER_H
#define SPICEOS_VIDEO_DECODER_H

#include <stdint.h>
#include <stddef.h>
#define PLM_NO_STDIO
#include "vendor/pl_mpeg.h"
#define VIDEO_WIDTH 256u
#define VIDEO_HEIGHT 144u
#define VIDEO_FILE_LIMIT SIZE_MAX
/* Input is borrowed until plm_destroy. Only MPEG-1 program streams. */
plm_t *VideoDecoderCreate(uint8_t *,size_t);
/* Decode PCM without advancing the video clock or signalling video EOF. */
plm_samples_t *VideoDecodeAudio(plm_t *);
double VideoAudioStartOffset(const uint8_t *,size_t);
void VideoConvertFrame(plm_t *,const plm_frame_t *,uint32_t *);

#endif
