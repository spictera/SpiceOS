#!/usr/bin/env python3
"""Exercise the shared MPEG decoder with an original generated program stream."""
from pathlib import Path
import os,subprocess,tempfile
ROOT=Path(__file__).resolve().parent.parent
source=r'''
#include "apps/videoplayer/decoder.h"
#include <stdio.h>
#include <stdlib.h>
#include <assert.h>
#include <string.h>
static unsigned frames,audio_blocks,changes;static unsigned long checksum;
static uint32_t pixels[VIDEO_WIDTH*VIDEO_HEIGHT];
static void video(plm_t *d,plm_frame_t *f,void *u){
 (void)d;(void)u;VideoConvertFrame(d,f,pixels);unsigned long sum=0;
 for(unsigned i=0;i<VIDEO_WIDTH*VIDEO_HEIGHT;i++){assert((pixels[i]>>24)==255);sum=sum*33+pixels[i];}
 if(frames&&sum!=checksum)changes++;
 checksum=sum;frames++;
}
static void audio(plm_t *d,plm_samples_t *s,void *u){
 (void)d;(void)u;assert(s->count==1152);audio_blocks++;
 for(unsigned i=0;i<s->count*2;i++)assert(s->interleaved[i]>=-1.1f&&s->interleaved[i]<=1.1f);
}
int main(int argc,char **argv){
 assert(argc==2);FILE *f=fopen(argv[1],"rb");assert(f);fseek(f,0,SEEK_END);long n=ftell(f);rewind(f);
 uint8_t *b=malloc(n);assert(b&&fread(b,1,n,f)==(size_t)n);fclose(f);
 assert(!VideoDecoderCreate(b,0));assert(!VideoDecoderCreate((uint8_t*)"RIFF AVI not MPEG",17));
 assert(!VideoDecoderCreate(b,16));plm_t *d=VideoDecoderCreate(b,n);assert(d);
 double offset=VideoAudioStartOffset(b,n);
 assert(offset>-.012&&offset<-.010);
 assert(plm_get_width(d)==160&&plm_get_height(d)==120&&plm_get_samplerate(d)==44100);
 plm_set_video_decode_callback(d,video,NULL);plm_set_audio_decode_callback(d,audio,NULL);
 for(unsigned i=0;i<2000&&!plm_has_ended(d);i++)plm_decode(d,1.0/25);
 assert(plm_has_ended(d)&&frames>=590&&frames<=601&&changes>500&&audio_blocks>800);
 plm_destroy(d);
 /* Video-only streams are useful on machines without an audio device. */
 d=VideoDecoderCreate(b,n);assert(d);plm_set_audio_enabled(d,0);plm_set_video_decode_callback(d,video,NULL);
 for(unsigned i=0;i<2000&&!plm_has_ended(d);i++)plm_decode(d,1.0/25);
 assert(plm_has_ended(d));plm_destroy(d);free(b);
 puts("PASS: MPEG-1/MP2 decoding, changing frames, RGB conversion, video-only decode, EOF and invalid inputs");
}
'''
with tempfile.TemporaryDirectory(prefix='video-codec-') as tmp:
    p=Path(tmp);(p/'test.c').write_text(source)
    subprocess.run(['cc','-std=c11','-O1','-g','-fsanitize=address,undefined','-Wall','-Wextra','-iquote',str(ROOT),str(p/'test.c'),str(ROOT/'apps/videoplayer/decoder.c'),'-o',str(p/'test')],check=True)
    env=dict(os.environ,ASAN_OPTIONS='detect_leaks=0',UBSAN_OPTIONS='halt_on_error=1')
    subprocess.run([str(p/'test'),str(ROOT/'apps/videoplayer/samples/demo.mpg')],check=True,env=env)
