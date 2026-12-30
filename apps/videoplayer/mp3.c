#include "mp3.h"
#include <string.h>

#ifdef VIDEOPLAYER_NATIVE
	#include <exec/execbase.h>
	#include <proto/exec.h>
	static void *RawAlloc(size_t size) 
	{ 
		return AllocVec(size, MEMF_ANY); 
	}
	static void RawFree(void *p) 
	{ 
		if (p) FreeVec(p); 
	}
#else
	#include <stdlib.h>
	static void *RawAlloc(size_t size) 
	{ 
		return malloc(size); 
	}
	static void RawFree(void *p) 
	{ 
		free(p); 
	}
#endif

/* Keep the allocation's original capability, including the aligned prefix. */
typedef union Header {
	size_t size;
	void *alignment;
	long double scalar;
} Header;

static void *AudioAlloc(size_t size)
{
	if (size > SIZE_MAX - sizeof(Header)) return NULL;
	Header *h = RawAlloc(sizeof(Header) + size);
	if (!h) return NULL;
	h->size = size;
	return h + 1;
}

static void AudioFree(void *p)
{
	if (p) RawFree((Header *)p - 1);
}

static void *AudioResize(void *p, size_t size)
{
	if (!p) return AudioAlloc(size);
	if (!size) 
	{ 
		AudioFree(p); 
		return NULL; 
	}
	Header *h = (Header *)p - 1;
	void *copy = AudioAlloc(size);
	if (copy) 
	{
		memcpy(copy, p, h->size < size ? h->size : size);
		AudioFree(p);
	}
	return copy;
}

#define DR_MP3_NO_STDIO
#define DR_MP3_NO_SIMD
#ifdef VIDEOPLAYER_NATIVE
	#define DRMP3_ASSERT(x) do { if (!(x)) __builtin_trap(); } while (0)
#endif
#define DRMP3_MALLOC(n) AudioAlloc(n)
#define DRMP3_REALLOC(p, n) AudioResize(p, n)
#define DRMP3_FREE(p) AudioFree(p)
#define DR_MP3_IMPLEMENTATION
#include "../mp3player/vendor/dr_mp3.h"

struct VideoMp3 {
	drmp3 decoder;
	unsigned char *encoded;
	size_t encoded_size;
	unsigned sample_rate;
	plm_samples_t samples;
};

/* The audio track is MPEG-1 Layer III: header bits 20..19 (layer) == 01. */
static int LayerThree(const uint8_t *p, size_t n)
{
	for (size_t i = 0; i + 3 < n; i++)
		if (p[i] == 0xff && (p[i + 1] & 0xe0) == 0xe0)
		{
			unsigned version = (p[i + 1] >> 3) & 3;
			unsigned layer = (p[i + 1] >> 1) & 3;
			return version == 3 && layer == 1; /* MPEG-1, Layer III */
		}
	return 0;
}

/* Collect the MPEG-PS audio packets (without PES headers: plm_demux returns
 * payload bytes) and measure the audio-video start offset. */
static unsigned char *CollectAudio(const uint8_t *data, size_t size, size_t *out_size, double *offset)
{
	plm_buffer_t *buffer = plm_buffer_create_with_memory((uint8_t *)data, size, 0);
	if (!buffer) return NULL;
	plm_demux_t *demux = plm_demux_create(buffer, 1);
	if (!demux) 
	{ 
		plm_buffer_destroy(buffer); 
		return NULL; 
	}

	unsigned char *audio = NULL;
	size_t used = 0, capacity = 0;
	double video = PLM_PACKET_INVALID_TS, aud = PLM_PACKET_INVALID_TS;
	plm_packet_t *packet;
	while ((packet = plm_demux_decode(demux)))
	{
		if (packet->type == PLM_DEMUX_PACKET_VIDEO_1) 
		{
			if (video == PLM_PACKET_INVALID_TS && packet->pts != PLM_PACKET_INVALID_TS) video = packet->pts;
			continue;
		}
		if (packet->type != PLM_DEMUX_PACKET_AUDIO_1 || !packet->length) continue;
		if (aud == PLM_PACKET_INVALID_TS && packet->pts != PLM_PACKET_INVALID_TS) aud = packet->pts;
		if (used + packet->length > capacity) 
		{
			size_t next = capacity ? capacity : 32768;
			while (next < used + packet->length) next *= 2;
			unsigned char *copy = AudioAlloc(next);
			if (!copy) 
			{ 
				AudioFree(audio); 
				audio = NULL; 
				break; 
			}
			if (used) memcpy(copy, audio, used);
			AudioFree(audio);
			audio = copy;
			capacity = next;
		}
		memcpy(audio + used, packet->data, packet->length);
		used += packet->length;
	}
	plm_demux_destroy(demux);
	*out_size = used;
	if (offset)
		*offset = (video == PLM_PACKET_INVALID_TS || aud == PLM_PACKET_INVALID_TS) ? 0 : aud - video;
	return audio;
}

double VideoMp3StartOffset(const uint8_t *data, size_t size)
{
	size_t used = 0;
	double offset = 0;
	unsigned char *audio = CollectAudio(data, size, &used, &offset);
	if (!audio) return 0;
	AudioFree(audio);
	return offset;
}

VideoMp3 *VideoMp3Create(const uint8_t *data, size_t size)
{
	size_t used = 0;
	unsigned char *audio = CollectAudio(data, size, &used, NULL);
	if (!audio) return NULL;
	if (!used || !LayerThree(audio, used < 4096 ? used : 4096)) 
	{ 
		AudioFree(audio); 
		return NULL; 
	}

	VideoMp3 *mp3 = AudioAlloc(sizeof(*mp3));
	if (!mp3) 
	{ 
		AudioFree(audio); 
		return NULL; 
	}
	memset(mp3, 0, sizeof(*mp3));
	mp3->encoded = audio;
	mp3->encoded_size = used;
	if (!drmp3_init_memory(&mp3->decoder, audio, used, NULL)) 
	{
		AudioFree(audio);
		AudioFree(mp3);
		return NULL;
	}
	if (mp3->decoder.channels != 1 && mp3->decoder.channels != 2) 
	{
		drmp3_uninit(&mp3->decoder);
		AudioFree(audio);
		AudioFree(mp3);
		return NULL;
	}
	mp3->sample_rate = mp3->decoder.sampleRate;
	mp3->samples.count = 0;
	return mp3;
}

void VideoMp3Destroy(VideoMp3 *mp3)
{
	if (!mp3) return;
	drmp3_uninit(&mp3->decoder);
	AudioFree(mp3->encoded);
	AudioFree(mp3);
}

unsigned VideoMp3SampleRate(VideoMp3 *mp3)
{
	return mp3 ? mp3->sample_rate : 0;
}

plm_samples_t *VideoMp3Decode(VideoMp3 *mp3)
{
	if (!mp3) return NULL;
	unsigned channels = mp3->decoder.channels;
	float *out = mp3->samples.interleaved;
	if (channels == 2) 
	{
		drmp3_uint64 got = drmp3_read_pcm_frames_f32(&mp3->decoder, PLM_AUDIO_SAMPLES_PER_FRAME, out);
		if (!got) return NULL;
		mp3->samples.count = (unsigned)got;
		return &mp3->samples;
	}
	/* Mono: decode into the buffer, then duplicate to interleaved stereo. */
	float scratch[PLM_AUDIO_SAMPLES_PER_FRAME];
	drmp3_uint64 got = drmp3_read_pcm_frames_f32(&mp3->decoder, PLM_AUDIO_SAMPLES_PER_FRAME, scratch);
	if (!got) return NULL;
	for (unsigned i = 0; i < (unsigned)got; i++) 
	{
		out[i * 2] = scratch[i];
		out[i * 2 + 1] = scratch[i];
	}
	mp3->samples.count = (unsigned)got;
	return &mp3->samples;
}
