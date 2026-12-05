#ifndef SPICEOS_MP3_PLAYER_H
#define SPICEOS_MP3_PLAYER_H

#include <stdint.h>

enum {
	MP3_STOPPED,
	MP3_LOADING,
	MP3_PLAYING,
	MP3_FINISHED,
	MP3_ERROR,
	MP3_PAUSED
};

enum {
	MP3_ERROR_FILE=1,
	MP3_ERROR_FORMAT,
	MP3_ERROR_AUDIO,
	MP3_ERROR_WRITE
};

typedef struct Mp3PlayerStatus 
{
	unsigned state,
	error,track,
	frames,serial;
} Mp3PlayerStatus;

int Mp3PlayerInit(void (*log)(const char *));
int Mp3PlayerPlay(const char *path,unsigned track);
void Mp3PlayerStop(void);
void Mp3PlayerPause(void);
uint32_t Mp3PlayerSpectrum(void);
void Mp3PlayerVolume(unsigned percent);
Mp3PlayerStatus Mp3PlayerGetStatus(void);

#endif
