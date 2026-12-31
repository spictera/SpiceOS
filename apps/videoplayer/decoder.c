#include "decoder.h"
#include <string.h>

#ifdef VIDEOPLAYER_NATIVE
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

static void *VideoAlloc(size_t size)
{
	if(size > SIZE_MAX-sizeof(Header))return NULL;

	Header *h = RawAlloc(sizeof(Header)+size);

	if(!h)return NULL;

	h->size = size;

	return h + 1;
}

static void VideoFree(void *p)
{
	if(p)RawFree((Header *)p - 1);
}

static void *VideoResize(void *p,size_t size)
{
	if(!p)return VideoAlloc(size);
	if(!size)
	{
		VideoFree(p);
		return NULL;
	}
	Header *h = (Header *)p-1;
	void *copy = VideoAlloc(size);
	if(copy)
	{
		memcpy(copy,p,h->size<size ? h->size : size);
		VideoFree(p);
	}
	return copy;
}


#define PLM_NO_STDIO
#define PLM_MALLOC(n) VideoAlloc(n)
#define PLM_REALLOC(p,n) VideoResize(p,n)
#define PLM_FREE(p) VideoFree(p)
#define PL_MPEG_IMPLEMENTATION
static int VideoAbs(int n){return n<0?-n:n;}
#define abs VideoAbs
#include "vendor/pl_mpeg.h"
#undef abs

plm_samples_t *VideoDecodeAudio(plm_t *decoder)
{
	if(!plm_init_decoders(decoder) || !decoder->audio_packet_type) return NULL;
	return plm_audio_decode(decoder->audio_decoder);
}

/* Inspect the two PES timelines without rewinding the active demuxer.
 * Its cached start time belongs to the video stream. */
double VideoAudioStartOffset(const uint8_t *data, size_t size)
{
	plm_buffer_t *buffer = plm_buffer_create_with_memory((uint8_t *)data,size,0);
	if (!buffer) return 0;
	plm_demux_t *demux = plm_demux_create(buffer,1);
	if (!demux)
	{
		plm_buffer_destroy(buffer);
		return 0;
	}
	double video = PLM_PACKET_INVALID_TS, audio = PLM_PACKET_INVALID_TS;
	plm_packet_t *packet;
	while ((video == PLM_PACKET_INVALID_TS || audio == PLM_PACKET_INVALID_TS) &&
		(packet = plm_demux_decode(demux)))
	{
		if (packet->type == PLM_DEMUX_PACKET_VIDEO_1 && video == PLM_PACKET_INVALID_TS) video = packet->pts;
		if (packet->type == PLM_DEMUX_PACKET_AUDIO_1 && audio == PLM_PACKET_INVALID_TS) audio = packet->pts;
	}
	plm_demux_destroy(demux);
	return video == PLM_PACKET_INVALID_TS || audio == PLM_PACKET_INVALID_TS ? 0 : audio - video;
}

/* Bit reader over a payload that follows a 00 00 01 B5 extension start code. */
typedef struct { const uint8_t *p; size_t size; size_t bit; } BitReader;
static unsigned Bits(BitReader *b, unsigned n)
{
	unsigned v = 0;
	for (unsigned i = 0; i < n; i++) {
		size_t byte = b->bit >> 3;
		unsigned value = byte < b->size ? b->p[byte] : 0;
		v = (v << 1) | ((value >> (7 - (b->bit & 7))) & 1);
		b->bit++;
	}
	return v;
}

/* MPEG-2 sequence extension (extension_start_code_identifier 1) and picture
 * coding extension (8). pl_mpeg decodes MPEG-1 bitstreams with MPEG-1 tables;
 * MPEG-2 frames that select the MPEG-2-only tables or field pictures are
 * rejected. Defaults (linear quantiser scale, MPEG-2 Table B-14, zigzag scan,
 * 8-bit DC, progressive frame) match pl_mpeg's MPEG-1 decode path. */
static int Mpeg2Compatible(const uint8_t *data, size_t size)
{
	int saw_sequence_extension = 0;
	for (size_t i = 4; i + 4 < size; i++)
	{
		if (data[i] || data[i + 1] || data[i + 2] != 1 || data[i + 3] != 0xb5) continue;
		size_t start = i + 4;
		if (start + 2 > size) return 0;
		BitReader b = { data + start, size - start, 0 };
		unsigned id = Bits(&b, 4);
		if (id == 1) /* sequence extension */
		{
			saw_sequence_extension = 1;
			Bits(&b, 8);                    /* profile_and_level_indication */
			unsigned progressive = Bits(&b, 1);
			unsigned chroma = Bits(&b, 2);
			if (!progressive || chroma != 1) return 0; /* progressive 4:2:0 only */
			Bits(&b, 2 + 2 + 12 + 1 + 8 + 1 + 2 + 5); /* size ext, bitrate, vbv, frame rate ext */
		}
		else if (id == 8) /* picture coding extension */
		{
			Bits(&b, 16);                   /* f_code[2][2] */
			Bits(&b, 2);                    /* intra_dc_precision */
			unsigned structure = Bits(&b, 2);
			Bits(&b, 1);                    /* top_field_first */
			unsigned frame_pred_frame_dct = Bits(&b, 1);
			Bits(&b, 1);                    /* concealment_motion_vectors */
			Bits(&b, 1);                    /* q_scale_type */
			Bits(&b, 1);                    /* intra_vlc_format */
			Bits(&b, 1);                    /* alternate_scan */
			if (structure != 3 || !frame_pred_frame_dct)
				return 0;               /* field pictures / per-macroblock DCT unsupported */
		}
	}
	return saw_sequence_extension ? 2 : 1; /* 2 = accepted MPEG-2 subset, 1 = MPEG-1 */
}

plm_t *VideoDecoderCreate(uint8_t *data,size_t size)
{
	if(!data||size<16||size>VIDEO_FILE_LIMIT||memcmp(data,"\0\0\1\xba",4))return NULL;

	if (!Mpeg2Compatible(data, size)) return NULL;

	plm_t *d = plm_create_with_memory(data,size,0);

	if(!d)return NULL;

	unsigned w = plm_get_width(d),h = plm_get_height(d),rate = plm_get_samplerate(d);
	double fps = plm_get_framerate(d);

	/* rate==0 means pl_mpeg's demuxer did not find a Layer II audio header
	 * (e.g. MPEG-1 Layer III audio, which VideoMp3Open decodes and validates). */
	if(!plm_has_headers(d)||w<16||h<16||w>720||h>576||fps<20||fps>60||
		(plm_get_num_audio_streams(d) && rate != 0 && rate != 32000 && rate != 44100 && rate != 48000))
	{
		 plm_destroy(d);
		return NULL;
	}
	return d;
}

static unsigned Clamp(int n)
{
	return n < 0 ? 0 : n > 255 ? 255 : (unsigned)n;
}

void VideoConvertFrame(plm_t *decoder,const plm_frame_t *f,uint32_t *out)
{
	double ratio = plm_get_pixel_aspect_ratio(decoder);

	if(ratio <=0 )ratio = 1;

	double aspect = (double)f->width * ratio / f->height;
	unsigned w = VIDEO_WIDTH,h = (unsigned)(w / aspect);

	if(h > VIDEO_HEIGHT)
	{
		h = VIDEO_HEIGHT;
		w = (unsigned)(h * aspect);
	}
	if(!w) w = 1;
	if(!h) h = 1;

	unsigned left = (VIDEO_WIDTH - w) / 2,top = (VIDEO_HEIGHT - h) / 2;
	unsigned map[VIDEO_WIDTH];

	for(unsigned x = 0;x < w;x++) 
		map[x] = x * f->width / w;
	for(unsigned i = 0;i < VIDEO_WIDTH*VIDEO_HEIGHT;i++)
		out[i]=0xff000000;
	for(unsigned y = 0;y < h;y++)
	{
		unsigned sy = y * f->height / h;
		for(unsigned x = 0;x < w;x++)
		{
			unsigned sx = map[x],ci = (sy / 2) * f->cb.width + sx / 2;
			int cb = (int)f->cb.data[ci] - 128,cr = (int)f->cr.data[ci] - 128;
			int yy = (((int)f->y.data[sy * f->y.width + sx] - 16) * 76309)>>16;
			unsigned r = Clamp(yy + ((cr * 104597)>>16));
			unsigned g = Clamp(yy - ((cb * 25674 + cr * 53278)>>16));
			unsigned b = Clamp(yy + ((cb * 132201)>>16));
			out[(y + top) * VIDEO_WIDTH + x + left] = 0xff000000|(r<<16)|(g<<8)|b;
		}
	}
}
