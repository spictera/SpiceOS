#ifndef BROWSER_HTTP_H
#define BROWSER_HTTP_H
#include <stddef.h>
#include <stdint.h>
#define HTTP_URL_SIZE 512
#define HTTP_BODY_LIMIT 32768 /* Initial capacity; fixed-buffer callers retain this bound. */
#define HTTP_ENCODED_LIMIT 65536
#define HTTP_OK 0
#define HTTP_EURL -20
#define HTTP_EIO -21
#define HTTP_EPROTOCOL -22
#define HTTP_ELIMIT -23
#define HTTP_ECONTENT -24
#define HTTP_ESTATUS -25
#define HTTP_EREDIRECT -26
#define HTTP_EDOWNGRADE -27
#define HTTP_ETIMEOUT -28
#define HTTP_EGZIP -29
#define HTTP_ECORS -30
typedef struct HttpURL { 
	char host[254],target[HTTP_URL_SIZE],authority[HTTP_URL_SIZE]; 
	uint16_t port; 
	int tls; 
} HttpURL;

/* Transport owns one connection. read/write return byte counts or negative errors. */
/* Borrowed cumulative HTML prefix. Never retain the pointer across reads.
 * Return zero to stop observing. The final HTTP result may still fail. */
typedef int (*HttpPrefix)(const char *,size_t);
typedef struct HttpTransport {
	void *context;
	int subresource; /* WebCore CSS, classic scripts and binary images. */
	int script; /* Classic JavaScript MIME types only. */
	int stylesheet; /* Stylesheet request: text/css rather than HTML. */
	int font; /* Binary font resource, validated by the native font decoder. */
	int image; /* PNG/JPEG request: binary body, image MIME types only. */
	int (*connect)(void *,const HttpURL *);
	int (*read)(void *,void *,size_t);
	int (*write)(void *,const void *,size_t);
	void (*close)(void *);
	unsigned char *encoded;
	size_t encoded_capacity;
	/* With reserve, encoded and encoded_capacity may both start at zero.
	 * Optional growth; preserve existing bytes and reserve capacity+1 bytes.
	 * The callback owns and tracks the updated buffer; body is passed by value. */
	int (*reserve)(void *,int encoded,char **buffer,size_t *capacity,size_t minimum);
	/* Optional growth with exact valid prefix length; skips copying unused
	 * tail bytes (and skips copying entirely when used == 0). */
	int (*reserve_used)(void *,int encoded,char **buffer,size_t *capacity,size_t used,size_t minimum);
	HttpPrefix prefix;
	int no_redirect;
	/* Optional ownership transfer after a fully framed HTTP/1.1 GET.
	 * close still runs and must tolerate a transferred connection. */
	void (*recycle)(void *, const HttpURL *);
	int (*retry_stale)(void *);
} HttpTransport;

typedef struct HttpResult { 
	char url[HTTP_URL_SIZE]; 
	char content_type[96],encoding[32]; 
	size_t length; 
	unsigned status; 
	int error; 
} HttpResult;

typedef struct HttpScriptHeaders {
	char app_id[129],anonymous_id[129],origin_url[HTTP_URL_SIZE];
} HttpScriptHeaders;

int HttpParseURL(const char *,HttpURL *);
int HttpResolveURL(const char *base,const char *reference,char out[HTTP_URL_SIZE]);

/* body must cover cap+1 bytes, reserving one byte for expansion detection. */

int HttpFetch(const HttpTransport *,const char *,char *,size_t,HttpResult *);

/* Credential-free script GET with bounded custom headers. */

int HttpFetchScriptData(const HttpTransport *,const char *url,const char *document_url, const HttpScriptHeaders *,char *,size_t,HttpResult *);
const char *HttpErrorText(int);
#endif
