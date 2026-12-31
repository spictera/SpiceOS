/* Bounded HTTP/1.1 GET client. No sockets, GUI or OS dependencies in this layer. */
#include "SpiceOSHttp.h"
#include "SpiceOSGzip.h"
#include <string.h>
#include <strings.h>
#include <stdbool.h>

#define IMAGE_TYPES "image/png, image/jpeg, image/webp, image/gif"

static int ImageType(const char *type)
{
	return !strcasecmp(type,"image/png") || !strcasecmp(type,"image/jpeg")
		|| !strcasecmp(type,"image/jpg") || !strcasecmp(type,"image/webp")
		|| !strcasecmp(type,"image/gif") || !strcasecmp(type,"image/svg+xml");
}
static int Copy(char *out,size_t cap,const char *s,size_t n)
{
	if(n >= cap)return 0;

	memcpy(out,s,n);
	out[n] = 0;

	return 1;
}

static int Append(char *out,size_t cap,const char *s)
{
	size_t n = strlen(out),m = strlen(s);

	if(m >= cap - n)
		return 0;

	memcpy(out + n,s,m + 1);

	return 1;
}

static int ValidURL(const char *s)
{
	size_t n = 0;

	while(*s)
	{
		unsigned c = (unsigned char)*s++;
		if(c <= 32 || c >= 127 || c == '\\')
			return 0;

		if(++n >= HTTP_URL_SIZE)
			return 0;
	}

	return n != 0;
}

int HttpParseURL(const char *url,HttpURL *u)
{
	if(!url || !u || !ValidURL(url))
		return HTTP_EURL;

	memset(u,0,sizeof(*u));
	const char *start;

	if(!strncasecmp(url,"https://",8))
	{
		u->tls  = 1;
		u->port = 443;
		start = url + 8;
	}
	else if(!strncasecmp(url,"http://",7))
	{
		u->port = 80;
		start = url + 7;
	}
	else return HTTP_EURL;

	const char *end = start;
	while(*end && *end != '/' && *end != '?' && *end != '#') end++;

	if(end == start || !Copy(u->authority,sizeof(u->authority),start,end-start))
		return HTTP_EURL;

	const char *colon = NULL;
	for(const char *p = start;p < end;p++) 
	{
		if(*p == ':')
		{
			if(colon) return HTTP_EURL;
			colon = p;
		}
		else if(!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '.' || *p == '-'))
			return HTTP_EURL;
	}

	const char *host_end = colon ? colon : end;

	if(host_end == start || !Copy(u->host,sizeof(u->host),start,host_end-start))
		return HTTP_EURL;
	if(colon)
	{
		unsigned port = 0;
		if(colon + 1 == end)
			return HTTP_EURL;

		for(const char *p = colon + 1;p < end;p++)
		{
			if(*p < '0' || *p > '9')
				return HTTP_EURL;

			port = port * 10 + (*p - '0');

			if(port > 65535)
				return HTTP_EURL;
		}
		if(!port)
			return HTTP_EURL;

		u->port = port;
	}

	const char *fragment = end;
	while(*fragment && *fragment != '#') fragment++;

	if(end == fragment)
		strcpy(u->target,"/");
	else if(*end == '?')
	{
		strcpy(u->target,"/");
		if(!Copy(u->target + 1,sizeof(u->target) - 1,end,fragment - end))
			return HTTP_EURL;
	}
	else if(!Copy(u->target,sizeof(u->target),end,fragment - end))
		return HTTP_EURL;

	return HTTP_OK;
}

/* Dot-segment removal on paths, leaving query text and percent escapes intact. */
static void PopSegment(char *out,size_t *used)
{
	while(*used && out[*used - 1] != '/')(*used)--;

	if(*used)(*used)--;

	out[*used] = 0;
}

static int Normalize(const char *path,char *out,size_t cap)
{
	size_t length = 0;

	while(path[length] && path[length] != '?' && path[length] != '#') length++;

	size_t i = 0,used = 0;
	out[0] = 0;

	while(i < length) 
	{
		size_t left = length - i;

		if(left >= 3 && !memcmp(path + i,"../",3))
		{
			i += 3;
			continue;
		}
		if(left >= 2 && !memcmp(path + i,"./",2))
		{
			i += 2;
			continue;
		}
		if(left >= 3 && !memcmp(path + i,"/./",3))
		{
			i += 2;
			continue;
		}
		if(left == 2 && !memcmp(path + i,"/.",2))
		{
			i += 2;
			if(used + 1 >= cap)
				return 0;
			out[used++] = '/';
			break;
		}
		if(left >= 4 && !memcmp(path + i,"/../",4))
		{
			i += 3;
			PopSegment(out,&used);
			continue;
		}
		if(left == 3 && !memcmp(path + i,"/..",3))
		{
			i += 3;
			PopSegment(out,&used);
			if(used + 1 >= cap)
				return 0;

			out[used++] = '/';
			break;
		}
		if((left == 1 && path[i] == '.') || (left == 2 && !memcmp(path + i,"..",2)))
		{
			i = length;
			break;
		}

		size_t end = i + (path[i] == '/');
		while(end < length && path[end] != '/') end++;

		if(end - i >= cap - used)
			return 0;

		memcpy(out + used,path + i,end - i);
		used += end - i;
		i = end;
	}

	if(!used) out[used++] = '/';

	out[used] = 0;

	if(path[length] == '?')
	{
		const char *query = path + length,*end = query;
		while(*end && *end != '#') end++;

		if((size_t)(end-query) >= cap - used)
			return 0;

		memcpy(out + used,query,end - query);
		used += end - query;
		out[used] = 0;
	}
	return 1;
}

int HttpResolveURL(const char *base,const char *reference,char out[HTTP_URL_SIZE])
{
	HttpURL u;

	if(HttpParseURL(base,&u))
		return HTTP_EURL;
	if(!reference)
		return HTTP_EURL;

	/* Fragments identify the same fetched document; scrolling to anchors is pending. */

	if(!*reference || *reference == '#')
	{
		const char *end = base;
		while(*end && *end != '#') end++;
		return Copy(out,HTTP_URL_SIZE,base,end-base) ? 0 : HTTP_EURL;
	}
	if(!ValidURL(reference))
		return HTTP_EURL;

	const char *p = reference;
	while(*p && *p != '/' && *p != '?' && *p != '#')
	{
		if(*p == ':')
		{
			HttpURL absolute;

			if(HttpParseURL(reference,&absolute)) return HTTP_EURL;

			return Copy(out,HTTP_URL_SIZE,reference,strlen(reference)) ? 0 : HTTP_EURL;
		}
		p++;
	}

	strcpy(out,u.tls ? "https:" : "http:");

	if(reference[0] == '/' && reference[1] == '/')
		return Append(out,HTTP_URL_SIZE,reference) ? 0 : HTTP_EURL;
	if(!Append(out,HTTP_URL_SIZE,"//") || !Append(out,HTTP_URL_SIZE,u.authority))
		return HTTP_EURL;

	char path[HTTP_URL_SIZE],normalized[HTTP_URL_SIZE];
	path[0] = 0;

	if(reference[0] == '/') 
	{
		if(!Append(path,sizeof(path),reference))
			return HTTP_EURL;
	}
	else {
		size_t n = 0;
		while(u.target[n] && u.target[n] != '?') n++;

		if(reference[0] != '?')
			while(n && u.target[n - 1] != '/') n--;
		if(!Copy(path,sizeof(path),u.target,n) || !Append(path,sizeof(path),reference))
			return HTTP_EURL;
	}
	if(!Normalize(path,normalized,sizeof(normalized)) || !Append(out,HTTP_URL_SIZE,normalized))
		return HTTP_EURL;

	HttpURL check;
	return HttpParseURL(out,&check);
}

typedef struct Reader { const HttpTransport *io; unsigned char bytes[2048];size_t pos,end,budget;int error; } Reader;
static int Buffered(Reader *r)
{
	if(r->pos == r->end)
	{
		int n = r->io->read(r->io->context,r->bytes,sizeof(r->bytes));

		if(n < 0)
		{
			r->error = n;
			return 0;
		}
		if(!n)
			return 0;
		if(n > (int)sizeof(r->bytes))
		{
			r->error = HTTP_EIO;
			return 0;
		}

		r->pos = 0;
		r->end = n;
	}
	return 1;
}

static int Byte(Reader *r)
{
	return Buffered(r) ? r->bytes[r->pos++] : -1;
}

/* Consume only the requested body range. Leave chunk delimiters and
 * subsequent headers in the reader even when they share the last read. */
static int ReadBody(Reader *r,char *base,size_t offset,size_t bytes,HttpPrefix *prefix)
{
	char *out = base + offset;
	while(bytes)
	{
		/* Read large body ranges straight into their reserved destination.
		 * Keep the 2 KiB buffer for headers and small chunk boundaries. */
		if(r->pos == r->end && bytes >= sizeof(r->bytes))
		{
			size_t request = bytes < 16384 ? bytes : 16384;
			int n = r->io->read(r->io->context,out,request);
			if(n < 0)return n;
			if(!n)return HTTP_EPROTOCOL;
			if((size_t)n > request)return HTTP_EIO;
			out += n;
			bytes -= n;
		}
		else
		{
			if(!Buffered(r)) return r->error ? r->error : HTTP_EPROTOCOL;
			size_t n = r->end - r->pos;
			if(n > bytes)n = bytes;
			memcpy(out,r->bytes + r->pos,n);
			r->pos += n;
			out += n;
			bytes -= n;
		}
		if(*prefix && !(*prefix)(base,(size_t)(out-base))) *prefix = NULL;
	}
	return 0;
}

static int Line(Reader *r,char *out,size_t cap)
{
	size_t n = 0;
	int c;
	while((c = Byte(r)) >= 0)
	{
		if(!r->budget || n + 1 >= cap)
			return HTTP_ELIMIT;

		r->budget--;

		if(c == '\r')
		{
			if(!r->budget)
				return HTTP_ELIMIT;

			r->budget--;

			if(Byte(r) != '\n')
				return HTTP_EPROTOCOL;

			out[n] = 0;
			return 0;
		}

		if(c == '\n' || c == 0 || c == 127 || (c < 32 && c != '\t'))
			return HTTP_EPROTOCOL;

		out[n++] = c;
	}
	return r->error ? r->error : HTTP_EPROTOCOL;
}

static int Number(const char *p,size_t *value,unsigned base)
{
	size_t n = 0;
	int any = 0;
	for(;*p;p++)
	{
		unsigned d;
		if(*p >= '0' && *p <= '9')
			d = *p - '0';
		else if(*p >= 'a' && *p <= 'f')
			d = *p - 'a' + 10;
		else if(*p >= 'A' && *p <= 'F')
			d = *p - 'A' + 10;
		else break;
		if(d >= base)
			return HTTP_EPROTOCOL;
		if(n > (SIZE_MAX - d) / base)
			return HTTP_ELIMIT;

		n = n * base + d;
		any = 1;
	}
	if(!any)
		return HTTP_EPROTOCOL;
	if(base == 16 && *p == ';')
	{
		for(;*p;p++)
			if((unsigned char)*p < 32 || (unsigned char) *p >= 127)
				return HTTP_EPROTOCOL;
	}
	else 
	{
		while(*p == ' ' || *p == '\t')
			p++;
		if(*p)
			return HTTP_EPROTOCOL;
	}
	*value = n;
	return 0;
}

static int Reserve(const HttpTransport *io,int encoded,char **buffer,size_t *capacity,size_t used,size_t minimum)
{
	if(minimum <= *capacity) return 0;
	if(minimum == SIZE_MAX || (!io->reserve && !io->reserve_used)) return HTTP_ELIMIT;

	if(io->reserve_used)
		return io->reserve_used(io->context,encoded,buffer,capacity,used,minimum);
	return io->reserve(io->context,encoded,buffer,capacity,minimum);
}

static int HeaderToken(const char *list,const char *name)
{
	size_t size = strlen(name);
	while(*list)
	{
		while(*list == ' ' || *list == '\t') list++;
		const char *end = strchr(list,',');

		if(!end) end = list + strlen(list);

		const char *trim = end;
		while(trim > list && (trim[-1] == ' ' || trim[-1] == '\t'))
			trim--;

		if((size_t)(trim - list) == size && !strncasecmp(list,name,size))
			return 1;

		list = *end ? end + 1 : end;
	}
	return 0;
}

static const struct {
	const char *name;
	size_t offset,capacity;
} script_headers[] = {
	{"x-app-id",offsetof(HttpScriptHeaders,app_id),sizeof(((HttpScriptHeaders *)0)->app_id)},
	{"x-base44-anonymous-id",offsetof(HttpScriptHeaders,anonymous_id),sizeof(((HttpScriptHeaders *)0)->anonymous_id)},
	{"x-origin-url",offsetof(HttpScriptHeaders,origin_url),sizeof(((HttpScriptHeaders *)0)->origin_url)},
};

#define SCRIPT_HEADER_COUNT (sizeof(script_headers)/sizeof(script_headers[0]))
typedef struct {
	const char *origin;
	const HttpScriptHeaders *headers;
	unsigned required;
	int preflight;
} ScriptRequest;

/* Consume exactly one transfer range. Chunk delimiters and trailers
 * never reach the decoder, even when received in the same packet. */
typedef struct {
	Reader *reader;
	size_t left;
	int chunked,has_length,delimiter,finished;
} BodyCursor;

static int NextRange(BodyCursor *cursor)
{
	Reader *r = cursor->reader;
	if(cursor->left)return 1;
	if(!cursor->chunked)
	{
		if(cursor->has_length)return 0;
		if(!Buffered(r))return r->error;
		cursor->left = r->end - r->pos;
		return 1;
	}
	if(cursor->delimiter && (Byte(r) != '\r' || Byte(r) != '\n'))return HTTP_EPROTOCOL;
	cursor->delimiter = 1;
	char line[1024];
	r->budget = 4096;
	int e = Line(r,line,sizeof(line));
	if(e)return e;
	e = Number(line,&cursor->left,16);
	if(e || cursor->left)return e ? e : 1;
	r->budget = 4096;
	do {
		e = Line(r,line,sizeof(line));
		if(e)return e;
	} while(line[0]);
	return 0;
}

static int ReadCompressed(void *context)
{
	BodyCursor *cursor = context;
	int e = NextRange(cursor);
	if(!e)cursor->finished = 1;
	if(e <= 0)return e;
	Reader *r = cursor->reader;
	size_t n = cursor->left;
	if(n > r->io->encoded_capacity)n = r->io->encoded_capacity;
	if(n > 16384)n = 16384;
	/* Return on the first read so a short response fragment can
	 * produce preview text while the server is still sending data. */
	if(r->pos != r->end)
	{
		if(n > r->end - r->pos)n = r->end - r->pos;
		memcpy(r->io->encoded,r->bytes + r->pos,n);
		r->pos += n;
	}
	else
	{
		int count = r->io->read(r->io->context,r->io->encoded,n);
		if(count < 0)return count;
		if(!count)return HTTP_EPROTOCOL;
		if((size_t)count > n)return HTTP_EIO;
		n = (size_t)count;
	}
	cursor->left -= n;
	return (int)n;
}

static int FetchOne(const HttpTransport *io,const HttpURL *url,char *body,size_t cap,HttpResult *result,char *location,const ScriptRequest *script)
{
	char request[2048];
	strcpy(request,script && script->preflight ? "OPTIONS " : "GET ");

	if(!Append(request,sizeof(request),url->target) 
		|| !Append(request,sizeof(request)," HTTP/1.1\r\nHost: ") 
		|| !Append(request,sizeof(request),url->authority) 
		|| !Append(request,sizeof(request),"\r\nUser-Agent: ApricoteWeb/0.1\r\nAccept: ") 
		|| !Append(request,sizeof(request),script ? "*/*" : 
			io->subresource ? "text/css, text/javascript, application/javascript, " IMAGE_TYPES ", text/html, application/xhtml+xml" :
			io->script ? "text/javascript, application/javascript" : 
			io->font ? "font/ttf, font/otf, font/woff2, font/woff, application/font-sfnt, application/font-woff, application/octet-stream" : 
			io->image ? IMAGE_TYPES :
			io->stylesheet ? "text/css" : "text/html, application/xhtml+xml"))
		return HTTP_EURL;
	if(script && script->origin && (!Append(request,sizeof(request),"\r\nOrigin: ")||
		!Append(request,sizeof(request),script->origin)))
		return HTTP_EURL;
	if(script && script->preflight)
	{
		if(!Append(request,sizeof(request),"\r\nAccess-Control-Request-Method: GET\r\nAccess-Control-Request-Headers: "))
			return HTTP_EURL;
	}
	if(script)
	{
		bool first = true;
		for(unsigned i = 0;i < SCRIPT_HEADER_COUNT;i++)
			if(script->required&(1u<<i))
			{
				if(script->preflight)
				{
					if((!first && !Append(request,sizeof(request),", "))
						|| !Append(request,sizeof(request),script_headers[i].name))
						return HTTP_EURL;
				}
				else if(!Append(request,sizeof(request),"\r\n")
					|| !Append(request,sizeof(request),script_headers[i].name)
					|| !Append(request,sizeof(request),": ")
					|| !Append(request,sizeof(request),(const char *)script->headers + script_headers[i].offset))
					return HTTP_EURL;
				first=false;
			}
	}

	int persistent = !script && io->recycle;
	if(!Append(request,sizeof(request),persistent
		? "\r\nAccept-Encoding: gzip, identity\r\nConnection: keep-alive\r\n\r\n"
		: "\r\nAccept-Encoding: gzip, identity\r\nConnection: close\r\n\r\n"))
		return HTTP_EURL;

	int e = io->connect(io->context,url);

	if(e)return e;

	size_t sent = 0,total = strlen(request);
	while(sent < total)
	{
		int n = io->write(io->context,request + sent,total - sent);
		if(n <= 0 || n > (int)(total - sent))
			return n < 0 ? n : HTTP_EIO;
		sent += n;
	}
	Reader r = {
		.io     = io,
		.budget = 8192
	};
	char line[1024];
	int chunked = 0,has_length = 0,unsupported = 0,binary = 0;
	size_t length = 0;
	unsigned origins = 0,headers_allowed = 0;
	int origin_allowed = 0;

	for(unsigned interim = 0;;interim++) 
	{
		e = Line(&r,line,sizeof(line));

		if(e)return e;
		if((strncmp(line,"HTTP/1.1 ",9) && strncmp(line,"HTTP/1.0 ",9))
			|| strlen(line) < 12
			|| line[9] < '1'
			|| line[9] > '5'
			|| line[10] < '0'
			|| line[10] > '9'
			|| line[11] < '0'
			|| line[11] > '9'
			|| (line[12] && line[12] != ' '))
			return HTTP_EPROTOCOL;

		if(line[7] != '1') persistent = 0;
		result->status = (line[9] - '0') * 100 + (line[10] - '0') * 10 + line[11] - '0';
		chunked = 0;
		has_length = 0;
		unsupported = 0;
		binary = 0;
		length = 0;
		origins = 0;
		origin_allowed = headers_allowed = 0;
		location[0] = 0;
		result->content_type[0] = result->encoding[0] = 0;
		while(1) 
		{
			e = Line(&r,line,sizeof(line));

			if(e)return e;
			if(!line[0])break;

			char *colon = strchr(line,':');

			if(!colon || colon == line || line[0] == ' ' || line[0] == '\t')
				return HTTP_EPROTOCOL;

			*colon++ = 0;
			while(*colon == ' ' || *colon == '\t') colon++;
			size_t n = strlen(colon);
			while(n && (colon[n - 1] == ' ' || colon[n - 1] == '\t')) colon[--n] = 0;

			if(!strcasecmp(line,"Connection") && HeaderToken(colon,"close"))
				persistent = 0;
			else if(script && script->origin && !strcasecmp(line,"Access-Control-Allow-Origin"))
			{
				origins++;
				origin_allowed = !strcmp(colon,"*") || !strcmp(colon,script->origin);
			} 
			else if(script && script->preflight && !strcasecmp(line,"Access-Control-Allow-Headers"))
			{
				if(HeaderToken(colon,"*")) 
					headers_allowed = script->required;
				else for(unsigned i = 0;i < SCRIPT_HEADER_COUNT;i++)
					if(HeaderToken(colon,script_headers[i].name))
						headers_allowed |= 1u<<i;
			}
			else if(!strcasecmp(line,"Content-Length"))
			{
				size_t value;
				e = Number(colon,&value,10);

				if(e)return e;
				if(has_length && value != length) return HTTP_EPROTOCOL;

				has_length = 1;
				length = value;
			}
			else if(!strcasecmp(line,"Transfer-Encoding"))
			{
				if(chunked || strcasecmp(colon,"chunked"))
					return HTTP_EPROTOCOL;

				chunked = 1;
			}
			else if(!strcasecmp(line,"Content-Encoding"))
			{
				Copy(result->encoding,sizeof(result->encoding),colon,n < sizeof(result->encoding) ? n : sizeof(result->encoding) - 1);

				if(strcasecmp(colon,"identity") && strcasecmp(colon,"gzip") && strcasecmp(colon,"x-gzip"))
					unsupported = 1;
			}
			else if(!strcasecmp(line,"Content-Type")) 
			{
				Copy(result->content_type,sizeof(result->content_type),colon,n < sizeof(result->content_type) ? n : sizeof(result->content_type) - 1);
				char *semi = strchr(colon,';');

				if(semi)*semi = 0;
				if(io->subresource)
				{
					size_t len = strlen(colon);
					while(len && (colon[len-1]==' ' || colon[len-1]=='\t'))colon[--len]=0;
					Copy(result->content_type,sizeof(result->content_type),colon,len);
					binary = ImageType(colon);
					if(!binary && strcasecmp(colon,"text/javascript") && strcasecmp(colon,"application/javascript")
						&& strcasecmp(colon,"text/css") && strcasecmp(colon,"text/html") && strcasecmp(colon,"application/xhtml+xml"))
						unsupported = 1;
				}
				else if(io->script)
				{
					if(strcasecmp(colon,"text/javascript") 
						&& strcasecmp(colon,"application/javascript")
						&& strcasecmp(colon,"application/ecmascript")
						&& strcasecmp(colon,"text/ecmascript")
						&& strcasecmp(colon,"application/x-javascript"))
						unsupported = 1;
				}
				else if(io->font)
				{
					if(strncasecmp(colon,"font/",5)
						&& strcasecmp(colon,"application/octet-stream")
						&& strcasecmp(colon,"application/font-sfnt")
						&& strcasecmp(colon,"application/font-woff")
						&& strcasecmp(colon,"application/x-font-ttf")
						&& strcasecmp(colon,"application/x-font-opentype"))
						unsupported = 1;
				}
				else if(io->image)
				{
					if(!ImageType(colon))
						unsupported = 1;
				}
				else if(io->stylesheet)
				{
					if(strcasecmp(colon,"text/css"))
						unsupported = 1;
				}
				else if(!script && strcasecmp(colon,"text/html") && strcasecmp(colon,"application/xhtml+xml"))
					unsupported = 1;
			}
			else if(!strcasecmp(line,"Location") && !Copy(location,HTTP_URL_SIZE,colon,n))
				return HTTP_EURL;
		}
		if(result->status >= 200) break;
		if(result->status == 101 || interim >= 3)
			return HTTP_EPROTOCOL;
	}
	if(chunked && has_length) return HTTP_EPROTOCOL;
	if(script && script->origin && (origins != 1 || !origin_allowed)) return HTTP_ECORS;
	if(script && script->preflight)
		return result->status >= 200 && result->status < 300 && (headers_allowed&script->required) == script->required ? 0 : HTTP_ECORS;
	if(result->status == 301 
		|| result->status == 302 
		|| result->status == 303 
		|| result->status == 307 
		|| result->status == 308)
		return location[0] ? HTTP_EREDIRECT : HTTP_EPROTOCOL;

	if(!script && (result->status < 200 || result->status >= 300)) return HTTP_ESTATUS;
	if(unsupported) return HTTP_ECONTENT;

	result->length = 0;

	if(result->status == 204||(script && (result->status == 205 || result->status == 304)))
		return 0;

	int gzip = !strcasecmp(result->encoding,"gzip") || !strcasecmp(result->encoding,"x-gzip");
	HttpPrefix prefix = !script && result->status == 200 &&
		!strcasecmp(result->content_type,"text/html") ? io->prefix : NULL;
	char *received = gzip ? (char *)io->encoded : body;
	size_t receive_limit=gzip?io->encoded_capacity:cap;

	if(gzip && ((received != NULL) != (receive_limit != 0) || (!received && !io->reserve && !io->reserve_used)))
		return HTTP_ELIMIT;
	persistent = persistent && (chunked || has_length);
	/* A Content-Length response has a known body size: reserve once instead
	 * of growing by doubling (each growth copies the whole body so far).
	 * Streaming gzip preview keeps its reusable window. */
	if(has_length && !chunked && (io->reserve || io->reserve_used) && !(gzip && prefix) && length > 0)
	{
		e = Reserve(io,gzip,&received,&receive_limit,0,length);
		if(e)return e;
	}
	BodyCursor cursor = {&r,length,chunked,has_length,0,0};
	if(gzip && prefix)
	{
		/* Streaming uses a reusable input window. Buffered gzip instead
		 * reserves its first range below, once its size is known. */
		HttpTransport stream = *io;
		if(!received)
		{
			e = Reserve(io,1,&received,&receive_limit,0,HTTP_ENCODED_LIMIT);
			if(e)return e;
			stream.encoded = (unsigned char *)received;
			stream.encoded_capacity = receive_limit;
		}
		r.io = &stream;
		e = BrowserGzipStream(&stream,ReadCompressed,&cursor,&body,&cap,&result->length);
		if(e)return e;
		if(!script && !binary && !io->image && !io->font && memchr(body,0,result->length))return HTTP_ECONTENT;
		if(persistent && cursor.finished && r.pos == r.end)
			io->recycle(io->context,url);
		return HTTP_OK;
	}
	while((e = NextRange(&cursor)) > 0)
	{
		if(cursor.left > SIZE_MAX - result->length)return HTTP_ELIMIT;
		e = Reserve(io,gzip,&received,&receive_limit,result->length,result->length + cursor.left);
		if(e)return e;
		e = ReadBody(&r,received,result->length,cursor.left,&prefix);
		if(e)return e;
		result->length += cursor.left;
		cursor.left = 0;
	}
	if(e)return e;
	if(gzip)
	{
		if(!received)return HTTP_EGZIP;
		/* ISIZE describes only the last gzip member, modulo 2^32. Use
		 * it as a bounded hint so common responses inflate just once.
		 * Leave fixed buffers alone and retain growth and CRC checks. */
		if((io->reserve || io->reserve_used) && result->length >= 18)
		{
			const unsigned char *tail = (const unsigned char *)received + result->length - 4;
			uint32_t hint = (uint32_t)tail[0] | ((uint32_t)tail[1] << 8)
				| ((uint32_t)tail[2] << 16) | ((uint32_t)tail[3] << 24);
			if(hint > cap && hint <= 1024u * 1024u)
				(void)Reserve(io,0,&body,&cap,0,hint);
		}
		size_t decoded = 0;
		e = BrowserGzipDecode(received,result->length,body,cap,&decoded);
		if(e == HTTP_ELIMIT && (io->reserve || io->reserve_used) && cap < SIZE_MAX-1)
		{
			e = Reserve(io,0,&body,&cap,0,cap+1);
			if(!e)
				e = BrowserGzipDecodeGrow(io,received,result->length,&body,&cap,&decoded);
		}
		if(e)return e;

		result->length = decoded;
	}
	else body = received;

	/* The current renderer takes NUL-terminated text runs, so reject embedded NUL. */

	if(!script && !binary && !io->image && !io->font && memchr(body,0,result->length))
		return HTTP_ECONTENT;
	if(persistent && r.pos == r.end)
		io->recycle(io->context,url);
	return 0;
}

int HttpFetch(const HttpTransport *io,const char *url,char *body,size_t cap,HttpResult *result)
{
	memset(result,0,sizeof(*result));

	if(!io || !io->connect
		|| !io->read
		|| !io->write
		|| !io->close
		|| !body
		|| cap == SIZE_MAX
		|| !Copy(result->url,sizeof(result->url),url,strlen(url)))
		return result->error = HTTP_EURL;

	for(unsigned redirects = 0;;redirects++) 
	{
		HttpURL parsed;
		char location[HTTP_URL_SIZE],next[HTTP_URL_SIZE];
		int e = HttpParseURL(result->url,&parsed);

		if(e)return result->error = e;

		e = FetchOne(io,&parsed,body,cap,result,location,NULL);
		// Only retry a stale pooled GET before receiving any bytes.
		// No decoder, prefix observer or reallocations have run yet.
		if((e == HTTP_EIO || e == HTTP_EPROTOCOL) && io->retry_stale && io->retry_stale(io->context)) 
		{
			io->close(io->context);
			e = FetchOne(io,&parsed,body,cap,result,location,NULL);
		}
		io->close(io->context);

		if(e != HTTP_EREDIRECT || io->no_redirect) return result->error = e;
		if(redirects == 5)return result->error = HTTP_EREDIRECT;

		e = HttpResolveURL(result->url,location,next);

		if(e)return result->error = e;

		HttpURL dest;

		if(HttpParseURL(next,&dest)) return result->error = HTTP_EURL;
		if(parsed.tls && !dest.tls) return result->error = HTTP_EDOWNGRADE;

		strcpy(result->url,next);
	}
}

int HttpFetchScriptData(const HttpTransport *io,const char *url,const char *document_url, const HttpScriptHeaders *headers,char *body,size_t cap,HttpResult *result)
{
	memset(result,0,sizeof(*result));
	HttpURL source,dest;

	if(!io || !io->connect
		|| !io->read
		|| !io->write
		|| !io->close
		|| !body
		|| cap == SIZE_MAX
		|| HttpParseURL(document_url,&source)
		|| HttpParseURL(url,&dest))
		return result->error = HTTP_EURL;

	if(source.tls && !dest.tls)
		return result->error = HTTP_EDOWNGRADE;

	char origin[HTTP_URL_SIZE],location[HTTP_URL_SIZE];
	ScriptRequest script={.headers = headers};

	if(headers)
		for(unsigned i = 0;i < SCRIPT_HEADER_COUNT;i++)
		{
			const unsigned char *value = (const unsigned char *)headers + script_headers[i].offset;
			size_t length = 0;
			while(length < script_headers[i].capacity && value[length])
			{
				if(value[length] < 32 || value[length] >= 127)
					return result->error = HTTP_EURL;
				length++;
			}
			if(length == script_headers[i].capacity)
				return result->error = HTTP_EURL;
			if(length) script.required |= 1u<<i;
		}

	if(source.tls != dest.tls || source.port != dest.port || strcasecmp(source.host,dest.host))
	{
		strcpy(origin,source.tls ? "https://" : "http://");
		bool default_port = source.port == (source.tls ? 443 : 80);

		if(!Append(origin,sizeof(origin),default_port ? source.host : source.authority))
			return result->error = HTTP_EURL;

		for(char *p = origin;*p;p++)
			if(*p >= 'A' && *p <= 'Z') *p += 'a' - 'A';

		script.origin = origin;
	}
	if(script.origin && script.required)
	{
		script.preflight = 1;
		int e = FetchOne(io,&dest,body,cap,result,location,&script);
		io->close(io->context);

		if(e)return result->error = e;

		script.preflight = 0;
		memset(result,0,sizeof(*result));
	}
	strcpy(result->url,url);
	int e = FetchOne(io,&dest,body,cap,result,location,&script);
	io->close(io->context);

	return result->error = e == HTTP_EREDIRECT?HTTP_ECORS : e;
}

const char *HttpErrorText(int e)
{
	switch(e)
	{
		case HTTP_ECORS:
			return "Cross-origin response was not permitted.";
		case HTTP_EURL:
			return "Invalid URL (HTTP/HTTPS, IPv4/DNS hosts only).";
		case HTTP_EPROTOCOL:
			return "Invalid or incomplete HTTP response.";
		case HTTP_ELIMIT:
			return "Insufficient page memory or HTTP header limit exceeded.";
		case HTTP_EGZIP:
			return "Invalid, truncated or corrupt gzip response.";
		case HTTP_ECONTENT:
			return "Unsupported content type, compression or image format.";
		case HTTP_ESTATUS:
			return "Server returned an HTTP error.";
		case HTTP_EREDIRECT:
			return "Too many redirects.";
		case HTTP_EDOWNGRADE:
			return "HTTPS redirect to insecure HTTP refused.";
		case HTTP_ETIMEOUT:
			return "Page request timed out.";
		default:
			return "Network request failed.";
	}
}
