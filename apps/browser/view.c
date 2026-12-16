#include "view.h"
#include "webkit/session.h"
#include <stdlib.h>
#include "document.h"
#include "page_view.h"
#include "fetch.h"
#include "http.h"
#include "image.h"
#include "src/libs/lodepng/lodepng.h"
#include "libraries/dos_library.h"
#include <proto/exec.h>
#include <exec/execbase.h>
#include <string.h>
#include <strings.h>

static lv_obj_t *address,*page,*status,*back_button,*forward_button,*reload_button,*go_button,*plain_button;
static int pending_mode;
static unsigned pending_index;
static char source[BROWSER_MAX_SOURCE+1];
static char history[12][BROWSER_URL_SIZE];
static unsigned history_count,history_index;
static char queued_url[BROWSER_URL_SIZE];
static int loading_resource,queued_mode;
static int webcore_css_pending,webcore_script_pending,webcore_image_pending;
static unsigned queued_index;
static void LoadNextResource(void);

static const char welcome[]=
"<!doctype html><html><head><title>SpiceNet</title></head><body>"
"<h1>Welcome to SpiceNet</h1>"
"<p>Enter a web address above or open a local HTML file with a file: URL.</p>"
"<p><a href='about:javascript'>Try the JavaScript demo</a></p>"
"<p><a href='about:help'>Open the browser help page</a></p>"
"</body></html>";
static const char javascript_demo[]=
"<!doctype html><html><head><title>JavaScript demo</title><style>"
"body{font-family:sans-serif;color:#16283c}"
"#result{background:#edf2f7;padding:10px;width:300px}"
"#run{display:block;width:170px;padding:8px;background:#1a67a8;color:white;text-decoration:none}"
"</style></head><body><h1>JavaScript demo</h1>"
"<p id='result'>Waiting for JavaScript...</p>"
"<p><a id='run' href='about:javascript'>Run again</a></p>"
"<p>This page works offline in SpiceNet.</p>"
"<script type='module'>"
"const result=document.getElementById('result');"
"let runs=0;"
"function run(){"
"  result.textContent='JavaScript ran. Result: '+[2,4,6].reduce((a,b)=>a+b,0)+' | Runs: '+(++runs);"
"  result.style.backgroundColor=runs===1?'#c1e9d5':'#f6daa2';"
"  console.log('Apricote JavaScript demo run '+runs);"
"}"
"document.getElementById('run').addEventListener('click',event=>{event.preventDefault();run();});"
"run();"
"</script></body></html>";

static const char help[]=
"<!doctype html><html><head><title>Browser help</title></head><body>"
"<h1>Browser help</h1><p>Type a URL and press Enter or Go.</p>"
"<p>Use Back, Forward and Reload to navigate. Scroll the page with the mouse wheel.</p>"
"<h2>Network pages</h2><p>Enter an http:// or https:// URL. Bare hostnames use HTTPS. Network page buffers grow as needed. Requests run in a worker task.</p><h2>Local pages</h2><p>Open a UTF-8 HTML document with file:/docs/example.html. "
"Local files may be up to 32 KiB.</p>"
"<h2>Port status</h2><p>Hubbub performs HTML tokenization and entity decoding. "
"HTML5 DOM construction and CSS cascading are connected. Layout and browser API support remain incomplete. Pages execute JavaScript natively through QuickJS.</p>"
"<p>The browser is currently hosted inside Workbench, not an independently loaded process.</p>"
"<p><a href='about:welcome'>Return to the welcome page</a></p></body></html>";

extern void uart_puts(const char *);
static void Status(const char *text)
{
	lv_label_set_text(status,text);
}

typedef enum BrowserIcon { 
	ICON_BACK,
	ICON_FORWARD,
	ICON_RELOAD,
	ICON_GO 
} BrowserIcon;

static const BrowserIcon icon_kinds[]={
	ICON_BACK,
	ICON_FORWARD,
	ICON_RELOAD,
	ICON_GO
};

static void IconLine(lv_layer_t *layer,lv_color_t color,int x1,int y1,int x2,int y2)
{
	lv_draw_line_dsc_t line;
	lv_draw_line_dsc_init(&line);
	line.color = color;
	line.width = 2;
	line.round_start = line.round_end = 1;
	line.p1 = (lv_point_precise_t){x1,y1};
	line.p2 = (lv_point_precise_t){x2,y2};
	lv_draw_line(layer,&line);
}

static void DrawIcon(lv_event_t *e)
{
	lv_obj_t *obj = lv_event_get_target(e);
	lv_area_t area;
	lv_obj_get_coords(obj,&area);

	int pressed = lv_obj_has_state(obj,LV_STATE_PRESSED);
	int x=(area.x1 + area.x2) / 2 + pressed, y = (area.y1 + area.y2) / 2 + pressed;
	lv_color_t color = lv_color_hex(lv_obj_has_state(obj,LV_STATE_DISABLED) ? 0x9ba5b0 : pressed ? 0xffffff : 0x263f59);
	lv_layer_t *layer = lv_event_get_layer(e);
	BrowserIcon icon = *(const BrowserIcon *)lv_event_get_user_data(e);

	if(icon == ICON_RELOAD)
	{
		lv_draw_arc_dsc_t arc;
		lv_draw_arc_dsc_init(&arc);

		arc.center      = (lv_point_t){x,y};
		arc.radius      = 7;
		arc.width       = 2;
		arc.start_angle = 45;
		arc.end_angle   = 315;
		arc.color       = color;
		arc.rounded     = 1;

		lv_draw_arc(layer,&arc);
		IconLine(layer,color,x+5,y-5,x+5,y-10);
		IconLine(layer,color,x+5,y-5,x,y-5);
	}
	else 
	{
		int direction = icon == ICON_BACK ? -1 : 1;
		IconLine(layer,color,x - 6 * direction,y,x + 6 * direction,y);
		IconLine(layer,color,x + 6 * direction,y,x + direction,y - 5);
		IconLine(layer,color,x + 6 * direction,y,x + direction,y + 5);
	}
}

static lv_obj_t *Button(lv_obj_t *parent,BrowserIcon icon,int width,lv_event_cb_t callback)
{
	lv_obj_t *b = lv_button_create(parent);
	lv_obj_set_size(b,width,26);
	lv_obj_set_style_pad_all(b,2,0);
	lv_obj_set_style_radius(b,3,0);
	lv_obj_set_style_bg_color(b,lv_color_hex(0xe5ebf2),0);
	lv_obj_set_style_bg_opa(b,LV_OPA_COVER,0);
	lv_obj_set_style_border_color(b,lv_color_hex(0x98a6b5),0);
	lv_obj_set_style_border_width(b,1,0);
	lv_obj_set_style_bg_color(b,lv_color_hex(0x2869ac),LV_STATE_PRESSED);
	lv_obj_set_style_border_color(b,lv_color_hex(0x123e72),LV_STATE_PRESSED);
	lv_obj_set_style_bg_color(b,lv_color_hex(0xf5f8fc),LV_STATE_HOVERED);
	lv_obj_set_style_bg_color(b,lv_color_hex(0x2869ac),LV_STATE_HOVERED|LV_STATE_PRESSED);
	lv_obj_set_style_bg_color(b,lv_color_hex(0xdde1e6),LV_STATE_DISABLED);
	lv_obj_set_style_outline_width(b,2,LV_STATE_FOCUS_KEY);
	lv_obj_set_style_outline_color(b,lv_color_hex(0x2869ac),LV_STATE_FOCUS_KEY);
	lv_obj_add_event_cb(b,DrawIcon,LV_EVENT_DRAW_MAIN,(void *)&icon_kinds[icon]);
	lv_obj_add_event_cb(b,callback,LV_EVENT_CLICKED,NULL);

	return b;
}

typedef struct {
	lv_image_dsc_t descriptor;
	uint32_t pixels[][WEBCORE_FRAME_WIDTH];
} WebCorePreview;

static WebCoreSession *session;
static WebCorePreview *pending_preview;
static const char *pending_route;
static int webcore_busy;
static const char live_home[] =
	"<!doctype html><style>body{margin:0;background:white;font:16px DejaVu Sans;color:#102845}"
	"#box{margin-left:12px;width:50%;height:32px;background:#2468ac;color:white;line-height:32px;text-align:center}"
	"#chart{position:absolute;left:12px;right:12px;top:44px;height:124px;background:#102845}"
	"#chart div{position:absolute;bottom:12px;width:36px;background:#40cdb5}"
	"a{display:block;color:#175ca0;margin:16px 12px;line-height:36px}</style>"
	"<div id=box>WebCore</div><div id=chart>"
	"<div style='left:16px;height:28px'></div><div style='left:72px;height:64px'></div>"
	"<div style='left:128px;height:46px'></div><div style='left:184px;height:80px'></div>"
	"<div style='left:240px;height:100px;background:#ffc85c'></div></div>"
	"<a style='margin-top:152px' href='about:webkit/details'>Explore the chart &#8594;</a>"
	"<p style='margin:12px'>Scroll down for session controls.</p>"
	"<a style='margin-top:142px' href='about:webkit/stop'>End WebCore session</a>";
static const char live_details[] =
	"<!doctype html><style>body{margin:12px;font:16px DejaVu Sans;color:#102845;background:white}"
	"h1{background:#102845;color:white;font-size:22px;padding:12px}a{color:#175ca0}</style>"
	"<h1>Chart values</h1><p>28, 64, 46, 80 and 100</p>"
	"<p>The gold bar marks the highest value.</p><a href='about:webkit'>Return to chart</a>";

static int LiveAvailable(void)
{
	if(!session)
	{
		WebCoreLibrary *lib = OpenLibrary(WEBCORE_SESSION_NAME,1);
		if(!lib)return 0;
		// The renderer image remains resident even after it goes offline.
		session = lib->session;
		CloseLibrary(&lib->library);
	}
	return __atomic_load_n(&session->state,__ATOMIC_ACQUIRE)==WC_IDLE;
}

static void WebCoreClick(lv_event_t *event)
{
	lv_indev_t *input = lv_indev_active();
	if(!input || webcore_busy || BrowserFetchBusy() || !LiveAvailable())return;
	lv_point_t point;
	lv_area_t bounds;
	lv_indev_get_point(input,&point);
	lv_obj_get_coords(lv_event_get_target(event),&bounds);
	session->x = point.x - bounds.x1;
	session->y = point.y - bounds.y1;
	webcore_busy = 1;
	__atomic_store_n(&session->state,WC_HIT,__ATOMIC_RELEASE);
}

static void FreeWebCorePreview(lv_event_t *event)
{
	WebCorePreview *preview = lv_event_get_user_data(event);
	lv_image_cache_drop(&preview->descriptor);
	free(preview);
}

static void ShowWebCorePreview(WebCorePreview *preview,unsigned height)
{
	preview->descriptor = (lv_image_dsc_t){
		.header = {
			.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888,
			.w = WEBCORE_FRAME_WIDTH, .h = height,
			.stride = sizeof(preview->pixels[0])
		},
		.data_size = height * sizeof(preview->pixels[0]),
		.data = (const uint8_t *)preview->pixels
	};
	BrowserPageClear();
	lv_obj_t *image = lv_image_create(page);
	lv_obj_add_event_cb(image,FreeWebCorePreview,LV_EVENT_DELETE,preview);
	lv_image_set_src(image,&preview->descriptor);
	lv_obj_scroll_to_y(page,0,LV_ANIM_OFF);
	if(height == WEBCORE_PAGE_HEIGHT)
	{
		lv_obj_add_flag(image,LV_OBJ_FLAG_CLICKABLE);
		lv_obj_remove_flag(image,LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_add_event_cb(image,WebCoreClick,LV_EVENT_CLICKED,NULL);
	}
}

static int LoadWebCorePreview(void)
{
	DOSLibrary_t *dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
	DOSFile_t *file = dos ? dos->OpenFile(WEBCORE_FRAME_PATH,DOS_MODE_READ) : NULL;
	WebCorePreview *preview = NULL;
	size_t used = 0;
	if(file && dos->SeekFile(file,0,2) == sizeof(WebCoreFrame) && !dos->SeekFile(file,0,0))
		preview = malloc(sizeof(*preview) + sizeof(WebCoreFrame));
	while(preview && used < sizeof(WebCoreFrame))
	{
		int64_t n = dos->ReadFile(file,(uint8_t *)preview->pixels + used,sizeof(WebCoreFrame) - used);
		if(n <= 0)break;
		used += n;
	}
	if(file)dos->CloseFile(file);
	if(dos)CloseLibrary(&dos->library);
	if(used != sizeof(WebCoreFrame))
	{
		free(preview);
		Status("WebCore preview unavailable. Run the WebCore frame test first.");
		return 0;
	}

	ShowWebCorePreview(preview,WEBCORE_FRAME_HEIGHT);
	lv_textarea_set_text(address,"about:webkit");
	Status("WebCore preview from SpiceFS. Reload to read the latest frame.");
	uart_puts("Browser: displayed WebCore Cairo frame\r\n");
	return 1;
}

static int Load(const char *url)
{
	const char *html = NULL;
	size_t length = 0;

	if(!strcmp(url,"about:welcome"))
	{
		html = welcome;
		length = sizeof(welcome)-1;
	}
	else if(!strcmp(url,"about:help"))
	{
		html = help;
		length=sizeof(help)-1;
	}
	else if(!strcmp(url,"about:javascript"))
	{
		html = javascript_demo;
		length = sizeof(javascript_demo)-1;
	}
	else if(!strncmp(url,"file:/",6)) 
	{
		DOSLibrary_t *dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
		if(!dos)
		{
			Status("File service unavailable.");
			return 0;
		}

		DOSFile_t *file=dos->OpenFile(url+5,DOS_MODE_READ);

		if(!file)
		{
			CloseLibrary(&dos->library);
			Status("Cannot open local HTML file.");
			return 0;
		}

		int64_t size = dos->SeekFile(file,0,2);

		if(size < 0||size > BROWSER_MAX_SOURCE||dos->SeekFile(file,0,0) != 0) 
		{
			dos->CloseFile(file);
			CloseLibrary(&dos->library);
			Status("Local page exceeds 32 KiB or cannot be read.");
			return 0;
		}
		size_t used = 0;
		while(used < (size_t)size)
		{
			int64_t n = dos->ReadFile(file,source+used,size-used);

			if(n <= 0) break;

			used+=n;
		}

		dos->CloseFile(file);
		CloseLibrary(&dos->library);

		if(used != (size_t)size)
		{
			Status("Local page read failed.");
			return 0;
		}

		source[used] = 0;
		html = source;
		length = used;
	}
	else 
	{
		uart_puts("Browser: unsupported URL rejected\r\n");
		Status("Enter an HTTP, HTTPS or file: URL, or open about:help.");
		return 0;
	}

	if(!BrowserPageSet(page,html,length,url))
	{
		Status("HTML parser could not create the page.");
		return 0;
	}
	lv_textarea_set_text(address,url);
	return 1;
}

static void UpdateHistory(void)
{
	int busy = webcore_busy || (BrowserFetchBusy() && !loading_resource);

	if(history_index && !busy)lv_obj_remove_state(back_button,LV_STATE_DISABLED);
	else lv_obj_add_state(back_button,LV_STATE_DISABLED);

	if(history_index + 1 < history_count && !busy)lv_obj_remove_state(forward_button,LV_STATE_DISABLED);
	else lv_obj_add_state(forward_button,LV_STATE_DISABLED);

	if(busy)
	{
		lv_obj_add_state(reload_button,LV_STATE_DISABLED);
		lv_obj_add_state(go_button,LV_STATE_DISABLED);
	}
	else 
	{
		lv_obj_remove_state(reload_button,LV_STATE_DISABLED);
		lv_obj_remove_state(go_button,LV_STATE_DISABLED);
	}
}

/* Commit navigation only after the page has been fetched and parsed successfully. */
static void Commit(const char *url,int mode,unsigned index)
{
	if(mode)
	{
		history_index = index;
		strcpy(history[index],url);
		UpdateHistory();
		return;
	}

	if(history_count && !strcmp(history[history_index],url))
	{
		UpdateHistory();
		return;
	}
	if(history_count)history_count = history_index + 1;
	if(history_count == 12)
	{
		memmove(history,history + 1,11 * sizeof(history[0]));
		history_count = 11;
	}
	strcpy(history[history_count],url);
	history_index = history_count++;
	UpdateHistory();
}

static void Navigate(const char *url,int mode,unsigned index)
{
	if(!address||!url||webcore_busy)return;
	if(BrowserFetchBusy())
	{
		if(loading_resource && strlen(url) < sizeof(queued_url))
		{
			strcpy(queued_url,url);
			queued_mode = mode;
			queued_index = index;
			Status("Opening page...");
		}
		else Status("A page is loading; please wait for it to finish.");
		return;
	}
	char copy[BROWSER_URL_SIZE];
	size_t n = strlen(url);

	if(n >= sizeof(copy))
	{
		Status("URL is too long.");
		return;
	}

	if(!strchr(url,':') && url[0])
	{
		if(n + 8 >= sizeof(copy))
		{
			Status("URL is too long.");
			return;
		}
		strcpy(copy,"https://");memcpy(copy+8,url,n+1);
	}
	else memcpy(copy,url,n+1);

	if(!strncasecmp(copy,"http://",7)||!strncasecmp(copy,"https://",8)) 
	{
		HttpURL parsed;

		if(HttpParseURL(copy,&parsed))
		{
			Status(HttpErrorText(HTTP_EURL));
			return;
		}
		if(!BrowserFetchStart(copy))
		{
			Status("Cannot start the network worker.");
			return;
		}

		pending_mode = mode;
		pending_index = index;
		lv_textarea_set_text(address,copy);
		Status(parsed.tls?"Loading HTTPS page (verifying certificate)...":"Loading HTTP page...");
		UpdateHistory();
		uart_puts("Browser: fetching ");
		uart_puts(copy);
		uart_puts("\r\n");

		return;
	}
	if(!strcmp(copy,"about:webkit/stop") && LiveAvailable())
	{
		__atomic_store_n(&session->state,WC_STOP,__ATOMIC_RELEASE);
		Status("WebCore session ended.");
		uart_puts("Browser: closed WebCore session\r\n");
		return;
	}
	if(!strcmp(copy,"about:webkit") || !strcmp(copy,"about:webkit/details"))
	{
		int details = !strcmp(copy,"about:webkit/details");
		if(!LiveAvailable())
		{
			if(details)Status("WebCore session unavailable.");
			else if(LoadWebCorePreview())Commit(copy,mode,index);
			return;
		}
		pending_preview = malloc(sizeof(*pending_preview)+sizeof(session->pixels));
		if(!pending_preview){Status("Not enough memory for WebCore.");return;}
		session->url[0]=0;
		pending_route = details ? "about:webkit/details" : "about:webkit";
		pending_mode = mode;
		pending_index = index;
		_Static_assert(sizeof(live_home)<=sizeof(session->html) && sizeof(live_details)<=sizeof(session->html),"WebCore page too large");
		strcpy(session->html,details ? live_details : live_home);
		webcore_busy = 1;
		UpdateHistory();
		Status("Rendering with WebCore...");
		__atomic_store_n(&session->state,WC_LOAD,__ATOMIC_RELEASE);
		return;
	}
	if(!Load(copy))return;
	Commit(copy,mode,index);
	LoadNextResource();
}

void BrowserViewNavigate(const char *url)
{
	Navigate(url,0,0);
}

static void LoadNextResource(void)
{
	for(;;)
	{
		char url[BROWSER_URL_SIZE];
		int kind = BrowserPageNext(url);

		if(kind == PAGE_RESOURCE_ERROR)
		{
			loading_resource = 0;
			UpdateHistory();
			Status("CSS style selection or page layout failed.");
			uart_puts("Browser: fetch failed: CSS/layout failed.\r\n");
			return;
		}
		if(BrowserPageDrawn()) Status(BrowserPageTitle()[0] ? BrowserPageTitle() : "HTML page");
		if(kind == PAGE_RESOURCE_DONE)
		{
			loading_resource = 0;
			UpdateHistory();
			uart_puts("Browser: image loading complete\r\n");
			return;
		}

		int started = kind == PAGE_RESOURCE_SCRIPT ? BrowserFetchScriptStart(url) : kind == PAGE_RESOURCE_CSS ? BrowserFetchStyleStart(url) : kind == PAGE_RESOURCE_FONT ? BrowserFetchFontStart(url) : kind == PAGE_RESOURCE_DATA ? BrowserPageStartData(url) : BrowserFetchImageStart(url);

		if(started)
		{
			loading_resource = kind;
			UpdateHistory();
			if(kind==PAGE_RESOURCE_DATA)uart_puts("Browser: requesting page data\r\n");

			if(kind == PAGE_RESOURCE_SCRIPT)
			{
				Status("Loading page scripts...");
				uart_puts("Browser: fetching JavaScript ");
				uart_puts(url);
				uart_puts("\r\n");
			}
			if(kind == PAGE_RESOURCE_FONT)
			{
				Status("Loading web fonts...");
				uart_puts("Browser: fetching web font ");
				uart_puts(url);
				uart_puts("\r\n");
			}
			if(kind == PAGE_RESOURCE_CSS)
			{
				Status("Loading page styles...");
				uart_puts("Browser: fetching stylesheet ");
				uart_puts(url);
				uart_puts("\r\n");
			}
			return;
		}
		HttpResult failed = {
			.error = HTTP_EIO
		};
		BrowserPageResourceDone(kind,&failed,"",NULL);
	}
}

static void PollWebCore(void)
{
	unsigned state = __atomic_load_n(&session->state,__ATOMIC_ACQUIRE);
	if(state==WC_LOAD || state==WC_HIT)return;
	webcore_busy = 0;
	if(state==WC_PAINTED && pending_preview)
	{
		memcpy(pending_preview->pixels,session->pixels,sizeof(session->pixels));
		ShowWebCorePreview(pending_preview,WEBCORE_PAGE_HEIGHT);
		pending_preview = NULL;
		lv_textarea_set_text(address,pending_route);
		Commit(pending_route,pending_mode,pending_index);
		Status("WebCore live session");
		uart_puts("Browser: WebCore painted ");uart_puts(pending_route);uart_puts("\r\n");
	}
	else if(pending_preview)
	{
		free(pending_preview);
		pending_preview = NULL;
		Status("WebCore could not render this page.");
	}
	const char *link = NULL;
	if(state==WC_LINK)
	{
		if(!strcmp(session->link,"about:webkit"))link="about:webkit";
		else if(!strcmp(session->link,"about:webkit/details"))link="about:webkit/details";
		else if(!strcmp(session->link,"about:webkit/stop"))link="about:webkit/stop";
		else
		{
			char resolved[HTTP_URL_SIZE];
			const char *base=pending_route&&pending_route[0]?pending_route:session->url;
			if(!HttpResolveURL(base,session->link,resolved))
				BrowserViewNavigate(resolved);
		}
	}
	if(state!=WC_OFFLINE)__atomic_store_n(&session->state,WC_IDLE,__ATOMIC_RELEASE);
	UpdateHistory();
	if(link)BrowserViewNavigate(link);
}

static char WebCoreFold(char value)
{
	return value>='A'&&value<='Z'?value+32:value;
}

static const char *WebCoreFindCase(const char *text,const char *needle)
{
	if(!*needle)return text;
	for(;*text;text++)
	{
		const char *a=text,*b=needle;
		while(*a&&*b&&WebCoreFold(*a)==WebCoreFold(*b)){a++;b++;}
		if(!*b)return text;
	}
	return NULL;
}

static int WebCoreFindStylesheet(const char *html,char resolved[HTTP_URL_SIZE])
{
	const char *link=WebCoreFindCase(html,"<link");
	while(link)
	{
		const char *end=strchr(link,'>');
		if(!end)return 0;
		const char *href=WebCoreFindCase(link,"href");
		if(href&&href<end)
		{
			href=strchr(href,'=');
			if(href&&href<end)
			{
				href++;while(href<end&&(*href==' '||*href=='\t'||*href=='\r'||*href=='\n'))href++;
				char quote=(*href=='\"'||*href=='\'' )?*href++:0;
				const char *finish=href;
				if(quote)while(finish<end&&*finish!=quote)finish++;
				else while(finish<end&&*finish!=' '&&*finish!='\t'&&*finish!='>' )finish++;
				char reference[HTTP_URL_SIZE];size_t length=(size_t)(finish-href);
				if(length&&length<sizeof(reference))
				{
					memcpy(reference,href,length);reference[length]=0;
					if(!HttpResolveURL(pending_route&&pending_route[0]?pending_route:session->url,reference,resolved))return 1;
				}
			}
		}
		link=WebCoreFindCase(end+1,"<link");
	}
	return 0;
}

static void WebCoreInlineStylesheet(const char *css,size_t css_length)
{
	char *link=(char *)WebCoreFindCase(session->html,"<link");
	if(!link)return;
	char *end=strchr(link,'>');
	if(!end)return;
	const char *html=session->html;
	size_t prefix=(size_t)(link-html);
	size_t suffix=strlen(end+1);
	const char open[]="<style>";
	const char close[]="</style>";
	size_t total=prefix+sizeof(open)-1+css_length+sizeof(close)-1+suffix;
	if(total>=sizeof(source))return;
	size_t used=0;
	memcpy(source,html,prefix);used+=prefix;
	memcpy(source+used,open,sizeof(open)-1);used+=sizeof(open)-1;
	memcpy(source+used,css,css_length);used+=css_length;
	memcpy(source+used,close,sizeof(close)-1);used+=sizeof(close)-1;
	memcpy(source+used,end+1,suffix+1);used+=suffix+1;
	if(used<=sizeof(session->html))memcpy(session->html,source,used);
}

static int WebCoreFindScript(const char *html,char resolved[HTTP_URL_SIZE])
{
	const char *script=WebCoreFindCase(html,"<script");
	while(script)
	{
		const char *end=strchr(script,'>');
		if(!end)return 0;
		const char *src=WebCoreFindCase(script,"src");
		if(src&&src<end)
		{
			src=strchr(src,'=');
			if(src&&src<end)
			{
				src++;while(src<end&&(*src==' '||*src=='\t'||*src=='\r'||*src=='\n'))src++;
				char quote=(*src=='"'||*src=='\'' )?*src++:0;
				const char *finish=src;
				if(quote)while(finish<end&&*finish!=quote)finish++;
				else while(finish<end&&*finish!=' '&&*finish!='\t'&&*finish!='>' )finish++;
				char reference[HTTP_URL_SIZE];size_t length=(size_t)(finish-src);
				if(length&&length<sizeof(reference))
				{
					memcpy(reference,src,length);reference[length]=0;
					if(!HttpResolveURL(pending_route&&pending_route[0]?pending_route:session->url,reference,resolved))return 1;
				}
			}
		}
		script=WebCoreFindCase(end+1,"<script");
	}
	return 0;
}

static void WebCoreInlineScript(const char *javascript,size_t javascript_length)
{
	char *script=(char *)WebCoreFindCase(session->html,"<script");
	while(script)
	{
		char *opening=strchr(script,'>');
		if(!opening)return;
		if(!WebCoreFindCase(script,"src"))
		{
			script=(char *)WebCoreFindCase(opening+1,"<script");
			continue;
		}
		char *closing=(char *)WebCoreFindCase(opening+1,"</script>");
		if(!closing){closing=(char *)session->html+strlen(session->html);}
		else closing+=sizeof("</script>")-1;
		const char open[]="<script>";
		const char close[]="</script>";
		size_t prefix=(size_t)(script-session->html);
		size_t suffix=strlen(closing);
		size_t total=prefix+sizeof(open)-1+javascript_length+sizeof(close)-1+suffix;
		if(total>=sizeof(source))return;
		size_t used=0;
		memcpy(source,session->html,prefix);used+=prefix;
		memcpy(source+used,open,sizeof(open)-1);used+=sizeof(open)-1;
		memcpy(source+used,javascript,javascript_length);used+=javascript_length;
		memcpy(source+used,close,sizeof(close)-1);used+=sizeof(close)-1;
		memcpy(source+used,closing,suffix+1);used+=suffix+1;
		if(used<=sizeof(session->html))memcpy(session->html,source,used);
		return;
	}
}

static int WebCoreFindImage(const char *html,char resolved[HTTP_URL_SIZE])
{
	const char *img=WebCoreFindCase(html,"<img");
	while(img)
	{
		const char *end=strchr(img,'>');
		if(!end)return 0;
		const char *src=WebCoreFindCase(img,"src");
		if(src&&src<end)
		{
			src=strchr(src,'=');
			if(src&&src<end)
			{
				src++;while(src<end&&(*src==' '||*src=='\t'||*src=='\r'||*src=='\n'))src++;
				char quote=(*src=='"'||*src=='\'' )?*src++:0;
				const char *finish=src;
				if(quote)while(finish<end&&*finish!=quote)finish++;
				else while(finish<end&&*finish!=' '&&*finish!='\t'&&*finish!='>' )finish++;
				char reference[HTTP_URL_SIZE];size_t length=(size_t)(finish-src);
				if(length&&length<sizeof(reference))
				{
					memcpy(reference,src,length);reference[length]=0;
					if(!HttpResolveURL(pending_route&&pending_route[0]?pending_route:session->url,reference,resolved))return 1;
				}
			}
		}
		img=WebCoreFindCase(end+1,"<img");
	}
	return 0;
}

static void WebCoreInlineImage(BrowserBitmap *bitmap)
{
	if(!bitmap)return;
	unsigned char *png=NULL;size_t png_length=0;
	if(lodepng_encode32(&png,&png_length,bitmap->pixels,bitmap->width,bitmap->height))return;
	char *img=(char *)WebCoreFindCase(session->html,"<img");
	if(!img){lodepng_free(png);return;}
	char *src=WebCoreFindCase(img,"src");
	if(!src||src>(char *)strchr(img,'>')){lodepng_free(png);return;}
	char *equals=strchr(src,'=');
	if(!equals){lodepng_free(png);return;}
	equals++;while(*equals==' '||*equals=='\t')equals++;
	char quote=(*equals=='"'||*equals=='\'' )?*equals++:0;
	char *finish=equals;
	if(quote)while(*finish&&*finish!=quote)finish++;
	else while(*finish&&*finish!=' '&&*finish!='\t'&&*finish!='>')finish++;
	const char prefix[]="data:image/png;base64,";
	static const char base64[]="ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
	size_t base64_length=((png_length+2)/3)*4;
	size_t total=(size_t)(equals-session->html)+sizeof(prefix)-1+base64_length+(size_t)strlen(finish);
	if(total>=sizeof(source)){lodepng_free(png);return;}
	size_t used=0;
	memcpy(source,session->html,equals-session->html);used+=equals-session->html;
	memcpy(source+used,prefix,sizeof(prefix)-1);used+=sizeof(prefix)-1;
	for(size_t i=0;i<png_length;i+=3)
	{
		uint32_t v=((uint32_t)png[i]<<16)|((i+1<png_length?(uint32_t)png[i+1]:0)<<8)|(i+2<png_length?(uint32_t)png[i+2]:0);
		source[used++]=base64[(v>>18)&63];source[used++]=base64[(v>>12)&63];source[used++]=i+1<png_length?base64[(v>>6)&63]: '=';source[used++]=i+2<png_length?base64[v&63]:'=';
	}
	if(quote)source[used++]=quote;
	memcpy(source+used,finish,strlen(finish)+1);used+=strlen(finish)+1;
	if(used<=sizeof(session->html))memcpy(session->html,source,used);
	lodepng_free(png);
}

static int WebCoreFindImage(const char *html,char resolved[HTTP_URL_SIZE])
{
	const char *img=WebCoreFindCase(html,"<img");
	while(img)
	{
		const char *end=strchr(img,'>');
		if(!end)return 0;
		const char *src=WebCoreFindCase(img,"src");
		if(src&&src<end)
		{
			src=strchr(src,'=');
			if(src&&src<end)
			{
				src++;while(src<end&&(*src==' '||*src=='\t'||*src=='\r'||*src=='\n'))src++;
				char quote=(*src=='"'||*src=='\'' )?*src++:0;
				const char *finish=src;
				if(quote)while(finish<end&&*finish!=quote)finish++;
				else while(finish<end&&*finish!=' '&&*finish!='\t'&&*finish!='>' )finish++;
				char reference[HTTP_URL_SIZE];size_t length=(size_t)(finish-src);
				if(length&&length<sizeof(reference))
				{
					memcpy(reference,src,length);reference[length]=0;
					if(!HttpResolveURL(pending_route&&pending_route[0]?pending_route:session->url,reference,resolved))return 1;
				}
			}
		}
		img=WebCoreFindCase(end+1,"<img");
	}
	return 0;
}

static void FetchComplete(lv_timer_t *timer)
{
	(void)timer;
	const HttpResult *result;
	const char *body,*error;

	if(webcore_busy){PollWebCore();return;}
	if(!BrowserFetchPoll(&result,&body,&error))
	{
		if(!BrowserFetchBusy() && BrowserPagePollScripts())LoadNextResource();
		return;
	}
	if(loading_resource)
	{
		int kind = loading_resource;
		loading_resource = 0;
		if(webcore_script_pending&&kind==-1)
		{
			webcore_script_pending=0;
			if(!result->error)WebCoreInlineScript(body,result->length);
			char stylesheet[HTTP_URL_SIZE];
			if(WebCoreFindStylesheet(session->html,stylesheet)&&BrowserFetchStyleStart(stylesheet))
			{
				loading_resource=PAGE_RESOURCE_CSS;
				webcore_css_pending=1;
				Status("Loading WebCore stylesheet...");
				return;
			}
			webcore_busy=1;
			Status("Rendering with WebCore...");
			__atomic_store_n(&session->state,WC_LOAD,__ATOMIC_RELEASE);
			return;
		}
		if(webcore_css_pending&&kind==PAGE_RESOURCE_CSS)
		{
			webcore_css_pending=0;
			if(!result->error)WebCoreInlineStylesheet(body,result->length);
			char image[HTTP_URL_SIZE];
			if(WebCoreFindImage(session->html,image)&&BrowserFetchImageStart(image))
			{
				loading_resource=PAGE_RESOURCE_IMAGE;
				webcore_image_pending=1;
				Status("Loading WebCore image...");
				return;
			}
			webcore_busy=1;
			Status("Rendering with WebCore...");
			__atomic_store_n(&session->state,WC_LOAD,__ATOMIC_RELEASE);
			return;
		}
		if(webcore_image_pending&&kind==PAGE_RESOURCE_IMAGE)
		{
			webcore_image_pending=0;
			BrowserBitmap *bitmap=BrowserFetchTakeImage();
			if(!result->error&&bitmap)WebCoreInlineImage(bitmap);
			BrowserImageFree(bitmap);
			webcore_busy=1;
			Status("Rendering with WebCore...");
			__atomic_store_n(&session->state,WC_LOAD,__ATOMIC_RELEASE);
			return;
		}
		BrowserBitmap *bitmap = BrowserFetchTakeImage();

		if(queued_url[0])
		{
			if(kind==PAGE_RESOURCE_DATA)BrowserPageResourceDone(kind,result,body,bitmap);
			else BrowserImageFree(bitmap);
			char url[BROWSER_URL_SIZE];
			strcpy(url,queued_url);
			queued_url[0] = 0;
			Navigate(url,queued_mode,queued_index);
			return;
		}
		if(kind == PAGE_RESOURCE_CSS && result->error)
		{
			uart_puts("Browser: stylesheet failed ");
			uart_puts(result->url);
			uart_puts("\r\n");
		}
		BrowserPageResourceDone(kind,result,body,bitmap);LoadNextResource();
		return;
	}
	UpdateHistory();
	if(result->error)
	{
		if(result->error == HTTP_ECONTENT && result->encoding[0] && strcasecmp(result->encoding,"identity") && strcasecmp(result->encoding,"gzip") && strcasecmp(result->encoding,"x-gzip"))
			lv_label_set_text_fmt(status,"This page uses %s compression, which is not supported yet.",result->encoding);
		else if(result->error == HTTP_ECONTENT && result->content_type[0])
			lv_label_set_text_fmt(status,"Unsupported page type: %s",result->content_type);
		else if(result->status)lv_label_set_text_fmt(status,"%s (HTTP %u)",error,result->status);
		else Status(error);
		uart_puts("Browser: fetch failed: ");
		uart_puts(error);
		if(result->error == HTTP_ECONTENT)
		{
			uart_puts(" type=");
			uart_puts(result->content_type);
			uart_puts(" encoding=");
			uart_puts(result->encoding);
		}
		uart_puts("\r\n");return;
	}
	if(!strcasecmp(result->encoding,"gzip")||!strcasecmp(result->encoding,"x-gzip"))
		uart_puts("Browser: decoded gzip response\r\n");
	if(LiveAvailable() && !strncasecmp(result->content_type,"text/html",9) &&
		result->length > 0 && result->length < sizeof(session->html))
	{
		if(pending_preview){free(pending_preview);pending_preview=NULL;}
		pending_preview=malloc(sizeof(*pending_preview)+sizeof(session->pixels));
		if(pending_preview)
		{
			memcpy(session->html,body,result->length);
			session->html[result->length]=0;
			strcpy(session->url,result->url);
			pending_route=session->url;
			char script[HTTP_URL_SIZE];
			if(WebCoreFindScript(session->html,script)&&BrowserFetchScriptStart(script))
			{
				loading_resource=-1;
				webcore_script_pending=1;
				Status("Loading WebCore script...");
				return;
			}
			char stylesheet[HTTP_URL_SIZE];
			if(WebCoreFindStylesheet(session->html,stylesheet)&&BrowserFetchStyleStart(stylesheet))
			{
				loading_resource=PAGE_RESOURCE_CSS;
				webcore_css_pending=1;
				Status("Loading WebCore stylesheet...");
				return;
			}
			char image[HTTP_URL_SIZE];
			if(WebCoreFindImage(session->html,image)&&BrowserFetchImageStart(image))
			{
				loading_resource=PAGE_RESOURCE_IMAGE;
				webcore_image_pending=1;
				Status("Loading WebCore image...");
				return;
			}
			webcore_busy=1;
			Status("Rendering with WebCore...");
			__atomic_store_n(&session->state,WC_LOAD,__ATOMIC_RELEASE);
			return;
		}
	}
	if(!BrowserPageSet(page,body,result->length,result->url))
	{
		Status("HTML parsing failed.");
		uart_puts("Browser: fetch failed: HTML parsing failed.\r\n");
		return;
	}
	lv_textarea_set_text(address,result->url);
	Commit(result->url,pending_mode,pending_index);
	LoadNextResource();
}

static void Go(lv_event_t *e)
{
	(void)e;
	BrowserViewNavigate(lv_textarea_get_text(address));
}

static void Back(lv_event_t *e)
{
	(void)e;
	if(history_index)Navigate(history[history_index-1],1,history_index-1);
}

static void Forward(lv_event_t *e)
{
	(void)e;
	if(history_index + 1 < history_count)Navigate(history[history_index+1],1,history_index+1);
}

static void Reload(lv_event_t *e)
{
	(void)e;
	if(history_count)Navigate(history[history_index],1,history_index);
}

static void TogglePlainView(lv_event_t *event)
{
	(void)event;
	if(BrowserFetchBusy())
	{
		Status("Wait for the current resource to finish.");
		return;
	}
	int plain = BrowserPageTogglePlainView();
	if(plain < 0)return;
	if(plain)lv_obj_add_state(plain_button,LV_STATE_CHECKED);
	else lv_obj_remove_state(plain_button,LV_STATE_CHECKED);
	LoadNextResource();
}

void BrowserViewCreate(lv_obj_t *parent)
{
	if(address)return;
	lv_obj_set_flex_flow(parent,LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(parent,6,0);
	lv_obj_set_style_pad_row(parent,4,0);
	lv_obj_t *toolbar=lv_obj_create(parent);
	lv_obj_remove_style_all(toolbar);
	lv_obj_set_size(toolbar,lv_pct(100),32);
	lv_obj_remove_flag(toolbar,LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_flex_flow(toolbar,LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_column(toolbar,4,0);
	lv_obj_set_flex_align(toolbar,LV_FLEX_ALIGN_START,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
	back_button=Button(toolbar,ICON_BACK,28,Back);
	forward_button=Button(toolbar,ICON_FORWARD,28,Forward);
	reload_button=Button(toolbar,ICON_RELOAD,50,Reload);
	plain_button=lv_button_create(toolbar);
	lv_obj_set_size(plain_button,48,26);
	lv_obj_set_style_pad_all(plain_button,0,0);
	lv_obj_set_style_radius(plain_button,3,0);
	lv_obj_set_style_bg_color(plain_button,lv_color_hex(0xe5ebf2),0);
	lv_obj_set_style_bg_opa(plain_button,LV_OPA_COVER,0);
	lv_obj_set_style_border_color(plain_button,lv_color_hex(0x98a6b5),0);
	lv_obj_set_style_border_width(plain_button,1,0);
	lv_obj_set_style_bg_color(plain_button,lv_color_hex(0xaeccea),LV_STATE_CHECKED);
	lv_obj_t *plain_label=lv_label_create(plain_button);
	lv_label_set_text(plain_label,"Plain");
	lv_obj_center(plain_label);
	lv_obj_add_event_cb(plain_button,TogglePlainView,LV_EVENT_CLICKED,NULL);
	lv_obj_t *url_label=lv_label_create(toolbar);
	lv_label_set_text(url_label,"URL");
	address=lv_textarea_create(toolbar);
	lv_textarea_set_one_line(address,true);
	lv_textarea_set_max_length(address,BROWSER_URL_SIZE-1);
	lv_obj_set_height(address,28);
	lv_obj_set_flex_grow(address,1);
	lv_obj_set_style_pad_all(address,4,0);
	/* Workbench disables LVGL themes, so the editable control needs explicit
	 * styling to distinguish it from the surrounding toolbar labels. */
	lv_obj_set_style_min_width(address,60,0);
	lv_obj_set_style_bg_color(address,lv_color_white(),0);
	lv_obj_set_style_bg_opa(address,LV_OPA_COVER,0);
	lv_obj_set_style_text_color(address,lv_color_hex(0x172536),0);
	lv_obj_set_style_border_width(address,1,0);
	lv_obj_set_style_border_color(address,lv_color_hex(0x6d7888),0);
	lv_obj_set_style_radius(address,3,0);
	lv_obj_set_style_border_width(address,2,LV_STATE_FOCUSED);
	lv_obj_set_style_border_color(address,lv_color_hex(0x1659b6),LV_STATE_FOCUSED);
	lv_obj_set_style_border_width(address,2,LV_PART_CURSOR);
	lv_obj_set_style_border_side(address,LV_BORDER_SIDE_LEFT,LV_PART_CURSOR);
	lv_obj_set_style_border_color(address,lv_color_hex(0x172536),LV_PART_CURSOR);
	lv_textarea_set_placeholder_text(address,"Enter a URL...");
	lv_obj_add_event_cb(address,Go,LV_EVENT_READY,NULL);
	go_button=Button(toolbar,ICON_GO,32,Go);
	page=lv_obj_create(parent);
	lv_obj_set_width(page,lv_pct(100));
	lv_obj_set_flex_grow(page,1);
	lv_obj_set_flex_flow(page,LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(page,8,0);
	lv_obj_set_style_pad_row(page,7,0);
	lv_obj_set_style_bg_color(page,lv_color_white(),0);
	lv_obj_set_style_radius(page,0,0);
	lv_obj_set_scroll_dir(page,LV_DIR_VER);
	status=lv_label_create(parent);
	lv_obj_set_width(status,lv_pct(100));
	lv_label_set_long_mode(status,LV_LABEL_LONG_WRAP);
	lv_timer_create(FetchComplete,20,NULL);
	BrowserViewNavigate("about:welcome");
}
