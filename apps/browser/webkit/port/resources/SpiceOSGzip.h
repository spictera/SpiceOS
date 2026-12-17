#ifndef BROWSER_GZIP_H
#define BROWSER_GZIP_H
#include <stddef.h>
/* out must cover limit+1 bytes: the extra byte detects overlong expansions. */
int BrowserGzipDecode(const void *input,size_t length,void *out,size_t limit,size_t *written);
#endif
