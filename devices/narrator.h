#ifndef DEVICES_NARRATOR_H
#define DEVICES_NARRATOR_H

#include <exec/io.h>
#include <stdint.h>

#define NARRATOR_DEVICE_NAME "narrator.device"

#define NARRATOR_CMD_WRITE   1u /* Speak UTF-8/ASCII text in r->data (r->length bytes) */
#define NARRATOR_CMD_FLUSH   2u /* Abort current speech */

#endif

