#ifndef SPICEOS_VIDEO_MP3_H
#define SPICEOS_VIDEO_MP3_H

#include <stdint.h>
#include <stddef.h>
#define PLM_NO_STDIO
#include "vendor/pl_mpeg.h"

/* MPEG-1 Layer III (MP3) audio track inside an MPEG-1 program stream.
 * pl_mpeg decodes Layer II only; audio packets with a Layer III header are
 * collected from the demuxer and decoded with dr_mp3. */
typedef struct VideoMp3 VideoMp3;

/* Returns NULL when the stream has no Layer III audio track. Input stays
 * borrowed until VideoMp3Destroy. */
VideoMp3 *VideoMp3Create(const uint8_t *data, size_t size);
void VideoMp3Destroy(VideoMp3 *mp3);
/* Next decoded block, or NULL at the end of the audio. The returned block
 * is owned by the decoder until the next call. */
plm_samples_t *VideoMp3Decode(VideoMp3 *mp3);
unsigned VideoMp3SampleRate(VideoMp3 *mp3);
/* Audio minus video start time in seconds (0 when one is unknown). */
double VideoMp3StartOffset(const uint8_t *data, size_t size);

#endif
