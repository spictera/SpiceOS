#include "grid.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
static void Skip(const char **s){while(isspace((unsigned char)**s))(*s)++;}
typedef struct {int value,minimum;unsigned unit;} Track;
enum {PX,PERCENT,EM,REM,FR,AUTO};
static int Number(const char **s,int *number)
{
 const char *p=*s;int n=0,f=0,scale=1,seen=0;
 while(*p>='0'&&*p<='9'){if(n>100000)return 0;n=n*10+*p++-'0';seen=1;}
 if(*p=='.'){p++;while(*p>='0'&&*p<='9'){if(scale<1000){f=f*10+*p-'0';scale*=10;}p++;seen=1;}}
 if(!seen)return 0;*number=n*1024+f*1024/scale;*s=p;return 1;
}
static int Single(const char **s,Track *track)
{
 Skip(s);track->minimum=0;
 if(!strncmp(*s,"auto",4)){*s+=4;track->unit=AUTO;track->value=0;return 1;}
 if(!strncmp(*s,"min-content",11)){*s+=11;track->unit=AUTO;track->value=0;return 1;}
 if(!strncmp(*s,"max-content",11)){*s+=11;track->unit=AUTO;track->value=0;return 1;}
 if(!Number(s,&track->value))return 0;
 if(!strncmp(*s,"rem",3)){*s+=3;track->unit=REM;}
 else if(!strncmp(*s,"px",2)){*s+=2;track->unit=PX;}
 else if(!strncmp(*s,"em",2)){*s+=2;track->unit=EM;}
 else if(!strncmp(*s,"fr",2)){*s+=2;track->unit=FR;}
 else if(**s=='%'){(*s)++;track->unit=PERCENT;}
 else if(!track->value)track->unit=PX;
 else return 0;
 return 1;
}
static int Pixels(Track t,int available,int em,int rem)
{
 int64_t value=t.value;
 if(t.unit==PERCENT)value=value*available/100;
 else if(t.unit==EM)value*=em;else if(t.unit==REM)value*=rem;
 value/=1024;return value>1000000?1000000:(int)value;
}
static int List(const char **s,Track *tracks,unsigned *count,unsigned capacity,int available,int gap,int em,int rem,unsigned depth)
{
 if(depth>8)return 0;
 for(;;){
  Skip(s);if(!**s||**s==')')return 1;
  if(**s=='['){while(**s&&**s!=']')(*s)++;if(!**s)return 0;(*s)++;continue;}
  if(!strncmp(*s,"repeat(",7)){
   *s+=7;Skip(s);int repeats=1,automatic=0;
   if(!strncmp(*s,"auto-fill",9)){*s+=9;automatic=1;}
   else if(!strncmp(*s,"auto-fit",8)){*s+=8;automatic=1;}
   else{if(!Number(s,&repeats)||repeats%1024)return 0;repeats/=1024;}
   if(repeats<1||repeats>(int)capacity)return 0;Skip(s);if(**s!=',')return 0;(*s)++;
   unsigned first=*count;
   if(!List(s,tracks,count,capacity,available,gap,em,rem,depth+1)||**s!=')')return 0;(*s)++;
   unsigned size=*count-first;if(!size)return 0;
   if(automatic){
    int minimum=0;for(unsigned k=first;k<*count;k++)minimum+=tracks[k].unit==FR?tracks[k].minimum:Pixels(tracks[k],available<0?0:available,em,rem);
    minimum+=gap*(int)(size-1);if(minimum<1)minimum=1;
    repeats=available<0?1:(available+gap)/(minimum+gap);if(repeats<1)repeats=1;
    unsigned maximum=(capacity-first)/size;if((unsigned)repeats>maximum)repeats=(int)maximum;
   }
   if(size*(unsigned)(repeats-1)>capacity-*count)return 0;
   for(int i=1;i<repeats;i++)for(unsigned k=0;k<size;k++)tracks[(*count)++]=tracks[first+k];
   continue;
  }
  if(*count==capacity)return 0;
  Track t={0};
  if(!strncmp(*s,"minmax(",7)){
   *s+=7;Track minimum;if(!Single(s,&minimum)||minimum.unit==FR)return 0;Skip(s);if(**s!=',')return 0;(*s)++;
   if(!Single(s,&t))return 0;Skip(s);if(**s!=')')return 0;(*s)++;
   t.minimum=minimum.unit==AUTO?0:Pixels(minimum,available,em,rem);
  }else if(!Single(s,&t))return 0;
  tracks[(*count)++]=t;
 }
}
int BrowserGridTracks(const char *source,int available,int gap,int em,int rem,int32_t *out,unsigned capacity)
{
 if(!source)return 0;const char *s=source;Skip(&s);if(!strcmp(s,"none"))return 0;
 Track tracks[BROWSER_GRID_ROWS];unsigned count=0;if(capacity>BROWSER_GRID_ROWS)capacity=BROWSER_GRID_ROWS;
 if(!List(&s,tracks,&count,capacity,available,gap,em,rem,0)||*s||!count)return 0;
 int64_t fixed=count>1?(int64_t)gap*(count-1):0,weights=0;
 for(unsigned i=0;i<count;i++){
  Track t=tracks[i];if(t.unit==FR){out[i]=t.minimum;weights+=t.value;fixed+=t.minimum;}
  else if(t.unit==AUTO)out[i]=-1;
  else{out[i]=Pixels(t,available<0?0:available,em,rem);if(out[i]<t.minimum)out[i]=t.minimum;fixed+=out[i];}
 }
 /* Freeze flexible tracks whose minimum exceeds their proportional share. */
 unsigned frozen[BROWSER_GRID_ROWS]={0};
 if(available>=0&&weights){
  for(unsigned pass=0;pass<count;pass++){
   int changed=0;int64_t room=available-(count>1?(int64_t)gap*(count-1):0);
   for(unsigned i=0;i<count;i++)if(tracks[i].unit!=FR||frozen[i]){if(out[i]>0)room-=out[i];}
   if(room<0)room=0;
   for(unsigned i=0;i<count;i++)if(tracks[i].unit==FR&&!frozen[i]&&(int64_t)tracks[i].minimum*weights>room*tracks[i].value){frozen[i]=1;weights-=tracks[i].value;changed=1;}
   if(!changed||!weights)break;
  }
  int64_t room=available-(count>1?(int64_t)gap*(count-1):0),used=0,weight=0;
  for(unsigned i=0;i<count;i++)if(tracks[i].unit!=FR||frozen[i]){if(out[i]>0)room-=out[i];}
  if(room<0)room=0;
  for(unsigned i=0;i<count;i++)if(tracks[i].unit==FR&&!frozen[i]){weight+=tracks[i].value;int64_t end=weights?room*weight/weights:0;out[i]=(int32_t)(end-used);used=end;}
 }else for(unsigned i=0;i<count;i++)if(tracks[i].unit==FR)out[i]=available<0?-2:tracks[i].minimum;
 return (int)count;
}
static int Store(BrowserGrid *grid,unsigned property,const char *value,unsigned rank,uint32_t specificity)
{
 if(grid->value[property]&&(rank<grid->rank[property]||(rank==grid->rank[property]&&specificity<grid->specificity[property])))return 1;
 char *copy=malloc(strlen(value)+1);if(!copy)return 0;strcpy(copy,value);free(grid->value[property]);grid->value[property]=copy;grid->rank[property]=rank;grid->specificity[property]=specificity;return 1;
}
void BrowserGridDestroy(BrowserGrid *grid){if(!grid)return;for(unsigned i=0;i<GRID_PROPERTIES;i++)free(grid->value[i]);free(grid->areas);free(grid);}
static int WideValue(const char *value)
{
 Skip(&value);size_t length=strlen(value);while(length&&isspace((unsigned char)value[length-1]))length--;
 const char *words[]={"none","initial","unset","inherit","revert","revert-layer"};
 for(unsigned i=0;i<sizeof(words)/sizeof(words[0]);i++)if(strlen(words[i])==length&&!memcmp(words[i],value,length))return 1;
 return 0;
}

/* Parse named template areas once; reject ragged rows and nonrectangular names
 * so an invalid declaration cannot silently move children to the wrong cell. */
static int Areas(const char *value,BrowserGridArea **out,unsigned *count,unsigned *columns,unsigned *rows)
{
 *out=NULL;*count=*columns=*rows=0;Skip(&value);if(!strcmp(value,"none"))return 1;
 BrowserGridArea *areas=calloc(128,sizeof(*areas));if(!areas)return -1;
 while(*value){Skip(&value);if(!*value)break;char quote=*value++;if(quote!='\''&&quote!='"')goto invalid;
  unsigned col=0;
  while(*value&&*value!=quote){Skip(&value);if(*value==quote)break;if(!*value||col==BROWSER_GRID_TRACKS)goto invalid;
   char name[64];unsigned size=0;
   if(*value=='.'){while(*value=='.')value++;name[0]=0;}
   else{if(!isalpha((unsigned char)*value)&&*value!='_'&&*value!='-')goto invalid;
    while(isalnum((unsigned char)*value)||*value=='_'||*value=='-'){if(size==63)goto invalid;name[size++]=*value++;}name[size]=0;
    if(*value&&*value!=quote&&!isspace((unsigned char)*value)&&*value!='.')goto invalid;
   }
   if(*name){unsigned index=0;while(index<*count&&strcmp(name,areas[index].name))index++;
    if(index==*count){if(*count==128)goto invalid;strcpy(areas[index].name,name);areas[index].column=(int)col;areas[index].row=(int)*rows;(*count)++;}
    BrowserGridArea *a=&areas[index];if((int)col<a->column)goto invalid;
    if((int)col-a->column+1>a->columns)a->columns=(int)col-a->column+1;a->rows=(int)*rows-a->row+1;a->cells++;
   }col++;
  }
  if(*value++!=quote||!col||(*rows&&col!=*columns)||*rows==BROWSER_GRID_ROWS)goto invalid;
  *columns=col;(*rows)++;
 }
 if(!*rows)goto invalid;
 for(unsigned i=0;i<*count;i++)if(areas[i].cells!=(unsigned)(areas[i].columns*areas[i].rows))goto invalid;
 *out=areas;return 1;
 invalid:free(areas);*count=*columns=*rows=0;return 0;
}
int BrowserGridAreaPosition(const BrowserGrid *grid,const char *name,int *column,int *row,int *columns,int *rows)
{
 if(!grid||!name)return 0;Skip(&name);size_t n=strlen(name);while(n&&isspace((unsigned char)name[n-1]))n--;
 for(unsigned i=0;i<grid->area_count;i++){const BrowserGridArea *a=&grid->areas[i];if(strlen(a->name)==n&&!memcmp(a->name,name,n)){*column=a->column;*row=a->row;*columns=a->columns;*rows=a->rows;return 1;}}
 return 0;
}
css_error BrowserGridSet(BrowserGrid **slot,const char *name,const char *value,css_origin origin,uint32_t specificity,bool important)
{
 static const char *names[]={"grid-template-columns","grid-template-rows","grid-auto-columns","grid-auto-rows","grid-auto-flow","grid-column-start","grid-column-end","grid-row-start","grid-row-end","gap","justify-items","justify-self","grid-template-areas"};
 if(!strcmp(name,"grid-template-columns")||!strcmp(name,"grid-template-rows")||!strcmp(name,"grid-auto-columns")||!strcmp(name,"grid-auto-rows")){
  int32_t tracks[BROWSER_GRID_ROWS];
  if(!WideValue(value)&&!BrowserGridTracks(value,1024,0,16,16,tracks,BROWSER_GRID_ROWS))return CSS_INVALID;
 }
 if(!*slot){*slot=calloc(1,sizeof(**slot));if(!*slot)return CSS_NOMEM;}
 unsigned rank=important?5-(unsigned)origin:(unsigned)origin;
 if(!strcmp(name,"grid-template-areas")){
  BrowserGridArea *areas=NULL;unsigned count,columns,rows;int valid=Areas(value,&areas,&count,&columns,&rows);if(valid<0)return CSS_NOMEM;if(!valid)return CSS_INVALID;
  if((*slot)->value[GRID_AREAS]&&(rank<(*slot)->rank[GRID_AREAS]||(rank==(*slot)->rank[GRID_AREAS]&&specificity<(*slot)->specificity[GRID_AREAS]))){free(areas);return CSS_OK;}
  if(!Store(*slot,GRID_AREAS,value,rank,specificity)){free(areas);return CSS_NOMEM;}
  free((*slot)->areas);(*slot)->areas=areas;(*slot)->area_count=count;(*slot)->area_columns=columns;(*slot)->area_rows=rows;return CSS_OK;
 }
 for(unsigned i=0;i<GRID_PROPERTIES;i++)if(!strcmp(name,names[i]))return Store(*slot,i,value,rank,specificity)?CSS_OK:CSS_NOMEM;
 if(!strcmp(name,"grid-column")||!strcmp(name,"grid-row")||!strcmp(name,"grid-area")){
  unsigned indices[4],count=2;
  if(!strcmp(name,"grid-column")){indices[0]=GRID_COLUMN_START;indices[1]=GRID_COLUMN_END;}
  else if(!strcmp(name,"grid-row")){indices[0]=GRID_ROW_START;indices[1]=GRID_ROW_END;}
  else{indices[0]=GRID_ROW_START;indices[1]=GRID_COLUMN_START;indices[2]=GRID_ROW_END;indices[3]=GRID_COLUMN_END;count=4;}
  const char *p=value;
  for(unsigned i=0;i<count;i++){
   const char *end=strchr(p,'/');size_t length=end?(size_t)(end-p):strlen(p);if(length>255)return CSS_OK;
   char part[256];memcpy(part,p,length);part[length]=0;
   if(!Store(*slot,indices[i],*p?part:"auto",rank,specificity))return CSS_NOMEM;
   p=end?end+1:"";
  }
 }
 return CSS_OK;
}
int BrowserGridLine(const char *value,unsigned tracks,int *span)
{
 *span=1;if(!value)return -1;while(isspace((unsigned char)*value))value++;
 int spanning=!strncmp(value,"span ",5);if(spanning)value+=5;
 char *end;long n=strtol(value,&end,10);while(isspace((unsigned char)*end))end++;
 if(*end||!n||n>128||n< -129)return -1;
 if(spanning){if(n>0)*span=(int)n;return -1;}
 return n>0?(int)n-1:(int)tracks+(int)n+1;
}
