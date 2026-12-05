#ifndef ETHERNET_TRANSPORT_H
#define ETHERNET_TRANSPORT_H
#include <exec/types.h>
#include <stddef.h>
#define ETHERNET_LIBRARY_NAME "ethernet.library"
/* Hardware-only bridge; no IP, DNS, sockets or TLS state. */
typedef struct EthernetLibrary {
	Library_t library;
	int      (*Initialize) (void);
	int      (*GetMac)     (uint8_t *, size_t);
	int      (*Receive)    (void *, size_t);
	int      (*Send)       (const void *, size_t);
	int      (*Random)     (uint8_t *, size_t);
	uint64_t (*UnixTime)   (void);
} EthernetLibrary_t;
extern EthernetLibrary_t EthernetLibrary;
#endif
