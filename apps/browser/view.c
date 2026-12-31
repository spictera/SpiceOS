#include "view.h"
#include "allocator_stats.h"
#include "webkit/session.h"
#include <stdlib.h>
#include "document.h"
#include "page_view.h"
#include "fetch.h"
#include "http.h"
#include "image.h"
#include "libraries/dos_library.h"
#include "libraries/program_library.h"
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
static int webcore_css_pending,webcore_script_pending;
static unsigned queued_index;
extern void uart_puts(const char *);
static BrowserReallocStats load_start;
static int measuring_load;
static uint32_t navigation_start,document_ms,layout_ms;
static int timing_navigation,layout_recorded,webcore_navigation;

static uint32_t NavigationTime(void)
{
	uint64_t ticks;
	__asm__ volatile("rdtime %0":"=r"(ticks));
	return ticks / 10000;
}

static int LoadBuiltinPage(const char *html,size_t length,const char *url)
{
	load_start = BrowserReallocSnapshot();
	measuring_load = BrowserPageSet(page,html,length,url);
	return measuring_load;
}

static void ReportBuiltinLoad(void)
{
	if(!measuring_load)return;
	measuring_load = 0;
	BrowserReallocStats end = BrowserReallocSnapshot();
	char line[128];
	lv_snprintf(line,sizeof(line),"Browser: NetSurf page realloc=%u moved=%u copied_bytes=%u\r\n",
		end.calls-load_start.calls,end.moves-load_start.moves,end.copied-load_start.copied);
	uart_puts(line);
	if(timing_navigation)
	{
		lv_snprintf(line,sizeof(line),"Browser: NetSurf navigation document_ms=%u layout_ms=%u complete_ms=%u\r\n",
			document_ms,layout_ms,NavigationTime()-navigation_start);
		uart_puts(line);
		timing_navigation = 0;
	}
}

static void LoadNextResource(void);

#ifndef SPICEOS_WEBKIT_BROWSER
static const char welcome[]=
"<!doctype html><html><head><title>SpiceNet</title></head><body>"
"<h1>Welcome to SpiceNet</h1>"
"<p>Enter a web address above or open a local HTML file with a file: URL.</p>"
"<p><a href='about:javascript'>Try the JavaScript demo</a></p>"
"<p><a href='about:help'>Open the browser help page</a></p>"
"</body></html>";
#endif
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
static int renderer_preview,preview_shown,renderer_article;
static int renderer_snapshot,snapshot_shown,renderer_refresh;
#define WEBCORE_OVERSCAN_ABOVE_PCT    50
#define WEBCORE_OVERSCAN_BELOW_PCT    100
#define WEBCORE_OVERSCAN_PREFETCH_PCT 35
#define WEBCORE_BAND_MAX_BYTES        (6u * 1024u * 1024u)

static int renderer_target,renderer_overscan,renderer_band;
static uint32_t *alternate_frame;
static uint32_t *band_buffers[2];
static int band_stride,band_capacity_h;
static int displayed_paint_y,displayed_paint_h,band_offset;
static int last_scroll_y,scroll_dir,pending_scroll_prefetch;
static unsigned article_shown,article_checked;
static int renderer_links,article_clicked;
static int renderer_keyboard,renderer_progress,webcore_plain,renderer_text;
static lv_obj_t *reader_panel;
static int reader_more,reader_appending;
static unsigned progress_second;
static char navigation_url[BROWSER_URL_SIZE];
static uint32_t key_queue[32];
static unsigned key_count;
static WebCorePreview *pending_preview;
static WebCorePreview *loading_frame;
static WebCorePreview *live_preview;
static lv_obj_t *live_image;
static int updating_viewport;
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
static const char live_help[] =
	"<!doctype html><title>SpiceNet Help</title>"
	"<style>body{margin:16px;background:white;color:#102845;font:16px DejaVu Sans}"
	"h1{background:#154c79;color:white;padding:10px;font-size:22px}a{color:#175ca0}</style>"
	"<h1>SpiceNet Help</h1><p>Enter a web address and press Enter or Go. "
	"SpiceNet uses HTTPS when you omit the scheme.</p>"
	"<p>WebCore displays web pages and JavaScriptCore runs their scripts. "
	"Click a text field to type. Use Back, Forward and Reload to navigate.</p>"
	"<p>Open local HTML with file:/docs/example.html. Local files up to 32 KiB "
	"use the built-in browser.</p><a href='about:welcome'>Return to welcome</a>";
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
		renderer_band = lib->library.version >= WEBCORE_BAND_VERSION;
		renderer_overscan = lib->library.version >= WEBCORE_OVERSCAN_VERSION;
		renderer_target = lib->library.version >= WEBCORE_TARGET_VERSION;
		renderer_refresh = lib->library.version >= WEBCORE_REFRESH_VERSION;
		renderer_snapshot = lib->library.version >= WEBCORE_SNAPSHOT_VERSION;
		renderer_links = lib->library.version >= WEBCORE_LINK_VERSION;
		renderer_article = lib->library.version >= WEBCORE_ARTICLE_VERSION;
		if(renderer_links)uart_puts("Browser: WebCore preview links supported\r\n");
		renderer_preview = lib->library.version >= WEBCORE_PREVIEW_VERSION;
		if(renderer_preview)uart_puts("Browser: WebCore early preview ready\r\n");
		renderer_text = lib->library.version >= WEBCORE_TEXT_VERSION;
		if(renderer_text)uart_puts("Browser: WebCore native text ready\r\n");
		renderer_progress = lib->library.version >= WEBCORE_PROGRESS_VERSION;
		if(renderer_progress)uart_puts("Browser: WebCore Plain mode ready\r\n");
		renderer_keyboard = lib->library.version >= WEBCORE_KEYBOARD_VERSION;
		if(renderer_keyboard)uart_puts("Browser: WebCore keyboard ready\r\n");
		session = lib->session;
		CloseLibrary(&lib->library);
	}
	return __atomic_load_n(&session->state,__ATOMIC_ACQUIRE)==WC_IDLE;
}

// Keep loading and WebCore's event loop off the Workbench UI task.
static Task_t renderer_task = { .tc_Name = "SpiceNet.WebCore" };
static _Alignas(16) uint8_t renderer_stack[256 * 1024];
static int renderer_starting;
static char renderer_url[BROWSER_URL_SIZE];
static int renderer_mode;
static unsigned renderer_index;
static unsigned renderer_exited;
static uint32_t renderer_start_tick, renderer_seconds;

static void RendererProgress(void)
{
	lv_label_set_text_fmt(status,renderer_url[0] ?
		"Starting WebCore (%u s). Page queued." :
		"Starting WebCore (%u s). You can enter an address now.",renderer_seconds);
}

static void WelcomeAction(lv_event_t *event)
{
	BrowserViewNavigate(lv_event_get_user_data(event));
}

static void WelcomeButton(lv_obj_t *row,const char *caption,const char *url,int primary)
{
	lv_obj_t *button = lv_button_create(row);
	lv_obj_set_size(button,LV_SIZE_CONTENT,38);
	lv_obj_set_style_pad_hor(button,16,0);
	lv_obj_set_style_bg_opa(button,LV_OPA_COVER,0);
	lv_obj_set_style_bg_color(button,lv_color_hex(0x346995),LV_STATE_PRESSED);
	lv_obj_set_style_radius(button,6,0);
	lv_obj_set_style_shadow_width(button,0,0);
	lv_obj_set_style_bg_color(button,lv_color_hex(primary ? 0x175ca0 : 0xe5ebf2),0);
	lv_obj_set_style_text_color(button,lv_color_hex(primary ? 0xffffff : 0x172536),0);
	lv_obj_add_event_cb(button,WelcomeAction,LV_EVENT_CLICKED,(void *)url);
	lv_obj_t *label = lv_label_create(button);
	lv_label_set_text(label,caption);
	lv_obj_center(label);
}

static void ShowNativeWelcome(void)
{
	BrowserPageClear(page);
	lv_obj_set_style_bg_opa(page,LV_OPA_COVER,0);
	lv_obj_t *panel = lv_obj_create(page);
	lv_obj_remove_style_all(panel);
	lv_obj_set_width(panel,lv_pct(100));
	lv_obj_set_height(panel,LV_SIZE_CONTENT);
	lv_obj_set_style_pad_all(panel,20,0);
	lv_obj_set_style_pad_row(panel,14,0);
	lv_obj_set_flex_flow(panel,LV_FLEX_FLOW_COLUMN);
	lv_obj_t *title = lv_label_create(panel);
	lv_obj_set_style_text_font(title,&lv_font_montserrat_24,0);
	lv_obj_set_style_text_color(title,lv_color_hex(0x102845),0);
	lv_label_set_text(title,"Welcome to SpiceNet");
	lv_obj_t *hint = lv_label_create(panel);
	lv_obj_set_width(hint,lv_pct(100));
	lv_label_set_text(hint,"Enter a web address above or try the local WebKit demo.");
	lv_obj_t *row = lv_obj_create(panel);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row,lv_pct(100),LV_SIZE_CONTENT);
	lv_obj_set_flex_flow(row,LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_style_pad_gap(row,8,0);
	WelcomeButton(row,"Open the WebKit demo","about:webkit",1);
	WelcomeButton(row,"Help","about:help",0);
	lv_textarea_set_text(address,"about:welcome");
	if(renderer_starting)RendererProgress();
	else Status(LiveAvailable() ? "WebCore ready" : "SpiceNet");
	uart_puts("Browser: rendered about:welcome with native LVGL controls\r\n");
}

static void RendererWorker(void)
{
	ProgramLibrary_t *program = OpenLibrary(PROGRAM_LIBRARY_NAME,PROGRAM_LIBRARY_VERSION);
	if(program)
	{
		int error;
		int (*entry)(int,char **) = program->Load(PROGRAM_WEBCORE_PATH,&error);
		CloseLibrary(&program->library);
		if(entry)
		{
			char *argv[] = { "WebCore", NULL };
			entry(1,argv);
		}
	}
	__atomic_store_n(&renderer_exited,1,__ATOMIC_RELEASE);
}

static void SendQueuedKey(void)
{
	if(!key_count || webcore_busy)return;
	if(!renderer_keyboard || !live_image || lv_group_get_focused(lv_group_get_default()) != live_image || BrowserFetchBusy() || !LiveAvailable())
	{
		key_count = 0;
		return;
	}
	uint32_t key = key_queue[0];
	memmove(key_queue,key_queue+1,--key_count * sizeof(key));
	switch(key)
	{
		case LV_KEY_BACKSPACE: session->key = WC_KEY_BACKSPACE; break;
		case LV_KEY_DEL:       session->key = WC_KEY_DELETE; break;
		case LV_KEY_ENTER:     session->key = WC_KEY_ENTER; break;
		case LV_KEY_ESC:       session->key = WC_KEY_ESCAPE; break;
		case LV_KEY_LEFT:      session->key = WC_KEY_LEFT; break;
		case LV_KEY_RIGHT:     session->key = WC_KEY_RIGHT; break;
		case LV_KEY_UP:        session->key = WC_KEY_UP; break;
		case LV_KEY_DOWN:      session->key = WC_KEY_DOWN; break;
		default:               session->key = WC_KEY_TEXT;
			/* KeyCode packs UTF-8 bytes into the LVGL key value. */
			memcpy(session->key_text,&key,sizeof(key));
			session->key_text[sizeof(key)] = 0;
	}
	webcore_busy = 1;
	__atomic_store_n(&session->state,WC_KEY,__ATOMIC_RELEASE);
}

int BrowserViewKey(uint32_t key)
{
	if(!live_image || !renderer_keyboard || !lv_obj_is_visible(live_image) ||
	   lv_group_get_focused(lv_group_get_default()) != live_image ||
	   BrowserFetchBusy() || pending_preview)return 0;
	/* Keep Tab traversal and unsupported control keys in Workbench. */
	if(key < 32 && key != LV_KEY_BACKSPACE && 
		key != LV_KEY_ENTER && 
		key != LV_KEY_ESC &&
		key != LV_KEY_LEFT && 
		key != LV_KEY_RIGHT && 
		key != LV_KEY_UP && 
		key != LV_KEY_DOWN &&
		key != LV_KEY_DEL)
		return 0;
	if(key_count < sizeof(key_queue)/sizeof(key_queue[0]))
		key_queue[key_count++] = key;
	SendQueuedKey();
	return 1;
}

static void WebCoreClick(lv_event_t *event)
{
	lv_indev_t *input = lv_indev_active();
	if(!input || band_offset || webcore_busy || BrowserFetchBusy() || !LiveAvailable())return;
	lv_point_t point;
	lv_area_t bounds;
	lv_indev_get_point(input,&point);
	lv_obj_get_coords(lv_event_get_target(event),&bounds);
	if(renderer_keyboard)
	{
		if(!lv_obj_get_group(live_image))lv_group_add_obj(lv_group_get_default(),live_image);
		lv_group_focus_obj(live_image);
	}
	int y = point.y - bounds.y1;
	if(renderer_overscan && displayed_paint_h > 0)
	{
		int scroll_y = lv_obj_get_scroll_y(page);
		int limit = session->document_height - session->height;
		if(scroll_y > limit)scroll_y = limit;
		if(scroll_y < 0)scroll_y = 0;
		session->scroll_y = scroll_y;
		y += displayed_paint_y - scroll_y;
	}
	session->x = point.x - bounds.x1;
	session->y = y;
	webcore_busy = 1;
	__atomic_store_n(&session->state,WC_HIT,__ATOMIC_RELEASE);
}

static int MeasureWebCore(void)
{
	int width = lv_obj_get_content_width(page);
	int height = lv_obj_get_content_height(page);
	if(width <= 0)width = WEBCORE_FRAME_WIDTH;
	if(width > WEBCORE_MAX_WIDTH)width = WEBCORE_MAX_WIDTH;
	if(height < WEBCORE_PAGE_HEIGHT)height = WEBCORE_PAGE_HEIGHT;
	if(height > WEBCORE_MAX_HEIGHT)height = WEBCORE_MAX_HEIGHT;
	if(width == session->width && height == session->height)return 0;
	session->width = width;
	session->height = height;
	return 1;
}

static int DesiredBandHeight(int width,int height)
{
	if(width <= 0 || height <= 0)return 0;
	size_t row_bytes = (size_t)width * sizeof(uint32_t);
	int max_h = (int)(WEBCORE_BAND_MAX_BYTES / row_bytes);
	int desired = height + (height * (WEBCORE_OVERSCAN_ABOVE_PCT + WEBCORE_OVERSCAN_BELOW_PCT)) / 100;
	if(desired > max_h)desired = max_h;
	if(desired < height)desired = height;
	return desired;
}

static int EnsureBandBuffers(void)
{
	if(!renderer_band || session->width <= 0 || session->height <= 0)return 0;
	int target_stride = session->width;
	int target_h = DesiredBandHeight(target_stride,session->height);
	if(band_buffers[0] && band_buffers[1] && band_stride == target_stride && band_capacity_h == target_h)
		return 1;
	if(live_preview && (live_preview->descriptor.data == (const uint8_t *)band_buffers[0] ||
	                    live_preview->descriptor.data == (const uint8_t *)band_buffers[1]))
		return 0;
	size_t bytes = (size_t)target_stride * (size_t)target_h * sizeof(uint32_t);
	uint32_t *a = malloc(bytes);
	uint32_t *b = a ? malloc(bytes) : NULL;
	if(!a || !b)
	{
		free(a);
		free(b);
		return 0;
	}
	free(band_buffers[0]);
	free(band_buffers[1]);
	band_buffers[0] = a;
	band_buffers[1] = b;
	band_stride = target_stride;
	band_capacity_h = target_h;
	char line[96];
	lv_snprintf(line,sizeof(line),"Browser: WebCore scroll band %dx%d x2 (%u KiB each)\r\n",
		target_stride,target_h,(unsigned)(bytes/1024));
	uart_puts(line);
	return 1;
}

static void FreeBandBuffers(void)
{
	free(band_buffers[0]);
	free(band_buffers[1]);
	band_buffers[0] = band_buffers[1] = NULL;
	band_stride = 0;
	band_capacity_h = 0;
}

static void SelectWebCoreTarget(void);

static void RequestWebCore(unsigned request)
{
	MeasureWebCore();
	if(renderer_overscan)
	{
		session->overscan = 1;
		if(renderer_band)
		{
			session->overscan_above_pct = WEBCORE_OVERSCAN_ABOVE_PCT;
			session->overscan_below_pct = WEBCORE_OVERSCAN_BELOW_PCT;
			session->scroll_dir = 0;
			if(request==WC_NAVIGATE || request==WC_LOAD)
			{
				last_scroll_y = 0;
				scroll_dir = 0;
				SelectWebCoreTarget();
			}
		}
		if(request==WC_NAVIGATE || request==WC_LOAD)
		{
			session->paint_y = 0;
			session->paint_height = 0;
		}
	}
	if(renderer_refresh && request==WC_NAVIGATE)session->progressive = 1;
	if(renderer_snapshot && request==WC_NAVIGATE)
	{
		size_t bytes = session->width * sizeof(uint32_t) * WEBCORE_PAGE_HEIGHT;
		loading_frame = malloc(sizeof(*loading_frame) + bytes);
		session->snapshot_pixels = loading_frame ? (uint32_t *)loading_frame->pixels : NULL;
		__atomic_store_n(&session->snapshot_state,loading_frame ? WC_SNAPSHOT_REQUESTED : WC_SNAPSHOT_OFF,__ATOMIC_RELAXED);
	}
	__atomic_store_n(&session->state,request,__ATOMIC_RELEASE);
}

static void FreeWebCorePreview(lv_event_t *event)
{
	WebCorePreview *preview = lv_event_get_user_data(event);
	if(preview == live_preview)
	{
		key_count = 0;
		live_image = NULL;
		band_offset = 0;
		live_preview = NULL;
	}
	lv_image_cache_drop(&preview->descriptor);
	free(preview);
}

/* LVGL may redraw the current image during any renderer command. Grant
 * WebCore only the other frame, after LVGL has accepted the last result.
 * Derive ownership from the displayed descriptor so a failed paint, miss
 * or cancelled navigation never switches buffers. */
static void SelectWebCoreTarget(void)
{
	if(!renderer_target)return;
	session->paint_target = NULL;
	if(renderer_band)
	{
		session->paint_target_stride = 0;
		session->paint_target_height = 0;
		// A resize may invalidate the old stride. Use the fixed frame
		// until LVGL releases the displayed band, then rebuild the pair.
		if(EnsureBandBuffers())
		{
			const uint8_t *shown = live_preview ? live_preview->descriptor.data : NULL;
			session->paint_target = (shown == (const uint8_t *)band_buffers[0])
				? band_buffers[1] : band_buffers[0];
			session->paint_target_stride = band_stride;
			session->paint_target_height = band_capacity_h;
			return;
		}
	}
	if(!live_preview || live_preview->descriptor.data != (const uint8_t *)session->pixels)return;
	if(!alternate_frame)
	{
		alternate_frame = malloc(sizeof(session->pixels));
		uart_puts(alternate_frame ? "Browser: WebCore double buffering ready\r\n" :
			"Browser: WebCore low memory, using single buffer\r\n");
	}
	session->paint_target = alternate_frame;
}

static void DescribeWebCore(WebCorePreview *preview,int live)
{
	unsigned width = live ? session->width : WEBCORE_FRAME_WIDTH;
	unsigned height = live ? session->height : WEBCORE_FRAME_HEIGHT;
	if(live && renderer_overscan && session->paint_height > 0)height = session->paint_height;
	unsigned stride = (live ? WEBCORE_MAX_WIDTH : WEBCORE_FRAME_WIDTH) * sizeof(uint32_t);
	const uint32_t *pixels = live ? &session->pixels[0][0] : &preview->pixels[0][0];
	if(live && renderer_target && session->paint_target)
	{
		pixels = session->paint_target;
		if(renderer_band && session->paint_target_stride >= session->width && session->paint_target_height > 0)
			stride = (unsigned)session->paint_target_stride * sizeof(uint32_t);
	}
	if(live)
	{
		displayed_paint_y = (renderer_overscan && session->paint_height > 0) ? session->paint_y : session->scroll_y;
		displayed_paint_h = (int)height;
	}
	preview->descriptor = (lv_image_dsc_t){
		.header = {
			.magic  = LV_IMAGE_HEADER_MAGIC, 
			.cf     = LV_COLOR_FORMAT_ARGB8888,
			.w      = width, 
			.h      = height,
			.stride = stride
		},
		.data_size = height * stride,
		.data = (const uint8_t *)pixels
	};
}

/* A fling may outrun the renderer. Keep the nearest painted rows
 * visible until the next band arrives. Leave the LVGL scroll position
 * untouched so the renderer still receives the latest destination. */
static void PositionPaintedBand(lv_event_t *event)
{
	if(!live_image || !renderer_band)return;
	int top = lv_obj_get_scroll_y(page);
	int visible = lv_obj_get_content_height(page);
	if(visible > displayed_paint_h)visible = displayed_paint_h;
	int last = displayed_paint_y + displayed_paint_h - visible;
	int offset = top < displayed_paint_y ? top - displayed_paint_y :
		top > last ? top - last : 0;
	if(event && band_offset == offset)return;
	band_offset = offset;
	lv_obj_set_y(live_image,displayed_paint_y + offset);
}

/* The wrapper reserves the document height in LVGL. Its single image
 * tracks the slice WebCore painted, including the final clamped slice. */
static void PlaceWebCoreImage(void)
{
	int height = session->document_height;
	if(height < session->height)height = session->height;
	lv_obj_set_height(lv_obj_get_parent(live_image),height);
	if(renderer_band)PositionPaintedBand(NULL);
	else lv_obj_set_y(live_image,displayed_paint_y);
}

static void ShowWebCorePreview(WebCorePreview *preview,int live)
{
	DescribeWebCore(preview,live);
	BrowserPageClear(page);
	lv_obj_t *parent = page;
	if(live)
	{
		parent = lv_obj_create(page);
		lv_obj_remove_style_all(parent);
		lv_obj_set_width(parent,lv_pct(100));
		lv_obj_remove_flag(parent,LV_OBJ_FLAG_SCROLLABLE | LV_OBJ_FLAG_CLICKABLE);
	}
	lv_obj_t *image = lv_image_create(parent);
	lv_obj_add_event_cb(image,FreeWebCorePreview,LV_EVENT_DELETE,preview);
	lv_image_set_src(image,&preview->descriptor);
	lv_obj_scroll_to_y(page,0,LV_ANIM_OFF);
	if(live)
	{
		live_preview = preview;
		live_image = image;
		PlaceWebCoreImage();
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

	ShowWebCorePreview(preview,0);
	lv_textarea_set_text(address,"about:webkit");
	Status("WebCore preview from SpiceFS. Reload to read the latest frame.");
	uart_puts("Browser: displayed WebCore Cairo frame\r\n");
	return 1;
}

static int Load(const char *url)
{
	const char *html = NULL;
	size_t length = 0;

#ifndef SPICEOS_WEBKIT_BROWSER
	if(!strcmp(url,"about:welcome"))
	{
		html = welcome;
		length = sizeof(welcome)-1;
	}
	else
#endif
	if(!strcmp(url,"about:help"))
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

	if(!LoadBuiltinPage(html,length,url))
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
	if(!address||!url)return;
	if(webcore_busy || BrowserFetchBusy())
	{
		if((reader_appending || updating_viewport || loading_resource) && strlen(url) < sizeof(queued_url))
		{
			strcpy(queued_url,url);
			queued_mode = mode;
			queued_index = index;
			Status("Opening page...");
		}
		else Status("A page is loading; please wait for it to finish.");
		return;
	}
	timing_navigation = 0;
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

	if(renderer_starting)
	{
		renderer_url[0] = 0;
		if(!strncasecmp(copy,"http://",7) || !strncasecmp(copy,"https://",8) || !strncmp(copy,"about:webkit",12) || !strcmp(copy,"about:help"))
		{
			strcpy(renderer_url,copy);
			renderer_mode = mode;
			renderer_index = index;
			RendererProgress();
			return;
		}
	}
	if(!strncasecmp(copy,"http://",7)||!strncasecmp(copy,"https://",8)) 
	{
		HttpURL parsed;

		if(HttpParseURL(copy,&parsed))
		{
			Status(HttpErrorText(HTTP_EURL));
			return;
		}
		navigation_start = NavigationTime();
		if(LiveAvailable() && (pending_preview = malloc(sizeof(*pending_preview))))
		{
			_Static_assert(sizeof(copy)<=sizeof(session->url),"WebCore URL buffer too small");
			strcpy(session->url,copy);
			pending_route = session->url;
			pending_mode = mode;
			pending_index = index;
			webcore_busy = 1;
			lv_textarea_set_text(address,copy);
			Status("Loading page with WebCore...");
			UpdateHistory();
			strcpy(navigation_url,copy);
			progress_second = 0;
			if(renderer_progress)
			{
				session->plain = webcore_plain;
				session->limited = 0;
				__atomic_store_n(&session->requests,0,__ATOMIC_RELAXED);
				__atomic_store_n(&session->phase,WC_DOCUMENT,__ATOMIC_RELAXED);
				__atomic_store_n(&session->skip_resources,0,__ATOMIC_RELAXED);
				if(webcore_plain)uart_puts("Browser: WebCore Plain navigation\r\n");
			}
			preview_shown = snapshot_shown = 0;
			article_shown = article_checked = 0;
			article_clicked = 0;
			if(renderer_links)
			{
				__atomic_store_n(&session->article_links_ready,0,__ATOMIC_RELAXED);
				__atomic_store_n(&session->cancel_render,0,__ATOMIC_RELAXED);
			}
			if(renderer_article)__atomic_store_n(&session->article_rows,0,__ATOMIC_RELAXED);
			if(renderer_preview)__atomic_store_n(&session->preview_ready,0,__ATOMIC_RELAXED);
			webcore_navigation = 1;
			RequestWebCore(renderer_text && webcore_plain ? WC_READ_TEXT : WC_NAVIGATE);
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
	int show_help = !strcmp(copy,"about:help") && LiveAvailable();
	if(show_help || !strcmp(copy,"about:webkit") || !strcmp(copy,"about:webkit/details"))
	{
		int details = !strcmp(copy,"about:webkit/details");
		if(!LiveAvailable())
		{
			if(details)Status("WebCore session unavailable.");
			else if(LoadWebCorePreview())Commit(copy,mode,index);
			return;
		}
		pending_preview = malloc(sizeof(*pending_preview));
		if(!pending_preview){Status("Not enough memory for WebCore.");return;}
		session->url[0]=0;
		pending_route = show_help ? "about:help" : details ? "about:webkit/details" : "about:webkit";
		pending_mode = mode;
		pending_index = index;
		_Static_assert(sizeof(live_home)<=sizeof(session->html) && sizeof(live_help)<=sizeof(session->html) && sizeof(live_details)<=sizeof(session->html),"WebCore page too large");
		strcpy(session->html,show_help ? live_help : details ? live_details : live_home);
		webcore_busy = 1;
		UpdateHistory();
		Status("Rendering with WebCore...");
		RequestWebCore(WC_LOAD);
		return;
	}
	if(!strcmp(copy,"about:welcome") && BrowserViewWebKitEnabled())
	{
		ShowNativeWelcome();
		Commit(copy,mode,index);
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
		if(timing_navigation && !layout_recorded && BrowserPageDrawn())
		{
			layout_ms = NavigationTime()-navigation_start;
			layout_recorded = 1;
		}

		if(kind == PAGE_RESOURCE_ERROR)
		{
			loading_resource = 0;
			UpdateHistory();
			Status("CSS style selection or page layout failed.");
			uart_puts("Browser: fetch failed: CSS/layout failed.\r\n");
			return;
		}
		if(BrowserPageScriptsTimedOut()) Status("QuickJS timed out. Scripts stopped for this page.");
		else if(BrowserPageDrawn()) Status(BrowserPageTitle()[0] ? BrowserPageTitle() : "HTML page");
		if(kind == PAGE_RESOURCE_DONE)
		{
			ReportBuiltinLoad();
			loading_resource = 0;
			UpdateHistory();
			uart_puts("Browser: image loading complete\r\n");
			return;
		}

		int started = kind == PAGE_RESOURCE_SCRIPT ? BrowserFetchScriptStart(url) : 
			kind == PAGE_RESOURCE_CSS ? BrowserFetchStyleStart(url) : 
			kind == PAGE_RESOURCE_FONT ? BrowserFetchFontStart(url) : 
			kind == PAGE_RESOURCE_DATA ? BrowserPageStartData(url) : 
			BrowserFetchImageStart(url);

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

static void OpenQueuedPage(void)
{
	char url[BROWSER_URL_SIZE];
	strcpy(url,queued_url);
	queued_url[0] = 0;
	Navigate(url,queued_mode,queued_index);
}

static void FreeReaderLink(lv_event_t *event)
{
	free(lv_event_get_user_data(event));
}

static void ReaderClosed(lv_event_t *event)
{
	(void)event;
	reader_panel = NULL;
	reader_more = 0;
}

/* The embedded Montserrat subset lacks typographic quotes and dashes.
 * Substitute glyphs at paint time without changing the decoded UTF-8. */
static uint32_t ReaderGlyph(uint32_t ch)
{
	switch(ch)
	{
		case 0x00a0: 
		case 0x2009: 
		case 0x202f: 
			return ' ';
		case 0x2010: 
		case 0x2011: 
		case 0x2012: 
		case 0x2013: 
		case 0x2014: 
			return '-';
		case 0x2018: 
		case 0x2019: 
		case 0x201a: 
			return 0x27;
		case 0x201c: 
		case 0x201d: 
		case 0x201e: 
			return '"';
		default: 
			return ch;
	}
}

static bool ReaderGlyphDescriptor(const lv_font_t *font,lv_font_glyph_dsc_t *out,uint32_t ch,uint32_t next)
{
	return lv_font_montserrat_16.get_glyph_dsc(font,out,ReaderGlyph(ch),ReaderGlyph(next));
}

/* WebCore returns decoded text and hrefs. Keep LVGL objects independent
 * of the session buffer so the worker can fill it again while scrolling. */
static void DisplayReaderBatch(int first,int more,int preview,unsigned rows)
{
	const WebCoreTextBatch *batch = preview==2 ? &session->article : &session->text;
	if(first)
	{
		BrowserPageClear(page);
		reader_panel = lv_obj_create(page);
		lv_obj_remove_style_all(reader_panel);
		lv_obj_set_size(reader_panel,lv_pct(100),LV_SIZE_CONTENT);
		lv_obj_remove_flag(reader_panel,LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_flex_flow(reader_panel,LV_FLEX_FLOW_COLUMN);
		lv_obj_set_style_pad_all(reader_panel,12,0);
		lv_obj_set_style_pad_row(reader_panel,6,0);
		lv_obj_add_event_cb(reader_panel,ReaderClosed,LV_EVENT_DELETE,NULL);
	}
	reader_more = more;
	if(!reader_panel)return;
	static lv_font_t font;
	font = lv_font_montserrat_16;
	font.get_glyph_dsc = ReaderGlyphDescriptor;
	font.fallback = LV_FONT_DEFAULT;
	if(preview && first)
		lv_label_set_text(lv_label_create(reader_panel),preview==2 ? "Article preview - loading full page..." : "Text preview - loading full page...");
	for(unsigned i=preview==2 ? article_shown : 0;i<rows && i<WEBCORE_TEXT_ROWS;i++)
	{
		if(!memchr(batch->rows[i].text,0,sizeof(batch->rows[i].text)))continue;
		const char *href = batch->rows[i].href;
		lv_obj_t *label = lv_label_create(reader_panel);
		lv_obj_set_width(label,lv_pct(100));
		lv_obj_set_style_text_font(label,&font,0);
		lv_obj_set_style_text_color(label,lv_color_hex(preview==2 && session->article_heading[i] ? 0x175ca0 : 0x102845),0);
		lv_label_set_text(label,batch->rows[i].text);
		char resolved[HTTP_URL_SIZE];
		if(preview || !memchr(href,0,sizeof(batch->rows[i].href)) || !*href || *href=='#' || HttpResolveURL(first ? session->url : history[history_index],href,resolved))continue;
		char *url = malloc(strlen(resolved)+1);
		if(!url)continue;
		strcpy(url,resolved);
		lv_obj_set_style_text_color(label,lv_color_hex(0x175ca0),0);
		lv_obj_add_flag(label,LV_OBJ_FLAG_CLICKABLE);
		lv_obj_add_event_cb(label,WelcomeAction,LV_EVENT_CLICKED,url);
		lv_obj_add_event_cb(label,FreeReaderLink,LV_EVENT_DELETE,url);
	}
	if(!more && !lv_obj_get_child_count(reader_panel))
		lv_label_set_text(lv_label_create(reader_panel),"No readable text. Turn off Plain to load the full page.");
	lv_obj_update_layout(reader_panel);
}

/* A link can be activated while WebCore still owns the frame and URL.
 * Transfer only a cancellation signal until the worker returns ownership. */
static void OpenArticleLink(lv_event_t *event)
{
	if(!webcore_navigation || !article_shown || queued_url[0])return;
	const char *url = lv_event_get_user_data(event);
	strcpy(queued_url,url);
	queued_mode = queued_index = 0;
	article_clicked = 1;
	lv_textarea_set_text(address,url);
	Status("Opening article...");
	__atomic_store_n(&session->skip_resources,1,__ATOMIC_RELEASE);
	__atomic_store_n(&session->cancel_render,1,__ATOMIC_RELEASE);
	uart_puts("Browser: WebCore article selected\r\n");
}

static void ActivateArticleLinks(void)
{
	if(!renderer_links || !reader_panel || article_checked >= article_shown ||
	   !__atomic_load_n(&session->article_links_ready,__ATOMIC_ACQUIRE))return;
	unsigned enabled = 0;
	while(article_checked < article_shown)
	{
		unsigned i = article_checked++;
		const char *target = session->article_links[i];
		HttpURL parsed;
		if(!*target || !memchr(target,0,sizeof(session->article_links[i])) || HttpParseURL(target,&parsed))continue;
		/* The panel's first child is the preview caption. */
		lv_obj_t *label = lv_obj_get_child(reader_panel,i+1);
		if(!label)continue;
		char *url = malloc(strlen(target)+1);
		if(!url)continue;
		strcpy(url,target);
		lv_obj_set_style_text_color(label,lv_color_hex(0x175ca0),0);
		lv_obj_set_style_text_decor(label,LV_TEXT_DECOR_UNDERLINE,0);
		lv_obj_add_flag(label,LV_OBJ_FLAG_CLICKABLE);
		lv_obj_add_event_cb(label,OpenArticleLink,LV_EVENT_CLICKED,url);
		lv_obj_add_event_cb(label,FreeReaderLink,LV_EVENT_DELETE,url);
		enabled++;
	}
	if(enabled)
	{
		/* Show the verified source before accepting a link from a redirect.
		 * Leave any address the user is currently typing alone. */
		if(!strcmp(lv_textarea_get_text(address),navigation_url) && strcmp(navigation_url,session->article_source))
			lv_textarea_set_text(address,session->article_source);
		lv_label_set_text(lv_obj_get_child(reader_panel,0),"Open an underlined article while the page loads");
		char line[96];
		lv_snprintf(line,sizeof(line),"Browser: WebCore article links=%u ready_ms=%u\r\n",enabled,NavigationTime()-navigation_start);
		uart_puts(line);
	}
}

/* Keep the provisional image independent of the final viewport and of
 * future navigations. Existing article links remain below the snapshot. */
static void ShowLoadingFrame(void)
{
	snapshot_shown = 1;
	if(lv_obj_get_scroll_y(page) || session->width <= 0 || session->width > WEBCORE_MAX_WIDTH)return;
	unsigned width = session->width;
	unsigned stride = width * sizeof(uint32_t);
	unsigned bytes = stride * WEBCORE_PAGE_HEIGHT;
	WebCorePreview *preview = loading_frame;
	if(!preview)return;
	loading_frame = NULL;
	uint8_t *pixels = (uint8_t *)preview->pixels;
	preview->descriptor = (lv_image_dsc_t){
		.header = {
			.magic = LV_IMAGE_HEADER_MAGIC,
			.cf = LV_COLOR_FORMAT_ARGB8888,
			.w = width,
			.h = WEBCORE_PAGE_HEIGHT,
			.stride = stride
		},
		.data_size = bytes,
		.data = pixels
	};
	if(preview_shown && reader_panel)
		lv_obj_set_y(reader_panel,WEBCORE_PAGE_HEIGHT);
	else BrowserPageClear(page);
	lv_obj_t *image = lv_image_create(page);
	lv_obj_add_event_cb(image,FreeWebCorePreview,LV_EVENT_DELETE,preview);
	lv_image_set_src(image,&preview->descriptor);
	char line[80];
	lv_snprintf(line,sizeof(line),"Browser: WebCore snapshot_ms=%u\r\n",NavigationTime()-navigation_start);
	uart_puts(line);
}

static void PollWebCore(void)
{
	unsigned state = __atomic_load_n(&session->state,__ATOMIC_ACQUIRE);
	if((state==WC_NAVIGATE || state==WC_READ_TEXT) && renderer_progress && webcore_navigation)
	{
		unsigned elapsed = (NavigationTime()-navigation_start)/1000;
		if(!snapshot_shown && renderer_preview && state==WC_NAVIGATE && !preview_shown && !queued_url[0] && elapsed && __atomic_load_n(&session->preview_ready,__ATOMIC_ACQUIRE))
		{
			preview_shown = 1;
			DisplayReaderBatch(1,0,1,session->text.count);
			char line[80];
			lv_snprintf(line,sizeof(line),"Browser: WebCore preview_ms=%u\r\n",NavigationTime()-navigation_start);
			uart_puts(line);
		}
		if(!snapshot_shown && renderer_article && state==WC_NAVIGATE && elapsed && !queued_url[0])
		{
			unsigned rows = __atomic_load_n(&session->article_rows,__ATOMIC_ACQUIRE);
			if(rows > article_shown && rows <= WEBCORE_TEXT_ROWS)
			{
				DisplayReaderBatch(!article_shown,0,2,rows);
				preview_shown = 1;
				article_shown = rows;
				char line[96];
				lv_snprintf(line,sizeof(line),"Browser: WebCore article_ms=%u rows=%u\r\n",NavigationTime()-navigation_start,rows);
				uart_puts(line);
			}
			ActivateArticleLinks();
		}
		if(article_clicked)return;
		if(renderer_snapshot && !snapshot_shown && state==WC_NAVIGATE && !queued_url[0] &&
		   __atomic_load_n(&session->snapshot_state,__ATOMIC_ACQUIRE)==WC_SNAPSHOT_READY)
			ShowLoadingFrame();
		if(elapsed != progress_second)
		{
			static const char *phases[] = {"Downloading HTML","Parsing HTML and scripts","Fetching resources","Layout","Painting"};
			unsigned phase = __atomic_load_n(&session->phase,__ATOMIC_ACQUIRE);
			unsigned count = __atomic_load_n(&session->requests,__ATOMIC_RELAXED);
			if(phase > WC_PAINT)phase = WC_DOCUMENT;
			const char *activity = phase == WC_PARSE && session->plain ? "Extracting text and links" : phases[phase];
			progress_second = elapsed;
			char line[128];
			lv_snprintf(line,sizeof(line),"%s (%u s, %u resources)%s",activity,elapsed,count,
				queued_url[0] ? " - reload queued" : !session->plain && elapsed >= 10 ? " - try Plain" : "");
			Status(line);
			if(elapsed%5 == 0){uart_puts("Browser: WebCore ");uart_puts(line);uart_puts("\r\n");}
		}
		return;
	}
	if(state == WC_REFRESH || 
		state == WC_MORE_TEXT || 
		state == WC_LOAD || 
		state == WC_NAVIGATE || 
		state == WC_HIT || 
		state == WC_KEY || 
		state == WC_RESIZE || 
		state == WC_SCROLL)
		return;
	webcore_busy = 0;
	// A terminal state returns any unpublished frame to Workbench.
	if(renderer_snapshot && webcore_navigation)
	{
		session->snapshot_pixels = NULL;
		free(loading_frame);
		loading_frame = NULL;
	}
	int network_page = webcore_navigation;
	int text_result = renderer_text && (state==WC_TEXT || state==WC_TEXT_END);
	int appended = reader_appending;
	reader_appending = 0;
	if(text_result)
	{
		DisplayReaderBatch(!appended,state==WC_TEXT,0,session->text.count);
		if(appended)uart_puts("WebCore Plain extended document\r\n");
		state = WC_PAINTED;
	}
	else if(appended)
	{
		reader_more = 0;
		Status("Could not load more text.");
	}
	if(webcore_navigation && article_clicked)
	{
		webcore_navigation = article_clicked = 0;
		free(pending_preview);
		pending_preview = NULL;
		Commit(session->article_source,pending_mode,pending_index);
		BrowserPageClear(page);
		__atomic_store_n(&session->state,WC_IDLE,__ATOMIC_RELEASE);
		key_count = 0;
		OpenQueuedPage();
		return;
	}
	if(webcore_navigation)
	{
		webcore_navigation = 0;
		if(state == WC_PAINTED)
		{
			char line[80];
			lv_snprintf(line,sizeof(line),"Browser: WebCore navigation paint_ms=%u\r\n",
				NavigationTime()-navigation_start);
			uart_puts(line);
		}
	}
	if(updating_viewport || (state==WC_PAINTED && !pending_preview && !appended && !text_result))
	{
		int interaction = !updating_viewport;
		int was_prefetch = pending_scroll_prefetch;
		pending_scroll_prefetch = 0;
		updating_viewport = 0;
		if(state==WC_PAINTED && live_image)
		{
			int old_top = displayed_paint_y;
			int old_bot = displayed_paint_y + displayed_paint_h;
			int cur_y = lv_obj_get_scroll_y(page);
			lv_image_cache_drop(&live_preview->descriptor);
			DescribeWebCore(live_preview,1);
			lv_image_set_src(live_image,&live_preview->descriptor);
			PlaceWebCoreImage();
			if(!was_prefetch || cur_y < old_top || cur_y + session->height > old_bot)
				lv_obj_invalidate(page);
			if(interaction)uart_puts("Browser: WebCore interaction repainted\r\n");
		}
	}
	else if(state==WC_PAINTED && pending_preview)
	{
		if(text_result)free(pending_preview);
		else ShowWebCorePreview(pending_preview,1);
		pending_preview = NULL;
		lv_textarea_set_text(address,pending_route);
		Commit(pending_route,pending_mode,pending_index);
		if(network_page && renderer_progress && session->plain)
			Status("WebCore Plain - scripts and external resources disabled");
		else if(network_page && renderer_article && (session->limited & 2))
			Status("WebCore - slow scripts interrupted");
		else if(network_page && renderer_progress && session->limited)
			Status("WebCore - some resources skipped after timeout");
		else Status("WebCore live session");
		uart_puts("Browser: WebCore painted ");uart_puts(pending_route);uart_puts("\r\n");
	}
	else if(pending_preview)
	{
		free(pending_preview);
		pending_preview = NULL;
		if(snapshot_shown || (preview_shown && reader_panel))BrowserPageClear(page);
		Status("WebCore could not render this page.");
		uart_puts("Browser: WebCore page failed\r\n");
	}

	const char *link = NULL;
	char resolved[HTTP_URL_SIZE];

	if(state == WC_LINK)
	{
		if(!strcmp(session->link,"about:welcome"))link="about:welcome";
		else if(!strcmp(session->link,"about:webkit"))link="about:webkit";
		else if(!strcmp(session->link,"about:webkit/details"))link="about:webkit/details";
		else if(!strcmp(session->link,"about:webkit/stop"))link="about:webkit/stop";
		else
		{
			const char *base=history_count ? history[history_index] : session->url;
			if(!HttpResolveURL(base,session->link,resolved))
				link=resolved;
		}
	}
	if(state != WC_OFFLINE)
	{
		SelectWebCoreTarget();
		__atomic_store_n(&session->state,WC_IDLE,__ATOMIC_RELEASE);
	}
	UpdateHistory();
	if(queued_url[0])
	{
		key_count = 0;
		OpenQueuedPage();
	}
	else if(link)BrowserViewNavigate(link);
	else SendQueuedKey();
}

static char WebCoreFold(char value)
{
	return value >= 'A' && value <= 'Z' ? value + 32 : value;
}

static const char *WebCoreFindCase(const char *text,const char *needle)
{
	if(!*needle)return text;
	for(;*text;text++)
	{
		const char *a=text,*b=needle;
		while(*a && *b && WebCoreFold(*a) == WebCoreFold(*b))
		{
			a++;
			b++;
		}
		if(!*b)return text;
	}
	return NULL;
}

static int WebCoreFindStylesheet(const char *html,char resolved[HTTP_URL_SIZE])
{
	const char *link = WebCoreFindCase(html,"<link");
	while(link)
	{
		const char *end = strchr(link,'>');
		if(!end)return 0;

		const char *href = WebCoreFindCase(link,"href");

		if(href && href < end)
		{
			href = strchr(href,'=');
			if(href && href < end)
			{
				href++;
				while(href < end && (*href == ' ' || *href == '\t' || *href == '\r' || *href == '\n'))href++;
				char quote=(*href == '\"' || *href == '\'' ) ? *href++ : 0;
				const char *finish = href;

				if(quote)
					while(finish < end && *finish != quote)finish++;
				else while(finish < end && *finish != ' ' && *finish != '\t' && *finish != '>' )finish++;

				char reference[HTTP_URL_SIZE];
				size_t length = (size_t)(finish-href);

				if(length && length < sizeof(reference))
				{
					memcpy(reference,href,length);reference[length]=0;
					if(!HttpResolveURL(pending_route && pending_route[0] ? pending_route : session->url,reference,resolved))
						return 1;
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

	char *end = strchr(link,'>');

	if(!end)return;

	const char *html=session->html;
	size_t prefix = (size_t)(link-html);
	size_t suffix = strlen(end + 1);
	const char open[] = "<style>";
	const char close[] = "</style>";
	size_t inserted = sizeof(open) - 1 + css_length + sizeof(close) - 1;
	size_t total = prefix + inserted + suffix;

	if(total >= sizeof(source) || total >= sizeof(session->html))return;

	char *target = session->html + prefix;
	memmove(target + inserted,end + 1,suffix + 1);
	memcpy(target,open,sizeof(open) - 1);
	memcpy(target + sizeof(open) - 1,css,css_length);
	memcpy(target + sizeof(open) - 1 + css_length,close,sizeof(close) - 1);
}

static int WebCoreFindScript(const char *html,char resolved[HTTP_URL_SIZE])
{
	const char *script = WebCoreFindCase(html,"<script");
	while(script)
	{
		const char *end = strchr(script,'>');

		if(!end)return 0;

		const char *src = WebCoreFindCase(script,"src");

		if(src && src < end)
		{
			src = strchr(src,'=');

			if(src && src < end)
			{
				src++;while(src < end && (*src == ' ' || *src == '\t' || *src == '\r' || *src == '\n'))src++;
				char quote=(*src == '"' || *src == '\'' )? *src++ : 0;
				const char *finish = src;

				if(quote)while(finish < end && *finish != quote)finish++;
				else while(finish < end && *finish != ' ' && *finish != '\t' && *finish != '>' )finish++;

				char reference[HTTP_URL_SIZE];
				size_t length = (size_t)(finish-src);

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
		char *opening = strchr(script,'>');

		if(!opening)return;
		if(!WebCoreFindCase(script,"src"))
		{
			script = (char *)WebCoreFindCase(opening+1,"<script");
			continue;
		}
		char *closing=(char *)WebCoreFindCase(opening+1,"</script>");

		if(!closing)
		{
			closing = (char *)session->html + strlen(session->html);}
		else closing += sizeof("</script>")-1;

		const char open[] = "<script>";
		const char close[] = "</script>";
		size_t prefix = (size_t)(script-session->html);
		size_t suffix = strlen(closing);
		size_t inserted = sizeof(open) - 1 + javascript_length + sizeof(close) - 1;
		size_t total = prefix + inserted + suffix;

		if(total >= sizeof(source) || total >= sizeof(session->html))return;

		char *target = session->html + prefix;
		memmove(target + inserted,closing,suffix + 1);
		memcpy(target,open,sizeof(open) - 1);
		memcpy(target + sizeof(open) - 1,javascript,javascript_length);
		memcpy(target + sizeof(open) - 1 + javascript_length,close,sizeof(close) - 1);

		return;
	}
}

static void FetchComplete(lv_timer_t *timer)
{
	(void)timer;
	const HttpResult *result;
	const char *body,*error;

	if(renderer_starting)
	{
		uint32_t seconds = lv_tick_elaps(renderer_start_tick) / 1000;
		if(seconds != renderer_seconds)
		{
			renderer_seconds = seconds;
			RendererProgress();
		}
	}
	if(renderer_starting && (LiveAvailable() || __atomic_load_n(&renderer_exited,__ATOMIC_ACQUIRE)))
	{
		renderer_starting = 0;
		if(webcore_plain && !renderer_progress)
		{
			/* Do not silently run scripts on an older renderer. */
			webcore_plain = 0;
			lv_obj_remove_state(plain_button,LV_STATE_CHECKED);

			if(renderer_url[0])lv_textarea_set_text(address,renderer_url);

			renderer_url[0] = 0;
			Status("Plain needs a newer WebCore. Press Go for full mode.");
			return;
		}
		Status(LiveAvailable() ? (webcore_plain ? "WebCore ready - Plain enabled" : "WebCore ready") :
			"WebCore unavailable. Using the built-in renderer.");
		if(renderer_url[0])
		{
			char url[BROWSER_URL_SIZE];
			strcpy(url,renderer_url);
			renderer_url[0] = 0;
			Navigate(url,renderer_mode,renderer_index);
			return;
		}
	}
	if(webcore_busy)
	{
		PollWebCore();
		return;
	}
	if((alternate_frame || band_buffers[0] || band_buffers[1]) && !live_preview)
	{
		unsigned state = __atomic_load_n(&session->state,__ATOMIC_ACQUIRE);
		if(state == WC_IDLE || state == WC_OFFLINE)
		{
			session->paint_target = NULL;
			if(renderer_band)
			{
				session->paint_target_stride = 0;
				session->paint_target_height = 0;
			}
			free(alternate_frame);
			alternate_frame = NULL;
			FreeBandBuffers();
		}
	}
	if(reader_panel && reader_more && !BrowserFetchBusy() && LiveAvailable() && lv_obj_get_scroll_bottom(page) < lv_obj_get_content_height(page))
	{
		reader_appending = webcore_busy = 1;
		__atomic_store_n(&session->state,WC_MORE_TEXT,__ATOMIC_RELEASE);
		return;
	}
	if(live_image && !BrowserFetchBusy() && LiveAvailable())
	{
		int resize = MeasureWebCore();
		if(resize && renderer_band)SelectWebCoreTarget();
		int y = lv_obj_get_scroll_y(page);
		int limit = session->document_height - session->height;
		if(y > limit)y = limit;
		if(y < 0)y = 0;
		int delta = y - last_scroll_y;
		if(delta != 0)
		{
			scroll_dir = delta > 0 ? 1 : -1;
			last_scroll_y = y;
		}
		int refresh = renderer_refresh && __atomic_load_n(&session->refresh_ready,__ATOMIC_ACQUIRE);
		int out_of_band = (renderer_overscan && displayed_paint_h > 0)
			? (y < displayed_paint_y || y + session->height > displayed_paint_y + displayed_paint_h)
			: (y != session->scroll_y);
		int prefetch_band = 0;
		if(renderer_band && !out_of_band && displayed_paint_h > session->height && y != session->scroll_y)
		{
			int max_margin = (displayed_paint_h - session->height) / 4;
			int margin = (session->height * WEBCORE_OVERSCAN_PREFETCH_PCT) / 100;
			if(margin > max_margin)margin = max_margin;
			int bot = displayed_paint_y + displayed_paint_h;
			if(scroll_dir < 0 && displayed_paint_y > 0 && y < displayed_paint_y + margin)
				prefetch_band = 1;
			else if(scroll_dir > 0 && bot < session->document_height && y + session->height > bot - margin)
				prefetch_band = 1;
		}
		int need_scroll = out_of_band || prefetch_band;
		if(resize || need_scroll || refresh)
		{
			unsigned request = resize ? WC_RESIZE : need_scroll ? WC_SCROLL : WC_REFRESH;
			if(!resize && (need_scroll || (refresh && renderer_band)))
			{
				session->scroll_y = y;
				if(renderer_band)session->scroll_dir = scroll_dir;
			}
			pending_scroll_prefetch = (!resize && prefetch_band && !out_of_band);
			updating_viewport = webcore_busy = 1;
			__atomic_store_n(&session->state,request,__ATOMIC_RELEASE);
			return;
		}
	}
	if(!BrowserFetchPoll(&result,&body,&error))
	{
		if(!BrowserFetchBusy() && BrowserPagePollScripts())LoadNextResource();
		return;
	}
	if(loading_resource)
	{
		int kind = loading_resource;
		loading_resource = 0;
		if(webcore_script_pending && kind == -1)
		{
			webcore_script_pending=0;

			if(!result->error)WebCoreInlineScript(body,result->length);

			char stylesheet[HTTP_URL_SIZE];

			if(WebCoreFindStylesheet(session->html,stylesheet)&&BrowserFetchStyleStart(stylesheet))
			{
				loading_resource=PAGE_RESOURCE_CSS;
				webcore_css_pending = 1;
				Status("Loading WebCore stylesheet...");
				return;
			}
			webcore_busy = 1;
			Status("Rendering with WebCore...");
			RequestWebCore(WC_LOAD);
			return;
		}
		if(webcore_css_pending && kind == PAGE_RESOURCE_CSS)
		{
			webcore_css_pending = 0;

			if(!result->error)WebCoreInlineStylesheet(body,result->length);

			webcore_busy = 1;
			Status("Rendering with WebCore...");
			RequestWebCore(WC_LOAD);
			return;
		}
		BrowserBitmap *bitmap = BrowserFetchTakeImage();

		if(queued_url[0])
		{
			if(kind == PAGE_RESOURCE_DATA)BrowserPageResourceDone(kind,result,body,bitmap);
			else BrowserImageFree(bitmap);
			OpenQueuedPage();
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
		if(pending_preview)
		{
			free(pending_preview);
			pending_preview=NULL;
		}
		pending_preview=malloc(sizeof(*pending_preview));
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
			webcore_busy=1;
			Status("Rendering with WebCore...");
			RequestWebCore(WC_LOAD);
			return;
		}
	}
	document_ms = NavigationTime()-navigation_start;
	timing_navigation = 1;
	layout_recorded = 0;
	if(!LoadBuiltinPage(body,result->length,result->url))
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
	if((renderer_progress || renderer_starting) && !BrowserFetchBusy() && (webcore_navigation || live_image || reader_panel ||
	   (history_count && !strcmp(history[history_index],"about:welcome"))))
	{
		if(webcore_busy && !webcore_navigation)
		{
			Status("Wait for the current interaction to finish.");
			return;
		}
		if(article_clicked)return;
		webcore_plain = !webcore_plain;
		if(webcore_plain)lv_obj_add_state(plain_button,LV_STATE_CHECKED);
		else lv_obj_remove_state(plain_button,LV_STATE_CHECKED);
		if(webcore_navigation)
		{
			/* The renderer owns session.url until it publishes a result. */
			__atomic_store_n(&session->skip_resources,1,__ATOMIC_RELEASE);
			strcpy(queued_url,navigation_url);
			queued_mode = pending_mode;
			queued_index = pending_index;
			Status("Reload queued. Waiting for the current operation.");
		}
		else if((live_image || reader_panel) && history_count && (!strncasecmp(history[history_index],"http://",7) ||
			!strncasecmp(history[history_index],"https://",8)))
			Reload(NULL);
		else Status(webcore_plain ? "Plain enabled for the next web address." : "Full web pages enabled.");
		return;
	}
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

int BrowserViewAutoStart(void)
{
#ifdef SPICEOS_WEBKIT_BROWSER
	return 1;
#else
	return 0;
#endif
}

/* Probe only when SpiceNet is first opened. The ordinary desktop can
 * boot without WebCore and keeps its built-in browser on small disks. */
int BrowserViewWebKitEnabled(void)
{
	static int installed = -1;
	if(BrowserViewAutoStart())return 1;
	if(installed < 0)
	{
		DOSLibrary_t *dos = OpenLibrary(DOS_LIBRARY_NAME,DOS_LIBRARY_VERSION);

		if(!dos)return 0;

		DOSFile_t *file = dos->OpenFile(PROGRAM_WEBCORE_PATH,DOS_MODE_READ);
		installed = file != NULL;

		if(file)dos->CloseFile(file);

		CloseLibrary(&dos->library);
	}
	return installed;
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

	back_button = Button(toolbar,ICON_BACK,28,Back);
	forward_button = Button(toolbar,ICON_FORWARD,28,Forward);
	reload_button = Button(toolbar,ICON_RELOAD,50,Reload);
	plain_button = lv_button_create(toolbar);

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

	address = lv_textarea_create(toolbar);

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

	go_button = Button(toolbar,ICON_GO,32,Go);
	page = lv_obj_create(parent);

	lv_obj_set_width(page,lv_pct(100));
	lv_obj_set_flex_grow(page,1);
	lv_obj_set_flex_flow(page,LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(page,8,0);
	lv_obj_set_style_pad_row(page,7,0);
	lv_obj_set_style_bg_color(page,lv_color_white(),0);
	lv_obj_set_style_radius(page,0,0);
	lv_obj_set_scroll_dir(page,LV_DIR_VER);
	lv_obj_add_event_cb(page,PositionPaintedBand,LV_EVENT_SCROLL,NULL);
	lv_obj_set_scrollbar_mode(page,LV_SCROLLBAR_MODE_AUTO);
	lv_obj_set_style_width(page,6,LV_PART_SCROLLBAR);
	lv_obj_set_style_pad_right(page,1,LV_PART_SCROLLBAR);
	lv_obj_set_style_bg_color(page,lv_color_hex(0x677d92),LV_PART_SCROLLBAR);
	lv_obj_set_style_bg_opa(page,LV_OPA_COVER,LV_PART_SCROLLBAR);
	status=lv_label_create(parent);
	lv_obj_set_width(status,lv_pct(100));
	lv_label_set_long_mode(status,LV_LABEL_LONG_WRAP);
	lv_timer_create(FetchComplete,20,NULL);
	BrowserViewNavigate("about:welcome");

	if(!BrowserViewWebKitEnabled())return;

	/* Keep startup feedback above the page, clear of the Workbench dock. */
	lv_obj_move_to_index(status,1);
	if(!LiveAvailable() && !session)
	{
		renderer_start_tick = lv_tick_get();
		renderer_starting = AddTask(&renderer_task,RendererWorker,renderer_stack,sizeof(renderer_stack),1);
		if(renderer_starting)RendererProgress();
		else Status("WebCore unavailable. Using the built-in renderer.");
	}
}
