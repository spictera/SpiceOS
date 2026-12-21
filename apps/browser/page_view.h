#ifndef BROWSER_PAGE_VIEW_H
#define BROWSER_PAGE_VIEW_H

#include "lvgl.h"
#include "fetch.h"

enum {
	PAGE_RESOURCE_DONE  = 0,
	PAGE_RESOURCE_CSS   = 1,
	PAGE_RESOURCE_IMAGE = 2,
	PAGE_RESOURCE_FONT  = 3,
	PAGE_RESOURCE_SCRIPT= 4,
	PAGE_RESOURCE_DATA  = 5,
	PAGE_RESOURCE_ERROR = -1
};

void BrowserPageClear(lv_obj_t *target);
int BrowserPageSet(lv_obj_t *viewport,const char *html,size_t length,const char *url);
int BrowserPageNext(char url[HTTP_URL_SIZE]);
int BrowserPageStartData(const char *url);
void BrowserPageResourceDone(int kind,const HttpResult *,const char *body,BrowserBitmap *);
const char *BrowserPageTitle(void);
int BrowserPageScriptsTimedOut(void);
int BrowserPageDrawn(void);
int BrowserPagePollScripts(void);
int BrowserPageTogglePlainView(void);

#endif
