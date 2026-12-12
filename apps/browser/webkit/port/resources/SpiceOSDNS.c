#include "SpiceOSDNS.h"

#include "libraries/network_library.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>

int spiceOSResolveIPv4(const char* hostname, size_t length, uint8_t address[4])
{
    NetworkingRequest_t request = {
        .operation = NET_OP_RESOLVE,
        .timeout_ms = 15000,
    };
    if (!length || length > NET_MAX_HOST || memchr(hostname, '\0', length))
        return 0;

    NetworkLibrary_t* network = (NetworkLibrary_t*)OpenLibrary(NETWORK_LIBRARY_NAME, NETWORK_LIBRARY_VERSION);
    if (!network)
        return 0;

    memcpy(request.hostname, hostname, length);
    int status = network->Request(&request);
    CloseLibrary(&network->library);
    if (status != NET_OK)
        return 0;

    memcpy(address, request.resolved, sizeof(request.resolved));
    return 1;
}
