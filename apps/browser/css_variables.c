/* CSS custom properties are computed in the declaring element's scope before
 * inheritance. Maps are immutable once selection begins evaluating values. */
#include "css_variables.h"
#include <stdlib.h>
#include <string.h>
#define VARIABLE_LIMIT (256u*1024u)
#define VARIABLE_DEPTH 128
struct Entry {
 struct Entry *next;
 lwc_string *name,*raw,*computed;
 uint32_t specificity;
 unsigned rank,state; /* 0 unevaluated, 1 active, 2 valid, 3 invalid */
};
struct BrowserVariables {BrowserVariables *parent;struct Entry *entries;};
typedef struct {struct Entry *stack[VARIABLE_DEPTH];unsigned depth,nesting;} Evaluation;
typedef struct {char *data;size_t length,capacity;} Buffer;
static css_error Append(Buffer *b,const char *s,size_t n)
{
 if(n>VARIABLE_LIMIT-b->length)return CSS_INVALID;
 if(b->length+n+1>b->capacity){size_t cap=(b->length+n+1)*2;char *p=realloc(b->data,cap);if(!p)return CSS_NOMEM;b->data=p;b->capacity=cap;}
 memcpy(b->data+b->length,s,n);b->length+=n;b->data[b->length]=0;return CSS_OK;
}
BrowserVariables *BrowserVariablesCreate(BrowserVariables *parent)
{BrowserVariables *v=calloc(1,sizeof(*v));if(v)v->parent=parent;return v;}
void BrowserVariablesDestroy(BrowserVariables *v)
{if(!v)return;for(struct Entry *e=v->entries;e;){struct Entry *next=e->next;lwc_string_unref(e->name);lwc_string_unref(e->raw);lwc_string_unref(e->computed);free(e);e=next;}free(v);}
static struct Entry *Find(BrowserVariables *v,const char *name,size_t size)
{for(struct Entry *e=v?v->entries:NULL;e;e=e->next)if(lwc_string_length(e->name)==size&&!memcmp(lwc_string_data(e->name),name,size))return e;return NULL;}
css_error BrowserVariablesSet(BrowserVariables *v,lwc_string *name,lwc_string *raw,css_origin origin,uint32_t specificity,bool important)
{
 unsigned rank=important?5-(unsigned)origin:(unsigned)origin;
 struct Entry *e=Find(v,lwc_string_data(name),lwc_string_length(name));
 if(e&&(rank<e->rank||(rank==e->rank&&specificity<e->specificity)))return CSS_OK;
 if(!e){e=calloc(1,sizeof(*e));if(!e)return CSS_NOMEM;e->name=lwc_string_ref(name);e->next=v->entries;v->entries=e;}
 lwc_string_unref(e->raw);lwc_string_unref(e->computed);e->computed=NULL;e->raw=lwc_string_ref(raw);e->rank=rank;e->specificity=specificity;e->state=0;return CSS_OK;
}
static int Space(char c){return c==' '||c=='\n'||c=='\r'||c=='\t'||c=='\f';}
static int Ident(char c){return (c>='a'&&c<='z')||(c>='A'&&c<='Z')||(c>='0'&&c<='9')||c=='-'||c=='_'||(unsigned char)c>=128;}
/* Find the end and first top-level comma of a var() argument. */
static int Arguments(const char *s,size_t n,size_t begin,size_t *end,size_t *comma)
{
 unsigned depth=0;char quote=0;*comma=n;
 for(size_t i=begin;i<n;i++){
  char c=s[i];if(c=='\\'){i++;continue;}
  if(quote){if(c==quote)quote=0;continue;}
  if(c=='\''||c=='"'){quote=c;continue;}
  if(c=='('||c=='['||c=='{')depth++;
  else if(c==')'){if(!depth){*end=i;return 1;}depth--;}
  else if(c==']'||c=='}'){if(!depth)return 0;depth--;}
  else if(c==','&&!depth&&*comma==n)*comma=i;
 }
 return 0;
}
static css_error Resolve(BrowserVariables *,const char *,size_t,Evaluation *,lwc_string **);
static css_error Expand(BrowserVariables *,const char *,size_t,Evaluation *,Buffer *);
static css_error ExpandBody(BrowserVariables *v,const char *s,size_t n,Evaluation *ev,Buffer *out)
{
 char quote=0;size_t previous=0;
 for(size_t i=0;i<n;i++){
  char c=s[i];if(c=='\\'){i++;continue;}
  if(quote){if(c==quote)quote=0;continue;}
  if(c=='\''||c=='"'){quote=c;continue;}
  if(i+4>n || (s[i]!='v'&&s[i]!='V') ||
     (s[i+1]!='a'&&s[i+1]!='A') || (s[i+2]!='r'&&s[i+2]!='R') ||
     s[i+3]!='(' || (i&&Ident(s[i-1])))continue;
  size_t end,comma;
  if(!Arguments(s,n,i+4,&end,&comma))return CSS_INVALID;
  size_t first=i+4,last=comma<n?comma:end;
  while(first<last&&Space(s[first]))first++;
  while(last>first&&Space(s[last-1]))last--;
  if(last-first<=2||s[first]!='-'||s[first+1]!='-')return CSS_INVALID;
  for(size_t k=first;k<last;k++)if(!Ident(s[k]))return CSS_INVALID;
  lwc_string *value=NULL;
  css_error error=Resolve(v,s+first,last-first,ev,&value);
  if(error==CSS_NOMEM)return error;
  error=Append(out,s+previous,i-previous);if(error!=CSS_OK)return error;
  error=Append(out," ",1);if(error!=CSS_OK)return error;
  if(value)error=Append(out,lwc_string_data(value),lwc_string_length(value));
  else if(comma<n)error=Expand(v,s+comma+1,end-comma-1,ev,out);
  else return CSS_INVALID;
  if(error!=CSS_OK)return error;
  error=Append(out," ",1);if(error!=CSS_OK)return error;
  i=end;previous=end+1;
 }
 return Append(out,s+previous,n-previous);
}
static css_error Expand(BrowserVariables *v,const char *s,size_t n,Evaluation *ev,Buffer *out)
{
 if(ev->nesting==VARIABLE_DEPTH)return CSS_INVALID;
 ev->nesting++;
 css_error error=ExpandBody(v,s,n,ev,out);
 ev->nesting--;
 return error;
}
static int Keyword(const char *s,size_t n,const char *word)
{
 size_t length=strlen(word);if(n!=length)return 0;
 for(size_t i=0;i<n;i++){char c=s[i];if(c>='A'&&c<='Z')c+=32;if(c!=word[i])return 0;}return 1;
}
static css_error Resolve(BrowserVariables *v,const char *name,size_t size,Evaluation *ev,lwc_string **value)
{
 *value=NULL;if(!v)return CSS_INVALID;
 struct Entry *e=Find(v,name,size);
 if(!e)return Resolve(v->parent,name,size,ev,value);
 if(e->state==2){*value=e->computed;return CSS_OK;}
 if(e->state==3)return CSS_INVALID;
 if(e->state==1){unsigned i=0;while(i<ev->depth&&ev->stack[i]!=e)i++;for(;i<ev->depth;i++)ev->stack[i]->state=3;return CSS_INVALID;}
 if(ev->depth==VARIABLE_DEPTH)return CSS_INVALID;
 const char *s=lwc_string_data(e->raw);size_t n=lwc_string_length(e->raw);
 while(n&&Space(*s)){s++;n--;}while(n&&Space(s[n-1]))n--;
 if(Keyword(s,n,"initial")){e->state=3;return CSS_INVALID;}
 if(Keyword(s,n,"inherit")||Keyword(s,n,"unset")){
  css_error error=Resolve(v->parent,name,size,ev,value);
  if(error==CSS_OK){e->computed=lwc_string_ref(*value);e->state=2;}else if(error!=CSS_NOMEM)e->state=3;
  return error;
 }
 /* Cascade layers and revert require an origin history, not literal tokens. */
 if(Keyword(s,n,"revert")||Keyword(s,n,"revert-layer")){e->state=3;return CSS_INVALID;}
 e->state=1;ev->stack[ev->depth++]=e;
 Buffer out={0};
 css_error error=Expand(v,s,n,ev,&out);
 ev->depth--;
 if(e->state==3)error=CSS_INVALID;
 if(error==CSS_OK && lwc_intern_string(out.data?out.data:"",out.length,&e->computed)!=lwc_error_ok)error=CSS_NOMEM;
 free(out.data);
 e->state=error==CSS_OK?2:error==CSS_NOMEM?0:3;
 if(error==CSS_OK)*value=e->computed;
 return error;
}
css_error BrowserVariablesExpand(BrowserVariables *v,lwc_string *input,lwc_string **output)
{
 Evaluation ev={0};Buffer out={0};*output=NULL;
 css_error error=Expand(v,lwc_string_data(input),lwc_string_length(input),&ev,&out);
 if(error==CSS_OK&&lwc_intern_string(out.data?out.data:"",out.length,output)!=lwc_error_ok)error=CSS_NOMEM;
 free(out.data);return error;
}
