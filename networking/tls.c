#include "internal.h"
#include "net_platform.h"
#include "mbedtls/ctr_drbg.h"
#include "mbedtls/x509.h"
#include <string.h>
static mbedtls_ctr_drbg_context random_state;
static int Entropy(void *ctx,unsigned char *data,size_t n)
{ 
	(void)ctx; 
	return NetHardware->Random(data,n) == (int)n?0:-1; 
}

int NetTlsInitialize(void)
{
	mbedtls_ctr_drbg_init(&random_state);
	const unsigned char name[]="ExecSG networking.service";
	return mbedtls_ctr_drbg_seed(&random_state,Entropy,NULL,name,sizeof(name)-1);
}

static int64_t Epoch(const mbedtls_x509_time *t)
{
	int y = t->year,m = t->mon;
	y -= m<=2;
	int era=y/400;
	unsigned yoe = y-era*400;
	unsigned doy = (153*(m+(m>2?-3:9))+2)/5+t->day-1;
	unsigned doe = yoe*365+yoe/4-yoe/100+doy;
	return ((int64_t)era*146097+doe-719468)*86400+t->hour*3600+t->min*60+t->sec;
}

static int Verify(void *ctx,mbedtls_x509_crt *crt,int depth,uint32_t *flags)
{
	(void)ctx;(void)depth;
	uint64_t now = NetHardware->UnixTime();
	if (now<1577836800u || now>4102444800u) *flags|=MBEDTLS_X509_BADCERT_OTHER;
	else 
	{
		if ((int64_t)now<Epoch(&crt->valid_from)) *flags|=MBEDTLS_X509_BADCERT_FUTURE;
		if ((int64_t)now>Epoch(&crt->valid_to)) *flags|=MBEDTLS_X509_BADCERT_EXPIRED;
	}
	if(*flags) 
	{
		extern void uart_puts(const char *);
		char line[240],subject[128];
		size_t used=0;
		const mbedtls_x509_name *name=&crt->subject;

		for(;name;name = name->next)if(name->oid.len == 3 && name->oid.p[0] == 0x55 && name->oid.p[1] == 4 && name->oid.p[2] == 3) 
		{
			used = name->val.len<sizeof(subject)-1?name->val.len:sizeof(subject)-1;
			memcpy(subject,name->val.p,used);break;
		}
		subject[used] = 0;
		NetSnprintf(line,sizeof(line),"networking.service: certificate depth %d CN %s flags %u UTC %llu\r\n",depth,subject,(unsigned)*flags,(unsigned long long)now);
		uart_puts(line);
	}
	return 0; /* Never clear the library's signature, trust or hostname flags. */
}

/* Only the networking service task drives TLS. Cache one parsed trust
 * bundle, never a verification result. A connection pins the chain until
 * its SSL configuration has been released. */
static struct {
	unsigned char *pem;
	size_t length;
	unsigned users;
	mbedtls_x509_crt chain;
} roots;

static int LoadRoots(NetConnection *c,const void *pem,size_t length)
{
	/* Compare and parse the same private snapshot of the caller's bytes. */
	unsigned char *copy = NetCalloc(1,length+1);
	if(!copy) return -1;
	memcpy(copy,pem,length);
	if(roots.pem && roots.length == length && !memcmp(roots.pem,copy,length))
	{
		NetFree(copy);
		++roots.users;
		c->shared_ca = 1;
		return 0;
	}

	/* A different caller must never inherit the active trust store. */
	if(roots.users)
	{
		int result = mbedtls_x509_crt_parse(&c->ca,copy,length+1);
		NetFree(copy);
		return result;
	}
	if(roots.pem)
	{
		mbedtls_x509_crt_free(&roots.chain);
		NetFree(roots.pem);
		roots.pem = NULL;
	}
	mbedtls_x509_crt_init(&roots.chain);
	int result = mbedtls_x509_crt_parse(&roots.chain,copy,length+1);
	if(result)
	{
		mbedtls_x509_crt_free(&roots.chain);
		NetFree(copy);
		return result;
	}
	roots.pem = copy;
	roots.length = length;
	roots.users = 1;
	c->shared_ca = 1;
	return 0;
}

int NetTlsSetup(NetConnection *c,const char *host,const void *pem,size_t length)
{
	mbedtls_ssl_init(&c->ssl); mbedtls_ssl_config_init(&c->config); mbedtls_x509_crt_init(&c->ca);
	c->tls = 1;
	int result = LoadRoots(c,pem,length);
	if(result) return result;

	result = mbedtls_ssl_config_defaults(&c->config,MBEDTLS_SSL_IS_CLIENT,MBEDTLS_SSL_TRANSPORT_STREAM,MBEDTLS_SSL_PRESET_DEFAULT);

	if (result) return result;

	mbedtls_ssl_conf_authmode(&c->config,MBEDTLS_SSL_VERIFY_REQUIRED);
	mbedtls_ssl_conf_ca_chain(&c->config,c->shared_ca ? &roots.chain : &c->ca,NULL);
	mbedtls_ssl_conf_verify(&c->config,Verify,NULL);
	mbedtls_ssl_conf_rng(&c->config,mbedtls_ctr_drbg_random,&random_state);
	result = mbedtls_ssl_setup(&c->ssl,&c->config);

	if (!result) result=mbedtls_ssl_set_hostname(&c->ssl,host);
	if (!result) mbedtls_ssl_set_bio(&c->ssl,c,NetTransportSend,NetTransportRead,NULL);

	return result;
}

int NetTlsHandshake(NetConnection *c)
{
	int result = mbedtls_ssl_handshake(&c->ssl);
	if(result == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED) 
	{
		extern void uart_puts(const char *);
		uint32_t flags = mbedtls_ssl_get_verify_result(&c->ssl);
		char text[11] = "0x00000000";
		for(unsigned i = 0;i < 8;i++)text[9-i] = "0123456789abcdef"[(flags>>(i*4))&15];
		uart_puts("networking.service: TLS certificate flags ");
		uart_puts(text);uart_puts("\r\n");
	}
	return result;
}

int NetTlsRead(NetConnection *c,void *p,size_t n) 
{ 
	return mbedtls_ssl_read(&c->ssl,p,n); 
}

int NetTlsWrite(NetConnection *c,const void *p,size_t n) 
{ 
	return mbedtls_ssl_write(&c->ssl,p,n); 
}

void NetTlsFree(NetConnection *c)
{
	if (!c->tls) return;
	mbedtls_ssl_free(&c->ssl); 
	mbedtls_ssl_config_free(&c->config); 
	mbedtls_x509_crt_free(&c->ca); 
	if(c->shared_ca)
	{
		--roots.users;
		c->shared_ca = 0;
	}
	c->tls = 0;
}
