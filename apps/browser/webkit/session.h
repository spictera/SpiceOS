#ifndef SPICEOS_WEBCORE_SESSION_H
#define SPICEOS_WEBCORE_SESSION_H

#include "frame.h"

#define WEBCORE_SESSION_NAME "webcore.preview.v3"
#define WEBCORE_MAX_WIDTH 1024
#define WEBCORE_MAX_HEIGHT 768
#define WEBCORE_PAGE_HEIGHT 480

/* One Workbench producer and one WebCore consumer. Release/acquire on
 * state transfers ownership of the inline request and result buffers. */
enum WebCoreState {
	WC_OFFLINE, WC_IDLE, WC_LOAD, WC_HIT, WC_STOP, WC_PAINTED, WC_LINK, WC_MISS, WC_ERROR,
	WC_RESIZE, WC_SCROLL, WC_NAVIGATE /* Fetch session.url directly, ignoring the inline HTML buffer. */
};
typedef struct WebCoreSession {
	unsigned state;
	int x, y;
	int width, height;
	int scroll_y, document_height;
	char html[32769];
	char url[256];
	char link[128];
	uint32_t pixels[WEBCORE_MAX_HEIGHT][WEBCORE_MAX_WIDTH];
} WebCoreSession;

#ifndef __cplusplus
#include <exec/types.h>
typedef struct WebCoreLibrary {
	Library_t library;
	WebCoreSession *session;
} WebCoreLibrary;
#endif
#endif
