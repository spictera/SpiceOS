#include "apps/mp3player/decoder.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned ReadAll(Mp3Decoder *d,unsigned gain,long double *energy,unsigned *crossings,int mono)
{
    int16_t pcm[1024*2];unsigned frames=0,previous=0;*energy=0;*crossings=0;
    for(unsigned iteration=0;iteration<200;iteration++){
        unsigned n=Mp3DecoderFill(d,pcm,1024,gain);assert(n<=1024);
        for(unsigned i=0;i<n;i++){
            if(mono)assert(pcm[2*i]==pcm[2*i+1]);
            *energy+=(long double)pcm[2*i]*pcm[2*i]+(long double)pcm[2*i+1]*pcm[2*i+1];
            unsigned sign=pcm[2*i]>0;if(sign&&!previous)(*crossings)++;previous=sign;
        }
        frames+=n;
        if(Mp3DecoderEnded(d)){assert(Mp3DecoderFill(d,pcm,1024,100)==0);return frames;}
        assert(n>0);
    }
    assert(!"decoder did not reach EOF");return 0;
}
int main(int argc,char **argv)
{
    assert(argc>1);
    for(int arg=1;arg<argc;arg++){
        FILE *file=fopen(argv[arg],"rb");assert(file);fseek(file,0,SEEK_END);long size=ftell(file);rewind(file);
        unsigned char *bytes=malloc(size);assert(bytes);assert(fread(bytes,1,size,file)==(size_t)size);fclose(file);
        Mp3Decoder d={0};long double loud,quiet,muted;unsigned crosses;
        assert(Mp3DecoderLoad(&d,bytes,size));
        unsigned frames=ReadAll(&d,100,&loud,&crosses,strstr(argv[arg],"mono")!=NULL);
        assert(frames>=44098&&frames<=44102);assert(loud>100000000);assert(crosses>400&&crosses<480);
        assert(Mp3DecoderLoad(&d,bytes,size));assert(ReadAll(&d,50,&quiet,&crosses,0)==frames);
        assert(quiet>loud*.249L&&quiet<loud*.251L);
        assert(Mp3DecoderLoad(&d,bytes,size));assert(ReadAll(&d,0,&muted,&crosses,0)==frames);assert(muted==0);
        unsigned char junk[2048];memset(junk,0x55,sizeof(junk));
        assert(!Mp3DecoderLoad(&d,junk,sizeof(junk)));assert(Mp3DecoderEnded(&d)); // failed load preserves prior decoder
        assert(!Mp3DecoderLoad(&d,bytes,MP3_FILE_LIMIT+1));
        for(unsigned n=0;n<4;n++)assert(!Mp3DecoderLoad(&d,bytes,n));
        for(unsigned n=4;n<2048;n+=137){
            memset(junk,0,sizeof(junk));memcpy(junk,"ID3\4\0\0\x7f\x7f\x7f\x7f",10);
            if(Mp3DecoderLoad(&d,junk,n)){int16_t pcm[2048];Mp3DecoderFill(&d,pcm,1024,100);}
        }
        for(unsigned n=0;n<8;n++){assert(Mp3DecoderLoad(&d,bytes,size));Mp3DecoderUnload(&d);Mp3DecoderUnload(&d);}
        free(bytes);
    }
    puts("PASS: MP3 stereo/mono, 44.1/48/22.05 kHz resampling, pitch, volume/mute, EOF and invalid inputs");
}
