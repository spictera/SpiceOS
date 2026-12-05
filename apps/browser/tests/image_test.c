#include "../image.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static void Check(const char *path,int png)
{
    FILE *file=fopen(path,"rb");assert(file);fseek(file,0,SEEK_END);size_t n=ftell(file);rewind(file);
    unsigned char *bytes=malloc(n);assert(fread(bytes,1,n,file)==n);fclose(file);
    BrowserBitmap *image=BrowserImageDecode(bytes,n);assert(image&&image->width==64&&image->height==48);
    assert(image->pixels[2]>240&&image->pixels[0]<16&&image->pixels[3]==255);
    if(png)assert(image->pixels[(47*64+63)*4+3]==0);
    BrowserImageFree(image);
    /* Every prefix stays within the actual input allocation. JPEG decoders can
     * accept a completed scan without its optional trailing EOI marker. */
    for(size_t i=0;i<n;i++){
        unsigned char *prefix=malloc(i?i:1);memcpy(prefix,bytes,i);
        image=BrowserImageDecode(prefix,i);if(png)assert(!image);BrowserImageFree(image);free(prefix);
    }
    free(bytes);
}
int main(int argc,char **argv)
{
    if(argc==2){
        FILE *file=fopen(argv[1],"rb");assert(file);fseek(file,0,SEEK_END);size_t n=ftell(file);rewind(file);
        unsigned char *bytes=malloc(n);assert(fread(bytes,1,n,file)==n);fclose(file);
        BrowserBitmap *image=BrowserImageDecode(bytes,n);printf("Image decoded: %s\n",image?"yes":"no");
        int ok=image!=NULL;BrowserImageFree(image);free(bytes);return ok?0:1;
    }
    assert(argc==6);Check(argv[1],1);Check(argv[2],0);Check(argv[5],0);
    for(int i=3;i<6;i++){
        FILE *file=fopen(argv[i],"rb");assert(file);fseek(file,0,SEEK_END);size_t n=ftell(file);rewind(file);
        unsigned char *bytes=malloc(n);assert(fread(bytes,1,n,file)==n);fclose(file);
        BrowserBitmap *image=BrowserImageDecode(bytes,n);
        if(i==3){assert(image&&image->width==440&&image->height==220);BrowserImageFree(image);}
        else if(i==4)assert(!image);
        else{assert(image&&image->width==64&&image->height==48);BrowserImageFree(image);}
        free(bytes);
    }
    assert(!BrowserImageDecode("broken",6));assert(!BrowserImageDecode(NULL,0));
    puts("PASS: PNG/JPEG decoding, BGRA channels, PNG transparency and bounded truncated input");
}
