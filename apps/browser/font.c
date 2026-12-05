#include "font.h"
#include "font_engine.h"
#include "font_source.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <libcss/font_face.h>
#define FONT_RESOURCES 48
#define FONT_INSTANCES 96
#define FONT_GLYPHS 64
typedef struct FontResource {const css_font_face *definition;lwc_string *family;BrowserFontFace *face;unsigned source;int weight,italic,done;char url[HTTP_URL_SIZE];} FontResource;
typedef struct Glyph {struct Glyph *next;BrowserFontGlyph metrics;lv_draw_buf_t *bitmap;unsigned stamp,pins;uint32_t unicode;} Glyph;
typedef struct FontInstance {struct FontInstance *next;lv_font_t font;FontResource *resource;Glyph *glyphs;int pixels,requested_height;unsigned count,stamp;} FontInstance;
static FontResource resources[FONT_RESOURCES];static unsigned resource_count,instance_count;
static FontResource *active;
static FontInstance *instances;
static FontResource default_resource;
extern const unsigned char BrowserDefaultFontData[];
extern const size_t BrowserDefaultFontSize;
extern void uart_puts(const char *);
static int Weight(unsigned weight)
{if(weight==CSS_FONT_WEIGHT_NORMAL)return 400;if(weight==CSS_FONT_WEIGHT_BOLD)return 700;return weight>=CSS_FONT_WEIGHT_100&&weight<=CSS_FONT_WEIGHT_900?(int)(weight-CSS_FONT_WEIGHT_100+1)*100:400;}
static FontResource *Find(const StyledNode *n,int create)
{
 lwc_string **families=NULL;css_computed_font_family(n->style,&families);if(!families)return NULL;
 int weight=Weight(css_computed_font_weight(n->style)),italic=css_computed_font_style(n->style)!=CSS_FONT_STYLE_NORMAL;
 for(unsigned f=0;families[f];f++){
  css_select_font_faces_results *result=NULL;
  if(css_select_font_faces(n->page->selection,&n->page->media,&n->page->units,families[f],&result)!=CSS_OK)return NULL;
  const css_font_face *best=NULL;int distance=100000;
  if(result)for(unsigned i=0;i<result->n_font_faces;i++){
   const css_font_face *face=result->font_faces[i];int w=Weight(css_font_face_font_weight(face)),style=css_font_face_font_style(face)!=CSS_FONT_STYLE_NORMAL;
   int delta=w-weight;if(delta<0)delta=-delta;delta+=(style!=italic)*2000;
   if(delta<distance){best=face;distance=delta;}
  }
  if(result)css_select_font_faces_results_destroy(result);
  if(!best)continue;
  for(unsigned i=0;i<resource_count;i++)if(resources[i].definition==best)return &resources[i];
  if(!create||resource_count==FONT_RESOURCES)return NULL;
  FontResource *resource=&resources[resource_count++];resource->definition=best;resource->family=lwc_string_ref(families[f]);resource->weight=weight;resource->italic=italic;return resource;
 }
 return NULL;
}
int BrowserFontsPrepare(StyledPage *page)
{
 for(StyledNode *n=page->nodes;n;n=n->all_next)if(n->style&&css_computed_display(n->style,false)!=CSS_DISPLAY_NONE)Find(n,1);
 return 1;
}
int BrowserFontsNext(char url[HTTP_URL_SIZE])
{
 for(unsigned i=0;i<resource_count;i++){
  FontResource *r=&resources[i];if(r->done)continue;uint32_t count=0;css_font_face_count_srcs(r->definition,&count);
  while(r->source<count){
   const css_font_face_src *src=NULL;css_font_face_get_src(r->definition,r->source,&src);
   lwc_string *location=NULL;if(src&&css_font_face_src_location_type(src)==CSS_FONT_FACE_LOCATION_TYPE_URI)css_font_face_src_get_location(src,&location);
   if(location&&lwc_string_length(location)<HTTP_URL_SIZE){
    size_t size=lwc_string_length(location);memcpy(r->url,lwc_string_data(location),size);r->url[size]=0;
    if(BrowserFontSourceSupported(css_font_face_src_format(src),r->url,size)){strcpy(url,r->url);active=r;return 1;}
   }
   r->source++;
  }
  r->done=1;
 }
 active=NULL;return 0;
}
void BrowserFontsLoaded(const HttpResult *result,const char *body)
{
 if(!active)return;
 if(!result->error)active->face=BrowserFontFaceCreate(body,result->length);
 if(active->face){active->done=1;uart_puts("Browser: loaded web font ");uart_puts(active->url);uart_puts("\r\n");}
 else{active->source++;uart_puts("Browser: web font failed ");uart_puts(active->url);uart_puts("\r\n");}
 active=NULL;
}
static Glyph *LoadGlyph(FontInstance *font,uint32_t unicode,unsigned index)
{
 for(Glyph *g=font->glyphs;g;g=g->next)if((index&&g->metrics.index==index)||(unicode&&g->unicode==unicode)){g->stamp=++font->stamp;return g;}
 BrowserFontGlyph glyph;
 int ok=index?BrowserFontRenderIndex(font->resource->face,font->pixels,index,&glyph):BrowserFontRender(font->resource->face,font->pixels,unicode,&glyph);
 if(!ok)return NULL;
 for(Glyph *g=font->glyphs;g;g=g->next)if(g->metrics.index==glyph.index){free(glyph.pixels);g->stamp=++font->stamp;return g;}
 Glyph *entry=NULL;
 if(font->count>=FONT_GLYPHS){
  for(Glyph *g=font->glyphs;g;g=g->next)if(!g->pins&&(!entry||g->stamp<entry->stamp))entry=g;
  if(!entry){free(glyph.pixels);return NULL;}
  if(entry->bitmap)lv_draw_buf_destroy(entry->bitmap);free(entry->metrics.pixels);
 }else{entry=calloc(1,sizeof(*entry));if(!entry){free(glyph.pixels);return NULL;}entry->next=font->glyphs;font->glyphs=entry;font->count++;}
 entry->metrics=glyph;entry->unicode=unicode;entry->stamp=++font->stamp;entry->bitmap=NULL;
 if(glyph.width&&glyph.height){
  entry->bitmap=lv_draw_buf_create(glyph.width,glyph.height,LV_COLOR_FORMAT_A8,LV_STRIDE_AUTO);
  if(!entry->bitmap){free(entry->metrics.pixels);memset(&entry->metrics,0,sizeof(entry->metrics));entry->unicode=0;return NULL;}
  for(unsigned y=0;y<glyph.height;y++)memcpy(entry->bitmap->data+(size_t)y*entry->bitmap->header.stride,glyph.pixels+(size_t)y*glyph.width,glyph.width);
  free(entry->metrics.pixels);entry->metrics.pixels=NULL;
 }
 return entry;
}
static bool Descriptor(const lv_font_t *font,lv_font_glyph_dsc_t *out,uint32_t unicode,uint32_t next)
{
 FontInstance *instance=(FontInstance *)font->dsc;
 if(unicode<32){memset(out,0,sizeof(*out));out->format=LV_FONT_GLYPH_FORMAT_NONE;return true;}
 Glyph *g=LoadGlyph(instance,unicode,0);if(!g)return false;
 memset(out,0,sizeof(*out));int advance=g->metrics.advance+BrowserFontKern(instance->resource->face,instance->pixels,g->metrics.index,next);
 out->adv_w=advance<0?0:advance;out->box_w=g->metrics.width;out->box_h=g->metrics.height;out->ofs_x=g->metrics.left;out->ofs_y=g->metrics.top-(int)g->metrics.height;
 out->gid.index=g->metrics.index;out->format=LV_FONT_GLYPH_FORMAT_A8;return true;
}
static const void *Bitmap(lv_font_glyph_dsc_t *dsc,lv_draw_buf_t *unused)
{
 (void)unused;FontInstance *font=(FontInstance *)dsc->resolved_font->dsc;
 Glyph *g=LoadGlyph(font,0,dsc->gid.index);if(!g)return NULL;g->pins++;dsc->entry=(lv_cache_entry_t *)g;return g->bitmap;
}
static void Release(const lv_font_t *font,lv_font_glyph_dsc_t *dsc)
{(void)font;Glyph *glyph=(Glyph *)dsc->entry;if(glyph&&glyph->pins)glyph->pins--;dsc->entry=NULL;}
static const lv_font_t *FontForResource(FontResource *resource,const StyledNode *n,int pixels,const lv_font_t *fallback)
{
 if(!resource||!resource->face)return fallback;
 css_fixed value;css_unit unit;unsigned line=css_computed_line_height(n->style,&value,&unit);int requested_height=0;
 if(line==CSS_LINE_HEIGHT_NUMBER)requested_height=(int)(((int64_t)value*pixels+(1<<(CSS_RADIX_POINT-1)))>>CSS_RADIX_POINT);
 else if(line==CSS_LINE_HEIGHT_DIMENSION)requested_height=StyledPixels(n,value,unit,pixels);
 if(requested_height<0)requested_height=0;if(requested_height>2048)requested_height=2048;
 for(FontInstance *font=instances;font;font=font->next)if(font->resource==resource&&font->pixels==pixels&&font->requested_height==requested_height)return &font->font;
 if(instance_count==FONT_INSTANCES)return fallback;
 int height,baseline;if(!BrowserFontMetrics(resource->face,pixels,&height,&baseline))return fallback;
 FontInstance *font=calloc(1,sizeof(*font));if(!font)return fallback;
 font->requested_height=requested_height;
 if(requested_height){baseline+=(requested_height-height)/2;height=requested_height;}
 font->resource=resource;font->pixels=pixels;font->font=(lv_font_t){.get_glyph_dsc=Descriptor,.get_glyph_bitmap=Bitmap,.release_glyph=Release,.line_height=height,.base_line=baseline,.dsc=font,.fallback=fallback,.underline_thickness=1,.kerning=LV_FONT_KERNING_NORMAL};
 font->next=instances;instances=font;instance_count++;return &font->font;
}
const lv_font_t *BrowserFontForNode(const StyledNode *n,int pixels,const lv_font_t *fallback)
{return FontForResource(Find(n,0),n,pixels,fallback);}
int BrowserFontIsNative(const lv_font_t *font){return font&&font->get_glyph_dsc==Descriptor;}
static void ClearShapedRuns(void);
void BrowserFontsClear(void)
{
 ClearShapedRuns();
 for(FontInstance *font=instances;font;){FontInstance *next=font->next;for(Glyph *g=font->glyphs;g;){Glyph *next_g=g->next;if(g->bitmap)lv_draw_buf_destroy(g->bitmap);free(g->metrics.pixels);free(g);g=next_g;}free(font);font=next;}
 for(unsigned i=0;i<resource_count;i++){BrowserFontFaceDestroy(resources[i].face);lwc_string_unref(resources[i].family);}
 BrowserFontFaceDestroy(default_resource.face);memset(&default_resource,0,sizeof(default_resource));
 memset(resources,0,sizeof(resources));resource_count=instance_count=0;instances=NULL;active=NULL;
}

/* A run font maps visual glyph positions to private-use text. LVGL still owns
 * clipping and line boxes; OpenType substitutions and mark positioning come
 * from HarfBuzz rather than isolated Unicode character lookup. */
typedef struct ShapedRun {struct ShapedRun *next;FontInstance *instance;lv_font_t font;BrowserShapedGlyph *glyphs;unsigned count;int space;} ShapedRun;
static ShapedRun *shaped_runs;
static bool ShapedDescriptor(const lv_font_t *font,lv_font_glyph_dsc_t *out,uint32_t code,uint32_t next)
{
 (void)next;ShapedRun *run=(ShapedRun *)font->dsc;
 if(code==32&&run->space>=0)code=0xf0000+(unsigned)run->space;
 if(code<0xf0000||code-0xf0000>=run->count)return false;
 BrowserShapedGlyph *position=&run->glyphs[code-0xf0000];Glyph *glyph=LoadGlyph(run->instance,0,position->index);if(!glyph)return false;
 memset(out,0,sizeof(*out));out->adv_w=(position->advance+32)/64;out->box_w=glyph->metrics.width;out->box_h=glyph->metrics.height;
 out->ofs_x=glyph->metrics.left+(position->x_offset+32)/64;out->ofs_y=glyph->metrics.top-(int)glyph->metrics.height+(position->y_offset+32)/64;
 out->gid.index=position->index;out->format=LV_FONT_GLYPH_FORMAT_A8;return true;
}
static const void *ShapedBitmap(lv_font_glyph_dsc_t *dsc,lv_draw_buf_t *unused)
{
 ShapedRun *run=(ShapedRun *)dsc->resolved_font->dsc;(void)unused;Glyph *glyph=LoadGlyph(run->instance,0,dsc->gid.index);if(!glyph)return NULL;glyph->pins++;dsc->entry=(lv_cache_entry_t *)glyph;return glyph->bitmap;
}
void BrowserFontSetText(lv_obj_t *label,const StyledNode *node,const char *text)
{
 const lv_font_t *font=lv_obj_get_style_text_font(label,0);int complex=0;
 for(const unsigned char *p=(const unsigned char *)text;*p;p++)if(*p>=0xcc){complex=1;break;}
 if(complex&&!BrowserFontIsNative(font)){
  if(!default_resource.face)default_resource.face=BrowserFontFaceCreate(BrowserDefaultFontData,BrowserDefaultFontSize);
  css_fixed value;css_unit unit;css_computed_font_size(node->style,&value,&unit);int pixels=StyledPixels(node,value,unit,16);
  font=FontForResource(&default_resource,node,pixels,font);if(BrowserFontIsNative(font))lv_obj_set_style_text_font(label,font,0);
 }
 if(!complex||!BrowserFontIsNative(font)||strchr(text,'\n')){lv_label_set_text(label,text);return;}
 FontInstance *instance=(FontInstance *)font->dsc;ShapedRun *run=calloc(1,sizeof(*run));if(!run){lv_label_set_text(label,text);return;}
 int rtl=css_computed_direction(node->style)==CSS_DIRECTION_RTL;
 if(!BrowserFontShape(instance->resource->face,instance->pixels,text,strlen(text),rtl,&run->glyphs,&run->count)||run->count>65534){free(run->glyphs);free(run);lv_label_set_text(label,text);return;}
 char *encoded=malloc((size_t)run->count*4+1);if(!encoded){free(run->glyphs);free(run);lv_label_set_text(label,text);return;}
 size_t at=0;run->space=-1;
 for(unsigned i=0;i<run->count;i++){
  if(text[run->glyphs[i].cluster]==' '){if(run->space<0)run->space=(int)i;encoded[at++]=' ';continue;}
  uint32_t code=0xf0000+i;encoded[at++]=0xf0|(code>>18);encoded[at++]=0x80|((code>>12)&63);encoded[at++]=0x80|((code>>6)&63);encoded[at++]=0x80|(code&63);
 }encoded[at]=0;
 run->instance=instance;run->font=*font;run->font.dsc=run;run->font.get_glyph_dsc=ShapedDescriptor;run->font.get_glyph_bitmap=ShapedBitmap;run->font.fallback=NULL;run->font.kerning=LV_FONT_KERNING_NONE;run->next=shaped_runs;shaped_runs=run;
 lv_obj_set_style_text_font(label,&run->font,0);lv_label_set_text(label,encoded);free(encoded);
}
static void ClearShapedRuns(void)
{while(shaped_runs){ShapedRun *next=shaped_runs->next;free(shaped_runs->glyphs);free(shaped_runs);shaped_runs=next;}}
