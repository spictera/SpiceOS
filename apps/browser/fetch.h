#ifndef BROWSER_FETCH_H
#define BROWSER_FETCH_H
#include "http.h"
#include "image.h"
/* Single in-flight fetch; all calls except the worker itself run on the UI task. */
int BrowserFetchStart(const char *url);
int BrowserFetchBusy(void);
int BrowserFetchImageStart(const char *url);
int BrowserFetchStyleStart(const char *url);
int BrowserFetchFontStart(const char *url);
int BrowserFetchScriptStart(const char *url);
int BrowserFetchDataStart(const char *url,const char *document_url,const HttpScriptHeaders *headers);
/* Transfer decoded pixels after polling an image completion. */
BrowserBitmap *BrowserFetchTakeImage(void);
/* Completion buffer remains valid until the next Start. */
int BrowserFetchPoll(const HttpResult **result,const char **body,const char **error);
#endif
