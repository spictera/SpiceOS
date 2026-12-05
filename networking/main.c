#include <devices/platform.serial/uart.h>
#include "internal.h"
#include "lwip_port.h"
#include "networking/settings.h"
#include "workbench/identity.h"
#include "lwip/dns.h"
#include "lwip/dhcp.h"
#include "lwip/netif.h"
#include "lwip/pbuf.h"
#include "lwip/sys.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>

EthernetLibrary_t *NetHardware;
static NetConnection connections[NET_CONNECTIONS];
static NetPending pending[NET_PENDING];
static uint64_t generation;
static int ready;
static unsigned settings_flags=NET_SETTING_ENABLED|NET_SETTING_DHCP;
void uart_puts(const char *text)
{
	SerialWriteText(text);
}
static int Can(const void *p,size_t n,size_t perms)
{
	if (!p || !__builtin_cheri_tag_get(p) || __builtin_cheri_sealed_get(p) ||
		(__builtin_cheri_perms_get(p)&perms)!=perms) return 0;
	uint64_t a=__builtin_cheri_address_get(p),b=__builtin_cheri_base_get(p);
	size_t length=__builtin_cheri_length_get(p);
	return a>=b && a-b<=length && n<=length-(a-b);
}

static int Hostname(char *out,const char *in)
{
	for(size_t i=0;i<=NET_MAX_HOST;i++) 
	{
		if(!in[i]) 
		{
			out[i]=0;
			return i!=0;
		}
		unsigned char ch=in[i];
		if (!((ch>='a'&&ch<='z')||(ch>='A'&&ch<='Z')||(ch>='0'&&ch<='9')||ch=='.'||ch=='-')) return 0;
		out[i]=ch;
	}
	return 0;
}

static void Finish(NetPending *p,int result,size_t bytes,int tls_error)
{
	NetworkingRequest_t *r=p->request;
	if(p->connection && p->connection->pending==p) p->connection->pending=NULL;
	if(r) 
	{
		r->result     = result;
		r->transferred = bytes;
		r->tls_error   = tls_error;

		if(result && p->operation==NET_OP_CONNECT) r->connection=0;

		r->message.reply_port = p->reply;

		ReplyMsg(&r->message);
	}
	p->request=NULL;p->connection=NULL;
	/* lwIP retains the DNS callback argument. Keep timed-out DNS slots until
	 * its callback completes, rather than reusing one for a different caller. */
	if(!p->dns_wait) memset(p,0,sizeof(*p));
}

static void Drop(NetConnection *c)
{
	if(c->pcb) 
	{
		tcp_arg(c->pcb,NULL);
		tcp_err(c->pcb,NULL);
		tcp_recv(c->pcb,NULL);
		tcp_abort(c->pcb);
		c->pcb=NULL;
	}

	NetTlsFree(c);
	memset(c,0,sizeof(*c));
}

static err_t Received(void *arg,struct tcp_pcb *pcb,struct pbuf *packet,err_t error)
{
	NetConnection *c=arg;(void)pcb;
	if(!c) 
	{
		if(packet)pbuf_free(packet);
		return ERR_OK;
	}

	if(!packet) 
	{
		c->eof = 1;
		return ERR_OK;
	}

	if(error!=ERR_OK) 
	{
		pbuf_free(packet);
		c->error = NET_EIO;
		return ERR_OK;
	}

	if(packet->tot_len>NET_RX_SIZE-c->rx_count) return ERR_MEM;

	uint32_t end   = (c->rx_start+c->rx_count)%NET_RX_SIZE;
	uint32_t first = NET_RX_SIZE-end;

	if(first>packet->tot_len) first = packet->tot_len;

	pbuf_copy_partial(packet,c->rx+end,first,0);

	if(first<packet->tot_len) pbuf_copy_partial(packet,c->rx,packet->tot_len-first,first);

	c->rx_count += packet->tot_len;
	pbuf_free(packet);
	return ERR_OK;
}

static void Lost(void *arg,err_t error)
{ 
	NetConnection *c=arg;
	(void)error;
	if(c)
	{
		c->pcb   = NULL;
		c->error = NET_EIO;
	} 
}

static void Attach(NetConnection *c)
{ 
	tcp_arg(c->pcb,c);
	tcp_recv(c->pcb,Received);
	tcp_err(c->pcb,Lost); 
}

static err_t Connected(void *arg,struct tcp_pcb *pcb,err_t error)
{ 
	NetConnection *c=arg;
	(void)pcb;

	if(c)
	{
		c->connected = error == ERR_OK;
		c->error     = error == ERR_OK?0:NET_EIO;
	}
	return ERR_OK; 
}

int NetTransportSend(void *arg,const unsigned char *data,size_t n)
{
	NetConnection *c = arg;

	if(!c->pcb || c->error) return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	if(n>tcp_sndbuf(c->pcb)) n=tcp_sndbuf(c->pcb);
	if(!n) return MBEDTLS_ERR_SSL_WANT_WRITE;

	err_t result = tcp_write(c->pcb,data,(u16_t)n,TCP_WRITE_FLAG_COPY);

	if(result == ERR_MEM) return MBEDTLS_ERR_SSL_WANT_WRITE;
	if(result != ERR_OK)  return MBEDTLS_ERR_SSL_INTERNAL_ERROR;

	tcp_output(c->pcb);
	return (int)n;
}

int NetTransportRead(void *arg,unsigned char *data,size_t n)
{
	NetConnection *c = arg;

	if(c->error)     return MBEDTLS_ERR_SSL_INTERNAL_ERROR;
	if(!c->rx_count) return c->eof?0:MBEDTLS_ERR_SSL_WANT_READ;
	if(n>c->rx_count) n=c->rx_count;

	size_t first = NET_RX_SIZE-c->rx_start;if(first>n)first=n;
	memcpy(data,c->rx+c->rx_start,first);memcpy(data+first,c->rx,n-first);
	c->rx_start = (c->rx_start+n)%NET_RX_SIZE;c->rx_count-=n;

	if(c->pcb) tcp_recved(c->pcb,(u16_t)n);

	return (int)n;
}
static void Resolved(const char *name,const ip_addr_t *address,void *arg)
{
	(void)name;
	NetPending *p = arg;

	if(!p->used || !p->dns_wait) return;

	p->dns_wait = 0;

	if(!p->request) 
	{
		memset(p,0,sizeof(*p));
		return;
	}

	p->dns_result = address?NET_OK:NET_EDNS;

	if(address) p->address=*address;
}

static void Config(NetworkIPv4Config_t *out)
{
	const struct netif *n = LwipNetworkInterface();
	const ip4_addr_t *values[] = {
		netif_ip4_addr(n),
		netif_ip4_netmask(n),
		netif_ip4_gw(n),
		ip_2_ip4(dns_getserver(0))
	};

	uint8_t *dest[] = {
		out->address,
		out->netmask,
		out->gateway,
		out->dns
	};

	for(size_t i = 0;i < 4;i++) 
	{
		uint32_t a = ip4_addr_get_u32(values[i]);
		for(size_t j = 0;j < 4;j++)dest[i][j] = (uint8_t)(a>>(8*j));
	}
}

static void Dispatch(Message_t *message)
{
	uint64_t user = 0,group = 0,app = 0;
	int authenticated = GetMessageCredentials(message,&user,&group,&app);
	const size_t rw   = __CHERI_CAP_PERMISSION_PERMIT_LOAD__|__CHERI_CAP_PERMISSION_PERMIT_STORE__;
	const size_t caps = __CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__|__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__;

	if(!Can(message,sizeof(*message),rw|caps)) return;

	NetworkingRequest_t *r = message->payload;

	if(!Can(r,sizeof(*r),rw|caps) || __builtin_cheri_address_get(r)!=__builtin_cheri_address_get(message)) 
	{
		ReplyMsg(message);
		return;
	}
	NetPending temporary = {
		.request   = r,
		.reply     = message->reply_port,
		.operation = r->operation
	};
	r->transferred = 0;
	r->tls_error   = 0;

	if(!authenticated) 
	{
		Finish(&temporary,NET_EACCESS,0,0);
		return;
	}
	if(r->version != NETWORKING_PROTOCOL_VERSION) {
		Finish(&temporary,NET_EINVAL,0,0);
		return;
	}
	if(r->operation == NET_OP_GET_SETTINGS)
	{
		r->flags=settings_flags;
		if(ready)
		{
			Config(&r->config);

			if(netif_is_link_up(LwipNetworkInterface())) r->flags|=NET_STATE_LINK;
			if((settings_flags&NET_SETTING_ENABLED) && LwipNetworkHasIPv4()) r->flags|=NET_STATE_IPV4;
		}
		Finish(&temporary,ready?NET_OK:NET_ENOTREADY,0,0);

		return;
	}
	if(r->operation == NET_OP_SET_SETTINGS)
	{
		if(user != 0 && !(user == WORKBENCH_USER_ID && group == WORKBENCH_GROUP_ID && app == WORKBENCH_APPLICATION_ID))
		{
			Finish(&temporary,NET_EACCESS,0,0);
			return;
		}
		if(!ready)
		{
			Finish(&temporary,NET_ENOTREADY,0,0);
			return;
		}
		if(r->flags&~(NET_SETTING_ENABLED|NET_SETTING_DHCP) ||
			(!(r->flags&NET_SETTING_DHCP)&&!WB_ValidIPv4Config(&r->config)))
		{
			Finish(&temporary,NET_EINVAL,0,0);
			return;
		}

		/* DNS callbacks retain pending slots until completion. Do not mutate
		 * addressing underneath outstanding lookups. Other I/O is cancelled. */

		for(size_t i = 0;i < NET_PENDING;i++)
			if(pending[i].used && pending[i].dns_wait)
			{
				Finish(&temporary,NET_EBUSY,0,0);
				return;
			}
		for(size_t i = 0;i < NET_PENDING;i++)
			if(pending[i].used) Finish(&pending[i],NET_ECLOSED,0,0);
		for(size_t i = 0;i < NET_CONNECTIONS;i++)
			if(connections[i].used) Drop(&connections[i]);

		struct netif *n = LwipNetworkInterface();
		dhcp_stop(n);
		netif_set_down(n);
		ip4_addr_t address,mask,gateway;
		ip4_addr_set_zero(&address);
		ip4_addr_set_zero(&mask);
		ip4_addr_set_zero(&gateway);

		if(!(r->flags&NET_SETTING_DHCP))
		{
			IP4_ADDR(&address,r->config.address[0],r->config.address[1],r->config.address[2],r->config.address[3]);
			IP4_ADDR(&mask,r->config.netmask[0],r->config.netmask[1],r->config.netmask[2],r->config.netmask[3]);
			IP4_ADDR(&gateway,r->config.gateway[0],r->config.gateway[1],r->config.gateway[2],r->config.gateway[3]);
		}
		netif_set_addr(n,&address,&mask,&gateway);
		settings_flags = r->flags;

		if(settings_flags&NET_SETTING_ENABLED)
		{
			netif_set_up(n);
			if(settings_flags&NET_SETTING_DHCP)
			{
				if(dhcp_start(n) != ERR_OK)
				{
					settings_flags &= ~NET_SETTING_ENABLED;
					netif_set_down(n);
					Finish(&temporary,NET_EIO,0,0);
					return;
				}
			}
			else
			{
				ip_addr_t dns;
				IP_ADDR4(&dns,r->config.dns[0],r->config.dns[1],r->config.dns[2],r->config.dns[3]);
				dns_setserver(0,&dns);
				LwipNetworkSetDnsPort(53);
			}
		}
		uart_puts("networking.service: settings applied\r\n");
		Finish(&temporary,NET_OK,0,0);
		
		return;
	}
	if(!ready || !(settings_flags&NET_SETTING_ENABLED) || !LwipNetworkHasIPv4()) 
	{
		Finish(&temporary,NET_ENOTREADY,0,0);
		return;
	}
	if(r->operation == NET_OP_STATUS) 
	{
		Config(&r->config);
		Finish(&temporary,NET_OK,0,0);
		return;
	}
	if(r->operation == NET_OP_SET_DNS) 
	{
		if(user != 0) 
		{
			Finish(&temporary,NET_EACCESS,0,0);
			return;
		}

		if(!r->port || !r->config.dns[0] || r->config.dns[0]>=224) 
		{
			Finish(&temporary,NET_EINVAL,0,0);
			return;
		}

		for(size_t i = 0;i < NET_PENDING;i++) 		
			if(pending[i].used && pending[i].dns_wait) 
			{
				Finish(&temporary,NET_EBUSY,0,0);return;
			}

		ip_addr_t server;
		IP_ADDR4(&server,r->config.dns[0],r->config.dns[1],r->config.dns[2],r->config.dns[3]);
		dns_setserver(0,&server);
		LwipNetworkSetDnsPort(r->port);
		Finish(&temporary,NET_OK,0,0);
		return;
	}

	if(r->operation<NET_OP_RESOLVE || r->operation>NET_OP_CLOSE || r->flags&~NET_FLAG_TLS || r->timeout_ms>120000) 
	{
		Finish(&temporary,NET_EINVAL,0,0);return;
	}

	NetPending *p = NULL;
	for(size_t i = 0;i < NET_PENDING;i++)
		if(!pending[i].used)
		{
			p = &pending[i];
			break;
		}

	if(!p)
	{
		Finish(&temporary,NET_ENOSPC,0,0);
		return;
	}

	*p = temporary;
	p->used     = 1;
	p->deadline = sys_now()+(r->timeout_ms?r->timeout_ms:10000);
	p->buffer   = r->buffer;
	p->length   = r->length;
 	p->port     = r->port;

	if(r->operation == NET_OP_RESOLVE || r->operation == NET_OP_CONNECT) 
	{
		if(!Hostname(p->hostname,r->hostname) || (r->operation == NET_OP_CONNECT&&!r->port)) 
		{
			Finish(p,NET_EINVAL,0,0);
			return;
		}
		if(r->operation == NET_OP_CONNECT) 
		{
			NetConnection *c = NULL;
			for(size_t i = 0;i < NET_CONNECTIONS;i++)
				if(!connections[i].used)
				{
					c=&connections[i];
					break;
				}
			if(!c || generation >= UINT64_MAX/256) 
			{
				Finish(p,NET_ENOSPC,0,0);
				return;
			}

			memset(c,0,sizeof(*c));c->used=1;
			c->handle     = (++generation<<8)|(uint64_t)(c-connections+1);
			c->user       = user;
			c->group      = group;
			c->app        = app;
			c->pending    = p;
			p->connection = c;

			if(r->flags&NET_FLAG_TLS) 
			{
				if(!r->ca_length || r->ca_length>NET_MAX_CA || !Can(r->ca_pem,r->ca_length,__CHERI_CAP_PERMISSION_PERMIT_LOAD__)) 
				{
					Finish(p,NET_EINVAL,0,0);Drop(c);return;
				}
				int error = NetTlsSetup(c,p->hostname,r->ca_pem,r->ca_length);
				if(error)
				{
					Finish(p,NET_ETLS,0,error);
					Drop(c);
					return;
				}
			}
		}
		p->dns_wait = 1;
		err_t result = dns_gethostbyname(p->hostname,&p->address,Resolved,p);

		if(result!=ERR_INPROGRESS) 
		{
			p->dns_wait = 0;
			p->dns_result = result == ERR_OK?NET_OK:NET_EDNS;
		}
	} 
	else 
	{
		NetConnection *c = NULL;
		for(size_t i = 0;i < NET_CONNECTIONS;i++)
			if(connections[i].used&&connections[i].handle==r->connection)
			{
				c = &connections[i];
				break;
			}

		if(!c || c->user != user || c->group != group || c->app != app)
		{
			Finish(p,NET_EACCESS,0,0);
			return;
		}

		if(c->pending)
		{
			Finish(p,NET_EBUSY,0,0);
			return;
		}

		if(r->operation != NET_OP_CLOSE && (!p->length || p->length>NET_MAX_IO ||
			!Can(p->buffer,p->length,r->operation == NET_OP_READ?__CHERI_CAP_PERMISSION_PERMIT_STORE__:__CHERI_CAP_PERMISSION_PERMIT_LOAD__))) 
		{
			Finish(p,NET_EINVAL,0,0);
			return;
		}
		p->connection = c;
		c->pending    = p;
	}
}

static void Pump(NetPending *p)
{
	if(!p->used || !p->request) return;

	NetConnection *c=p->connection;

	if((int32_t)(sys_now()-p->deadline)>=0)
 	{
		Finish(p,NET_ETIMEOUT,0,0);
		if(c)Drop(c);
		return;
	}

	if(p->dns_wait) return;
	if(p->operation == NET_OP_RESOLVE) 
	{
		if(!p->dns_result) 
		{
			uint32_t a=ip4_addr_get_u32(ip_2_ip4(&p->address));
			for(int i=0;i<4;i++)p->request->resolved[i]=(uint8_t)(a>>(8*i));
		}
		Finish(p,p->dns_result,0,0);
		return;
	}

	if(c->error)
	{
		Finish(p,c->error,0,0);
		Drop(c);
		return;
	}

	if(p->operation==NET_OP_CONNECT) 
	{
		if(p->dns_result)
		{
			Finish(p,NET_EDNS,0,0);
			Drop(c);
			return;
		}

		if(!c->pcb) 
		{
			c->pcb=tcp_new();
			if(!c->pcb)
			{
				Finish(p,NET_ENOSPC,0,0);
				Drop(c);
				return;
			}

			Attach(c);
			if(tcp_connect(c->pcb,&p->address,p->port,Connected)!=ERR_OK)
			{
				Finish(p,NET_EIO,0,0);
				Drop(c);
				return;
			}
			return;
		}
		if(!c->connected) return;
		if(c->tls) 
		{
			int result = NetTlsHandshake(c);
			if(result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE) return;
			if(result || mbedtls_ssl_get_verify_result(&c->ssl)) 
			{
				Finish(p,NET_ETLS,0,result);
				Drop(c);
				return;
			}
		}
		p->request->connection=c->handle;
		Finish(p,NET_OK,0,0);
		return;
	}

	if(p->operation == NET_OP_CLOSE) 
	{
		if(c->tls) 
		{
			int result = mbedtls_ssl_close_notify(&c->ssl);
			if(result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE) return;
		}
		if(c->pcb) 
		{
			tcp_arg(c->pcb,NULL);
			tcp_err(c->pcb,NULL);
			tcp_recv(c->pcb,NULL);
			err_t result = tcp_close(c->pcb);
			if(result == ERR_MEM) 
			{
				Attach(c);
				return;
			}
			c->pcb=NULL;
		}
		Finish(p,NET_OK,0,0);
		Drop(c);
		return;
	}

	int result;
	if(p->operation == NET_OP_READ) 
		result = c->tls ? NetTlsRead(c,p->buffer,p->length) : NetTransportRead(c,p->buffer,p->length);
	else result = c->tls ? NetTlsWrite(c,p->buffer,p->length) : NetTransportSend(c,p->buffer,p->length);
	if(result == MBEDTLS_ERR_SSL_WANT_READ || result == MBEDTLS_ERR_SSL_WANT_WRITE) return;
	if(result == MBEDTLS_ERR_SSL_PEER_CLOSE_NOTIFY) result=0;
	if(result<0)
	{
		Finish(p,c->tls?NET_ETLS:NET_EIO,0,result);
		Drop(c);
		return;
	}
	Finish(p,NET_OK,result,0);
}

static void Idle(void)
{
	/* A service must block its task, not park a hart with runnable work. */
	static volatile uint32_t idle_word;
	uint64_t now;__asm__ volatile("rdtime %0":"=r"(now));
	WaitWordUntil(&idle_word,0,now+50000); /* 5 ms RX/lwIP polling. */
}

void main(void)
{
	MessagePort_t *port=CurrentServicePort();
	NetHardware = (EthernetLibrary_t *)OpenLibrary(ETHERNET_LIBRARY_NAME,1);
	ready=port && NetHardware && !LwipNetworkInit() && !NetTlsInitialize();
	uart_puts(ready?"networking.service: DHCP, DNS, TCP/IP and TLS ready\r\n":"networking.service: initialization failed\r\n");
	int announced=0;
	for(;;) 
	{
		if(ready)LwipNetworkPoll();
		if(ready && !announced && LwipNetworkHasIPv4())
		{
			announced=1;
			uart_puts("networking.service: DHCP address acquired\r\n");
		}

		for(int i = 0;i < 8;i++)
		{
			Message_t *m=GetMsg(port);
			if(!m)break;
			Dispatch(m);
		}

		for(size_t i = 0;i < NET_PENDING;i++)Pump(&pending[i]);
		Idle();
	}
}
