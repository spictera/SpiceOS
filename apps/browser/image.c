/* Decode vendored PNG and JPEG formats off the UI task. */
#include "image.h"
#include <stdlib.h>
#include <string.h>
#include "src/libs/lodepng/lodepng.h"
/* LVGL's vendored LodePNG returns draw-buffer structs. Give it private
 * buffers backed by Exec rather than touching the GUI allocator/cache. */
lv_draw_buf_t *BrowserPngBufferCreate(const lv_draw_buf_handlers_t *handlers,uint32_t w,uint32_t h,lv_color_format_t cf,uint32_t stride)
{
    (void)handlers;(void)cf;
    if(!w||!h||w>4096||h>4096||stride!=w*4)return NULL;
    lv_draw_buf_t *buffer=malloc(sizeof(*buffer));if(!buffer)return NULL;
    memset(buffer,0,sizeof(*buffer));buffer->data_size=stride*h;
    buffer->data=malloc(buffer->data_size);
    if(!buffer->data){free(buffer);return NULL;}return buffer;
}
void BrowserPngBufferDestroy(lv_draw_buf_t *buffer)
{if(buffer){free(buffer->data);free(buffer);}}
void *lodepng_malloc(size_t n){return malloc(n);}
void *lodepng_realloc(void *p,size_t n){return realloc(p,n);}
void lodepng_free(void *p){free(p);}
static int Dimensions(unsigned w,unsigned h)
{return w&&h&&w<=4096&&h<=4096;}
void BrowserImageFree(BrowserBitmap *image)
{if(image){free(image->pixels);free(image);}}
BrowserBitmap *BrowserImageDecode(const void *data,size_t length)
{
    const uint8_t *bytes=data;unsigned w=0,h=0;uint8_t *rgba=NULL;
    if(!data)return NULL;
    if(length>=8&&!memcmp(bytes,"\x89PNG\r\n\x1a\n",8)){
        LodePNGState state;lodepng_state_init(&state);
        unsigned error=lodepng_inspect(&w,&h,&state,bytes,length);
        /* LVGL's variant allocates four bytes per source pixel; 16-bit PNG
         * channels need a different backing-buffer contract. */
        if(error||!Dimensions(w,h)||state.info_png.color.bitdepth>8){lodepng_state_cleanup(&state);return NULL;}
        state.decoder.zlibsettings.max_output_size=(size_t)w*h*4+(size_t)h*8+1024;
        unsigned char *decoded=NULL;
        error=lodepng_decode(&decoded,&w,&h,&state,bytes,length);
        lodepng_state_cleanup(&state);
        lv_draw_buf_t *buffer=(lv_draw_buf_t *)decoded;
        if(error){BrowserPngBufferDestroy(buffer);return NULL;}
        rgba=buffer->data;free(buffer);
    }else if(length>=2&&bytes[0]==255&&bytes[1]==216){
        rgba=BrowserJpegDecode(data,length,&w,&h);if(!rgba)return NULL;
    }else return NULL;
    unsigned dw=w,dh=h;
    if(dw>440){dh=(unsigned)((uint64_t)dh*440/dw);dw=440;}
    if(dh>280){dw=(unsigned)((uint64_t)dw*280/dh);dh=280;}
    if(!dw)dw=1;if(!dh)dh=1;
    BrowserBitmap *image=malloc(sizeof(*image));
    if(!image){free(rgba);return NULL;}
    *image=(BrowserBitmap){.width=dw,.height=dh,.pixels=malloc((size_t)dw*dh*4)};
    if(!image->pixels){free(image);free(rgba);return NULL;}
    for(unsigned y=0;y<dh;y++)for(unsigned x=0;x<dw;x++){
        const uint8_t *src=rgba+((size_t)(y*h/dh)*w+x*w/dw)*4;
        uint8_t *out=image->pixels+((size_t)y*dw+x)*4;
        out[0]=src[2];out[1]=src[1];out[2]=src[0];out[3]=src[3];
    }
    free(rgba);return image;
}
