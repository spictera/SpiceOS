#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_SYSTEM_H
#include FT_ERRORS_H
#include <stdlib.h>
#include <string.h>
static void *Allocate(FT_Memory memory,long size){(void)memory;return size>0?malloc((size_t)size):NULL;}
static void Release(FT_Memory memory,void *block){(void)memory;free(block);}
static void *Resize(FT_Memory memory,long old,long size,void *block){(void)memory;(void)old;return size>0?realloc(block,(size_t)size):NULL;}
FT_Memory FT_New_Memory(void)
{FT_Memory memory=malloc(sizeof(*memory));if(memory){memory->user=NULL;memory->alloc=Allocate;memory->free=Release;memory->realloc=Resize;}return memory;}
void FT_Done_Memory(FT_Memory memory){free(memory);}
FT_Error FT_Stream_Open(FT_Stream stream,const char *path){(void)stream;(void)path;return FT_Err_Cannot_Open_Resource;}
/* Heap sort keeps allocation bounded; capability-aware memcpy preserves pointer
 * fields when FreeType sorts table indexes or character maps. */
static void Swap(unsigned char *a,unsigned char *b,size_t width,void *scratch)
{memcpy(scratch,a,width);memcpy(a,b,width);memcpy(b,scratch,width);}
static void Sift(unsigned char *base,size_t root,size_t count,size_t width,int (*compare)(const void *,const void *),void *scratch)
{while(root<count/2){size_t child=root*2+1;if(child+1<count&&compare(base+child*width,base+(child+1)*width)<0)child++;if(compare(base+root*width,base+child*width)>=0)return;Swap(base+root*width,base+child*width,width,scratch);root=child;}}
void BrowserFTQsort(void *base,size_t count,size_t width,int (*compare)(const void *,const void *))
{
 if(count<2||!width||count>(size_t)-1/width)return;
 void *scratch=malloc(width);if(!scratch)return;
 for(size_t i=count/2;i>0;i--)Sift(base,i-1,count,width,compare,scratch);
 for(size_t i=count-1;i>0;i--){Swap(base,(unsigned char *)base+i*width,width,scratch);Sift(base,0,i,width,compare,scratch);}free(scratch);
}

char *BrowserFTStrrchr(const char *s,int ch){const char *last=NULL;do{if(*s==(char)ch)last=s;}while(*s++);return (char *)last;}
char *BrowserFTStrcat(char *d,const char *s){size_t n=strlen(d);strcpy(d+n,s);return d;}
