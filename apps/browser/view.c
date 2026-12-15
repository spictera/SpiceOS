#include "view.h"
#include "webkit/frame.h"
#include <stdlib.h>
#include "document.h"
#include "page_view.h"
#include "fetch.h"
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
	WebCoreFrame pixels;
} WebCorePreview;

static void FreeWebCorePreview(lv_event_t *event)
{
	WebCorePreview *preview = lv_event_get_user_data(event);
	lv_image_cache_drop(&preview->descriptor);
	free(preview);
}

static int LoadWebCorePreview(void)
{
	DOSLibrary_t *dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);
	DOSFile_t *file = dos ? dos->OpenFile(WEBCORE_FRAME_PATH,DOS_MODE_READ) : NULL;
	WebCorePreview *preview = NULL;
	size_t used = 0;
	if(file && dos->SeekFile(file,0,2) == sizeof(WebCoreFrame) && !dos->SeekFile(file,0,0))
		preview = malloc(sizeof(*preview));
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

	preview->descriptor = (lv_image_dsc_t){
		.header = {
			.magic = LV_IMAGE_HEADER_MAGIC, .cf = LV_COLOR_FORMAT_ARGB8888,
			.w = WEBCORE_FRAME_WIDTH, .h = WEBCORE_FRAME_HEIGHT,
			.stride = sizeof(preview->pixels[0])
		},
		.data_size = sizeof(preview->pixels),
		.data = (const uint8_t *)preview->pixels
	};
	BrowserPageClear();
	lv_obj_t *image = lv_image_create(page);
	lv_obj_add_event_cb(image,FreeWebCorePreview,LV_EVENT_DELETE,preview);
	lv_image_set_src(image,&preview->descriptor);
	lv_obj_scroll_to_y(page,0,LV_ANIM_OFF);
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
	int busy = BrowserFetchBusy() && !loading_resource;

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
	if(!address||!url)return;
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
	if(!strcmp(copy,"about:webkit"))
	{
		if(LoadWebCorePreview())Commit(copy,mode,index);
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

static void FetchComplete(lv_timer_t *timer)
{
	(void)timer;
	const HttpResult *result;
	const char *body,*error;

	if(!BrowserFetchPoll(&result,&body,&error))
	{
		if(!BrowserFetchBusy() && BrowserPagePollScripts())LoadNextResource();
		return;
	}
	if(loading_resource)
	{
		int kind = loading_resource;
		loading_resource = 0;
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
