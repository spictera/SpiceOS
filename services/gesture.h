#ifndef SPICEOS_GESTURE_H
#define SPICEOS_GESTURE_H

#include <devices/platform.camera/camera.h>
#include <exec/io.h>

typedef enum {
	GESTURE_NONE, 
	GESTURE_CAST, 
	GESTURE_UNCAST, 
	GESTURE_PREVIOUS, 
	GESTURE_NEXT,
	GESTURE_LOUDER, 
	GESTURE_QUIETER, 
	GESTURE_MUTE, 
	GESTURE_PLAY_PAUSE
} GestureAction;

typedef struct {
	IORequest_t camera;
	uint8_t background[CAMERA_FRAME_BYTES], frame[CAMERA_FRAME_BYTES];
	uint8_t mask[CAMERA_FRAME_BYTES];
	uint16_t component[CAMERA_FRAME_BYTES];
	struct { int x, y; } path[32];
	GestureAction pose;
	unsigned count, stable, open, calibrated, latched, background_frames, absent, pose_frames;
	unsigned host_recognition, hand_status;
} GestureService;

int GestureStart(GestureService *service);
int GestureMirror(GestureService *service, int enabled);
void GestureStop(GestureService *service);
GestureAction GesturePoll(GestureService *service);

#endif
