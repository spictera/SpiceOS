#include "../styled.h"
#include "../font_source.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
void uart_puts(const char *s){fputs(s,stderr);}
static int fail_malloc;
void *__real_malloc(size_t);
void *__wrap_malloc(size_t bytes)
{if(fail_malloc){fail_malloc--;return NULL;}return __real_malloc(bytes);}
static StyledNode *Id(StyledPage *page,const char *id)
{for(StyledNode *n=page->nodes;n;n=n->all_next)if(n->id&&lwc_string_length(n->id)==strlen(id)&&!memcmp(lwc_string_data(n->id),id,strlen(id)))return n;return NULL;}
static char *Read(const char *path,size_t *size)
{
    FILE *file=fopen(path,"rb");if(!file)return NULL;fseek(file,0,SEEK_END);*size=ftell(file);rewind(file);
    char *data=malloc(*size+1);assert(fread(data,1,*size,file)==*size);data[*size]=0;fclose(file);return data;
}
static void VariableLimits(void)
{
 BrowserVariables *vars=BrowserVariablesCreate(NULL);assert(vars);
 for(unsigned i=0;i<22;i++){
  char name[32],raw[128];snprintf(name,sizeof(name),"--v%u",i);
  if(i)snprintf(raw,sizeof(raw),"var(--v%u)var(--v%u)",i-1,i-1);else strcpy(raw,"x");
  lwc_string *key=NULL,*value=NULL;assert(lwc_intern_string(name,strlen(name),&key)==lwc_error_ok);
  assert(lwc_intern_string(raw,strlen(raw),&value)==lwc_error_ok);
  assert(BrowserVariablesSet(vars,key,value,CSS_ORIGIN_AUTHOR,0,false)==CSS_OK);
  lwc_string_unref(key);lwc_string_unref(value);
 }
 lwc_string *input=NULL,*output=NULL;
 const char oversized[]="var(--v21)";
 assert(lwc_intern_string(oversized,sizeof(oversized)-1,&input)==lwc_error_ok);
 assert(BrowserVariablesExpand(vars,input,&output)==CSS_INVALID&&!output);lwc_string_unref(input);
 char nested[4096];size_t length=0;
 for(unsigned i=0;i<140;i++){memcpy(nested+length,"var(--missing,",14);length+=14;}
 nested[length++]='x';for(unsigned i=0;i<140;i++)nested[length++]=')';
 assert(lwc_intern_string(nested,length,&input)==lwc_error_ok);
 assert(BrowserVariablesExpand(vars,input,&output)==CSS_INVALID&&!output);lwc_string_unref(input);
 BrowserVariablesDestroy(vars);
}

static void Variables(void)
{
 char path[1024];snprintf(path,sizeof(path),"%s",__FILE__);
 char *slash=strrchr(path,'/');assert(slash);strcpy(slash+1,"variables.html");
 size_t html_size;char *html=Read(path,&html_size);assert(html);
 StyledPage *page=StyledPageCreate(html,html_size,"https://example.com/",500,300);assert(page);free(html);
 for(unsigned pass=0;pass<2;pass++){
  assert(StyledPageSelect(page,pass?700:500,300));
  const char *ids[]={"normal","priority","inline","nested","invalid","bad","cycle","fallbackcycle","initial","inherit","order","reverse","uppercase"};
  css_color expected[]={0xff008000,0xffff0000,0xff0000ff,0xff0000ff,0xffabcdef,0xffabcdef,0xff0000ff,0xffff0000,0xff0000ff,0xff008000,0xffff0000,pass?0xff0000ff:0xff123456,0xff0000ff};
  for(unsigned i=0;i<sizeof(ids)/sizeof(ids[0]);i++){
   css_color color;assert(css_computed_color(Id(page,ids[i])->style,&color)==CSS_COLOR_COLOR);
   if(color!=expected[i])fprintf(stderr,"variable %s: got %08x expected %08x\n",ids[i],color,expected[i]);
   assert(color==expected[i]);
  }
  lwc_string *url=NULL;assert(css_computed_background_image(Id(page,"url")->style,&url)==CSS_BACKGROUND_IMAGE_IMAGE);
  assert(url&&!strcmp(lwc_string_data(url),"https://example.com/image.png?x=1;y=2"));
  lwc_string **families=NULL;css_computed_font_family(Id(page,"quoted")->style,&families);
  assert(families&&families[0]&&!strcmp(lwc_string_data(families[0]),"Quoted; Family"));
  css_fixed length;css_unit unit;
  assert(css_computed_width(Id(page,"normal")->style,&length,&unit)==CSS_WIDTH_SET&&FIXTOINT(length)==72);
  assert(css_computed_display(Id(page,"normal")->style,false)==(pass?CSS_DISPLAY_BLOCK:CSS_DISPLAY_FLEX));
  const char *automatic[]={"invalid","empty","tokens"};
  for(unsigned i=0;i<3;i++)assert(css_computed_width(Id(page,automatic[i])->style,&length,&unit)==CSS_WIDTH_AUTO);
  assert(css_computed_margin_left(Id(page,"nested")->style,&length,&unit)==CSS_MARGIN_SET&&FIXTOINT(length)==4);
 }
 StyledPageDestroy(page);
 puts("PASS native custom properties: cascade, inheritance, media, fallback, cycles, invalid values and token boundaries");
}

static void FontSources(void)
{
    const struct {css_font_face_format format;const char *url;int supported;} cases[]={
        {CSS_FONT_FACE_FORMAT_EMBEDDED_OPENTYPE,"https://example.com/font?#iefix",0},
        {CSS_FONT_FACE_FORMAT_UNSPECIFIED,"https://example.com/css/../webfonts/fa-brands-400.eot?#iefix",0},
        {CSS_FONT_FACE_FORMAT_UNSPECIFIED,"https://example.com/FONT.WOFF2?v=1",1},
        {CSS_FONT_FACE_FORMAT_UNKNOWN,"https://example.com/font",0},
        {CSS_FONT_FACE_FORMAT_SVG,"https://example.com/font.svg#icon",0},
        {CSS_FONT_FACE_FORMAT_WOFF,"https://example.com/font.woff?v=1",1},
        {CSS_FONT_FACE_FORMAT_OPENTYPE,"https://example.com/font.ttf",1},
        {CSS_FONT_FACE_FORMAT_UNSPECIFIED,"https://example.com/font?id=42",1}};
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++)assert(BrowserFontSourceSupported(cases[i].format,cases[i].url,strlen(cases[i].url))==cases[i].supported);
    puts("PASS: skip unsupported EOT/SVG font sources and preserve supported source fallbacks");
}
static void GridAndContent(void)
{
 BrowserGrid *areas=NULL;
 assert(BrowserGridSet(&areas,"grid-template-areas","\"head head\" \"nav main\" \"foot foot\"",CSS_ORIGIN_AUTHOR,10,false)==CSS_OK);
 int col,row,cols,rows;assert(BrowserGridAreaPosition(areas,"foot",&col,&row,&cols,&rows)&&col==0&&row==2&&cols==2&&rows==1);
 assert(BrowserGridSet(&areas,"grid-template-areas","\"head head\" \"head main\"",CSS_ORIGIN_AUTHOR,10,false)==CSS_INVALID);
 assert(BrowserGridAreaPosition(areas,"foot",&col,&row,&cols,&rows));
 assert(BrowserGridSet(&areas,"grid-template-areas","\"a a\" \"b\"",CSS_ORIGIN_AUTHOR,10,false)==CSS_INVALID);
 BrowserGridDestroy(areas);
 int32_t tracks[32];
 assert(BrowserGridTracks("100px 1fr 2fr",520,10,16,16,tracks,32)==3&&tracks[0]==100&&tracks[1]==133&&tracks[2]==267);
 assert(BrowserGridTracks("repeat(3,minmax(0,1fr))",320,10,16,16,tracks,32)==3&&tracks[0]==100&&tracks[1]==100&&tracks[2]==100);
 assert(BrowserGridTracks("minmax(150px,1fr) 1fr",200,10,16,16,tracks,32)==2&&tracks[0]==150&&tracks[1]==40);
 assert(BrowserGridTracks("50% 1fr",200,10,16,16,tracks,32)==2&&tracks[0]==100&&tracks[1]==90);
 assert(BrowserGridTracks("repeat(auto-fill,minmax(100px,1fr))",350,10,16,16,tracks,32)==3&&tracks[0]==110&&tracks[1]==110&&tracks[2]==110);
 assert(BrowserGridTracks("repeat(auto-fit,minmax(100px,1fr))",350,10,16,16,tracks,2)==2&&tracks[0]==170&&tracks[1]==170);
 assert(BrowserGridTracks("[start] 2em 3rem [end]",300,0,10,20,tracks,32)==2&&tracks[0]==20&&tracks[1]==60);
 const char *invalid[]={"repeat(","repeat(0,1fr)","repeat(999999,1fr)","minmax(","minmax(0,)","minmax(0,1fr", "1fr garbage", "-2px", "repeat(32,repeat(32,1fr))"};
 for(unsigned i=0;i<sizeof(invalid)/sizeof(invalid[0]);i++)assert(!BrowserGridTracks(invalid[i],300,10,16,16,tracks,32));
 int span;assert(BrowserGridLine("-1",3,&span)==3&&span==1);assert(BrowserGridLine("span 2",3,&span)==-1&&span==2);
 const char html[]="<html><head><style>:root{--tracks:100px 1fr;--prefix:'Before ';color:#123456}#grid{display:grid;grid-template-columns:var(--tracks);grid-template-rows:30px;grid-template-areas:\"header header\";gap:10px}#grid{grid-template-columns:50px 2fr!important;grid-template-columns:unsupported!important}#item{grid-column:2 / span 2}#item::before{content:var(--prefix) attr(data-name);color:red;display:block}#item::after{content:' After';color:blue}@media(min-width:600px){#item::before{content:none}}</style></head><body><div id='grid'><span id='item' data-name='native'>Middle</span></div></body></html>";
 StyledPage *page=StyledPageCreate(html,sizeof(html)-1,"https://example.com/",500,300);assert(page&&StyledPageSelect(page,500,300));
 StyledNode *grid=Id(page,"grid"),*item=Id(page,"item");assert(grid&&item);
 assert(css_computed_display(grid->style,false)==CSS_DISPLAY_GRID);
 css_fixed gap;css_unit gap_unit;assert(css_computed_row_gap(grid->style,&gap,&gap_unit)==CSS_ROW_GAP_SET&&FIXTOINT(gap)==10);
 assert(grid->grid[0]&&!strcmp(grid->grid[0]->value[GRID_COLUMNS],"50px 2fr"));
 assert(grid->grid[0]->area_columns==2&&BrowserGridAreaPosition(grid->grid[0],"header",&col,&row,&cols,&rows)&&cols==2);
 assert(item->grid[0]&&!strcmp(item->grid[0]->value[GRID_COLUMN_END]," span 2"));
 assert(item->before&&item->before->style&&!strcmp(item->before->text,"Before native"));
 assert(item->after&&item->after->style&&!strcmp(item->after->text," After"));
 css_color color;assert(css_computed_color(item->before->style,&color)==CSS_COLOR_COLOR&&color==0xffff0000);
 assert(StyledPageSelect(page,700,300));assert(item->before&&!item->before->style);
 assert(item->after&&item->after->style&&!strcmp(item->after->text," After"));StyledPageDestroy(page);
 const char counters[]="<html><head><style>body{counter-reset:chapter}.section{counter-increment:chapter;counter-reset:part}.section::before{content:counter(chapter,upper-roman) '. '}.part{counter-increment:part}.part::before{content:counters(chapter,'.') '-' counter(part) ': '}#quote::before{content:open-quote}#quote::after{content:close-quote}#none{quotes:none}#none::before{content:open-quote 'plain' close-quote}</style></head><body><div id='s1' class='section'><span id='p1' class='part'>One</span><span id='p2' class='part'>Two</span></div><div id='s2' class='section'>Next</div><span id='quote'>Quoted</span><span id='none'></span></body></html>";
 page=StyledPageCreate(counters,sizeof(counters)-1,"https://example.com/",500,300);assert(page&&StyledPageSelect(page,500,300));
 assert(!strcmp(Id(page,"s1")->before->text,"I. ")&&!strcmp(Id(page,"s2")->before->text,"II. "));
 assert(!strcmp(Id(page,"p1")->before->text,"1-1: ")&&!strcmp(Id(page,"p2")->before->text,"1-2: "));
 assert(!strcmp(Id(page,"quote")->before->text,"\xe2\x80\x9c")&&!strcmp(Id(page,"quote")->after->text,"\xe2\x80\x9d"));
 assert(!strcmp(Id(page,"none")->before->text,"plain"));StyledPageDestroy(page);
 puts("PASS: native grid tracks, repeat/minmax/fractional sizing, placement, cascade and generated string/attribute content");
}

int main(int argc,char **argv)
{
    FontSources();
    GridAndContent();
    VariableLimits();
    Variables();
    if(argc==2){
        size_t length;char *html=Read(argv[1],&length);assert(html);
        StyledPage *page=StyledPageCreate(html,length,"https://spictera.com",526,264);assert(page);free(html);
        StyledSheet *sheet;unsigned number=0;
        while((sheet=StyledPageNextSheet(page))){char path[128];snprintf(path,sizeof(path),"/tmp/spictera-css-cache/%u.css",number++);char *css=Read(path,&length);fprintf(stderr,"CSS %s -> %s\n",sheet->url,path);StyledPageLoadSheet(page,sheet,css?css:"",css?length:0,sheet->url,css==NULL);free(css);}
        int ok=StyledPageSelect(page,526,264);printf("Real-page CSS selection %s, nodes %u, sheets %u\n",ok?"passed":"failed",page->node_count,page->sheet_count);StyledPageDestroy(page);return ok?0:1;
    }

    const char html[]="<html><head><title>Styled page</title><style>body{color:#123456}.card{padding:8px;background:#abcdef}#item{color:red}.card > p:first-child{margin-left:12px}@media(max-width:600px){#hidden{display:none}}</style><link rel='stylesheet' href='/style.css'></head><body><div class='card'><p id='item' style='color:#008800'>Hello <a href='/next'>link</a></p><p id='inherited'>Inherited</p></div><img id='logo' width='1024' height='809' style='width:120px;height:auto'><div id='hidden'>Hidden</div></body></html>";
    for(unsigned i=0;i<5;i++){
        StyledPage *page=StyledPageCreate(html,sizeof(html)-1,"https://example.com/path/",500,300);assert(page);
        StyledSheet *sheet=StyledPageNextSheet(page);assert(sheet&&!strcmp(sheet->url,"https://example.com/style.css"));
        const char css[]="@import url('/import.css'); #item{color:blue !important}#logo{max-width:90px}";
        assert(StyledPageLoadSheet(page,sheet,css,sizeof(css)-1,sheet->url,0));
        sheet=StyledPageNextSheet(page);assert(sheet&&!strcmp(sheet->url,"https://example.com/import.css"));
        const char imported[]="#inherited{font-size:24px}";assert(StyledPageLoadSheet(page,sheet,imported,sizeof(imported)-1,sheet->url,0));
        assert(!StyledPageNextSheet(page));assert(StyledPageSelect(page,500,300));
        css_color color;assert(css_computed_color(Id(page,"item")->style,&color)==CSS_COLOR_COLOR&&color==0xff0000ff);
        assert(css_computed_color(Id(page,"inherited")->style,&color)==CSS_COLOR_COLOR&&color==0xff123456);
        assert(css_computed_display(Id(page,"hidden")->style,false)==CSS_DISPLAY_NONE);
        css_fixed length;css_unit unit;assert(css_computed_width(Id(page,"logo")->style,&length,&unit)==CSS_WIDTH_SET&&FIXTOINT(length)==120);
        assert(css_computed_max_width(Id(page,"logo")->style,&length,&unit)==CSS_MAX_WIDTH_SET&&FIXTOINT(length)==90);
        assert(css_computed_font_size(Id(page,"inherited")->style,&length,&unit)==CSS_FONT_SIZE_DIMENSION&&FIXTOINT(length)==24);
        assert(StyledPageSelect(page,900,400));assert(css_computed_display(Id(page,"hidden")->style,false)!=CSS_DISPLAY_NONE);
        StyledPageDestroy(page);
    }
    const char fatal[]="<html><head><link rel='stylesheet' href='/fail.css'></head><body>Fatal</body></html>";
    StyledPage *page=StyledPageCreate(fatal,sizeof(fatal)-1,"https://example.com/",500,300);assert(page);
    fail_malloc=1; /* The required user-agent sheet cannot be replaced. */
    assert(!StyledPageSelect(page,500,300));assert(page->error&&!page->selection&&!fail_malloc);
    StyledPageDestroy(page);
    page=StyledPageCreate(fatal,sizeof(fatal)-1,"https://example.com/",500,300);assert(page);
    StyledSheet *pending=StyledPageNextSheet(page);assert(pending);
    assert(StyledPageLoadSheet(page,pending,"body{color:red}",15,pending->url,0));
    fail_malloc=2; /* Neither the author sheet nor its empty replacement fits. */
    assert(!StyledPageSelect(page,500,300));assert(page->error&&!page->selection&&!fail_malloc);
    StyledPageDestroy(page);
    const char cyclic[]="<html><head><link rel='stylesheet' href='/cycle.css'></head><body>Cycle</body></html>";
    StyledPage *cycle=StyledPageCreate(cyclic,sizeof(cyclic)-1,"https://example.com/",500,300);assert(cycle);
    pending=StyledPageNextSheet(cycle);assert(pending);
    const char import_cycle[]="@import url('/cycle.css');body{color:red}";
    assert(StyledPageLoadSheet(cycle,pending,import_cycle,sizeof(import_cycle)-1,pending->url,0));
    assert(!StyledPageNextSheet(cycle));assert(StyledPageSelect(cycle,500,300));StyledPageDestroy(cycle);
    /* A failed author sheet must not prevent DOM selection or leave an import
     * pending. The following sheet must still contribute its styles. */
    for(int imported_failure=0;imported_failure<2;imported_failure++){
        const char recovery[]="<html><head><link rel='stylesheet' href='/fail.css'><style>#item{color:red}</style></head><body><p id='item'>Recovered</p></body></html>";
        StyledPage *page=StyledPageCreate(recovery,sizeof(recovery)-1,"https://example.com/",500,300);assert(page);
        StyledSheet *sheet=StyledPageNextSheet(page);assert(sheet);
        const char css[]="@import url('/child.css');body{color:blue}";
        assert(StyledPageLoadSheet(page,sheet,css,sizeof(css)-1,sheet->url,0));
        if(imported_failure){
            sheet=StyledPageNextSheet(page);assert(sheet&&sheet->parent);
            assert(StyledPageLoadSheet(page,sheet,"p{color:blue}",13,sheet->url,0));
        }
        fail_malloc=1;
        assert(!StyledPageNextSheet(page));assert(!fail_malloc);
        assert(page->failed_sheets==1&&!page->error);
        for(StyledSheet *s=page->sheets;s;s=s->next)assert(s->sheet&&!s->source);
        assert(StyledPageSelect(page,500,300));
        css_color color;assert(css_computed_color(Id(page,"item")->style,&color)==CSS_COLOR_COLOR&&color==0xffff0000);
        StyledPageDestroy(page);
    }
    const char attributes[]="<html lang='sv-SE'><head><style>p{color:black}#eq[data-v='foo bar-baz'],#word[data-v~='bar-baz'],#dash[data-v|='foo'],#prefix[data-v^='foo'],#suffix[data-v$='baz'],#part[data-v*='bar'],#empty[data-empty],#language:lang(sv),#link:link,#checked:checked{color:red}#disabled:disabled{display:none}</style></head><body><p id='eq' data-v='foo bar-baz'></p><p id='word' data-v='foo bar-baz'></p><p id='dash' data-v='foo-bar'></p><p id='prefix' data-v='foo bar-baz'></p><p id='suffix' data-v='foo bar-baz'></p><p id='part' data-v='foo bar-baz'></p><p id='empty' data-empty=''></p><p id='language'></p><a id='link' href='/'>Link</a><input id='checked' checked><input id='disabled' disabled><p id='missing'></p></body></html>";
    page=StyledPageCreate(attributes,sizeof(attributes)-1,"https://example.com/",500,300);assert(page);
    const char *ids[]={"eq","word","dash","prefix","suffix","part","empty","language","link","checked"};
    for(unsigned pass=0;pass<2;pass++){
        assert(StyledPageSelect(page,500+pass*100,300));
        for(unsigned i=0;i<sizeof(ids)/sizeof(ids[0]);i++){css_color color;assert(css_computed_color(Id(page,ids[i])->style,&color)==CSS_COLOR_COLOR&&color==0xffff0000);}
        assert(css_computed_display(Id(page,"disabled")->style,false)==CSS_DISPLAY_NONE);
        assert(!StyledAttr(Id(page,"missing"),"data-empty"));
        char *empty=StyledAttr(Id(page,"empty"),"data-empty");assert(empty&&!*empty);free(empty);
        char *first=StyledAttr(Id(page,"eq"),"data-v"),*second=StyledAttr(Id(page,"eq"),"data-v");assert(first&&second&&first!=second);free(first);assert(!strcmp(second,"foo bar-baz"));free(second);
    }
    StyledPageDestroy(page);
    puts("PASS: HTML5 DOM, inline/external/imported CSS, specificity/important, inheritance, image dimensions, cached attribute selectors, media queries and repeated destruction");
}
