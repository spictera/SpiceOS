#pragma once

#include <stddef.h>

/* Fetch one HTTP(S) URL synchronously through network.library. Returns 0 on
 * success and fills *body (heap block, caller frees with spiceOSFetchFree),
 * *length, *status and the NUL-terminated content type. Returns an HTTP_E*
 * code from SpiceOSHttp.h on failure. */
int spiceOSFetchURL(const char* url, char** body, size_t* length, unsigned* status,
	char* content_type, size_t content_type_capacity);
void spiceOSFetchFree(void* body);
