#include "font_engine.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include "third_party/harfbuzz/src/hb.h"
#include "third_party/harfbuzz/src/hb-ot.h"
#include "third_party/fribidi/lib/fribidi.h"
#include <stdlib.h>
#include <string.h>
struct BrowserFontFace {FT_Library library;FT_Face face;unsigned char *source;};
BrowserFontFace *BrowserFontFaceCreate(const void *source,size_t size)
{
 if(!source||size<12||size>8u*1024u*1024u)return NULL;
 const unsigned char *bytes=source;
 if(!memcmp(bytes,"wOFF",4)||!memcmp(bytes,"wOF2",4)){
  if(size<(!memcmp(bytes,"wOF2",4)?48u:44u))return NULL;
  uint32_t expanded=(uint32_t)bytes[16]<<24|(uint32_t)bytes[17]<<16|(uint32_t)bytes[18]<<8|bytes[19];
  if(expanded>32u*1024u*1024u)return NULL;
 }
 BrowserFontFace *font=calloc(1,sizeof(*font));if(!font)return NULL;
 font->source=malloc(size);if(!font->source){free(font);return NULL;}memcpy(font->source,source,size);
 if(FT_Init_FreeType(&font->library)||FT_New_Memory_Face(font->library,font->source,(FT_Long)size,0,&font->face)||!FT_IS_SCALABLE(font->face)||FT_Select_Charmap(font->face,FT_ENCODING_UNICODE)){
  BrowserFontFaceDestroy(font);return NULL;
 }
 FT_UInt first_glyph=0;FT_Get_First_Char(font->face,&first_glyph);
 if(!first_glyph){BrowserFontFaceDestroy(font);return NULL;}
 return font;
}
void BrowserFontFaceDestroy(BrowserFontFace *font)
{if(!font)return;if(font->face)FT_Done_Face(font->face);if(font->library)FT_Done_FreeType(font->library);free(font->source);free(font);}
int BrowserFontMetrics(BrowserFontFace *font,int pixels,int *height,int *baseline)
{
 if(!font||pixels<1||pixels>512||FT_Set_Pixel_Sizes(font->face,0,(FT_UInt)pixels))return 0;
 FT_Size_Metrics *metrics=&font->face->size->metrics;
 int ascent=(int)((metrics->ascender+63)/64),descent=(int)((-metrics->descender+63)/64);
 *height=ascent+descent;*baseline=descent;return *height>0&&*height<2048;
}
int BrowserFontRenderIndex(BrowserFontFace *font,int pixels,unsigned index,BrowserFontGlyph *out)
{
 if(!font||!out||!index||pixels<1||pixels>512)return 0;
 memset(out,0,sizeof(*out));
 if(FT_Set_Pixel_Sizes(font->face,0,(FT_UInt)pixels)||FT_Load_Glyph(font->face,index,FT_LOAD_DEFAULT)||FT_Render_Glyph(font->face->glyph,FT_RENDER_MODE_NORMAL))return 0;
 FT_GlyphSlot glyph=font->face->glyph;FT_Bitmap *bitmap=&glyph->bitmap;
 if(bitmap->width>2048||bitmap->rows>2048||bitmap->pixel_mode!=FT_PIXEL_MODE_GRAY)return 0;
 size_t size=(size_t)bitmap->width*bitmap->rows;
 unsigned char *data=size?malloc(size):NULL;if(size&&!data)return 0;
 for(unsigned row=0;row<bitmap->rows;row++){
  const unsigned char *source=bitmap->buffer+(bitmap->pitch>=0?row:bitmap->rows-1-row)*(size_t)(bitmap->pitch>=0?bitmap->pitch:-bitmap->pitch);
  memcpy(data+(size_t)row*bitmap->width,source,bitmap->width);
 }
 out->index=index;out->width=bitmap->width;out->height=bitmap->rows;out->advance=(int)((glyph->advance.x+32)/64);out->left=glyph->bitmap_left;out->top=glyph->bitmap_top;out->pixels=data;return 1;
}
int BrowserFontRender(BrowserFontFace *font,int pixels,uint32_t unicode,BrowserFontGlyph *out)
{return font?BrowserFontRenderIndex(font,pixels,FT_Get_Char_Index(font->face,unicode),out):0;}
int BrowserFontKern(BrowserFontFace *font,int pixels,unsigned index,uint32_t next)
{
 if(!font||!next||pixels<1||pixels>512||FT_Set_Pixel_Sizes(font->face,0,(FT_UInt)pixels))return 0;
 FT_Vector kern={0};if(FT_Get_Kerning(font->face,index,FT_Get_Char_Index(font->face,next),FT_KERNING_DEFAULT,&kern))return 0;
 return (int)(kern.x/64);
}

static hb_blob_t *FontTable(hb_face_t *face,hb_tag_t tag,void *user)
{
 (void)face;BrowserFontFace *font=user;FT_ULong length=0;
 if(FT_Load_Sfnt_Table(font->face,tag,0,NULL,&length)||!length||length>32u*1024u*1024u)return hb_blob_get_empty();
 unsigned char *data=malloc(length);if(!data)return hb_blob_get_empty();
 if(FT_Load_Sfnt_Table(font->face,tag,0,data,&length)){free(data);return hb_blob_get_empty();}
 return hb_blob_create((const char *)data,length,HB_MEMORY_MODE_READONLY,data,free);
}
static int ShapeRun(BrowserFontFace *font,int pixels,const char *text,size_t length,int rtl,BrowserShapedGlyph **out,unsigned *count)
{
 if(!font||!out||!count||!text||length>65536||pixels<1||pixels>512)return 0;
 *out=NULL;*count=0;hb_face_t *face=hb_face_create_for_tables(FontTable,font,NULL);hb_font_t *shaper=hb_font_create(face);hb_face_destroy(face);hb_ot_font_set_funcs(shaper);hb_font_set_scale(shaper,pixels*64,pixels*64);
 hb_buffer_t *buffer=hb_buffer_create();hb_buffer_add_utf8(buffer,text,(int)length,0,(int)length);
 hb_buffer_set_direction(buffer,rtl?HB_DIRECTION_RTL:HB_DIRECTION_LTR);hb_buffer_guess_segment_properties(buffer);hb_shape(shaper,buffer,NULL,0);
 unsigned n=0;hb_glyph_info_t *info=hb_buffer_get_glyph_infos(buffer,&n);hb_glyph_position_t *positions=hb_buffer_get_glyph_positions(buffer,NULL);
 BrowserShapedGlyph *glyphs=n?calloc(n,sizeof(*glyphs)):NULL;int success=hb_buffer_allocation_successful(buffer)&&(!n||glyphs);
 if(success){for(unsigned i=0;i<n;i++){glyphs[i]=(BrowserShapedGlyph){info[i].codepoint,info[i].cluster,positions[i].x_advance,positions[i].x_offset,positions[i].y_offset};}*out=glyphs;*count=n;}
 else free(glyphs);hb_buffer_destroy(buffer);hb_font_destroy(shaper);return success;
}

/* Resolve UAX #9 levels before shaping each directional/script run. Characters
 * stay logical within each HarfBuzz run; only the runs are ordered visually. */
int BrowserFontShape(BrowserFontFace *font,int pixels,const char *text,size_t length,int rtl,BrowserShapedGlyph **out,unsigned *count)
{
 if(!font||!out||!count||!text||length>65536)return 0;*out=NULL;*count=0;
 if(!length)return 1;
 FriBidiChar *chars=calloc(length,sizeof(*chars));unsigned *offsets=calloc(length+1,sizeof(*offsets));
 FriBidiCharType *types=calloc(length,sizeof(*types));FriBidiBracketType *brackets=calloc(length,sizeof(*brackets));FriBidiLevel *levels=calloc(length,sizeof(*levels));FriBidiStrIndex *map=calloc(length,sizeof(*map));
 hb_script_t *scripts=calloc(length,sizeof(*scripts));unsigned *starts=calloc(length,sizeof(*starts)),*ends=calloc(length,sizeof(*ends));
 int ok=chars&&offsets&&types&&brackets&&levels&&map&&scripts&&starts&&ends;unsigned n=0;
 if(!ok)goto done;
 for(size_t at=0;at<length;){offsets[n]=(unsigned)at;unsigned c=(unsigned char)text[at++],need=0,min=0;
  if(c<128){}else if(c>=0xc2&&c<=0xdf){c&=31;need=1;min=128;}else if(c>=0xe0&&c<=0xef){c&=15;need=2;min=2048;}else if(c>=0xf0&&c<=0xf4){c&=7;need=3;min=65536;}else c=0xfffd;
  unsigned used=0;while(used<need&&at<length&&((unsigned char)text[at]&0xc0)==0x80){c=(c<<6)|((unsigned char)text[at++]&63);used++;}
  if(used!=need||c<min||c>0x10ffff||(c>=0xd800&&c<=0xdfff))c=0xfffd;
  chars[n]=c;map[n]=(FriBidiStrIndex)n;scripts[n]=hb_unicode_script(hb_unicode_funcs_get_default(),c);n++;
 }offsets[n]=(unsigned)length;
 fribidi_get_bidi_types(chars,(FriBidiStrIndex)n,types);fribidi_get_bracket_types(chars,(FriBidiStrIndex)n,types,brackets);FriBidiParType base=rtl?FRIBIDI_PAR_RTL:FRIBIDI_PAR_LTR;
 if(!fribidi_get_par_embedding_levels_ex(types,brackets,(FriBidiStrIndex)n,&base,levels)){ok=0;goto done;}
 hb_script_t previous=HB_SCRIPT_UNKNOWN;
 for(unsigned i=0;i<n;i++){
  if(scripts[i]==HB_SCRIPT_COMMON||scripts[i]==HB_SCRIPT_INHERITED||scripts[i]==HB_SCRIPT_UNKNOWN){
   hb_script_t inherited=previous;if(inherited==HB_SCRIPT_UNKNOWN)for(unsigned j=i+1;j<n;j++)if(scripts[j]!=HB_SCRIPT_COMMON&&scripts[j]!=HB_SCRIPT_INHERITED&&scripts[j]!=HB_SCRIPT_UNKNOWN){inherited=scripts[j];break;}
   scripts[i]=inherited;
  }else previous=scripts[i];
 }
 if(!fribidi_reorder_line(0,types,(FriBidiStrIndex)n,0,base,levels,NULL,map)){ok=0;goto done;}
 for(unsigned i=0;i<n;){unsigned end=i+1;while(end<n&&levels[end]==levels[i]&&scripts[end]==scripts[i])end++;for(unsigned j=i;j<end;j++){starts[j]=i;ends[j]=end;}i=end;}
 BrowserShapedGlyph *result=NULL;unsigned used=0;
 for(unsigned visual=0;visual<n;){unsigned logical=(unsigned)map[visual],first=starts[logical],end=ends[logical];BrowserShapedGlyph *part=NULL;unsigned part_count=0;
  if(!ShapeRun(font,pixels,text+offsets[first],offsets[end]-offsets[first],levels[logical]&1,&part,&part_count)){free(result);ok=0;goto done;}
  BrowserShapedGlyph *grown=realloc(result,(used+part_count)*sizeof(*grown));if(part_count&&!grown){free(part);free(result);ok=0;goto done;}result=grown;
  for(unsigned j=0;j<part_count;j++){part[j].cluster+=offsets[first];result[used++]=part[j];}free(part);visual+=end-first;
 }*out=result;*count=used;
 done:free(chars);free(offsets);free(types);free(brackets);free(levels);free(map);free(scripts);free(starts);free(ends);return ok;
}
