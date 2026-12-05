#ifndef BROWSER_DOCUMENT_H
#define BROWSER_DOCUMENT_H
#include <stddef.h>
#define BROWSER_MAX_SOURCE 32768u
#define BROWSER_MAX_RUNS 192
#define BROWSER_MAX_TEXT 16384
#define BROWSER_URL_SIZE 256
typedef enum BrowserRunKind { BROWSER_TEXT, BROWSER_HEADING, BROWSER_LINK, BROWSER_IMAGE } BrowserRunKind;
typedef struct BrowserRun { unsigned start,length; BrowserRunKind kind; char href[BROWSER_URL_SIZE]; char src[BROWSER_URL_SIZE],fallback[BROWSER_URL_SIZE],alt[128]; } BrowserRun;
typedef struct BrowserDocument {
    char text[BROWSER_MAX_TEXT],title[128];
    BrowserRun runs[BROWSER_MAX_RUNS];
    unsigned used,count; int truncated;
} BrowserDocument;
void BrowserImageSelectSource(char out[BROWSER_URL_SIZE],const unsigned char *,size_t);
int BrowserParse(BrowserDocument *,const char *,size_t);
#endif
