#ifndef SPICEOS_MOD_PLAYER_H
#define SPICEOS_MOD_PLAYER_H

#include <stdint.h>

enum {
	MOD_STOPPED,
	MOD_LOADING,
	MOD_PLAYING,
	MOD_FINISHED,
	MOD_ERROR,
	MOD_PAUSED
};

enum {
	MOD_ERROR_FILE=1,
	MOD_ERROR_FORMAT,
	MOD_ERROR_AUDIO,
	MOD_ERROR_WRITE
};

typedef struct ModPlayerStatus 
{
	unsigned state,
	error,track,
	frames,serial;
} ModPlayerStatus;

int ModPlayerInit(void (*log)(const char *));
int ModPlayerPlay(const char *path,unsigned track);
void ModPlayerStop(void);
void ModPlayerPause(void);
uint32_t ModPlayerSpectrum(void);
void ModPlayerVolume(unsigned percent);
ModPlayerStatus ModPlayerGetStatus(void);

#endif
