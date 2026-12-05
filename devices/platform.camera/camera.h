#ifndef SPICEOS_CAMERA_H
#define SPICEOS_CAMERA_H

#define CAMERA_DEVICE_NAME  "camera.device"
#define CAMERA_WIDTH        80
#define CAMERA_HEIGHT       60
#define CAMERA_FRAME_BYTES  (CAMERA_WIDTH * CAMERA_HEIGHT)
#define CAMERA_SHARED_BYTES 8192
/* Shared mailbox: little-endian sequence at byte 0, capture request at
 * byte 4, and one packed GRAY8 frame at byte 8. Odd sequences are in flight. */

/* Optional QEMU companion output. r->length is 0 to stop or 1 to mirror. */
#define CAMERA_CMD_MIRROR   0x100u

/* Optional host recognition. actual carries a new action or zero, length
 * reports whether the host recognizer is available. Frame offset is preserved. */
#define CAMERA_CMD_GESTURE  0x101u
#define CAMERA_CMD_GESTURE_STATUS 0x102u
#define CAMERA_GESTURE_STATUS_OFFSET (CAMERA_SHARED_BYTES - 20)
#define CAMERA_GESTURE_AVAILABLE_OFFSET (CAMERA_SHARED_BYTES - 16)
#define CAMERA_GESTURE_EVENT_OFFSET (CAMERA_SHARED_BYTES - 12)
enum CameraGesture {
	CAMERA_GESTURE_NONE, 
	CAMERA_GESTURE_UP, 
	CAMERA_GESTURE_DOWN,
	CAMERA_GESTURE_LEFT, 
	CAMERA_GESTURE_RIGHT, 
	CAMERA_GESTURE_CLOCKWISE,
	CAMERA_GESTURE_ANTICLOCKWISE, 
	CAMERA_GESTURE_FIST, 
	CAMERA_GESTURE_PALM
};

enum CameraHandStatus {
	CAMERA_HAND_UNKNOWN, 
	CAMERA_HAND_MISSING, 
	CAMERA_HAND_TRACKED,
	CAMERA_HAND_POINTING, 
	CAMERA_HAND_PALM, 
	CAMERA_HAND_FIST
};

/* Host voice is independent of camera capture. Unit 1 opens only when an
 * explicitly configured feeder offers local speech recognition. */
#define CAMERA_VOICE_UNIT             1u
#define CAMERA_CMD_VOICE_POLL         0x103u
#define CAMERA_VOICE_AVAILABLE_OFFSET 4864u
#define CAMERA_VOICE_REQUEST_OFFSET   4868u
#define CAMERA_VOICE_STATUS_OFFSET    4872u
#define CAMERA_VOICE_SEQUENCE_OFFSET  4876u
#define CAMERA_VOICE_TEXT_OFFSET      4880u
#define CAMERA_VOICE_TEXT_BYTES       128u

enum CameraVoiceStatus {
	CAMERA_VOICE_STARTING = 1, 
	CAMERA_VOICE_READY, 
	CAMERA_VOICE_QUIET,
	CAMERA_VOICE_SOUND, 
	CAMERA_VOICE_DECODING, 
	CAMERA_VOICE_ERROR
};

int RegisterPciCamera(void);

#endif
