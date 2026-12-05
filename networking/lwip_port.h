#ifndef LWIP_PORT_H
#define LWIP_PORT_H

int LwipNetworkInit(void);
void LwipNetworkSetDnsPort(unsigned short port);
void LwipNetworkPoll(void);
int LwipNetworkReady(void);
int LwipNetworkHasIPv4(void);
struct netif *LwipNetworkInterface(void);

#endif