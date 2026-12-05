#ifndef DEVICES_AUDIO_H
#define DEVICES_AUDIO_H

#include <exec/io.h>
#include <stdint.h>

#define AUDIO_DEVICE_NAME   "ahi.device"
#define AUDIO_DRIVER_NAME   "platform.audio"

/* Kommandon för BeginIO / DoIO */
#define AUDIO_CMD_WRITE         1u /* Spela upp PCM-buffert (16-bit signed stereo, 44.1 kHz) */
#define AUDIO_CMD_FLUSH         2u /* Stoppa och rensa pågående uppspelning */
#define AUDIO_CMD_DRAIN         4u /* Wait until queued PCM has played. */
#define AUDIO_CMD_SET_VOL       3u /* Sätt volym (offset: 0 = tyst, 65536 = max) */

#define AUDIO_CMD_PAUSE         5u /* Preserve queued PCM and current DMA position. */
#define AUDIO_CMD_RESUME        6u
#define AUDIO_CMD_POSITION      8u /* actual: played frames; offset: submitted frames;length: DMA active. */
/* Unit 1 is a non-exclusive mixer control handle; it cannot submit PCM. */
#define AUDIO_CONTROL_UNIT      1u
#define AUDIO_CONTROL_FLAG      0x8000u
#define AUDIO_CMD_GET_MASTER    9u /* offset: volume 0..65536, length: muted */
#define AUDIO_CMD_SET_MASTER    10u
#define AUDIO_CMD_SET_BUFFERING 7u /* offset: queue depth, 2..24 PCM blocks. */

/* Independent AC97 microphone, signed stereo PCM16 at 48 kHz.
 * Each read returns one 20 ms block (3840 bytes). */
#define AUDIO_CAPTURE_UNIT 2u
#define AUDIO_CAPTURE_FLAG 0x4000u
#define AUDIO_CMD_CAPTURE 11u
#define AUDIO_CMD_START 12u /* Start a partially filled output queue without draining. */
#define AUDIO_CAPTURE_FRAMES 960u

#endif

