#include <brotli/decode.h>
#include <stdlib.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "newlib_brotli_fixture.h"
#define CHECK(c) do{if(!(c)){fprintf(stderr,"newlib check failed: Brotli %s\n",#c);return 0;}}while(0)
struct Memory {void *blocks[64];size_t live,calls,fail_at;unsigned invalid;};
static void *Allocate(void *opaque,size_t size)
{
    struct Memory *m=opaque;
    if(m->calls++>=m->fail_at)return NULL;
    if(m->live==64){m->invalid=1;return NULL;}
    void *p=malloc(size);if(p)m->blocks[m->live++]=p;return p;
}
static void Release(void *opaque,void *p)
{
    struct Memory *m=opaque;if(!p)return;
    for(size_t i=0;i<m->live;i++)if(__builtin_cheri_equal_exact(p,m->blocks[i])){
        free(p);m->blocks[i]=m->blocks[--m->live];return;
    }
    m->invalid=1;
}
static int Matches(const unsigned char *bytes,size_t size)
{
    if(size!=PLAIN_SIZE)return 0;
    for(size_t i=0;i<PLAIN_REPEATS;i++)if(memcmp(bytes+i*(sizeof(line)-1),line,sizeof(line)-1))return 0;
    return 1;
}
static int Stream(unsigned char *output,size_t in_chunk,size_t out_chunk)
{
    struct Memory m={.fail_at=SIZE_MAX};
    BrotliDecoderState *state=BrotliDecoderCreateInstance(Allocate,Release,&m);CHECK(state);
    size_t input_used=0,output_used=0,total=0;
    BrotliDecoderResult result=BROTLI_DECODER_RESULT_NEEDS_MORE_INPUT;
    for(unsigned iteration=0;iteration<100000;iteration++){
        size_t input_count=sizeof(encoded)-input_used;
        if(input_count>in_chunk)input_count=in_chunk;
        size_t output_count=PLAIN_SIZE-output_used;
        if(output_count>out_chunk)output_count=out_chunk;
        const uint8_t *in=encoded+input_used;uint8_t *out=output+output_used;
        size_t offered_in=input_count,offered_out=output_count;
        result=BrotliDecoderDecompressStream(state,&input_count,&in,&output_count,&out,&total);
        input_used+=offered_in-input_count;output_used+=offered_out-output_count;
        CHECK(in==encoded+input_used&&out==output+output_used);
        if(result==BROTLI_DECODER_RESULT_SUCCESS||result==BROTLI_DECODER_RESULT_ERROR)break;
        CHECK(input_used<sizeof(encoded)||result==BROTLI_DECODER_RESULT_NEEDS_MORE_OUTPUT);
    }
    CHECK(result==BROTLI_DECODER_RESULT_SUCCESS&&input_used==sizeof(encoded)&&total==PLAIN_SIZE);
    CHECK(BrotliDecoderIsFinished(state)&&Matches(output,output_used));
    size_t calls=m.calls;
    BrotliDecoderDestroyInstance(state);CHECK(!m.live&&!m.invalid&&calls>1);
    return 1;
}
int NewlibBrotliSelfTest(void)
{
    CHECK(BrotliDecoderVersion()==0x1002001);
    unsigned char *output=malloc(PLAIN_SIZE);CHECK(output);
    size_t size=PLAIN_SIZE;
    CHECK(BrotliDecoderDecompress(sizeof(encoded),encoded,&size,output)==BROTLI_DECODER_RESULT_SUCCESS);
    CHECK(Matches(output,size));
    CHECK(Stream(output,1,17)&&Stream(output,7,1)&&Stream(output,sizeof(encoded),PLAIN_SIZE));
    /* The decoder must leave bytes after a completed stream untouched. */
    unsigned char with_tail[sizeof(encoded)+2];
    memcpy(with_tail,encoded,sizeof(encoded));with_tail[sizeof(encoded)]=0xde;with_tail[sizeof(encoded)+1]=0xad;
    struct Memory tail_memory={.fail_at=SIZE_MAX};
    BrotliDecoderState *tail=BrotliDecoderCreateInstance(Allocate,Release,&tail_memory);CHECK(tail);
    size_t input_count=sizeof(with_tail),output_count=PLAIN_SIZE,total=0;
    const uint8_t *in=with_tail;uint8_t *out=output;
    CHECK(BrotliDecoderDecompressStream(tail,&input_count,&in,&output_count,&out,&total)==BROTLI_DECODER_RESULT_SUCCESS);
    CHECK(input_count==2&&in==with_tail+sizeof(encoded)&&Matches(output,total));
    BrotliDecoderDestroyInstance(tail);CHECK(!tail_memory.live&&!tail_memory.invalid);
    /* Reserved large-window marker is invalid without the opt-in extension. */
    static const uint8_t invalid[]={0x11,0,0};
    struct Memory bad_memory={.fail_at=SIZE_MAX};
    BrotliDecoderState *bad=BrotliDecoderCreateInstance(Allocate,Release,&bad_memory);CHECK(bad);
    input_count=sizeof(invalid);output_count=PLAIN_SIZE;total=0;in=invalid;out=output;
    CHECK(BrotliDecoderDecompressStream(bad,&input_count,&in,&output_count,&out,&total)==BROTLI_DECODER_RESULT_ERROR);
    CHECK(BrotliDecoderGetErrorCode(bad)==BROTLI_DECODER_ERROR_FORMAT_WINDOW_BITS);
    BrotliDecoderDestroyInstance(bad);CHECK(!bad_memory.live&&!bad_memory.invalid);
    /* Every truncated prefix must fail the complete-buffer API. */
    for(size_t prefix=0;prefix<sizeof(encoded);prefix++){
        size=PLAIN_SIZE;
        CHECK(BrotliDecoderDecompress(prefix,encoded,&size,output)!=BROTLI_DECODER_RESULT_SUCCESS);
    }
    size=PLAIN_SIZE-1;
    CHECK(BrotliDecoderDecompress(sizeof(encoded),encoded,&size,output)!=BROTLI_DECODER_RESULT_SUCCESS);
    /* Sweep every allocation reached by a successful stateful decode. */
    size_t allocation_count=0;
    for(size_t fail=0;fail<64;fail++){
        struct Memory m={.fail_at=fail};
        BrotliDecoderState *state=BrotliDecoderCreateInstance(Allocate,Release,&m);
        BrotliDecoderResult result=BROTLI_DECODER_RESULT_ERROR;
        if(state){
            size_t input_count=sizeof(encoded),output_count=PLAIN_SIZE,total=0;
            const uint8_t *in=encoded;uint8_t *out=output;
            result=BrotliDecoderDecompressStream(state,&input_count,&in,&output_count,&out,&total);
            if(result==BROTLI_DECODER_RESULT_SUCCESS)CHECK(Matches(output,total));
            BrotliDecoderDestroyInstance(state);
        }
        CHECK(!m.invalid&&!m.live);
        if(result==BROTLI_DECODER_RESULT_SUCCESS){allocation_count=fail;break;}
        CHECK(m.calls>=fail+1);
    }
    CHECK(allocation_count>1&&allocation_count<64);
    free(output);
    puts("newlib Brotli streaming, truncation and allocation-failure cleanup passed");
    return 1;
}
