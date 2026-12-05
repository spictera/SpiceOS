#include "../decoder.h"
#include "libraries/program_image.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int64_t Energy(const int16_t *p,size_t n)
{
	int64_t sum = 0;
	while(n--)
	{
		sum += (int64_t)p[0]*p[0];
		p++;
	}
	return sum;
}

int main(int argc,char **argv)
{
	assert(argc == 2);
	FILE *f = fopen(argv[1],"rb");
	assert(f);
	fseek(f,0,SEEK_END);
	size_t size = ftell(f);
	rewind(f);
	unsigned char *bytes = malloc(size);
	assert(fread(bytes,1,size,f) == size);
	fclose(f);
	ModDecoder d = {0};
	int16_t loud[2048],quiet[2048],silent[2048];
	assert(ModDecoderLoad(&d,bytes,size));
	ModDecoderFill(&d,loud,1024,100);
	assert(Energy(loud,2048)>1000000);
	assert(ModDecoderLoad(&d,bytes,size));
	ModDecoderFill(&d,quiet,1024,50);
	int64_t a = Energy(loud,2048),b = Energy(quiet,2048);
	assert(b>a/5&&b<a/3);
	assert(ModDecoderLoad(&d,bytes,size));
	ModDecoderFill(&d,silent,1024,0);
	assert(!Energy(silent,2048));
	for(unsigned i = 0;i < 200;i++)ModDecoderFill(&d,loud,1024,100); // Exercise nonzero loop starts.
	for(size_t i = 0;i < size;i++)assert(!ModDecoderLoad(&d,bytes,i));
	unsigned char *bad = malloc(size);
	memcpy(bad,bytes,size);
	bad[950] = 0;
	assert(!ModDecoderLoad(&d,bad,size));
	memcpy(bad,bytes,size);
	bad[952] = 255;
	assert(!ModDecoderLoad(&d,bad,size));
	memcpy(bad,bytes,size);
	bad[45] = 255;
	assert(!ModDecoderLoad(&d,bad,size));
	memcpy(bad,bytes,size);
	bad[1084] = 0xf1;
	assert(!ModDecoderLoad(&d,bad,size));
	memcpy(bad,bytes,size);
	bad[46] = 0x7f;
	assert(!ModDecoderLoad(&d,bad,size));
	memcpy(bad,bytes,size);
	bad[1086] = 13;
	bad[1087] = 0x99;
	assert(!ModDecoderLoad(&d,bad,size));
	// Unused pattern-table bytes are not additional patterns.
	memcpy(bad,bytes,size);
	bad[1079] = 255;
	assert(ModDecoderLoad(&d,bad,size));
	for(unsigned i = 0;i < 10;i++)
	{
		assert(ModDecoderLoad(&d,bytes,size));
		ModDecoderFill(&d,loud,1024,75);
		ModDecoderUnload(&d);
	}
	ModDecoderUnload(&d);
	free(bytes);
	free(bad);
	ProgramImageHeader h = {
		PROGRAM_IMAGE_MAGIC,
		1,
		PROGRAM_LINK_ADDRESS,
		128,
		65536,
		64,
		80,
		40
	};
	assert(ProgramImageValid(&h,128));
	ProgramCapReloc r = {
		PROGRAM_LINK_ADDRESS + 64,
		PROGRAM_LINK_ADDRESS,
		64,
		128,
		UINT64_C(1)<<63
	};
	assert(ProgramRelocValid(&h,&r));
	r.location = UINT64_MAX;
	assert(!ProgramRelocValid(&h,&r));
	r.location = PROGRAM_LINK_ADDRESS+64;
	r.object = UINT64_MAX;
	assert(!ProgramRelocValid(&h,&r));
	h.memory_size = UINT64_MAX;
	assert(!ProgramImageValid(&h,128));
	h.memory_size = 65536;
	h.reloc_size = 41;
	assert(!ProgramImageValid(&h,128));
	puts("PASS: stereo MOD PCM, volume/mute, loop bounds, malformed/truncated files and program image validation");
}
