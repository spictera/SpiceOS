/* RFC 1952 framing around uzlib. Buffered and streamed inputs share the
 * same member, header, CRC and size checks. Only previews are provisional. */
#include "SpiceOSGzip.h"
#include "uzlib.h"
#include <string.h>

typedef struct {
	const HttpTransport *io;
	GzipRead read;
	void *context;
	int error;
} Source;

static int Refill(struct uzlib_uncomp *d)
{
	Source *s = d->source_context;
	int n = s->read(s->context);
	if(n <= 0)
	{
		s->error = n;
		return -1;
	}
	d->source = s->io->encoded;
	d->source_limit = d->source + n;
	return *d->source++;
}

static uint32_t Little(struct uzlib_uncomp *d,unsigned count)
{
	uint32_t value = 0;
	for(unsigned i = 0;i < count;i++)
		value |= (uint32_t)uzlib_get_byte(d) << (8*i);
	return value;
}

static unsigned char HeaderByte(struct uzlib_uncomp *d,uint32_t *crc)
{
	unsigned char b = uzlib_get_byte(d);
	*crc = uzlib_crc32(&b,1,*crc);
	return b;
}

static int Header(struct uzlib_uncomp *d)
{
	uint32_t crc = 0xffffffffu;
	if(HeaderByte(d,&crc) != 0x1f || HeaderByte(d,&crc) != 0x8b || HeaderByte(d,&crc) != 8)
		return HTTP_EGZIP;
	unsigned flags = HeaderByte(d,&crc);
	if(flags & 0xe0)return HTTP_EGZIP;
	for(int i=0;i<6;i++)HeaderByte(d,&crc);
	if(flags & 4)
	{
		unsigned n = HeaderByte(d,&crc);
		n |= (unsigned)HeaderByte(d,&crc) << 8;
		while(n-- && !d->eof)HeaderByte(d,&crc);
	}
	for(unsigned bit=8;bit<=16;bit*=2)
		if(flags & bit)
			while(HeaderByte(d,&crc)) {}
	if((flags & 2) && Little(d,2) != ((crc ^ 0xffffffffu) & 0xffff))return HTTP_EGZIP;
	return d->eof ? HTTP_EGZIP : HTTP_OK;
}

static int Decode(struct uzlib_uncomp *d,char **out,size_t *limit,size_t *written)
{
	Source *s = d->source_context;
	HttpPrefix prefix = s ? s->io->prefix : NULL;
	size_t total = 0,observed = 0;
	*written = 0;
	if(!*out || *limit == SIZE_MAX)return HTTP_EGZIP;
	for(;;)
	{
		uzlib_uncompress_init(d,NULL,0);
		if(Header(d))return HTTP_EGZIP;
		size_t start = total;
		for(;;)
		{
			/* Keep the member dictionary across output windows. Rebuild
			 * pointers after growth because reserve can move the buffer. */
			unsigned char *base = (unsigned char *)*out;
			d->dest_start = base + start;
			d->dest = base + total;
			size_t room = *limit - total + 1;
			if(prefix && room > 16384)room = 16384;
			d->dest_limit = d->dest + room;
			int status = uzlib_uncompress(d);
			total = (size_t)(d->dest - base);
			if(total > *limit)
			{
				if(!s || !s->io->reserve || total == SIZE_MAX)return HTTP_ELIMIT;
				/* The extra detection byte lies beyond reserve's copy range. */
				char last = (*out)[total-1];
				int e = s->io->reserve(s->io->context,0,out,limit,total);
				if(e)return e;
				(*out)[total-1] = last;
			}
			if(d->eof || (status != TINF_OK && status != TINF_DONE))return HTTP_EGZIP;
			if(prefix && total > observed)
			{
				observed = total;
				if(!prefix(*out,total))prefix = NULL;
			}
			if(status == TINF_DONE)break;
		}
		size_t bytes = total - start;
		uint32_t crc = uzlib_crc32((unsigned char *)*out + start,(unsigned)bytes,0xffffffffu)^0xffffffffu;
		if(Little(d,4) != crc || Little(d,4) != (uint32_t)bytes || d->eof)return HTTP_EGZIP;
		if(d->source == d->source_limit)
		{
			if(!s || Refill(d) < 0)break;
			--d->source;
		}
	}
	*written = total;
	return HTTP_OK;
}

int BrowserGzipDecode(const void *input,size_t length,void *output,size_t limit,size_t *written)
{
	*written = 0;
	if(!input || length < 18)return HTTP_EGZIP;
	struct uzlib_uncomp decoder = {0};
	decoder.source = input;
	decoder.source_limit = decoder.source + length;
	char *body = output;
	return Decode(&decoder,&body,&limit,written);
}

int BrowserGzipStream(const HttpTransport *io,GzipRead read,void *context,char **body,size_t *limit,size_t *written)
{
	Source source = {io,read,context,0};
	struct uzlib_uncomp decoder = {0};
	decoder.source = decoder.source_limit = io->encoded;
	decoder.source_read_cb = Refill;
	decoder.source_context = &source;
	int e = Decode(&decoder,body,limit,written);
	return source.error ? source.error : e;
}
