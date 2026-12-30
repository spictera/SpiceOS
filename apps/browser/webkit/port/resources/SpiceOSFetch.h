#pragma once

#include "SpiceOSHttp.h"

/* Fetch() uses HttpTransport.subresource, whose MIME allowlist excludes
 * binary fonts. The separate native font transport is not used by WebCore. */
enum { SpiceOSFetchSupportsRemoteFonts = 0 };

/* On success result contains the final URL after redirects. The caller owns
 * the response body and releases it with spiceOSFetchFree. */
int spiceOSFetchURL(const char* url, char** body, HttpResult* result);
int spiceOSFetchWithPrefix(const char*, char**, HttpResult*, HttpPrefix);
int spiceOSFetchSpeculative(const char*, char**, HttpResult*);
void spiceOSFetchFree(void* body);

/* Only the renderer invokes these hooks. A successful enqueue takes one
 * handle reference until completion. A null result denotes failure, and
 * abandon releases the reference without entering a discarded page. */
typedef void (*SpiceFetchComplete)(void*, char*, const HttpResult*, int abandon);
typedef int (*SpiceFetchEnqueue)(const char*, void*, SpiceFetchComplete, int image);
extern SpiceFetchEnqueue spiceOSFetchEnqueue;

void spiceOSPoolEnable(void);
void spiceOSPoolSweep(int shutdown);
void spiceOSPoolStats(unsigned* reused, unsigned* retries);
