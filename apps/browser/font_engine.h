#ifndef BROWSER_FONT_ENGINE_H
#define BROWSER_FONT_ENGINE_H
#include <stddef.h>
#include <stdint.h>
typedef struct BrowserFontFace BrowserFontFace;
typedef struct BrowserFontGlyph {unsigned index,width,height;int advance,left,top;unsigned char *pixels;} BrowserFontGlyph;
BrowserFontFace *BrowserFontFaceCreate(const void *,size_t);
void BrowserFontFaceDestroy(BrowserFontFace *);
int BrowserFontMetrics(BrowserFontFace *,int pixels,int *height,int *baseline);
int BrowserFontRender(BrowserFontFace *,int pixels,uint32_t unicode,BrowserFontGlyph *);
int BrowserFontRenderIndex(BrowserFontFace *,int pixels,unsigned index,BrowserFontGlyph *);
typedef struct BrowserShapedGlyph {unsigned index,cluster;int advance,x_offset,y_offset;} BrowserShapedGlyph;
/* Advances and offsets are in 26.6 pixels, glyph order is visual. */
int BrowserFontShape(BrowserFontFace *,int pixels,const char *,size_t,int rtl,BrowserShapedGlyph **out,unsigned *count);
int BrowserFontKern(BrowserFontFace *,int pixels,unsigned index,uint32_t next);
#endif
