#ifndef BROWSER_IMAGE_H
#define BROWSER_IMAGE_H
#include <stddef.h>
#include <stdint.h>
typedef struct BrowserBitmap { unsigned width,height;uint8_t *pixels; } BrowserBitmap;
/* Owned BGRA pixels, fitted to 440 x 280 without enlarging the source. */
/* Internal JPEG adapter; returned RGBA uses the browser allocator. */
uint8_t *BrowserJpegDecode(const void *,size_t,unsigned *,unsigned *);
BrowserBitmap *BrowserImageDecode(const void *,size_t);
void BrowserImageFree(BrowserBitmap *);
#endif
