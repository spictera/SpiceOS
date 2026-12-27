#ifndef LWIPOPTS_H
#define LWIPOPTS_H

#define NO_SYS 1
#define SYS_LIGHTWEIGHT_PROT 0
#define LWIP_SOCKET 0
#define LWIP_NETCONN 0
#define LWIP_IPV4 1
#define LWIP_IPV6 0
#define LWIP_ARP 1
#define LWIP_ETHERNET 1
#define LWIP_ICMP 1
#define LWIP_UDP 1
#define LWIP_TCP 1
#define LWIP_DHCP 1
#define LWIP_DNS 1
#define DNS_TABLE_SIZE 8
#define DNS_MAX_REQUESTS 8
#define IP_FRAG 0
#define IP_REASSEMBLY 0
#define LWIP_IGMP 0
#define LWIP_AUTOIP 0
#define LWIP_RAW 0
#define LWIP_STATS 0
#define LWIP_DEBUG 0
#define LWIP_TIMERS 1
#define LWIP_NETIF_HOSTNAME 0
#define MEM_ALIGNMENT 16
#define MEM_SIZE (64 * 1024)
#define MEMP_NUM_PBUF 16
#define PBUF_POOL_SIZE 24
#define PBUF_POOL_BUFSIZE 1600
#define MEMP_NUM_TCP_PCB 8
#define MEMP_NUM_TCP_SEG 64
#define MEMP_NUM_UDP_PCB 4
#define MEMP_NUM_SYS_TIMEOUT 16
#define TCP_MSS 1460
#define TCP_SND_BUF (8 * TCP_MSS)
#define TCP_WND (8 * TCP_MSS)
#define TCP_SND_QUEUELEN 64
#define TCP_QUEUE_OOSEQ 0
#define ARP_QUEUEING 1
#define ARP_QUEUE_LEN 4
#define LWIP_RAND() LwipRandom()

unsigned int LwipRandom(void);
unsigned short NetworkingDnsPort(void);
#define DNS_SERVER_PORT NetworkingDnsPort()

#endif