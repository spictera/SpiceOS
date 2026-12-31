#ifdef TEST_WEBCORE_HTTP
	#include "../webkit/port/resources/SpiceOSHttp.h"
	#include "../webkit/port/resources/SpiceOSGzip.h"
#else
	#include "../http.h"
	#include "../gzip.h"
#endif

#include "gzip_fixtures.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int connect_error;
static const char *responses[8];
static size_t response_sizes[8];
static unsigned char encoded[HTTP_ENCODED_LIMIT];
static unsigned calls,closes;
static size_t pos;
static char sent[4096];
static char body[HTTP_BODY_LIMIT+1];
static HttpResult result;

static int Connect(void *p,const HttpURL *u)
{
	(void)p;
	assert(u->port);
	calls++;
	pos = 0;
	return connect_error;
}

static int Read(void *p,void *out,size_t cap)
{
	(void)p;
	const char *s = responses[calls-1];
	size_t n = (response_sizes[calls-1] ? response_sizes[calls-1] : strlen(s)) - pos;

	if(n > 3) n = 3;
	if(n > cap) n = cap;

	memcpy(out,s + pos,n);
	pos += n;
	return (int)n;
}

static int Write(void *p,const void *data,size_t n)
{
	(void)p;
	if(n > 7) n = 7;

	size_t used = strlen(sent);
	assert(used + n < sizeof(sent));
	memcpy(sent + used,data,n);
	sent[used + n] = 0;

	return (int)n;
}

static void Close(void *p)
{
	(void)p;
	closes++;
}

#ifdef TEST_WEBCORE_HTTP
static int pool_enabled;
static unsigned recycled;
static void Recycle(void *context,const HttpURL *url)
{
	(void)context;
	assert(!strcmp(url->host,"example.com"));
	++recycled;
}

static HttpPrefix observe;
static size_t observed;
static int DecodedPrefix(const char *data,size_t length)
{
	assert(data && length > observed);
	observed = length;
	return 1;
}
static int Prefix(const char *data,size_t length)
{
	assert(length > observed && length <= 9 && !memcmp(data,"abcdefghi",length));
	observed = length;
	return length < 5;
}
#endif

static int FetchBytes(const void *reply,size_t length)
{
	memset(responses,0,sizeof(responses));
	memset(response_sizes,0,sizeof(response_sizes));
	responses[0] = reply;
	response_sizes[0] = length;
	calls = closes = 0;
	sent[0] = 0;
	HttpTransport io = {
#ifdef TEST_WEBCORE_HTTP
		.prefix           = observe,
		.recycle          = pool_enabled ? Recycle : NULL,
#endif
		.connect          = Connect,
		.read             = Read,
		.write            = Write,.
		close             = Close,
		.encoded          = encoded,
		.encoded_capacity = sizeof(encoded)
	};
	int e = HttpFetch(&io,"http://example.com/a/index.html",body,HTTP_BODY_LIMIT,&result);
	assert(closes == calls);

	return e;
}

static int Fetch(const char *reply)
{
	return FetchBytes(reply,strlen(reply));
}

static void TestScriptData(void)
{
	const char *success="HTTP/1.1 204 No Content\r\nAccess-Control-Allow-Origin: *\r\n"
	                    "Access-Control-Allow-Headers: x-origin-url, X-App-Id\r\n\r\n";
	const char *response="HTTP/1.1 403 Forbidden\r\nAccess-Control-Allow-Origin: https://site.test\r\n"
	                     "Content-Type: application/json\r\nContent-Length: 2\r\n\r\n{}";
	const char *url="https://api.test/settings",*origin="https://Site.test:443/doc";
	HttpScriptHeaders headers = {
	    .app_id = "public-id",
	    .origin_url = "https://site.test/doc"
	};
	HttpTransport io = {
		.connect = Connect,
		.read    = Read,
		.write   = Write,
		.close   = Close
	};
	memset(response_sizes,0,sizeof(response_sizes));
	responses[0] = success;
	responses[1] = response;
	calls = closes = 0;
	sent[0] = 0;
	assert(!HttpFetchScriptData(&io,url,origin,&headers,body,HTTP_BODY_LIMIT,&result));
	assert(calls == 2 && closes==2 && result.status == 403 && result.length == 2 && !memcmp(body,"{}",2));
	assert(strstr(sent,"OPTIONS /settings HTTP/1.1\r\n") && strstr(sent,"Origin: https://site.test\r\n"));
	assert(strstr(sent,"Access-Control-Request-Headers: x-app-id, x-origin-url\r\n"));
	char *get = strstr(sent,"GET /settings HTTP/1.1\r\n");
	assert(get && strstr(get,"x-app-id: public-id\r\n"));
	assert(!strstr(sent,"Cookie:")&&!strstr(sent,"Authorization:"));
	
	responses[0]="HTTP/1.1 204 No Content\r\nAccess-Control-Allow-Origin: *\r\n"
	             "Access-Control-Allow-Headers: x-app-id\r\n\r\n";
	calls = closes = 0;
	sent[0] = 0;
	assert(HttpFetchScriptData(&io,url,origin,&headers,body,HTTP_BODY_LIMIT,&result) == HTTP_ECORS);
	assert(calls == 1 && closes == 1 && !strstr(sent,"GET /settings"));
	responses[0] = success;
	responses[1] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\n{}";
	calls = closes = 0;
	sent[0] = 0;
	assert(HttpFetchScriptData(&io,url,origin,&headers,body,HTTP_BODY_LIMIT,&result) == HTTP_ECORS);
	assert(calls == 2 && closes == 2 && result.length == 0);
	strcpy(headers.app_id,"id\r\nInjected: yes");
	calls = closes = 0;
	assert(HttpFetchScriptData(&io,url,origin,&headers,body,HTTP_BODY_LIMIT,&result) == HTTP_EURL && calls == 0);
}

static void Resolve(const char *ref,const char *expected)
{
	char out[HTTP_URL_SIZE];
	assert(HttpResolveURL("https://example.com/a/b/index?q",ref,out) == 0);
	assert(!strcmp(out,expected));
}

static int Grow(void *context,int compressed,char **buffer,size_t *capacity,size_t minimum)
{
	(void)context;
	(void)compressed;
	size_t next = *capacity * 2;

	if(next < minimum) next = minimum;

	char *p = realloc(*capacity ? *buffer : NULL,next+1);

	if(!p)return HTTP_ELIMIT;

	*buffer = p;
	*capacity = next;
	return 0;
}

#ifdef TEST_WEBCORE_HTTP
static size_t last_used, reserve_used_calls;
static int GrowUsed(void *context,int compressed,char **buffer,size_t *capacity,size_t used,size_t minimum)
{
	(void)context;
	(void)compressed;
	assert(used <= *capacity);
	last_used = used;
	reserve_used_calls++;
	int e = Grow(context,compressed,buffer,capacity,minimum);
	if(!e && context)((char **)context)[compressed] = *buffer;
	return e;
}
#endif

static char *grown[2];
static unsigned body_growths;
static int GrowTracked(void *context,int compressed,char **buffer,size_t *capacity,size_t minimum)
{
	if(!compressed)
	{
		body_growths++;
		if(context && body_growths == 1)return HTTP_ELIMIT;
	}
	int e = Grow(context,compressed,buffer,capacity,minimum);
	if(!e)grown[compressed] = *buffer;
	return e;
}

static void TestImageRequest(void)
{
	static const char wire[] = "HTTP/1.1 200 OK\r\nContent-Type: image/png\r\nContent-Length: 4\r\n\r\na\0bc";
	responses[0] = wire;
	response_sizes[0] = sizeof(wire) - 1;
	calls = closes = 0;
	sent[0] = 0;
	HttpTransport io = {
		.image   = 1,
		.connect = Connect,
		.read    = Read,
		.write   = Write,
		.close   = Close
	};
	assert(HttpFetch(&io,"http://example.com/picture",body,HTTP_BODY_LIMIT,&result) == 0);
	assert(result.length == 4 && !memcmp(body,"a\0bc",4));
#ifdef TEST_WEBCORE_HTTP
	assert(strstr(sent,"Accept: image/png, image/jpeg, image/webp, image/gif\r\n"));
	static const char webp[] = "HTTP/1.1 200 OK\r\nContent-Type: image/webp\r\nContent-Length: 4\r\n\r\na\0bc";
	static const char gif[] = "HTTP/1.1 200 OK\r\nContent-Type: image/gif\r\nContent-Length: 4\r\n\r\na\0bc";
	for(int mode = 0; mode < 2; ++mode)
	{
		io.image = !mode;
		io.subresource = mode;
		for(int i = 0; i < 2; ++i)
		{
			responses[0] = i ? gif : webp;
			response_sizes[0] = (i ? sizeof(gif) : sizeof(webp)) - 1;
			calls = closes = 0;
			sent[0] = 0;
			assert(!HttpFetch(&io,"http://example.com/picture",body,HTTP_BODY_LIMIT,&result));
			assert(strstr(sent,"image/webp, image/gif"));
			assert(result.length == 4 && !memcmp(body,"a\0bc",4));
		}
	}
	io.image = 1;
	io.subresource = 0;
#else
	assert(strstr(sent,"Accept: image/png, image/jpeg\r\n"));
#endif
	responses[0] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 0\r\n\r\n";
	response_sizes[0] = 0;
	calls = closes = 0;
	sent[0] = 0;
	assert(HttpFetch(&io,"http://example.com/picture",body,HTTP_BODY_LIMIT,&result) == HTTP_ECONTENT);
	puts("PASS: image-only MIME negotiation and binary bodies with embedded NUL bytes");
}

static void TestFontRequest(void)
{
	static const char wire[] = "HTTP/1.1 200 OK\r\nContent-Type: font/ttf\r\nContent-Length: 4\r\n\r\na\0bc";
	responses[0] = wire;
	response_sizes[0] = sizeof(wire) - 1;
	calls = closes = 0;
	sent[0] = 0;
	HttpTransport io = {
		.font    = 1,
		.connect = Connect,
		.read    = Read,
		.write   = Write,	
		.close   = Close
	};
	assert(!HttpFetch(&io,"https://example.com/font",body,HTTP_BODY_LIMIT,&result));
	assert(result.length == 4 && !memcmp(body,"a\0bc",4) && strstr(sent,"Accept: font/ttf"));
	responses[0] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 0\r\n\r\n";
	response_sizes[0] = 0;
	calls = closes = 0;
	sent[0] = 0;
	assert(HttpFetch(&io,"https://example.com/font",body,HTTP_BODY_LIMIT,&result) == HTTP_ECONTENT);
	puts("PASS: font MIME negotiation, binary data and HTML-as-font rejection");
}

static void TestScriptRequest(void)
{
	responses[0] = "HTTP/1.1 200 OK\r\nContent-Type: application/javascript; charset=utf-8\r\nContent-Length: 3\r\n\r\nx=1";
	response_sizes[0] = 0;
	calls = closes = 0;
	sent[0] = 0;
	HttpTransport io = {
		.script  = 1,
		.connect = Connect,
		.read    = Read,
		.write   = Write,
		.close   = Close
	};
	assert(!HttpFetch(&io,"https://example.com/code.js",body,HTTP_BODY_LIMIT,&result));
	assert(result.length == 3 && !memcmp(body,"x=1",3) && strstr(sent,"Accept: text/javascript, application/javascript"));
	responses[0] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 0\r\n\r\n";
	calls = closes = 0;
	sent[0] = 0;
	assert(HttpFetch(&io,"https://example.com/code.js",body,HTTP_BODY_LIMIT,&result) == HTTP_ECONTENT);
	puts("PASS: JavaScript MIME negotiation and HTML-as-script rejection");
}

static void TestStyleRequest(void)
{
	responses[0] = "HTTP/1.1 200 OK\r\nContent-Type: text/css; charset=UTF-8\r\nContent-Length: 3\r\n\r\na{}";
	response_sizes[0] = 0;
	calls = closes = 0;
	sent[0] = 0;
	HttpTransport io = {
		.stylesheet = 1,
		.connect    = Connect,
		.read       = Read,
		.write      = Write,
		.close      = Close
	};
	assert(!HttpFetch(&io,"http://example.com/style.css",body,HTTP_BODY_LIMIT,&result));
	assert(result.length == 3 && !memcmp(body,"a{}",3) && strstr(sent,"Accept: text/css\r\n"));
	responses[0] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 0\r\n\r\n";
	calls = closes = 0;
	sent[0] = 0;
	assert(HttpFetch(&io,"http://example.com/style.css",body,HTTP_BODY_LIMIT,&result) == HTTP_ECONTENT);
	puts("PASS: explicit stylesheet MIME negotiation and HTML-as-CSS rejection");
}

static void TestGrowth(void)
{
	const size_t size = 256 * 1024;
	char *wire = malloc(size + 128);
	for(unsigned framing = 0;framing < 3;framing++)
	{
		int n = snprintf(wire,128,"HTTP/1.1 200 OK\r\n%s",framing == 1 ? "Transfer-Encoding: chunked\r\n\r\n40000\r\n" :
			framing == 2 ? "\r\n" :
			"Content-Length: 262144\r\n\r\n");
		memset(wire + n,'x',size);
		size_t length = n + size;

		if(framing == 1)
		{
			memcpy(wire + length,"\r\n0\r\n\r\n",7);
			length += 7;
		}
		responses[0] = wire;
		response_sizes[0] = length;
		calls = closes = 0;
		sent[0] = 0;
		grown[0] = malloc(33);
		grown[1] = NULL;
		HttpTransport io = {
			.connect = Connect,
			.read    = Read,
			.write   = Write,
			.close   = Close,
			.reserve = GrowTracked
		};
		assert(HttpFetch(&io,"http://example.com/",grown[0],32,&result) == 0);
		assert(!grown[1]);
		assert(result.length==size && grown[0][size-1] == 'x' && calls == 1 && closes == 1);
		free(grown[0]);
	}
	free(wire);
	for(unsigned i = 0;i < sizeof(gzip_http_cases) / sizeof(gzip_http_cases[0]); i++)
	{
		const GzipHttpCase *test = &gzip_http_cases[i];

		if(strcmp(test->name,"expansion_limit"))continue;

		responses[0] = (const char *)test->wire;
		response_sizes[0] = test->size;
		calls = closes = 0;
		sent[0] = 0;
		grown[0] = malloc(33);
		body_growths = 0;
		grown[1] = malloc(17);
		HttpTransport io = {
			.connect          = Connect,
			.read             = Read,
			.write            = Write,
			.close            = Close,
			.encoded          = (unsigned char *)grown[1],
			.encoded_capacity = 16,
			.reserve          = GrowTracked
		};
		assert(HttpFetch(&io,"http://example.com/",grown[0],32,&result) == 0);
		assert(result.length == 32769 && grown[0][32768] == 'x');
		assert(body_growths == 1);
#ifdef TEST_WEBCORE_HTTP
		/* The native fetcher lends a single detection byte until the
		 * first reserve. The gzip hint should allocate output once. */
		free(grown[0]);
		free(grown[1]);
		grown[0] = grown[1] = NULL;
		io.encoded = NULL;
		io.encoded_capacity = 0;
		char empty = 0;
		calls = closes = body_growths = 0;
		sent[0] = 0;
		assert(!HttpFetch(&io,"http://example.com/",&empty,0,&result));
		assert(body_growths == 1 && grown[0] && grown[1]);
		assert(result.length == 32769 && grown[0][32768] == 'x');
		for(int lazy = 0; lazy <= 1; ++lazy)
		{
			free(grown[0]);
			free(grown[1]);
			grown[0] = malloc(33);
			grown[1] = lazy ? NULL : malloc(17);
			io.encoded = (unsigned char *)grown[1];
			io.encoded_capacity = lazy ? 0 : 16;
			io.prefix = DecodedPrefix;
			observed = calls = closes = 0;
			sent[0] = 0;
			assert(!HttpFetch(&io,"http://example.com/",grown[0],32,&result));
			assert(grown[1] && observed == 32769 && observed == result.length);
			for(size_t j=0;j<observed;j++)assert(grown[0][j] == 'x');
		}
		io.prefix = NULL;
		io.encoded_capacity = 16;
#endif
		/* Reject the speculative reservation and require normal growth
		 * to recover using the original buffer. */
		free(grown[0]);
		free(grown[1]);
		calls = closes = body_growths = 0;
		sent[0] = 0;
		grown[0] = malloc(33);
#ifdef TEST_WEBCORE_HTTP
		grown[1] = NULL;
		io.encoded_capacity = 0;
#else
		grown[1] = malloc(17);
#endif
		io.encoded = (unsigned char *)grown[1];
		io.context = &body_growths;
		assert(HttpFetch(&io,"http://example.com/",grown[0],32,&result) == 0);
		assert(body_growths > 1 && result.length == 32769 && grown[0][32768] == 'x');
		free(grown[0]);
		free(grown[1]);
	}
#ifdef TEST_WEBCORE_HTTP
		/* Verify reserve_used passes used==0 on initial Content-Length reserve. */
		{
			grown[0] = malloc(33);
			static const char cl[] = "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 64\r\n\r\n"
				"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef";
			responses[0] = cl;
			response_sizes[0] = sizeof(cl) - 1;
			calls = closes = reserve_used_calls = 0;
			last_used = 999;
			sent[0] = 0;
			HttpTransport io_used = {
				.context      = grown,
				.connect      = Connect,
				.read         = Read,
				.write        = Write,
				.close        = Close,
				.reserve_used = GrowUsed
			};
			assert(!HttpFetch(&io_used, "http://example.com/", grown[0], 32, &result));
			assert(reserve_used_calls == 1 && last_used == 0 && result.length == 64);
			free(grown[0]);
		}
		/* Verify >256-byte image URLs, image/jpg alias, and image/svg+xml are accepted. */
		{
			char long_url[400];
			memset(long_url, 'a', sizeof(long_url));
			memcpy(long_url, "http://example.com/img/", 23);
			strcpy(long_url + 340, ".jpg");
			static const char jpg[] = "HTTP/1.1 200 OK\r\nContent-Type: image/jpg\r\nContent-Length: 4\r\n\r\na\0bc";
			responses[0] = jpg;
			response_sizes[0] = sizeof(jpg) - 1;
			calls = closes = 0;
			sent[0] = 0;
			HttpTransport io_img = {
				.image   = 1,
				.connect = Connect,
				.read    = Read,
				.write   = Write,
				.close   = Close
			};
			assert(!HttpFetch(&io_img, long_url, body, HTTP_BODY_LIMIT, &result));
			assert(result.length == 4 && !memcmp(body, "a\0bc", 4));
			static const char svg[] = "HTTP/1.1 200 OK\r\nContent-Type: image/svg+xml\r\nContent-Length: 6\r\n\r\n<svg/>";
			responses[0] = svg;
			response_sizes[0] = sizeof(svg) - 1;
			calls = closes = 0;
			sent[0] = 0;
			assert(!HttpFetch(&io_img, "http://example.com/logo.svg", body, HTTP_BODY_LIMIT, &result));
			assert(result.length == 6 && !memcmp(body, "<svg/>", 6));
		}
#endif
	puts("PASS: growing Content-Length, chunked, close-delimited and gzip buffers beyond initial capacities");
}

int main(void)
{
#ifdef TEST_WEBCORE_HTTP
	// Speculation must never follow a redirect, even to another HTTP origin.
	HttpTransport speculative = { 
		.connect     = Connect, 
		.read        = Read, 
		.write       = Write, 
		.close       = Close, 
		.no_redirect = 1 
	};
	responses[0] = "HTTP/1.1 302 Found\r\nLocation: https://other.test/x.css\r\n\r\n";
	assert(HttpFetch(&speculative,"http://example.com/a.css",body,HTTP_BODY_LIMIT,&result) == HTTP_EREDIRECT);
	assert(calls == 1 && closes == 1);
	pool_enabled = 1;
	assert(!Fetch("HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok"));
	assert(recycled == 1 && strstr(sent,"Connection: keep-alive\r\n"));
	assert(!Fetch("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\nX-T: x\r\n\r\n"));
	assert(recycled == 2);
	assert(!Fetch("HTTP/1.1 200 OK\r\nConnection: keep-alive, CLOSE\r\nContent-Length: 2\r\n\r\nok"));
	assert(!Fetch("HTTP/1.0 200 OK\r\nContent-Length: 2\r\n\r\nok"));
	assert(!Fetch("HTTP/1.1 200 OK\r\n\r\nok"));
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Length: 5\r\n\r\nok") == HTTP_EPROTOCOL);
	assert(Fetch("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2\r\nok\r\n0\r\n") == HTTP_EPROTOCOL);
	assert(recycled == 2);
	pool_enabled = 0;
	puts("PASS: reusable HTTP/1.1 framing, close, EOF and truncation");
	observe = Prefix;
	const char *framed[] = {
		"Content-Length: 9\r\n\r\nabcdefghi",
		"Transfer-Encoding: chunked\r\n\r\n3\r\nabc\r\n6\r\ndefghi\r\n0\r\n\r\n",
		"\r\nabcdefghi"
	};
	for(size_t i=0;i<3;i++)
	{
		char wire[200];
		snprintf(wire,sizeof(wire),"HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n%s",framed[i]);
		observed = 0;
		assert(!Fetch(wire) && observed >= 5 && observed < 9);
		assert(result.length == 9 && !memcmp(body,"abcdefghi",9));
	}
	observed = 0;
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 9\r\n\r\nabc") == HTTP_EPROTOCOL);
	assert(observed == 3);
	observed = 0;
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Encoding: gzip\r\n\r\nabcdefghi") == HTTP_EGZIP);
	assert(!observed);
	observe = NULL;
	puts("PASS: provisional HTML delivery, cancellation, truncation and invalid gzip rejection");
#endif
	HttpURL u;assert(!HttpParseURL("https://example.com:8443?x#y",&u));
	assert(u.tls && u.port == 8443 && !strcmp(u.target,"/?x"));
	const char *bad[] = {
		"http://a:0/",
		"http://a:65536/",
		"http://a:12x/",
		"http://user@a/",
		"http://[::1]/",
		"http://a/\r\nInjected:yes",
		"ftp://a/",
		"http:///x",
		"http://a\\x/"
	};
	for(size_t i = 0;i < sizeof(bad) / sizeof(bad[0]);i++)
		assert(HttpParseURL(bad[i],&u) == HTTP_EURL);
	Resolve("../next?x=1#part","https://example.com/a/next?x=1");
	Resolve("/root","https://example.com/root");
	Resolve("?new","https://example.com/a/b/index?new");
	Resolve("//other.test/path","https://other.test/path");
	Resolve("#part","https://example.com/a/b/index?q");
	Resolve(".","https://example.com/a/b/");
	Resolve("..","https://example.com/a/");
	Resolve("/a//b","https://example.com/a//b");
	assert(!Fetch("HTTP/1.1 200 OK\r\nContent-Type: text/html\r\nContent-Length: 5\r\n\r\nhello"));
	assert(result.length == 5 && !memcmp(body,"hello",5));
	assert(strstr(sent,"GET /a/index.html HTTP/1.1\r\n") && strstr(sent,"Host: example.com\r\n") && strstr(sent,"Accept-Encoding: gzip, identity"));
	assert(!Fetch("HTTP/1.1 100 Continue\r\n\r\nHTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n2;foo=bar\r\nhe\r\n3\r\nllo\r\n0\r\nX-End: yes\r\n\r\n"));
	assert(result.length == 5 && !memcmp(body,"hello",5));
	assert(!Fetch("HTTP/1.0 200 OK\r\n\r\nhello") && result.length == 5);
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Length: 6\r\n\r\nhello") == HTTP_EPROTOCOL);
	assert(Fetch("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\nContent-Length: 5\r\n\r\n") == HTTP_EPROTOCOL);
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Length: 5\r\nContent-Length: 6\r\n\r\nhello!") == HTTP_EPROTOCOL);
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\n\r\n") == HTTP_EGZIP);
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Type: image/png\r\n\r\n") == HTTP_ECONTENT);
	assert(Fetch("HTTP/1.1 404 Not Found\r\nContent-Length: 0\r\n\r\n") == HTTP_ESTATUS && result.status == 404);
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Length: 32769\r\n\r\n") == HTTP_ELIMIT);
	assert(Fetch("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n8001\r\n") == HTTP_ELIMIT);
	assert(Fetch("HTTP/1.1 200 OK\r\nTransfer-Encoding: chunked\r\n\r\n1\r\nx!\n0\r\n\r\n") == HTTP_EPROTOCOL);
	calls = closes = 0;
	sent[0] = 0;
	memset(response_sizes,0,sizeof(response_sizes));
	responses[0] = "HTTP/1.1 302 Found\r\nLocation: ../final\r\nContent-Type: text/plain\r\n\r\n";
	responses[1] = "HTTP/1.1 200 OK\r\nContent-Length: 2\r\n\r\nok";
	HttpTransport io = {
		.connect = Connect,
		.read    = Read,
		.write   = Write,
		.close   = Close
	};
	assert(!HttpFetch(&io,"http://example.com/a/index",body,HTTP_BODY_LIMIT,&result));
	assert(calls == 2 && closes == 2 && !strcmp(result.url,"http://example.com/final"));
	calls = closes = 0;
	sent[0] = 0;
	memset(response_sizes,0,sizeof(response_sizes));
	responses[0] = "HTTP/1.1 302 Found\r\nLocation: http://example.com/\r\n\r\n";
	assert(HttpFetch(&io,"https://example.com/",body,HTTP_BODY_LIMIT,&result) == HTTP_EDOWNGRADE && closes == 1);
	connect_error = HTTP_EIO;
	assert(Fetch("") == HTTP_EIO && closes == 1);
	connect_error = 0;
	assert(Fetch("HTTP/1.1 200 OK\r\nContent-Encoding: gzip\r\nContent-Length: 65537\r\n\r\n") == HTTP_ELIMIT);

	for(unsigned i = 0;i < sizeof(gzip_http_cases) / sizeof(gzip_http_cases[0]);i++) 
	{
		const GzipHttpCase *test = &gzip_http_cases[i];
#ifdef TEST_WEBCORE_HTTP
		observed = 0;
		observe = DecodedPrefix;
		assert(FetchBytes(test->wire,test->size) == test->expected);
		if(!test->expected)
		{
			assert(result.length == test->decoded && observed == result.length);
			assert(!memcmp(body,test->text,result.length));
		}
		observe = NULL;
#endif
		int e = FetchBytes(test->wire,test->size);

		if(e != test->expected)
		{
			fprintf(stderr,"gzip HTTP case %s returned %d, expected %d\n",test->name,e,test->expected);
			return 1;
		}
		if(!e)
		{
			assert(result.length == test->decoded);
			if(test->text)
				assert(!memcmp(body,test->text,result.length));
		}
	}

	size_t used;
	for(size_t n = 0;n < sizeof(gzip_optional);n++)
		assert(BrowserGzipDecode(gzip_optional,n,body,HTTP_BODY_LIMIT,&used) != 0);
	unsigned char corrupt[sizeof(gzip_optional)+4];
	memcpy(corrupt,gzip_optional,sizeof(gzip_optional));
	corrupt[sizeof(gzip_optional)-8]^=1;
	assert(BrowserGzipDecode(corrupt,sizeof(gzip_optional),body,HTTP_BODY_LIMIT,&used) == HTTP_EGZIP);
	memcpy(corrupt,gzip_optional,sizeof(gzip_optional));
	corrupt[sizeof(gzip_optional)-4]^=1;
	assert(BrowserGzipDecode(corrupt,sizeof(gzip_optional),body,HTTP_BODY_LIMIT,&used) == HTTP_EGZIP);
	memcpy(corrupt,gzip_optional,sizeof(gzip_optional));corrupt[3]|=0x20;
	assert(BrowserGzipDecode(corrupt,sizeof(gzip_optional),body,HTTP_BODY_LIMIT,&used) == HTTP_EGZIP);
	memcpy(corrupt,gzip_optional,sizeof(gzip_optional));
	corrupt[4]^=1;
	assert(BrowserGzipDecode(corrupt,sizeof(gzip_optional),body,HTTP_BODY_LIMIT,&used) == HTTP_EGZIP);
	memcpy(corrupt,gzip_optional,sizeof(gzip_optional));
	memset(corrupt+sizeof(gzip_optional),'x',4);
	assert(BrowserGzipDecode(corrupt,sizeof(corrupt),body,HTTP_BODY_LIMIT,&used) == HTTP_EGZIP);

	/* Exercise malformed streams with a small output bound under sanitizers. */

	unsigned seed = 12345;
	for(unsigned i = 0;i < 3000;i++) 
	{
		memcpy(corrupt,gzip_optional,sizeof(gzip_optional));
		seed = seed * 1664525 + 1013904223;
		size_t at = seed % sizeof(gzip_optional);
		corrupt[at]^=(1u<<((seed>>16)&7));
		BrowserGzipDecode(corrupt,sizeof(gzip_optional),body,128,&used);
	}
	TestGrowth();
	TestImageRequest();
	TestScriptRequest();
	TestStyleRequest();
	TestFontRequest();
	TestScriptData();
	puts("PASS: gzip stored/fixed/dynamic blocks, optional headers, CRC/size checks, truncation, concatenation and expansion limits");
	puts("PASS: fragmented HTTP reads/writes, URL resolution, framing, chunking, redirects and rejection limits");
}
