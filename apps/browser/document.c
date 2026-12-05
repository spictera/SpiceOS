/* Initial native viewer uses NetSurf's real Hubbub tokenizer. It deliberately
 * does not claim NetSurf's DOM tree repair, CSS cascade or layout engine. */
#include "document.h"
#include <hubbub/parser.h>
#include <string.h>
#include <strings.h>
typedef struct ParseContext {
    BrowserDocument *doc; hubbub_parser *parser;
    BrowserRunKind kind; char href[BROWSER_URL_SIZE];
    int hidden,title,break_run,pending_space;
} ParseContext;
static int Equal(hubbub_string s,const char *name)
{return s.len==strlen(name)&&!strncasecmp((const char *)s.ptr,name,s.len);}
static void Copy(char *out,size_t cap,hubbub_string s)
{size_t n=s.len<cap-1?s.len:cap-1;memcpy(out,s.ptr,n);out[n]=0;}
static void Break(ParseContext *p){p->break_run=1;p->pending_space=0;}
static void Text(ParseContext *p,hubbub_string s)
{
    BrowserDocument *d=p->doc;
    if(p->title){size_t used=strlen(d->title);for(size_t i=0;i<s.len&&used<sizeof(d->title)-1;i++)d->title[used++]=s.ptr[i];d->title[used]=0;return;}
    if(p->hidden)return;
    for(size_t i=0;i<s.len;i++) {
        unsigned char c=s.ptr[i];
        if(c==' '||c=='\t'||c=='\n'||c=='\r'||c=='\f'){p->pending_space=1;continue;}
        if(d->used+3>=BROWSER_MAX_TEXT || (p->break_run && d->count==BROWSER_MAX_RUNS)){d->truncated=1;return;}
        if(!d->count||p->break_run){
            if(d->count)d->text[d->used++]=0;
            BrowserRun *r=&d->runs[d->count++];r->start=d->used;r->kind=p->kind;r->length=0;
            memcpy(r->href,p->href,sizeof(r->href));p->break_run=0;p->pending_space=0;
        }
        BrowserRun *r=&d->runs[d->count-1];
        if(p->pending_space&&r->length){d->text[d->used++]=' ';r->length++;}
        d->text[d->used++]=c;r->length++;d->text[d->used]=0;p->pending_space=0;
    }
}
/* Prefer a responsive candidate that fits the narrow browser viewport. */
void BrowserImageSelectSource(char out[BROWSER_URL_SIZE],const unsigned char *data,size_t length)
{
    hubbub_string set={.ptr=data,.len=length};
    size_t at=0;unsigned best=0;hubbub_string choice={0};
    while(at<set.len){
        while(at<set.len&&(set.ptr[at]==' '||set.ptr[at]==','))at++;
        size_t begin=at;while(at<set.len&&set.ptr[at]!=' '&&set.ptr[at]!='\t'&&set.ptr[at]!=',')at++;
        size_t end=at;while(at<set.len&&(set.ptr[at]==' '||set.ptr[at]=='\t'))at++;
        unsigned width=0;while(at<set.len&&set.ptr[at]>='0'&&set.ptr[at]<='9'){
            if(width<100000)width=width*10+set.ptr[at]-'0';at++;
        }
        if(at<set.len&&set.ptr[at]=='w'&&width&&width<=440&&width>best&&end-begin<BROWSER_URL_SIZE){
            best=width;choice.ptr=set.ptr+begin;choice.len=end-begin;
        }
        while(at<set.len&&set.ptr[at]!=',')at++;
    }
    if(best)Copy(out,BROWSER_URL_SIZE,choice);
}
static void Image(ParseContext *p,hubbub_tag tag)
{
    BrowserDocument *d=p->doc;
    if(d->count==BROWSER_MAX_RUNS){d->truncated=1;return;}
    BrowserRun *run=&d->runs[d->count];memset(run,0,sizeof(*run));
    run->kind=BROWSER_IMAGE;memcpy(run->href,p->href,sizeof(run->href));
    hubbub_string src={0},lazy={0},set={0};
    for(unsigned i=0;i<tag.n_attributes;i++){
        hubbub_attribute a=tag.attributes[i];
        if(Equal(a.name,"src"))src=a.value;
        else if(Equal(a.name,"data-src")||Equal(a.name,"data-lazy-src"))lazy=a.value;
        else if(Equal(a.name,"srcset")||Equal(a.name,"data-srcset")||Equal(a.name,"data-lazy-srcset"))set=a.value;
        else if(Equal(a.name,"alt"))Copy(run->alt,sizeof(run->alt),a.value);
    }
    if(lazy.len)src=lazy;
    if(src.len>=sizeof(run->src)){d->truncated=1;return;}
    if(src.len)Copy(run->src,sizeof(run->src),src);
    BrowserImageSelectSource(run->src,set.ptr,set.len);
    if(src.len&&run->src[0]){
        char original[BROWSER_URL_SIZE];Copy(original,sizeof(original),src);
        if(strcmp(original,run->src))memcpy(run->fallback,original,strlen(original)+1);
    }
    if(!run->src[0])return;
    d->count++;
    /* Keep image runs out of the text arena; start a new text run afterwards. */
    Break(p);
}
static hubbub_error Token(const hubbub_token *token,void *pw)
{
    ParseContext *p=pw;
    if(token->type==HUBBUB_TOKEN_CHARACTER){Text(p,token->data.character);return HUBBUB_OK;}
    if(token->type!=HUBBUB_TOKEN_START_TAG&&token->type!=HUBBUB_TOKEN_END_TAG)return HUBBUB_OK;
    hubbub_tag tag=token->data.tag;int start=token->type==HUBBUB_TOKEN_START_TAG;
    if(Equal(tag.name,"title")){p->title=start;return HUBBUB_OK;}
    if(Equal(tag.name,"head")||Equal(tag.name,"script")||Equal(tag.name,"style")||Equal(tag.name,"noscript")) {
        if(start)p->hidden++;else if(p->hidden)p->hidden--;
        if(start&&(Equal(tag.name,"script")||Equal(tag.name,"style"))){
            hubbub_parser_optparams model={.content_model={.model=HUBBUB_CONTENT_MODEL_CDATA}};
            return hubbub_parser_setopt(p->parser,HUBBUB_PARSER_CONTENT_MODEL,&model);
        }
        return HUBBUB_OK;
    }
    if(p->hidden)return HUBBUB_OK;
    if(start&&Equal(tag.name,"img")){Image(p,tag);return HUBBUB_OK;}
    if(Equal(tag.name,"a")) {
        Break(p);p->kind=start?BROWSER_LINK:BROWSER_TEXT;p->href[0]=0;
        if(start)for(unsigned i=0;i<tag.n_attributes;i++)if(Equal(tag.attributes[i].name,"href"))Copy(p->href,sizeof(p->href),tag.attributes[i].value);
    }else if(Equal(tag.name,"h1")||Equal(tag.name,"h2")||Equal(tag.name,"h3")) {
        Break(p);p->kind=start?BROWSER_HEADING:BROWSER_TEXT;
    }else if(Equal(tag.name,"p")||Equal(tag.name,"div")||Equal(tag.name,"li")||Equal(tag.name,"br")||Equal(tag.name,"hr")||Equal(tag.name,"pre"))Break(p);
    return HUBBUB_OK;
}
int BrowserParse(BrowserDocument *doc,const char *source,size_t length)
{
    if(!doc||!source)return -1;
    memset(doc,0,sizeof(*doc));
    ParseContext context={.doc=doc,.break_run=1};
    if(hubbub_parser_create("UTF-8",true,&context.parser)!=HUBBUB_OK)return -1;
    hubbub_parser_optparams options={.token_handler={.handler=Token,.pw=&context}};
    hubbub_error e=hubbub_parser_setopt(context.parser,HUBBUB_PARSER_TOKEN_HANDLER,&options);
    /* Keep the parser input workspace independent of the fetched page size. */
    for(size_t at=0;e==HUBBUB_OK&&at<length;){
        size_t n=length-at;if(n>4096)n=4096;
        e=hubbub_parser_parse_chunk(context.parser,(const uint8_t *)source+at,n);at+=n;
    }
    if(e==HUBBUB_OK)e=hubbub_parser_completed(context.parser);
    hubbub_parser_destroy(context.parser);
    return e==HUBBUB_OK?0:-1;
}
