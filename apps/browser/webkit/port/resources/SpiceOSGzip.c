/* Strict RFC 1952 framing around upstream uzlib's bounded raw DEFLATE decoder.
 * Validate header CRC, data CRC and ISIZE here (not the upstream gzip wrapper,
 * which does not currently verify all of those fields). No dynamic allocation. */
#include "SpiceOSGzip.h"
#include "SpiceOSHttp.h"
#include "uzlib.h"
#include <string.h>
static uint32_t LE32(const unsigned char *p)
{
	return (uint32_t)p[0]|((uint32_t)p[1]<<8)|((uint32_t)p[2]<<16)|((uint32_t)p[3]<<24);
}

int BrowserGzipDecode(const void *input,size_t length,void *output,size_t limit,size_t *written)
{
	const unsigned char *data = input;
	unsigned char *out = output;
	size_t at = 0,total = 0;
	*written=0;

	if(!data || !out || limit == SIZE_MAX || length < 18)
		return HTTP_EGZIP;

	do {
		size_t header = at;

		if(length - at < 18 || data[at] != 0x1f || data[at + 1] != 0x8b || data[ at + 2] !=8 || (data[at + 3]&0xe0))
			return HTTP_EGZIP;

		unsigned flags=data[at+3];
		at+=10;

		if(flags&4)
		{
			if(length - at < 2)
				return HTTP_EGZIP;

			size_t n = data[at]|((size_t)data[at + 1]<<8);
			at += 2;

			if(n > length - at)
				return HTTP_EGZIP;

			at += n;
		}

		for(unsigned bit = 8;bit <= 16;bit *= 2)
			if(flags&bit)
			{
				while(at < length && data[at])at++;
				if(at == length)
					return HTTP_EGZIP;
				at++;
			}

		if(flags&2)
		{
			if(length - at < 2)
				return HTTP_EGZIP;

			uint32_t crc = uzlib_crc32(data+header,(unsigned)(at - header),0xffffffffu)^0xffffffffu;

			if((crc&0xffff) != (uint32_t)(data[at]|((unsigned)data[at + 1]<<8)))
				return HTTP_EGZIP;

			at += 2;
		}

		if(length - at < 8)
			return HTTP_EGZIP;

		struct uzlib_uncomp decoder;
		memset(&decoder,0,sizeof(decoder));
		uzlib_uncompress_init(&decoder,NULL,0);

		decoder.source       = data + at;
		decoder.source_limit = data + length;
		decoder.dest_start   = decoder.dest = out + total;
		decoder.dest_limit   = out + limit + 1;

		int status = uzlib_uncompress(&decoder);
		size_t bytes = (size_t)(decoder.dest - (out + total));

		if(bytes > limit - total)
			return HTTP_ELIMIT;
		if(status != TINF_DONE || decoder.eof)
			return HTTP_EGZIP;

		at = (size_t)(decoder.source-data);

		if(length - at < 8)
			return HTTP_EGZIP;

		uint32_t crc = uzlib_crc32(out + total,(unsigned)bytes,0xffffffffu)^0xffffffffu;

		if(crc != LE32(data + at) || bytes != LE32(data + at + 4))
			return HTTP_EGZIP;

		at += 8;
		total += bytes;
	} while(at < length);

	*written = total;

	return HTTP_OK;
}
