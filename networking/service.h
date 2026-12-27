#ifndef NETWORKING_SERVICE_H
#define NETWORKING_SERVICE_H

#include <exec/ports.h>

#define NETWORKING_SERVICE_NAME     "networking.service"
#define NETWORKING_PROTOCOL_VERSION 1u

#define NET_OK         0
#define NET_EINVAL    -1
#define NET_ENOSPC    -2
#define NET_ENOTREADY -3
#define NET_EIO       -4
#define NET_ETIMEOUT  -5
#define NET_EDNS      -6
#define NET_ETLS      -7
#define NET_EACCESS   -8
#define NET_EBUSY     -9
#define NET_ECLOSED   -10
#define NET_MAX_HOST  253
#define NET_MAX_IO    16384
#define NET_MAX_CA    (256u * 1024u - 1u)
#define NET_FLAG_TLS  1u

/* GET/SET_SETTINGS flags; Wi-Fi is advertised only by a future capable driver. */

#define NET_SETTING_ENABLED 1u
#define NET_SETTING_DHCP    2u
#define NET_STATE_LINK      4u
#define NET_STATE_IPV4      8u
#define NET_STATE_WIFI      16u

typedef struct NetworkIPv4Config {
	uint8_t address[4], 
	netmask[4], 
	gateway[4], 
	dns[4];
} NetworkIPv4Config_t;

typedef enum NetworkingOperation {
	NET_OP_STATUS = 1, 
	NET_OP_RESOLVE,
	NET_OP_CONNECT,
	NET_OP_READ,
	NET_OP_WRITE,
	NET_OP_CLOSE,
	NET_OP_SET_DNS,
	NET_OP_GET_SETTINGS,
	NET_OP_SET_SETTINGS
} NetworkingOperation_t;

typedef struct NetworkingRequest {
	Message_t message;
	uint32_t version, operation, flags, timeout_ms;
	int32_t result, tls_error;
	uint64_t connection;
	uint16_t port;
	char hostname[NET_MAX_HOST + 1];
	void *buffer;
	size_t length, transferred;
	const void *ca_pem;
	size_t ca_length;
	NetworkIPv4Config_t config;
	uint8_t resolved[4];
} NetworkingRequest_t;

/* NET_OK transfers ownership until this request's message is dequeued.
 * Keep the port, request and referenced buffers alive through that reply. */
int NetworkingSubmit(MessagePort_t *port, NetworkingRequest_t *request, MessagePort_t *reply);

/* Synchronous helper. Caller retains request/buffers until the reply arrives.
 * Obtain a service port through network.library; no lwIP pointers cross IPC. */
int NetworkingCall(MessagePort_t *port, NetworkingRequest_t *request);
int NetworkingCallWithReply(MessagePort_t *port, NetworkingRequest_t *request, MessagePort_t *reply);

#endif
