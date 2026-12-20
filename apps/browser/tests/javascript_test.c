#include "../styled.h"
#include "../javascript.h"
#undef NDEBUG
#include <assert.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <time.h>

void uart_puts(const char *s)
{
	fputs(s,stdout);
	fflush(stdout);
}

/* Network completion can re-enter QuickJS from a deeper native call chain. */
__attribute__((noinline)) static void LoadDeep(BrowserScripts *scripts,const char *source,size_t length,unsigned depth)
{
	volatile char frame[4096];
	frame[0] = (char)depth;
	if(depth)
		LoadDeep(scripts,source,length,depth-1);
	else 
		BrowserScriptsLoaded(scripts,source,length,NULL,0);
	/* Keep each frame live across the call; prevent tail-call elimination. */
	assert(frame[0] == (char)depth);
}

/* Advance only the script deadline clock, including under sanitizers. */
static int expire;
int BrowserTestClock(clockid_t id,struct timespec *t)
{
	int result = clock_gettime(id,t);
	if(!result && expire)t->tv_sec += 60 * (expire++);
	return result;
}

static void InterruptedBundle(void)
{
	const char html[] = "<p id='news'>Article</p><script defer src='/app.js'></script>"
	                    "<script defer src='/later.js'></script>";
	StyledPage *page = StyledPageCreate(html,sizeof(html)-1,"https://example.test/",640,480);
	assert(page);
	BrowserScripts *scripts = BrowserScriptsCreate(page->document,page->url,page->base);
	assert(scripts);
	char url[HTTP_URL_SIZE];
	assert(BrowserScriptsNext(scripts,url) && !strcmp(url,"https://example.test/app.js"));
	const char bundle[] = "document.getElementById('news').textContent='Updated';"
	                      "const xhr=new XMLHttpRequest();xhr.open('GET','https://example.test/data');xhr.send();setTimeout(()=>{throw Error('timer ran')},0);"
	                      "for(let i=0;i<1000000;i++){}";
	expire = 1;
	BrowserScriptsLoaded(scripts,bundle,sizeof(bundle)-1,url,0);
	expire = 0;
	assert(BrowserScriptsTimedOut(scripts) && !BrowserScriptsActive(scripts));
	assert(!BrowserScriptsNext(scripts,url) && !BrowserScriptsNextData(scripts,url));
	assert(BrowserScriptsPoll(scripts) && !BrowserScriptsPoll(scripts));
	assert(StyledPageRefresh(page));
	int seen = 0;
	for(StyledNode *n = page->nodes;n;n = n->all_next)
		if(n->text && !strcmp(n->text,"Updated"))seen++;
	assert(seen == 1);
	BrowserScriptsDestroy(scripts);
	StyledPageDestroy(page);
	puts("PASS: interrupted QuickJS bundle preserves article and skips remaining requests");
}

static void DeferredScripts(void)
{
	const char html[] = "<div id='deferred'></div><script defer src='/deferred.js'></script><script>const phases=['inline'];document.addEventListener('DOMContentLoaded',()=>document.getElementById('deferred').setAttribute('data-order',phases.join(',')));</script><script defer>phases.push('inline-defer');</script><script type='module' src='/entry.mjs'></script>";
	StyledPage *page = StyledPageCreate(html,sizeof(html) - 1,"https://example.test/",640,480);
	assert(page);
	BrowserScripts *scripts=BrowserScriptsCreate(page->document,page->url,page->base);
	assert(scripts);
	char url[HTTP_URL_SIZE];
	assert(!BrowserScriptsNextBlocking(scripts,url));
	assert(!BrowserScriptsPoll(scripts));
	assert(BrowserScriptsNext(scripts,url));
	assert(!strcmp(url,"https://example.test/deferred.js"));
	const char external[] = "if(document.readyState!=='interactive'||document.currentScript.src!=='https://example.test/deferred.js')throw Error('deferred script context');phases.push('deferred');let detached=document.createElement('div');detached.className='probe';detached.appendChild(document.createElement('span'));";
	BrowserScriptsLoaded(scripts,external,sizeof(external)-1,NULL,0);
	assert(!BrowserScriptsPoll(scripts));
	assert(BrowserScriptsNext(scripts,url));
	assert(!strcmp(url,"https://example.test/entry.mjs"));
	const char module[] = "export const value=42;if(document.currentScript!==null||import.meta.url!=='https://example.test/entry.mjs')throw Error('module context');phases.push('module:'+value);";
	BrowserScriptsLoaded(scripts,module,sizeof(module)-1,NULL,0);
	assert(!BrowserScriptsNext(scripts,url));
	assert(BrowserScriptsPoll(scripts));
	assert(StyledPageRefresh(page));
	int found = 0;
	for(StyledNode *n = page->nodes;n;n = n->all_next)
	{
		char *order = StyledAttr(n,"data-order");

		if(order)
		{
			assert(!strcmp(order,"inline,inline-defer,deferred,module:42"));
			free(order);
			found++;
		}
	}
	assert(found == 1);
	BrowserScriptsDestroy(scripts);
	StyledPageDestroy(page);
}

static void TimerTurns(void)
{
	const char html[] = "<p id='timer'></p><script>const timer=document.getElementById('timer');"
		"setTimeout(()=>timer.textContent='first',1);setTimeout(()=>timer.textContent='second',1);"
		"window.addEventListener('message',e=>{if(e.origin===location.origin&&e.source===window)timer.textContent=e.data.text;});"
		"window.postMessage({text:'wrong origin'},'https://other.test');"
		"const payload={text:'message'};window.postMessage(payload,location.origin);payload.text='mutated';</script>";
	StyledPage *page = StyledPageCreate(html,sizeof(html)-1,"https://example.test/",640,480);
	assert(page);
	BrowserScripts *scripts=BrowserScriptsCreate(page->document,page->url,page->base);
	assert(scripts);
	char url[HTTP_URL_SIZE];
	assert(!BrowserScriptsNext(scripts,url));
	dom_string *id = NULL;
	dom_element *element = NULL;
	assert(!dom_string_create((const uint8_t *)"timer",5,&id));
	assert(!dom_document_get_element_by_id(page->document,id,&element) && element);
	dom_string_unref(id);
	struct timespec delay= {0,10000000};
	nanosleep(&delay,NULL);
	const char *expected[] = {"first","second","message"};
	for(unsigned i = 0;i < 3;i++){
		assert(BrowserScriptsPoll(scripts));
		dom_string *content=NULL;
		assert(!dom_node_get_text_content((dom_node *)element,&content)&&content);
		assert(!strcmp(dom_string_data(content),expected[i]));
		dom_string_unref(content);
	}
	assert(!BrowserScriptsPoll(scripts));
	dom_node_unref(element);
	BrowserScriptsDestroy(scripts);StyledPageDestroy(page);
}

static void ScriptData(void)
{
	const char html[] = "<p id='result'></p><script>const xhr=new XMLHttpRequest();"
		"xhr.open('GET','https://api.example.test/data');xhr.setRequestHeader('X-App-Id','test-id');xhr.responseType='json';"
		"xhr.onloadend=()=>{if(xhr.status===403&&xhr.response.value===42&&xhr.getResponseHeader('Content-Type')==='application/json')"
		"document.getElementById('result').textContent='xhr passed';};xhr.send();</script>";
	StyledPage *page = StyledPageCreate(html,sizeof(html)-1,"https://example.test/",640,480);
	assert(page);
	BrowserScripts *scripts=BrowserScriptsCreate(page->document,page->url,page->base);
	assert(scripts);
	char url[HTTP_URL_SIZE];assert(!BrowserScriptsNext(scripts,url));
	assert(BrowserScriptsNextData(scripts,url) && !strcmp(url,"https://api.example.test/data"));
	assert(!strcmp(BrowserScriptsDataHeaders(scripts)->app_id,"test-id"));
	const char body[] = "{\"value\":42}";
	const HttpResult result = {
		.url          = "https://api.example.test/data",
		.status       = 403,
		.length       = sizeof(body)-1,
		.content_type = "application/json"
	};
	BrowserScriptsDataLoaded(scripts,&result,body);
	assert(!BrowserScriptsNextData(scripts,url) && BrowserScriptsPoll(scripts) && StyledPageRefresh(page));
	int seen = 0;
	for(StyledNode *node = page->nodes;node;node = node->all_next)
		if(node->text && !strcmp(node->text,"xhr passed"))seen++;
	assert(seen == 1);
	BrowserScriptsDestroy(scripts);
	StyledPageDestroy(page);
}

int main(int argc,char **argv)
{
	InterruptedBundle();
	DeferredScripts();
	TimerTurns();
	ScriptData();
	const char html[] = "<!doctype html><body><div id='probe' class='before'></div><script>let n=document.getElementById('probe');n.addEventListener('click',e=>{e.preventDefault();n.setAttribute('data-click','yes');setTimeout(()=>n.setAttribute('data-timer','yes'),1);});n.classList.add('after');n.style.width='123px';n.textContent=[1,2,3].map(x=>x*2).join(',');document.addEventListener('DOMContentLoaded',()=>n.setAttribute('data-ready','yes'));Promise.resolve().then(()=>n.classList.remove('before'));</script><script src='/test.js'></script><script>if(external!==42)throw Error('order');console.log('inline and external scripts passed');</script></body>";
	StyledPage *page = StyledPageCreate(html,sizeof(html)-1,"https://example.test/page",640,480);
	assert(page);
	BrowserScripts *scripts = BrowserScriptsCreate(page->document,page->url,page->base);
	assert(scripts);
	char url[HTTP_URL_SIZE];
	assert(BrowserScriptsNext(scripts,url));
	assert(!strcmp(url,"https://example.test/test.js"));
	const char external[] = "const external=6*7;const probe=document.getElementById('probe');if(!probe.matches('*:not(br):not(hr):not(iframe):not(pre)')||probe.matches('*:not(div)')||!probe.matches('*:not(br, hr)'))throw Error('negation selectors');let calls=0;const other=document.createElement('span');probe.appendChild(other);probe.addEventListener('isolation',()=>calls++);other.dispatchEvent(new Event('isolation'));Object.create(probe).dispatchEvent(new Event('isolation'));if(calls!==0)throw Error('listener isolation');probe.removeChild(other);document.querySelector('#probe.after').setAttribute('data-external','42');";
	LoadDeep(scripts,external,sizeof(external) - 1,48);
	if(argc > 1)
	{
		FILE *file = fopen(argv[1],"rb");
		assert(file);
		assert(!fseek(file,0,SEEK_END));
		long size = ftell(file);
		assert(size >= 0);
		rewind(file);
		char *source = calloc((size_t)size+1,1);
		assert(source);
		assert(fread(source,1,size,file) == (size_t)size);
		fclose(file);
		char *part = source,*end;
		const char delimiter[] = "\n// SCRIPT\n";

		while((end = strstr(part,delimiter)))
		{
			*end = 0;
			BrowserScriptsLoaded(scripts,part,(size_t)(end - part),NULL,0);
			part = end + sizeof(delimiter) - 1;
		}
		BrowserScriptsLoaded(scripts,part,strlen(part),NULL,0);
		free(source);
	}
	assert(!BrowserScriptsNext(scripts,url));
	assert(BrowserScriptsPoll(scripts));
	dom_node *probe = NULL;
	dom_string *id_string = NULL;
	dom_string_create((const uint8_t *)"probe",5,&id_string);
	dom_document_get_element_by_id(page->document,id_string,(dom_element **)&probe);
	dom_string_unref(id_string);
	assert(probe);
	assert(!BrowserScriptsClick(scripts,probe));
	dom_node_unref(probe);
	assert(BrowserScriptsPoll(scripts));
	struct timespec pause={0,10000000};
	nanosleep(&pause,NULL);
	BrowserScriptsPoll(scripts);
	assert(StyledPageRefresh(page));
	int found = 0;
	for(StyledNode *n = page->nodes;n;n = n->all_next)
	{
		char *id = StyledAttr(n,"id");
		if(id && !strcmp(id,"probe"))
		{
			char *cl = StyledAttr(n,"class"),*ready = StyledAttr(n,"data-ready"),*ext = StyledAttr(n,"data-external");
			assert(cl && !strcmp(cl,"after"));
			assert(ready && !strcmp(ready,"yes"));
			assert(ext && !strcmp(ext,"42"));

			if(argc > 1)
			{
				char *queries = StyledAttr(n,"data-queries");
				assert(queries && !strcmp(queries,"yes"));
				free(queries);
			}

			char *clicked = StyledAttr(n,"data-click"),*timer = StyledAttr(n,"data-timer");
			assert(clicked && !strcmp(clicked,"yes"));
			assert(timer && !strcmp(timer,"yes"));
			free(clicked);
			free(timer);
			free(cl);
			free(ready);
			free(ext);
			found++;
		}
		free(id);
	}
	assert(found == 1);
	BrowserScriptsDestroy(scripts);
	StyledPageDestroy(page);
	puts("PASS: native JavaScript DOM, modern syntax, promise jobs, events, click cancellation, timers and ordered external scripts");
	return 0;
}
