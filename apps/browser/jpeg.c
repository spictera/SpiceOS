/* JPEG-only stb_image build: baseline and progressive scans, no stdio/SIMD,
 * floating-point image conversion, thread locals, or other image formats.
 * Exact upstream revision and checksums are in vendor/stb/source.json. */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_JPEG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_NO_HDR
#define STBI_NO_SIMD
#define STBI_NO_THREAD_LOCALS
#define STBI_NO_FAILURE_STRINGS
#define STBI_MAX_DIMENSIONS 4096
#define STBI_ASSERT(x) ((void)0)
#include "vendor/stb/stb_image.h"
#include "image.h"
uint8_t *BrowserJpegDecode(const void *data,size_t length,unsigned *width,unsigned *height)
{
    if(length>INT_MAX)return NULL;
    int w,h,channels;
    if(!stbi_info_from_memory(data,(int)length,&w,&h,&channels)||w<=0||h<=0||w>4096||h>4096)return NULL;
    uint8_t *rgba=stbi_load_from_memory(data,(int)length,&w,&h,&channels,4);
    if(rgba){*width=(unsigned)w;*height=(unsigned)h;}return rgba;
}
