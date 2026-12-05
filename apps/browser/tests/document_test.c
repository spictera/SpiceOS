#include "../document.h"
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static BrowserDocument document;
static int Contains(const char *text)
{for(unsigned i=0;i<document.count;i++)if(strstr(document.text+document.runs[i].start,text))return 1;return 0;}
int main(void)
{
    const char *html="<!doctype html><html><head><title>Test &amp; title</title><style>hidden-style</style></head><body><h1>Heading</h1><p>A &amp; B &#60; C &#x1f600;</p><script>hidden-script <p>not-page</p></script><p><a href='about:help'>Help &gt;</a></p></body></html>";
    for(int i=0;i<100;i++) {
        assert(BrowserParse(&document,html,strlen(html))==0);
        assert(!strcmp(document.title,"Test & title"));
        assert(Contains("Heading")&&Contains("A & B < C")&&Contains("Help >"));
        assert(!Contains("hidden-script")&&!Contains("hidden-style")&&!Contains("not-page"));
        int link=0;for(unsigned j=0;j<document.count;j++)if(document.runs[j].kind==BROWSER_LINK&&!strcmp(document.runs[j].href,"about:help"))link=1;
        assert(link);
    }
    const char *pictures="<p>before</p><noscript><img src='duplicate.png'></noscript><a href='/target'><img src='placeholder.svg' data-src='/full.png' data-srcset='/small.png 300w, /large.png 1024w' alt='A &amp; B'></a><p>after</p>";
    assert(BrowserParse(&document,pictures,strlen(pictures))==0);
    unsigned image_count=0;
    for(unsigned i=0;i<document.count;i++)if(document.runs[i].kind==BROWSER_IMAGE){
        image_count++;assert(!strcmp(document.runs[i].src,"/small.png"));assert(!strcmp(document.runs[i].fallback,"/full.png"));
        assert(!strcmp(document.runs[i].alt,"A & B")&&!strcmp(document.runs[i].href,"/target"));
    }
    assert(image_count==1&&Contains("before")&&Contains("after"));
    char *large=malloc(BROWSER_MAX_SOURCE);memset(large,'a',BROWSER_MAX_SOURCE);
    assert(BrowserParse(&document,large,BROWSER_MAX_SOURCE)==0&&document.truncated);
    assert(document.used<BROWSER_MAX_TEXT);
    free(large);
    large=malloc(2*1024*1024);memset(large,'a',2*1024*1024);
    assert(BrowserParse(&document,large,2*1024*1024)==0&&document.truncated);free(large);
    char runs[4096];runs[0]=0;for(int i=0;i<250;i++)strcat(runs,"<p>x</p>");
    assert(BrowserParse(&document,runs,strlen(runs))==0&&document.truncated&&document.count==BROWSER_MAX_RUNS);
    assert(BrowserParse(&document,"<p>unclosed &amp; text",strlen("<p>unclosed &amp; text"))==0);
    assert(Contains("unclosed & text"));
    puts("PASS: upstream HTML parsing, entities, hidden content, links, malformed input, repeated teardown and display limits");
}
