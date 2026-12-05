#include "apps/common/application.h"
#include "libc/newlib/exec_startup.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <string.h>

enum { WIDTH = 320, HEIGHT = 200 };
static const ApplicationHost *host;
static lv_obj_t *window, *viewport, *canvas, *status;
static Task_t worker = {.tc_Name = "Lure"};
static _Alignas(4096) uint8_t stack[131072];
static _Alignas(16) uint32_t display_pixels[WIDTH * HEIGHT], frame[WIDTH * HEIGHT];
static unsigned frame_pending, stopped, finished, joined;
static bool presented, started, fullscreen;
static uint32_t key_queue[32], key_read, key_write;
static int32_t pointer_x, pointer_y, pointer_down;
static unsigned pointer_inside;
static int outcome;

extern int scummvm_port_main(int argc,char **argv);
extern void lure_audio_stop(void);

uint32_t *lure_frame_begin(void)
{
	return __atomic_load_n(&frame_pending,__ATOMIC_ACQUIRE) ? NULL : frame;
}

void lure_frame_ready(void)
{
	__atomic_store_n(&frame_pending,1,__ATOMIC_RELEASE);
}

int lure_should_stop(void)
{
	return __atomic_load_n(&stopped,__ATOMIC_ACQUIRE);
}

uint32_t lure_next_key(void)
{
	uint32_t read = __atomic_load_n(&key_read,__ATOMIC_RELAXED);
	if (read == __atomic_load_n(&key_write,__ATOMIC_ACQUIRE)) return 0;
	uint32_t key = key_queue[read % 32];
	__atomic_store_n(&key_read,read + 1,__ATOMIC_RELEASE);
	return key;
}

int lure_pointer(int32_t *x,int32_t *y,int32_t *down)
{
	*x = __atomic_load_n(&pointer_x,__ATOMIC_RELAXED);
	*y = __atomic_load_n(&pointer_y,__ATOMIC_RELAXED);
	*down = __atomic_load_n(&pointer_down,__ATOMIC_ACQUIRE);
	return __atomic_load_n(&pointer_inside,__ATOMIC_ACQUIRE);
}

static void SetFullscreen(bool enabled)
{
	fullscreen = enabled;
	host->video_view(viewport,canvas,enabled);
}

static void ToggleFullscreen(lv_event_t *event)
{
	(void)event;
	SetFullscreen(!fullscreen);
}

static bool Key(uint32_t key,bool repeat)
{
	if (fullscreen && key == LV_KEY_ESC)
	{
		if (!repeat) SetFullscreen(false);
		return true;
	}
	if (lure_should_stop() || __atomic_load_n(&finished,__ATOMIC_ACQUIRE)) return false;
	uint32_t write = __atomic_load_n(&key_write,__ATOMIC_RELAXED);
	if (write - __atomic_load_n(&key_read,__ATOMIC_ACQUIRE) < 32)
	{
		key_queue[write % 32] = key;
		__atomic_store_n(&key_write,write + 1,__ATOMIC_RELEASE);
	}
	return true;
}

static void Worker(void)
{
	char *argv[] = {"LureGame","--auto-detect","--path=/Lure","--extrapath=/Lure",
	                "--music-driver=adlib",NULL};
	outcome = SpiceOSNewlibRunMain(5,argv,scummvm_port_main);
	lure_audio_stop();
	__atomic_store_n(&finished,1,__ATOMIC_RELEASE);
}

static void Stop(void)
{
	if (fullscreen) SetFullscreen(false);
	__atomic_store_n(&stopped,1,__ATOMIC_RELEASE);
}

static void Poll(lv_timer_t *timer)
{
	(void)timer;
	if (__atomic_load_n(&frame_pending,__ATOMIC_ACQUIRE))
	{
		memcpy(display_pixels,frame,sizeof(frame));
		__atomic_store_n(&frame_pending,0,__ATOMIC_RELEASE);
		host->video_present(canvas,display_pixels,WIDTH,HEIGHT);
		if (!presented)
		{
			presented = true;
			host->log("LureGame: first frame\r\n");
			host->ui.lv_label_set_text(status,"Esc exits fullscreen");
		}
	}
	int32_t x,y;
	int down;
	bool inside = host->canvas_pointer(started && !joined ? canvas : NULL,&x,&y,&down);
	if (inside)
	{
		__atomic_store_n(&pointer_x,x,__ATOMIC_RELAXED);
		__atomic_store_n(&pointer_y,y,__ATOMIC_RELAXED);
	}
	else down = 0;
	__atomic_store_n(&pointer_down,down,__ATOMIC_RELEASE);
	__atomic_store_n(&pointer_inside,inside,__ATOMIC_RELEASE);
	if (!joined && __atomic_load_n(&finished,__ATOMIC_ACQUIRE))
	{
		JoinTask(&worker);
		joined = 1;
		if (fullscreen) SetFullscreen(false);
		host->ui.lv_label_set_text(status,outcome ? "Lure exited with an error." : "Lure closed. Reboot to start a new session.");
	}
}

static void Show(void)
{
	host->show_window(window);
	if (!joined || started) return;
	joined = 0;
	presented = false;
	__atomic_store_n(&finished,0,__ATOMIC_RELAXED);
	__atomic_store_n(&stopped,0,__ATOMIC_RELEASE);
	key_read = key_write = 0;
	host->ui.lv_label_set_text(status,"Loading Lure of the Temptress");
	if (PrepareTaskJoin(&worker))
	{
		if (AddTask(&worker,Worker,stack,sizeof(stack),2))
		{
			started = true;
			return;
		}
		CancelTaskJoin(&worker);
	}
	joined = 1;
	host->ui.lv_label_set_text(status,"Could not start ScummVM.");
}

static void Open(const char *file)
{
	(void)file;
	Show();
}

const Application *app_main(const ApplicationHost *api)
{
	static const Application app = {APPLICATION_ABI,Show,Open,Stop};
	if (!api || api->size < sizeof(*api) || !api->canvas_pointer) return NULL;
	host = api;
	window = host->window("Lure of the Temptress",540,360,Stop);
	if (!window) return NULL;
	viewport = host->ui.lv_obj_create(window);
	host->ui.lv_obj_set_width(viewport,host->ui.lv_pct(100));
	host->ui.lv_obj_set_height(viewport,host->ui.lv_pct(88));
	host->ui.lv_obj_set_style_pad_all(viewport,0,0);
	host->ui.lv_obj_set_style_border_width(viewport,0,0);
	host->ui.lv_obj_remove_flag(viewport,LV_OBJ_FLAG_SCROLLABLE);
	canvas = host->ui.lv_canvas_create(viewport);
	host->ui.lv_canvas_set_buffer(canvas,display_pixels,WIDTH,HEIGHT,LV_COLOR_FORMAT_XRGB8888);
	host->ui.lv_obj_add_flag(canvas,LV_OBJ_FLAG_CLICKABLE);
	status = host->ui.lv_label_create(window);
	host->ui.lv_obj_align(status,LV_ALIGN_BOTTOM_LEFT,8,-8);
	lv_obj_t *button = host->ui.lv_button_create(window);
	host->ui.lv_obj_set_size(button,110,24);
	host->ui.lv_obj_align(button,LV_ALIGN_BOTTOM_RIGHT,-8,-3);
	lv_obj_t *label = host->ui.lv_label_create(button);
	host->ui.lv_label_set_text(label,"Fullscreen");
	host->ui.lv_obj_align(label,LV_ALIGN_CENTER,0,0);
	host->ui.lv_obj_add_event_cb(button,ToggleFullscreen,LV_EVENT_CLICKED,NULL);
	host->media_keys(window,Key);
	host->video_view(viewport,canvas,false);
	host->ui.lv_timer_create(Poll,16,NULL);
	joined = 1;
	return &app;
}
