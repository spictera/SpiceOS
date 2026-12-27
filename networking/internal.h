#ifndef NETWORKING_INTERNAL_H
#define NETWORKING_INTERNAL_H
#include "service.h"
#include "devices/virtio.network/ethernet.h"
#include "lwip/tcp.h"
#include "mbedtls/ssl.h"
#include "mbedtls/x509_crt.h"
#define NET_CONNECTIONS 8
#define NET_PENDING 12
#define NET_RX_SIZE 32768u

typedef struct NetPending NetPending;
typedef struct NetConnection {
	struct tcp_pcb *pcb;
	NetPending *pending;
	uint64_t handle, user, group, app;
	uint32_t rx_start, rx_count;
	uint8_t used, connected, eof, tls, shared_ca;
	int error;
	unsigned char rx[NET_RX_SIZE];
	mbedtls_ssl_context ssl;
	mbedtls_ssl_config config;
	mbedtls_x509_crt ca;
} NetConnection;
struct NetPending {
	NetworkingRequest_t *request;
	MessagePort_t *reply;
	NetConnection *connection;
	uint32_t operation, deadline;
	void *buffer;
	size_t length;
	uint8_t used, dns_wait;
	int dns_result;
	ip_addr_t address;
	uint16_t port;
	char hostname[NET_MAX_HOST+1];
};
extern EthernetLibrary_t *NetHardware;
int NetTlsInitialize(void);
int NetTlsSetup(NetConnection *c, const char *hostname, const void *pem, size_t length);
int NetTlsHandshake(NetConnection *c);
int NetTlsRead(NetConnection *c,void *data,size_t length);
int NetTlsWrite(NetConnection *c,const void *data,size_t length);
void NetTlsFree(NetConnection *c);
int NetTransportSend(void *ctx,const unsigned char *data,size_t length);
int NetTransportRead(void *ctx,unsigned char *data,size_t length);
#endif
