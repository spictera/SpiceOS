#ifndef SPICEOS_VIDEO_PLAYER_H
#define SPICEOS_VIDEO_PLAYER_H

#include <stdint.h>

enum {
	VIDEO_STOPPED,
	VIDEO_LOADING,
	VIDEO_PLAYING,
	VIDEO_FINISHED,
	VIDEO_ERROR,
	VIDEO_PAUSED
};

enum {
	VIDEO_ERROR_FILE=1,
	VIDEO_ERROR_FORMAT,
	VIDEO_ERROR_AUDIO,
	VIDEO_ERROR_WRITE
};

typedef struct VideoPlayerStatus
{
	unsigned state,
	error,track,
	frames,serial, duration, width, height, rate, fps100, aspect100;
} VideoPlayerStatus;

int VideoPlayerInit(void (*log)(const char *));
int VideoPlayerPlay(const char *path,unsigned track);
void VideoPlayerStop(void);
void VideoPlayerVolume(unsigned percent);
VideoPlayerStatus VideoPlayerGetStatus(void);

void VideoPlayerPause(void);
const uint32_t *VideoPlayerAcquireFrame(unsigned *token);
void VideoPlayerReleaseFrame(unsigned token);
#define VIDEO_WIDTH 256u
#define VIDEO_HEIGHT 144u
#endif
