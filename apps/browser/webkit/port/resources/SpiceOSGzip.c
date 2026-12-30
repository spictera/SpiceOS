/* RFC 1952 framing around zlib. Buffered and streamed inputs share the
 * same member, header, CRC and size checks. Only previews are provisional.
 * zlib's table-driven inflate replaces uzlib's bit-by-bit decoder, which
 * dominated subresource CPU on the emulated guest. */
#include "SpiceOSGzip.h"
#include <zlib.h>
#include <string.h>

typedef struct {
	const HttpTransport *io;
	GzipRead read;
	void *context;
	int error;
} Source;

/* Returns 1 when input was supplied, 0 at the end of the body, -1 on a
 * read error (stored in source.error). */
static int Refill(z_streamp strm, Source *source)
{
	if (!source || !source->read)
		return 0;
	int n = source->read(source->context);
	if (n <= 0)
	{
		source->error = n;
		return -1;
	}
	strm->next_in = (Bytef *)source->io->encoded;
	strm->avail_in = (uInt)n;
	return 1;
}

static int Decode(z_streamp strm, Source *source, char **out, size_t *limit, size_t *written)
{
	HttpPrefix prefix = source ? source->io->prefix : NULL;
	size_t total = 0, observed = 0;
	*written = 0;
	if (!*out || *limit == SIZE_MAX)
		return HTTP_EGZIP;
	for (;;)
	{
		/* One member ends with Z_STREAM_END; another may follow. */
		int ended = 0;
		while (!ended)
		{
			size_t room = *limit - total + 1;
			if (prefix && room > 16384)
				room = 16384;
			strm->next_out = (Bytef *)*out + total;
			strm->avail_out = (uInt)room;
			int status = inflate(strm, Z_NO_FLUSH);
			total = (size_t)((char *)strm->next_out - *out);
			if (total > *limit)
			{
				if (!source || (!source->io->reserve && !source->io->reserve_used))
					return HTTP_ELIMIT;
				/* The extra detection byte lies beyond reserve's copy range. */
				char last = (*out)[total - 1];
				int e = source->io->reserve_used
					? source->io->reserve_used(source->io->context, 0, out, limit, *limit, total)
					: source->io->reserve(source->io->context, 0, out, limit, total);
				if (e)
					return e;
				(*out)[total - 1] = last;
				strm->next_out = (Bytef *)*out + total;
			}
			if (prefix && total > observed)
			{
				observed = total;
				if (!prefix(*out, total))
					prefix = NULL;
			}
			if (status == Z_STREAM_END)
			{
				ended = 1;
				break;
			}
			if (status == Z_BUF_ERROR)
			{
				/* No progress: grow the output or refill the input. */
				if (strm->avail_in == 0)
				{
					int filled = source ? Refill(strm, source) : 0;
					if (filled > 0)
						continue;
					if (filled < 0 && source->error)
						return source->error;
					return HTTP_EGZIP;
				}
				/* Output was full and has been grown above. */
				continue;
			}
			if (status != Z_OK)
				return HTTP_EGZIP;
			if (strm->avail_in == 0)
			{
				int filled = source ? Refill(strm, source) : 0;
				if (filled > 0)
					continue;
				if (filled < 0 && source->error)
					return source->error;
				/* Input ended before a complete member. */
				return HTTP_EGZIP;
			}
		}
		/* A new member needs more input when the body range is exhausted. */
		if (strm->avail_in == 0 && source)
		{
			int filled = Refill(strm, source);
			if (filled < 0 && source->error)
				return source->error;
			if (filled <= 0)
				break;
		}
		if (strm->avail_in == 0)
			break;
		if (inflateReset2(strm, 16 + MAX_WBITS) != Z_OK)
			return HTTP_EGZIP;
	}
	*written = total;
	return HTTP_OK;
}

int BrowserGzipDecode(const void *input, size_t length, void *output, size_t limit, size_t *written)
{
	*written = 0;
	if (!input || length < 18)
		return HTTP_EGZIP;
	z_stream strm;
	memset(&strm, 0, sizeof(strm));
	if (inflateInit2(&strm, 16 + MAX_WBITS) != Z_OK)
		return HTTP_EGZIP;
	strm.next_in = (Bytef *)input;
	strm.avail_in = (uInt)length;
	char *body = output;
	int e = Decode(&strm, NULL, &body, &limit, written);
	inflateEnd(&strm);
	return e;
}

int BrowserGzipDecodeGrow(const HttpTransport *io, const void *input, size_t length, char **body, size_t *limit, size_t *written)
{
	*written = 0;
	if (!input || length < 18)
		return HTTP_EGZIP;
	Source source = {io, NULL, NULL, 0};
	z_stream strm;
	memset(&strm, 0, sizeof(strm));
	if (inflateInit2(&strm, 16 + MAX_WBITS) != Z_OK)
		return HTTP_EGZIP;
	strm.next_in = (Bytef *)input;
	strm.avail_in = (uInt)length;
	int e = Decode(&strm, io && (io->reserve || io->reserve_used) ? &source : NULL, body, limit, written);
	inflateEnd(&strm);
	return e;
}

int BrowserGzipStream(const HttpTransport *io, GzipRead read, void *context, char **body, size_t *limit, size_t *written)
{
	Source source = {io, read, context, 0};
	z_stream strm;
	memset(&strm, 0, sizeof(strm));
	if (inflateInit2(&strm, 16 + MAX_WBITS) != Z_OK)
		return HTTP_EGZIP;
	strm.next_in = (Bytef *)io->encoded;
	strm.avail_in = 0;
	int e = Decode(&strm, &source, body, limit, written);
	inflateEnd(&strm);
	return source.error ? source.error : e;
}
