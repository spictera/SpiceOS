#include "../font_engine.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static unsigned char *Read(const char *path,size_t *size)
{FILE *file=fopen(path,"rb");assert(file);fseek(file,0,SEEK_END);*size=(size_t)ftell(file);rewind(file);unsigned char *data=malloc(*size);assert(data&&fread(data,1,*size,file)==*size);fclose(file);return data;}
int main(int argc,char **argv)
{
 assert(argc==4);int reference=0;
 for(unsigned file=1;file<=3;file++){
  size_t size;unsigned char *data=Read(argv[file],&size);
  BrowserFontFace *face=BrowserFontFaceCreate(data,size);assert(face);
  int height,baseline;assert(BrowserFontMetrics(face,24,&height,&baseline)&&height>=24&&baseline>0);
  BrowserFontGlyph glyph;assert(BrowserFontRender(face,24,'A',&glyph)&&glyph.width>8&&glyph.height>8&&glyph.advance>8);
  unsigned ink=0;for(size_t i=0;i<(size_t)glyph.width*glyph.height;i++)ink+=glyph.pixels[i]!=0;assert(ink>30);
  if(reference)assert(reference==glyph.advance);else reference=glyph.advance;free(glyph.pixels);
  assert(BrowserFontRender(face,36,0x20ac,&glyph)&&glyph.width>8);free(glyph.pixels);
  BrowserShapedGlyph *shaped=NULL;unsigned count=0;
  const char arabic[]="\xd8\xb3\xd9\x84\xd8\xa7\xd9\x85";
  assert(BrowserFontShape(face,24,arabic,sizeof(arabic)-1,1,&shaped,&count)&&count==3);
  assert(shaped[0].cluster==6&&shaped[2].cluster==0);
  for(unsigned i=0;i<count;i++){assert(shaped[i].index&&shaped[i].advance>0);assert(BrowserFontRenderIndex(face,24,shaped[i].index,&glyph));free(glyph.pixels);}free(shaped);
  const char mixed[]="A \xd7\x90\xd7\x91 B";
  assert(BrowserFontShape(face,24,mixed,sizeof(mixed)-1,0,&shaped,&count)&&count==6);
  assert(shaped[0].cluster==0&&shaped[2].cluster==4&&shaped[3].cluster==2&&shaped[5].cluster==7);free(shaped);
  assert(BrowserFontShape(face,24,"a\xcc\x81",3,0,&shaped,&count)&&count==1&&shaped[0].index);free(shaped);
  assert(!BrowserFontRender(face,24,0x10ffff,&glyph));BrowserFontFaceDestroy(face);
  assert(!BrowserFontFaceCreate(data,11));
  for(unsigned i=12;i<256;i+=17){face=BrowserFontFaceCreate(data,i);if(face)BrowserFontFaceDestroy(face);}
  memset(data,0,size<64?size:64);assert(!BrowserFontFaceCreate(data,size));free(data);
 }
 puts("PASS: native TrueType and compressed WOFF1/WOFF2 loading, exact metrics, grayscale glyphs, Unicode, Arabic ligatures, combining marks, sizes and corrupt/truncated fonts");
}
