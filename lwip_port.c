#include "lwip_port.h"
#include "devices/virtio.network/network.h"
#include "devices/virtio.network/ethernet.h"
#include <exec/execbase.h>
#include <proto/exec.h>
static EthernetLibrary_t *ethernet;
#include "lwip/dhcp.h"
#include "lwip/dns.h"
#include "lwip/etharp.h"
#include "lwip/init.h"
#include "lwip/ip4_addr.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/timeouts.h"
#include "netif/ethernet.h"

#define QEMU_VIRT_TIMEBASE_HZ 10000000ULL

static struct netif network_interface;
static uint8_t receive_frame[VIRTIO_NET_MAX_FRAME];
static uint8_t network_ready;

u32_t sys_now(void)
{
	uint64_t ticks;
	__asm__ volatile("rdtime %0" : "=r"(ticks));
	return (u32_t)(ticks / (QEMU_VIRT_TIMEBASE_HZ / 1000));
}

unsigned int LwipRandom(void)
{
	uint32_t value = 0;
	if (ethernet->Random((uint8_t *)&value, sizeof(value)) !=
		(int)sizeof(value)) {
		return 0;
	}
	return value;
}

static err_t NetworkLinkOutput(struct netif *interface, struct pbuf *packet)
{
	(void)interface;
	if (!packet || packet->tot_len > VIRTIO_NET_MAX_FRAME) {
		return ERR_BUF;
	}
	static uint8_t transmit_frame[VIRTIO_NET_MAX_FRAME];
	u16_t copied = pbuf_copy_partial(packet, transmit_frame,
		packet->tot_len, 0);
	if (copied != packet->tot_len ||
		ethernet->Send(transmit_frame, copied) != 0) {
		return ERR_IF;
	}
	return ERR_OK;
}

static err_t InitializeNetworkInterface(struct netif *interface)
{
	interface->name[0] = 'e';
	interface->name[1] = 'n';
	interface->output = etharp_output;
	interface->linkoutput = NetworkLinkOutput;
	interface->mtu = 1500;
	interface->hwaddr_len = 6;
	interface->flags = NETIF_FLAG_BROADCAST | NETIF_FLAG_ETHARP |
		NETIF_FLAG_ETHERNET;
	return ethernet->GetMac(interface->hwaddr, sizeof(interface->hwaddr)) == 0
		? ERR_OK : ERR_IF;
}

int LwipNetworkInit(void)
{
	if (network_ready) {
		return 0;
	}
	ethernet = (EthernetLibrary_t *)OpenLibrary(ETHERNET_LIBRARY_NAME, 1);
	if (!ethernet || ethernet->Initialize() != 0) {
		return -1;
	}
	lwip_init();
	ip4_addr_t address;
	ip4_addr_t netmask;
	ip4_addr_t gateway;
	ip4_addr_set_zero(&address);
	ip4_addr_set_zero(&netmask);
	ip4_addr_set_zero(&gateway);
	if (!netif_add(&network_interface, &address, &netmask, &gateway, 0,
		InitializeNetworkInterface, ethernet_input)) {
		return -1;
	}
	netif_set_default(&network_interface);
	netif_set_up(&network_interface);
	netif_set_link_up(&network_interface);
	if (dhcp_start(&network_interface) != ERR_OK) {
		netif_remove(&network_interface);
		return -1;
	}
	network_ready = 1;
	return 0;
}

void LwipNetworkPoll(void)
{
	if (!network_ready) {
		return;
	}
	sys_check_timeouts();
	for (uint32_t packet_count = 0; packet_count < 8; packet_count++) {
		int frame_length = ethernet->Receive(receive_frame,
			sizeof(receive_frame));
		if (frame_length <= 0) {
			break;
		}
		struct pbuf *packet = pbuf_alloc(PBUF_RAW,
			(u16_t)frame_length, PBUF_POOL);
		if (!packet) {
			continue;
		}
		if (pbuf_take(packet, receive_frame, (u16_t)frame_length) != ERR_OK ||
			network_interface.input(packet, &network_interface) != ERR_OK) {
			pbuf_free(packet);
		}
	}
}

int LwipNetworkReady(void)
{
	return network_ready != 0;
}

int LwipNetworkHasIPv4(void)
{
	return network_ready &&
		ip4_addr_get_u32(netif_ip4_addr(&network_interface)) != 0;
}

struct netif *LwipNetworkInterface(void)
{
	return network_ready ? &network_interface : 0;
}
static unsigned short dns_port=53;
unsigned short NetworkingDnsPort(void) { return dns_port; }
void LwipNetworkSetDnsPort(unsigned short port) { dns_port=port; }
