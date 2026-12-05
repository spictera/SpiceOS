#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef MODPLAYER_NATIVE
	#include <exec/execbase.h>
	#include <proto/exec.h>
	
	static void *ModAlloc(size_t n){return AllocVec(n,MEMF_ANY);}
	static void ModFree(void *p){if(p)FreeVec(p);}
#else
	#include <stdlib.h>

	static void *ModAlloc(size_t n){return malloc(n);}
	static void ModFree(void *p){free(p);}
#endif

#define JAR_MOD_NO_FILE_IO
#define JARMOD_MALLOC(n) ModAlloc(n)
#define JARMOD_FREE(p) ModFree(p)
#define JAR_MOD_IMPLEMENTATION

#include "decoder.h"

static unsigned BE16(const unsigned char *p)
{
	return (unsigned)p[0]*256+p[1];
}

void ModDecoderUnload(ModDecoder *d)
{
	if(d)
	{
		jar_mod_unload(&d->state);
		d->title[0]=0;
	}
}

int ModDecoderLoad(ModDecoder *d,const void *data,size_t size)
{
	if(!d||!data||size<1084||size>MOD_FILE_LIMIT)return 0;

	const unsigned char *p = data;

	if(!((p[1080] == 'M' && p[1081] == '.' && p[1082] == 'K' && p[1083] == '.')||
		(p[1080] == 'M' && p[1081] == '!' && p[1082] == 'K' && p[1083] == '!')|| 
		(p[1080] == '4' && p[1081] == 'C' && p[1082] == 'H' && p[1083] == 'N')))
	return 0;

	unsigned orders = p[950],patterns = 0;

	if(!orders||orders > 128) return 0;

	for(unsigned i = 0;i < orders;i++)
	{
		if(p[952+i] >= 128) return 0;
		if(p[952+i] >= patterns) patterns = p[952+i]+1;
	}

	size_t needed = 1084 + (size_t)patterns * 1024;

	if(needed > size) return 0;

	for(unsigned i = 0;i < 31;i++)
	{
		const unsigned char *sample = p + 20 + i * 30;
		unsigned length = BE16(sample + 22) * 2, start = BE16(sample + 26) * 2, loop = BE16(sample + 28) * 2;

		if(length > 65534 || sample[25] > 64 || (loop > 2 && (start > length || loop > length-start))) return 0;
		if(length > size - needed) return 0;

		needed += length;
	}

	for(size_t at = 1084;at < 1084 + (size_t)patterns * 1024; at += 4)
	{
		unsigned instrument = (p[at]&0xf0)|(p[at+2]>>4);

		if(instrument > 31) return 0;
		if((p[at + 2]&15) == 13 && ((p[at + 3]>>4) * 10 + (p[at + 3]&15)) > 63) return 0;
	}

	unsigned char *copy = ModAlloc(size+4);

	if(!copy) return 0;

	for(size_t i = 0;i < size;i++) copy[i] = p[i];
	for(unsigned i = 0;i < 4;i++) copy[size + i]  =0;
	for(unsigned i = orders;i < 128;i++)copy[952 + i] = 0;

	ModDecoderUnload(d);
	jar_mod_init(&d->state);
	jar_mod_setcfg(&d->state,44100,16,1,1,1);
	d->state.modfile     = copy;
	d->state.modfilesize = size+4;

	if(!jar_mod_load(&d->state,copy,size+4))
	{
		ModDecoderUnload(d);
		return 0;
	}

	for(unsigned i = 0;i < 20;i++) d->title[i] = copy[i] >= 32 && copy[i] < 127?copy[i]:' ';

	d->title[20] = 0;

	return 1;
}

void ModDecoderFill(ModDecoder *d,int16_t *out,unsigned frames,unsigned volume)
{
	if(!d||!out) return;
	if(volume > 100) volume=100;

	jar_mod_fillbuffer(&d->state,out,frames,NULL);

	for(size_t i = 0;i < (size_t)frames * 2;i++) out[i] = (int32_t)out[i]*(int32_t)volume/100;
}

uint64_t ModDurationSeconds(const void *bytes, size_t size)
{
	ModDecoder decoder = {0};
	if (!ModDecoderLoad(&decoder, bytes, size)) return 0;
	jar_mod_context_t *context = &decoder.state;
	uint64_t samples = 0;
	bool ended = false;
	/* Walk the decoder's row effects without mixing millions of PCM samples.
	 * A backward song jump starts another pass through the module. */
	for (unsigned rows = 0; rows < 128 * 64 * 32; rows++)
	{
		unsigned order = context->tablepos;
		unsigned channels = context->number_of_channels;
		note *row = context->patterndata[context->song.patterntable[order]] + context->patternpos;
		bool restart = false;
		for (unsigned ch = 0; ch < channels; ch++)
		{
			const unsigned char *cell = (const unsigned char *)&row[ch];
			if ((cell[2] & 15) == 11 && cell[3] <= order) restart = true;
			worknote(&row[ch], &context->channels[ch], (char)(ch + 1), context);
		}
		samples += (uint64_t)(context->patternticksaim + 2) * (context->patterndelay + 1);
		context->patterndelay = 0;
		if (!context->jump_loop_effect) context->patternpos += channels;
		context->jump_loop_effect = 0;
		if (context->patternpos == 64 * channels)
		{
			context->tablepos++;
			context->patternpos = 0;
		}
		if (restart || context->tablepos < order || context->tablepos >= context->song.length)
		{
			ended = true;
			break;
		}
	}
	ModDecoderUnload(&decoder);
	return ended ? (samples + 22050) / 44100 : 0;
}
