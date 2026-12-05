#include "file_associations.h"
#include <string.h>
#include <stdint.h>
#ifdef WB_ASSOC_HOST_TEST
#include <stdlib.h>
#define Allocate(n) calloc(1,n)
#define Release(p) free(p)
#else
#include <exec/execbase.h>
#include <proto/exec.h>
#define Allocate(n) AllocVec(n,MEMF_CLEAR)
#define Release(p) FreeVec(p)
#endif
const char WB_DefaultAssociations[]=
    "# Extension<TAB>MIME type<TAB>Program\n"
    "mod\taudio/x-mod\tMODPlayer\n"
    "mp3\taudio/mpeg\tMP3Player\n"
    "mpg\tvideo/mpeg\tVideoPlayer\n"
    "mpeg\tvideo/mpeg\tVideoPlayer\n"
    "mpe\tvideo/mpeg\tVideoPlayer\n"
    "wasm\tapplication/wasm\tWasmRun\n";
static unsigned Lower(unsigned c){return c>='A'&&c<='Z'?c+32:c;}
static int Equal(const char *a,const char *b)
{while(*a&&Lower((unsigned char)*a)==Lower((unsigned char)*b)){a++;b++;}return !*a&&!*b;}
void WB_AssociationsFree(WB_Associations *set)
{
    if(!set)return;
    while(set->head){WB_Association *next=set->head->next;Release(set->head);set->head=next;}
    if(set->text)Release(set->text);if(set->storage)Release(set->storage);Release(set);
}
WB_Associations *WB_AssociationsParse(const char *text)
{
    if(!text)return NULL;
    size_t n=strlen(text);if(n==SIZE_MAX)return NULL;
    WB_Associations *set=Allocate(sizeof(*set));if(!set)return NULL;
    set->text=Allocate(n+1);set->storage=Allocate(n+1);
    if(!set->text||!set->storage)goto invalid;
    memcpy(set->text,text,n+1);memcpy(set->storage,text,n+1);
    char *line=set->storage;
    while(*line){
        char *next=strchr(line,'\n');if(next)*next++=0;
        size_t len=strlen(line);if(len&&line[len-1]=='\r')line[len-1]=0;
        if(*line&&*line!='#'){
            char *mime=strchr(line,'\t');if(!mime)goto invalid;*mime++=0;
            char *program=strchr(mime,'\t');if(!program)goto invalid;*program++=0;
            if(*line=='.')line++;
            if(!*line||!*mime||!*program||!strchr(mime,'/')||strchr(program,'\t'))goto invalid;
            for(char *c=line;*c;c++){
                if(!((*c>='a'&&*c<='z')||(*c>='A'&&*c<='Z')||(*c>='0'&&*c<='9')||*c=='_'||*c=='-'||*c=='+'))goto invalid;
                *c=Lower((unsigned char)*c);
            }
            for(char *c=mime;*c;c++)if((unsigned char)*c<=32||*c==127)goto invalid;
            for(char *c=program;*c;c++)if((unsigned char)*c<32||*c==127)goto invalid;
            for(WB_Association *r=set->head;r;r=r->next)if(Equal(r->extension,line))goto invalid;
            WB_Association *row=Allocate(sizeof(*row));if(!row)goto invalid;
            row->extension=line;row->mime=mime;row->program=program;row->next=set->head;set->head=row;
        }
        if(!next)break;line=next;
    }
    return set;
invalid:
    WB_AssociationsFree(set);return NULL;
}
const WB_Association *WB_AssociationsFind(const WB_Associations *set,const char *path)
{
    if(!set||!path)return NULL;
    const char *base=strrchr(path,'/');base=base?base+1:path;
    const char *dot=strrchr(base,'.');if(!dot||dot==base||!dot[1])return NULL;
    for(WB_Association *r=set->head;r;r=r->next)if(Equal(r->extension,dot+1))return r;
    return NULL;
}
