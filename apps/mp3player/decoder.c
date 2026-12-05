#include "decoder.h"
#include <string.h>
#ifdef MP3PLAYER_NATIVE
	#define DRMP3_ASSERT(x) do {if(!(x))__builtin_trap();}while(0)
#endif

#define DR_MP3_NO_STDIO
#define DR_MP3_NO_SIMD
#define DRMP3_MALLOC(n) Mp3Alloc(n)
#define DRMP3_REALLOC(p,n) Mp3Resize(p,n)
#define DRMP3_FREE(p) Mp3Free(p)
static void *Mp3Alloc(size_t);
static void *Mp3Resize(void *,size_t);
static void Mp3Free(void *);
#define DR_MP3_IMPLEMENTATION
#include "vendor/dr_mp3.h"

#ifdef MP3PLAYER_NATIVE
	#include <exec/execbase.h>
	#include <proto/exec.h>
	static void *RawAlloc(size_t size)
	{
		return AllocVec(size,MEMF_ANY);
	}
	static void RawFree(void *p)
	{
		if(p)FreeVec(p);
	}
#else
	#include <stdlib.h>
	static void *RawAlloc(size_t size)
	{
		return malloc(size);
	}
	static void RawFree(void *p){free(p);}
#endif

/* Keep the allocation's original capability, including the aligned prefix. */
typedef union Header {
	size_t size;
	void *alignment;
	long double scalar;
} Header;

static void *Mp3Alloc(size_t size)
{
	if(size > SIZE_MAX-sizeof(Header))return NULL;

	Header *h = RawAlloc(sizeof(Header)+size);

	if(!h)return NULL;

	h->size = size;

	return h + 1;
}

static void Mp3Free(void *p)
{
	if(p)RawFree((Header *)p - 1);
}

static void *Mp3Resize(void *p,size_t size)
{
	if(!p)return Mp3Alloc(size);
	if(!size)
	{
		Mp3Free(p);
		return NULL;
	}
	Header *h = (Header *)p-1;
	void *copy = Mp3Alloc(size);
	if(copy)
	{
		memcpy(copy,p,h->size<size ? h->size : size);
		Mp3Free(p);
	}
	return copy;
}

typedef struct Decoder {
	drmp3 mp3;
	unsigned char *encoded;
	int16_t pcm[1152*2],a[2],b[2];
	unsigned available,next,phase,b_valid,ended;
} Decoder;

static int SourceFrame(Decoder *d,int16_t out[2])
{
	if(d->next==d->available)
	{
		d->available = (unsigned)drmp3_read_pcm_frames_s16(&d->mp3,1152,d->pcm);
		d->next=0;
		if(!d->available)return 0;
	}
	unsigned channels = d->mp3.channels,i=d->next++*channels;
	out[0] = d->pcm[i];
	out[1] = channels == 1 ? out[0] : d->pcm[i+1];

	return 1;
}

void Mp3DecoderUnload(Mp3Decoder *decoder)
{
	if(!decoder||!decoder->implementation)return;

	Decoder *d = decoder->implementation;
	drmp3_uninit(&d->mp3);
	Mp3Free(d->encoded);
	Mp3Free(d);
	decoder->implementation = NULL;
}

int Mp3DecoderLoad(Mp3Decoder *decoder,const void *bytes,size_t size)
{
	if(!decoder||!bytes||size<4||size > MP3_FILE_LIMIT)return 0;

	Decoder *d = Mp3Alloc(sizeof(*d));

	if(!d)return 0;

	memset(d,0,sizeof(*d));
	d->encoded = Mp3Alloc(size);

	if(!d->encoded)
	{
		Mp3Free(d);
		return 0;
	}

	memcpy(d->encoded,bytes,size);
	if(!drmp3_init_memory(&d->mp3,d->encoded,size,NULL))goto fail;
	if((d->mp3.channels != 1 && d->mp3.channels != 2)||d->mp3.sampleRate < 8000||d->mp3.sampleRate > 48000||!SourceFrame(d,d->a))
	{
		drmp3_uninit(&d->mp3);
		goto fail;
	}

	d->b_valid = SourceFrame(d,d->b);

	if(!d->b_valid)
	{
		d->b[0] = d->a[0];
		d->b[1] = d->a[1];
	}
	Mp3DecoderUnload(decoder);
	decoder->implementation = d;
	return 1;
fail:
	Mp3Free(d->encoded);
	Mp3Free(d);
	return 0;
}

unsigned Mp3DecoderFill(Mp3Decoder *decoder,int16_t *out,unsigned frames,unsigned volume)
{
	if(!decoder||!decoder->implementation||!out)return 0;

	Decoder *d = decoder->implementation;
	unsigned made = 0;

	if(volume > 100)volume = 100;

	/* At the output rate phase is always zero. Avoid doing interpolation
	 * and 64-bit resampling arithmetic for every sample in this common case. */
	if(d->mp3.sampleRate==44100&&d->phase==0)
	{
		while(made<frames&&!d->ended&&d->mp3.sampleRate==44100)
		{
			out[made*2]=(int16_t)((int32_t)d->a[0]*(int32_t)volume/100);
			out[made*2+1]=(int16_t)((int32_t)d->a[1]*(int32_t)volume/100);
			made++;
			if(!d->b_valid){d->ended=1;break;}
			d->a[0]=d->b[0];d->a[1]=d->b[1];
			d->b_valid=SourceFrame(d,d->b);
		}
		if(made==frames||d->ended)return made;
	}

	while(made < frames && !d->ended)
	{
		for(unsigned channel = 0;channel < 2;channel++)
		{
			int64_t value = ((int64_t)d->a[channel]*(44100-d->phase)+(int64_t)d->b[channel]*d->phase)/44100;
			out[made*2+channel] = (int16_t)(value*volume/100);
		}
		made++;
		d->phase += d->mp3.sampleRate;
		while(d->phase >= 44100)
		{
			d->phase -= 44100;
			if(!d->b_valid)
			{
				d->ended = 1;
				break;
			}
			d->a[0]    = d->b[0];
			d->a[1]    = d->b[1];
			d->b_valid = SourceFrame(d,d->b);

			if(!d->b_valid)
			{
				d->b[0] = d->a[0];
				d->b[1] = d->a[1];
			}
		}
	}
	return made;
}
int Mp3DecoderEnded(const Mp3Decoder *d)
{
	return !d||!d->implementation||((Decoder *)d->implementation)->ended;
}

uint64_t Mp3DurationSeconds(const void *bytes, size_t size)
{
	drmp3 decoder;
	if (!drmp3_init_memory(&decoder, bytes, size, NULL)) return 0;
	uint64_t frames = drmp3_get_pcm_frame_count(&decoder);
	unsigned rate = decoder.sampleRate;
	drmp3_uninit(&decoder);
	return rate && frames ? frames / rate + (frames % rate >= rate / 2) : 0;
}
