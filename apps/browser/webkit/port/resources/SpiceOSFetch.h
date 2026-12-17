#pragma once

#include "SpiceOSHttp.h"

/* On success result contains the final URL after redirects. The caller owns
 * the response body and releases it with spiceOSFetchFree. */
int spiceOSFetchURL(const char* url, char** body, HttpResult* result);
void spiceOSFetchFree(void* body);
