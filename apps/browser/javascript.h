#ifndef BROWSER_JAVASCRIPT_H
#define BROWSER_JAVASCRIPT_H
#include <dom/dom.h>
#include "http.h"
typedef struct BrowserScripts BrowserScripts;
BrowserScripts *BrowserScriptsCreate(dom_document *,const char *page_url,const char *base);
/* Run blocking classic scripts before first paint. External defer/async scripts
 * are queued until BrowserScriptsNext; async requests currently run in order. */
int BrowserScriptsNextBlocking(BrowserScripts *,char url[HTTP_URL_SIZE]);
/* Finish queued scripts and dispatch DOMContentLoaded/load. */
int BrowserScriptsNext(BrowserScripts *,char url[HTTP_URL_SIZE]);
void BrowserScriptsLoaded(BrowserScripts *,const char *,size_t,const char *final_url,int failed);
int BrowserScriptsPoll(BrowserScripts *);
int BrowserScriptsClick(BrowserScripts *,dom_node *);
int BrowserScriptsTimedOut(const BrowserScripts *);
int BrowserScriptsActive(const BrowserScripts *);
int BrowserScriptsNextData(BrowserScripts *,char url[HTTP_URL_SIZE]);
const HttpScriptHeaders *BrowserScriptsDataHeaders(const BrowserScripts *);
void BrowserScriptsDataLoaded(BrowserScripts *,const HttpResult *,const char *body);
void BrowserScriptsDestroy(BrowserScripts *);
#endif
