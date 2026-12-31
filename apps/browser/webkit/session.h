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
	WC_OFFLINE, 
	WC_IDLE, 
	WC_LOAD, 
	WC_HIT, 
	WC_STOP, 
	WC_PAINTED, 
	WC_LINK, 
	WC_MISS, 
	WC_ERROR,
	WC_RESIZE, 
	WC_SCROLL, 
	WC_NAVIGATE, /* Fetch session.url directly, ignoring the inline HTML buffer. */
	WC_KEY, /* Deliver one key press from session.key_text to the focused page element. */
	WC_READ_TEXT, 
	WC_MORE_TEXT, 
	WC_TEXT, 
	WC_TEXT_END,
	WC_REFRESH /* Deliver queued responses and repaint the current viewport. */
};
/* Key commands understood by the renderer. Text keys carry a UTF-8 character. */
enum WebCoreKey {
	WC_KEY_TEXT      = 0, 
	WC_KEY_BACKSPACE = 1, 
	WC_KEY_DELETE    = 2, 
	WC_KEY_ENTER     = 3,
	WC_KEY_TAB       = 4, 
	WC_KEY_ESCAPE    = 5, 
	WC_KEY_LEFT      = 6, 
	WC_KEY_RIGHT     = 7,
	WC_KEY_UP        = 8, 
	WC_KEY_DOWN      = 9
};
enum WebCorePhase { 
	WC_DOCUMENT, 
	WC_PARSE, 
	WC_RESOURCE, 
	WC_LAYOUT, 
WC_PAINT 
};
/* Revision 4 reuses the inline HTML slot for text returned to Workbench.
 * Keep the record byte-aligned for the original session layout. */
#define WEBCORE_TEXT_ROWS 24
typedef struct WebCoreTextBatch {
	unsigned char count;
	struct { char text[1024], href[256]; } rows[WEBCORE_TEXT_ROWS];
} WebCoreTextBatch;
typedef struct WebCoreSession {
	unsigned state;
	int x, y;
	int width, height;
	int scroll_y, document_height;
	union { char html[32769]; WebCoreTextBatch text; };
	char url[256];
	char link[128];
	uint32_t pixels[WEBCORE_MAX_HEIGHT][WEBCORE_MAX_WIDTH];
	/* Library revision 2 extension. Keep the revision 1 prefix intact. */
	unsigned key;      /* WebCoreKey command. */
	char key_text[8];  /* NUL-terminated UTF-8 text for WC_KEY_TEXT. */
	/* Revision 3. Only atomic fields may change while a request is active. */
	unsigned plain;
	unsigned phase, requests, skip_resources;
	unsigned limited;
	/* Revision 5. Once published during WC_NAVIGATE, text is immutable
	 * until Workbench issues the next command. */
	unsigned preview_ready;
	/* Revision 6. The renderer appends immutable rows and publishes
	 * their count with release ordering, independently of text. */
	unsigned article_rows;
	WebCoreTextBatch article;
	unsigned char article_heading[WEBCORE_TEXT_ROWS];
	/* Revision 7. Publish resolved destinations only after successful
	 * response validation. Workbench never reads the in-flight url. */
	unsigned article_links_ready, cancel_render;
	char article_source[256];
	char article_links[WEBCORE_TEXT_ROWS][256];
	/* Revision 8. Workbench arms one snapshot per navigation. WebCore
	 * publishes it once and paints the final frame into pixels as usual. */
	unsigned snapshot_state;
	uint32_t *snapshot_pixels; /* width * WEBCORE_PAGE_HEIGHT, owned by Workbench */
	/* Revision 9. Workbench opts in before navigation. The renderer
	 * signals readiness without writing to pixels while Workbench owns them. */
	unsigned progressive, refresh_ready;
	/* Revision 10. Workbench selects an unpublished frame for the next
	 * command. NULL selects pixels, including for older clients. */
	uint32_t *paint_target; /* WEBCORE_MAX_HEIGHT rows, stride WEBCORE_MAX_WIDTH */
	/* Revision 11. When opted in, WebCore paints a taller band within
	 * WEBCORE_MAX_HEIGHT so scrolling inside it avoids IPC and repaints. */
	unsigned overscan;
	int paint_y, paint_height;
	/* Revision 12. Configurable overscan percentages of viewport height and
	 * optional caller-owned scrolling band buffer with tight row stride. */
	int overscan_above_pct, overscan_below_pct, scroll_dir;
	int paint_target_stride, paint_target_height;
} WebCoreSession;

enum WebCoreSnapshotState { 
	WC_SNAPSHOT_OFF, 
	WC_SNAPSHOT_REQUESTED, 
	WC_SNAPSHOT_READY 
};

#define WEBCORE_KEYBOARD_VERSION 2
#define WEBCORE_PROGRESS_VERSION 3
#define WEBCORE_TEXT_VERSION 4
#define WEBCORE_PREVIEW_VERSION 5
#define WEBCORE_ARTICLE_VERSION 6
#define WEBCORE_LINK_VERSION 7
#define WEBCORE_SNAPSHOT_VERSION 8
#define WEBCORE_REFRESH_VERSION 9
#define WEBCORE_TARGET_VERSION 10
#define WEBCORE_OVERSCAN_VERSION 11
#define WEBCORE_BAND_VERSION 12
typedef char WebCoreV3LayoutCheck[
	__builtin_offsetof(WebCoreSession, html) == 28 &&
	__builtin_offsetof(WebCoreSession, pixels) == 33184 &&
	__builtin_offsetof(WebCoreSession, key) == 3178912 ? 1 : -1];

#ifndef __cplusplus
#include <exec/types.h>
typedef struct WebCoreLibrary {
	Library_t library;
	WebCoreSession *session;
} WebCoreLibrary;
#endif
#endif
