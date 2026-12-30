#ifndef BROWSER_GZIP_H
#define BROWSER_GZIP_H
#include "SpiceOSHttp.h"
/* Supply one framed HTTP body range, zero for end, negative for errors. */
typedef int (*GzipRead)(void *context);
int BrowserGzipStream(const HttpTransport *,GzipRead,void *,char **,size_t *,size_t *);
/* out must cover limit+1 bytes: the extra byte detects overlong expansions. */
int BrowserGzipDecode(const void *input,size_t length,void *out,size_t limit,size_t *written);
int BrowserGzipDecodeGrow(const HttpTransport *io,const void *input,size_t length,char **body,size_t *limit,size_t *written);
#endif
