#include "wb_wasm_host.h"
#include "workbench_wasm.h"
#include "wasm_export.h"
#include "lvgl.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include "devices/platform.audio/audio.h"
#include <string.h>

extern void uart_puts(const char *);

enum {
	MAX_WASM_APPS     = 4,
	MAX_MODULE_BYTES  = 2 * 1024 * 1024,
	MAX_CANVAS_WIDTH  = 640, MAX_CANVAS_HEIGHT = 480,
	WASM_STACK_SIZE   = 64 * 1024,
	MAX_WASM_PAGES    = 256,
	INIT_INSTRUCTIONS = 3000000,
	TICK_INSTRUCTIONS = 750000,
	AUDIO_SAMPLES     = 8192,
	WASI_FILES        = 8,
	KEY_QUEUE_SIZE    = 16,
};

typedef struct {
	wasm_module_t module;
	wasm_module_inst_t instance;
	wasm_exec_env_t exec;
	uint8_t *binary;
	lv_obj_t *window, *canvas;
	lv_timer_t *timer;
	uint32_t *pixels;
	uint32_t bytes, callback, keys[4];
	uint32_t key_queue[KEY_QUEUE_SIZE];
	unsigned key_read, key_write;
	int32_t wheel;
	DOSLibrary_t *dos;
	DOSFile_t *files[WASI_FILES];
	uint64_t rights[WASI_FILES];
	char arguments[512];
	unsigned argc, arg_bytes, wasi_io_left;
	int32_t drag_x, drag_y;
	uint32_t exit_status;
	bool preopened, exited;
} WasmAppContext;

static WasmAppContext apps[MAX_WASM_APPS];
static uint32_t pointer_buttons;
static int32_t pointer_x, pointer_y;
static bool initialized;
static WasmAppContext *audio_owner;
static unsigned audio_channels;
static Task_t audio_task = {.tc_Name = "WasmAudio"};
static _Alignas(4096) uint8_t audio_stack[32768];
static volatile uint32_t audio_signal;
static uint32_t audio_write_pos, audio_read_pos;
static int16_t audio_ring[AUDIO_SAMPLES];
static bool audio_started;
static unsigned audio_status;
enum { AUDIO_CLOSED, AUDIO_OPENING, AUDIO_RUNNING, AUDIO_CLOSING, AUDIO_FAILED };

static void AudioWorker(void)
{
	IORequest_t request = {0};
	int16_t chunk[1024];
	bool opened = false;
	for (;;)
	{
		uint32_t signal = __atomic_load_n(&audio_signal,__ATOMIC_ACQUIRE);
		unsigned status = __atomic_load_n(&audio_status,__ATOMIC_ACQUIRE);
		if (status == AUDIO_OPENING)
		{
			opened = OpenDevice(AUDIO_DEVICE_NAME,0,&request,0) == 0;
			unsigned opening = AUDIO_OPENING;
			__atomic_compare_exchange_n(&audio_status,&opening,
				opened ? AUDIO_RUNNING : AUDIO_FAILED,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
			continue;
		}
		if (status == AUDIO_CLOSING)
		{
			if (opened)
			{
				CloseDevice(&request);
				opened = false;
			}
			__atomic_store_n(&audio_status,AUDIO_CLOSED,__ATOMIC_RELEASE);
			continue;
		}
		if (status == AUDIO_RUNNING)
		{
			uint32_t read = __atomic_load_n(&audio_read_pos,__ATOMIC_RELAXED);
			uint32_t write = __atomic_load_n(&audio_write_pos,__ATOMIC_ACQUIRE);
			unsigned count = LV_MIN(write - read,sizeof(chunk)/sizeof(chunk[0]));
			if (count)
			{
				for (unsigned i = 0; i < count; ++i)
					chunk[i] = audio_ring[(read + i) % AUDIO_SAMPLES];
				__atomic_store_n(&audio_read_pos,read + count,__ATOMIC_RELEASE);
				request.command = AUDIO_CMD_WRITE;
				request.data = chunk;
				request.length = count * sizeof(chunk[0]);
				int error = DoIO(&request);
				if (!error)
				{
					request.command = AUDIO_CMD_START;
					error = DoIO(&request);
				}
				if (error)
				{
					unsigned running = AUDIO_RUNNING;
					__atomic_compare_exchange_n(&audio_status,&running,AUDIO_FAILED,
												 false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
				}
				continue;
			}
		}
		WaitWord(&audio_signal,signal);
	}
}

static void WakeAudio(void)
{
	__atomic_add_fetch(&audio_signal,1,__ATOMIC_RELEASE);
	WakeWord(&audio_signal,1);
}

static void Destroy(WasmAppContext *app)
{
	if (app->timer) lv_timer_delete(app->timer);
	if (app->window) lv_obj_delete(app->window);
	if (audio_owner == app)
	{
		audio_owner = NULL;
		__atomic_store_n(&audio_status,AUDIO_CLOSING,__ATOMIC_RELEASE);
		WakeAudio();
	}
	if (app->exec) wasm_runtime_destroy_exec_env(app->exec);
	if (app->instance) wasm_runtime_deinstantiate(app->instance);
	if (app->module) wasm_runtime_unload(app->module);
	for (unsigned i = 0; i < WASI_FILES; ++i)
		if (app->files[i]) app->dos->CloseFile(app->files[i]);
	lv_free(app->pixels);
	lv_free(app->binary);
	*app = (WasmAppContext){0};
}

static void Dismiss(lv_event_t *event)
{
	lv_obj_delete(lv_event_get_user_data(event));
}

static lv_obj_t *Window(const char *title, int32_t width, int32_t height)
{
	lv_obj_t *window = lv_win_create(lv_screen_active());
	if (!window) return NULL;
	lv_obj_set_size(window,width,height);
	lv_obj_set_style_bg_color(window,lv_color_hex(0x132435),0);
	lv_obj_set_style_bg_opa(window,LV_OPA_COVER,0);
	lv_obj_set_style_border_width(window,1,0);
	lv_obj_set_style_border_color(window,lv_color_hex(0x417185),0);
	lv_obj_set_style_text_color(window,lv_color_hex(0xe4f4ff),0);
	lv_obj_t *header = lv_win_get_header(window);
	lv_obj_set_height(header,34);
	lv_obj_set_style_bg_color(header,lv_color_hex(0x214959),0);
	lv_obj_set_style_bg_opa(header,LV_OPA_COVER,0);
	lv_obj_set_style_pad_hor(header,8,0);
	lv_win_add_title(window,title);
	return window;
}

static void StyleClose(lv_obj_t *button)
{
	lv_obj_set_style_bg_color(button,lv_color_hex(0x376578),0);
	lv_obj_set_style_bg_opa(button,LV_OPA_COVER,0);
	lv_obj_set_style_radius(button,4,0);
}

static void Report(const char *message)
{
	uart_puts("WASM: ");
	uart_puts(message);
	uart_puts("\r\n");
	lv_obj_t *dialog = Window("WebAssembly",LV_MIN(380,lv_display_get_horizontal_resolution(NULL)),132);
	if (!dialog) return;
	lv_obj_center(dialog);
	lv_obj_t *close = lv_win_add_button(dialog,LV_SYMBOL_CLOSE,40);
	StyleClose(close);
	lv_obj_add_event_cb(close,Dismiss,LV_EVENT_CLICKED,dialog);
	lv_obj_t *label = lv_label_create(lv_win_get_content(dialog));
	lv_obj_set_width(label,lv_pct(100));
	lv_label_set_text(label,message);
}

static void Trap(WasmAppContext *app)
{
	if (app->exited && !app->exit_status) { Destroy(app); return; }
	char message[160];
	const char *error = wasm_runtime_get_exception(app->instance);
	if (app->exited) lv_snprintf(message,sizeof(message),"Application exited with status %u",app->exit_status);
	else lv_snprintf(message,sizeof(message),"%s",error ? error : "Application trapped");
	Destroy(app);
	Report(message);
}

static void Tick(lv_timer_t *timer)
{
	WasmAppContext *app = lv_timer_get_user_data(timer);
	app->wasi_io_left = 2048;
	wasm_runtime_set_instruction_count_limit(app->exec,TICK_INSTRUCTIONS);
	if (!wasm_runtime_call_indirect(app->exec,app->callback,0,NULL)) Trap(app);
}

static void Close(lv_event_t *event)
{
	Destroy(lv_event_get_user_data(event));
	uart_puts("WASM: window closed\r\n");
}

static void LostFocus(lv_event_t *event)
{
	WasmAppContext *app = lv_event_get_user_data(event);
	memset(app->keys,0,sizeof(app->keys));
	app->key_read = app->key_write;
	app->wheel = 0;
}

static void FocusCanvas(lv_event_t *event)
{
	WasmAppContext *app = lv_event_get_user_data(event);
	lv_obj_move_foreground(app->window);
	lv_group_focus_obj(app->canvas);
}

static void DragWindow(lv_event_t *event)
{
	WasmAppContext *app = lv_event_get_user_data(event);
	if (lv_event_get_code(event) == LV_EVENT_PRESSED)
	{
		lv_obj_update_layout(app->window);
		app->drag_x = pointer_x - lv_obj_get_x(app->window);
		app->drag_y = pointer_y - lv_obj_get_y(app->window);
		lv_obj_move_foreground(app->window);
		lv_group_focus_obj(app->canvas);
	}
	else
	{
		int32_t right = lv_display_get_horizontal_resolution(NULL) - lv_obj_get_width(app->window);
		int32_t bottom = lv_display_get_vertical_resolution(NULL) - lv_obj_get_height(app->window);
		lv_obj_align(app->window,LV_ALIGN_TOP_LEFT,
					 LV_CLAMP(0,pointer_x - app->drag_x,right),
					 LV_CLAMP(0,pointer_y - app->drag_y,bottom));
	}
}

static void *GuestBytes(wasm_exec_env_t exec, uint32_t offset, uint32_t bytes)
{
	wasm_module_inst_t instance = wasm_runtime_get_module_inst(exec);
	if (!wasm_runtime_validate_app_addr(instance,offset,bytes)) return NULL;
	return wasm_runtime_addr_app_to_native(instance,offset);
}

static void CreateCanvas(wasm_exec_env_t exec, uint64_t *args)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t title = args[0], width = args[1], height = args[2], callback = args[3];
	args[0] = UINT32_MAX;
	if (!app || app->window || !width || !height ||
		width > MAX_CANVAS_WIDTH || height > MAX_CANVAS_HEIGHT) return;
	char name[48];
	for (unsigned i = 0; i < sizeof(name) - 1; ++i)
	{
		if (title > UINT32_MAX - i) return;
		const char *byte = GuestBytes(exec,title + i,1);
		if (!byte) return;
		name[i] = *byte;
		if (!name[i]) break;
	}
	name[sizeof(name) - 1] = 0;
	app->bytes = width * height * sizeof(uint32_t);
	app->pixels = lv_malloc_zeroed(app->bytes);
	if (!app->pixels) return;
	app->callback = callback;
	app->window = Window(name,
		LV_MIN(width + 12,lv_display_get_horizontal_resolution(NULL)),
		LV_MIN(height + 58,lv_display_get_vertical_resolution(NULL)));
	if (!app->window)
	{
		lv_free(app->pixels);
		app->pixels = NULL;
		return;
	}
	int32_t cascade = (app - apps) * 22;
	lv_obj_align(app->window,LV_ALIGN_CENTER,cascade,cascade);
	lv_obj_t *close = lv_win_add_button(app->window,LV_SYMBOL_CLOSE,40);
	StyleClose(close);
	lv_obj_add_event_cb(close,Close,LV_EVENT_CLICKED,app);
	lv_obj_t *header = lv_win_get_header(app->window);
	lv_obj_add_flag(header,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
	lv_obj_add_event_cb(header,DragWindow,LV_EVENT_PRESSED,app);
	lv_obj_add_event_cb(header,DragWindow,LV_EVENT_PRESSING,app);
	app->canvas = lv_canvas_create(lv_win_get_content(app->window));
	lv_canvas_set_buffer(app->canvas,app->pixels,width,height,LV_COLOR_FORMAT_ARGB8888);
	lv_obj_add_flag(app->canvas,LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_CLICK_FOCUSABLE);
	lv_obj_center(app->canvas);
	lv_group_add_obj(lv_group_get_default(),app->canvas);
	lv_group_focus_obj(app->canvas);
	lv_obj_add_event_cb(app->canvas,FocusCanvas,LV_EVENT_PRESSED,app);
	lv_obj_add_event_cb(app->canvas,LostFocus,LV_EVENT_DEFOCUSED,app);
	args[0] = (uint32_t)(app - apps) + 1;
}

static void Blit(wasm_exec_env_t exec, uint64_t *args)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t length = args[1];
	if (!app || !app->canvas || length != app->bytes) return;
	const void *pixels = GuestBytes(exec,args[0],length);
	if (!pixels) return;
	memcpy(app->pixels,pixels,length);
	lv_obj_invalidate(app->canvas);
}

static WasmAppContext *Focused(void)
{
	lv_obj_t *focus = lv_group_get_focused(lv_group_get_default());
	for (unsigned i = 0; focus && i < MAX_WASM_APPS; ++i)
		if (apps[i].canvas == focus) return &apps[i];
	return NULL;
}

static void GetKeys(wasm_exec_env_t exec, uint64_t *args)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	args[0] = app ? app->keys[0] | app->keys[1] | app->keys[2] | app->keys[3] : 0;
}

static void NextKey(wasm_exec_env_t exec, uint64_t *args)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	args[0] = app && app->key_read != app->key_write ?
		app->key_queue[app->key_read++ % KEY_QUEUE_SIZE] : 0;
}

static void GetWheel(wasm_exec_env_t exec, uint64_t *args)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	args[0] = app ? (uint32_t)app->wheel : 0;
	if (app) app->wheel = 0;
}

static bool OverCanvas(WasmAppContext *app, int32_t x, int32_t y)
{
	lv_area_t area;
	lv_obj_get_coords(app->canvas,&area);
	return x >= area.x1 && x <= area.x2 && y >= area.y1 && y <= area.y2;
}

static void GetMouse(wasm_exec_env_t exec, uint64_t *args)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	void *x = GuestBytes(exec,args[0],4);
	void *y = GuestBytes(exec,args[1],4);
	void *buttons = GuestBytes(exec,args[2],4);
	args[0] = UINT32_MAX;
	if (!app || !app->canvas || !x || !y || !buttons) return;
	lv_area_t area;
	lv_obj_get_coords(app->canvas,&area);
	int32_t relative_x = pointer_x - area.x1, relative_y = pointer_y - area.y1;
	uint32_t flags = Focused() == app && OverCanvas(app,pointer_x,pointer_y) ? pointer_buttons : 0;
	memcpy(x,&relative_x,4);
	memcpy(y,&relative_y,4);
	memcpy(buttons,&flags,4);
	args[0] = 0;
}

bool WB_WasmKey(unsigned device, uint16_t code, int value)
{
	WasmAppContext *app = Focused();
	if (!app || device >= 4) return false;
	unsigned bit;
	switch (code)
	{
		case 103: bit = WB_KEY_UP; break;
		case 108: bit = WB_KEY_DOWN; break;
		case 105: bit = WB_KEY_LEFT; break;
		case 106: bit = WB_KEY_RIGHT; break;
		case 28: bit = WB_KEY_ENTER; break;
		case 57: bit = WB_KEY_SPACE; break;
		case 1: bit = WB_KEY_ESCAPE; break;
		case 44: bit = WB_KEY_Z; break;
		case 45: bit = WB_KEY_X; break;
		case 30: bit = WB_KEY_A; break;
		case 48: bit = WB_KEY_B; break;
		default: return false;
	}
	if (value) app->keys[device] |= bit;
	else app->keys[device] &= ~bit;
	if (value == 1)
	{
		if (app->key_write - app->key_read == KEY_QUEUE_SIZE) ++app->key_read;
		app->key_queue[app->key_write++ % KEY_QUEUE_SIZE] = bit;
	}
	return true;
}

bool WB_WasmPointer(int32_t x, int32_t y, uint16_t button, bool down)
{
	pointer_x = x;
	pointer_y = y;
	if (button < 272 || button > 274) return false;
	uint32_t mask = 1u << (button - 272);
	if (down) pointer_buttons |= mask;
	else pointer_buttons &= ~mask;
	WasmAppContext *app = Focused();
	return app && OverCanvas(app,x,y);
}

bool WB_WasmScroll(int32_t x, int32_t y, int32_t steps)
{
	WasmAppContext *app = Focused();
	if (!app || !OverCanvas(app,x,y)) return false;
	app->wheel = LV_CLAMP(-127,app->wheel + LV_CLAMP(-127,steps,127),127);
	return true;
}

void WB_WasmResetInput(void)
{
	pointer_buttons = 0;
	for (unsigned i = 0; i < MAX_WASM_APPS; ++i)
	{
		memset(apps[i].keys,0,sizeof(apps[i].keys));
		apps[i].key_read = apps[i].key_write;
		apps[i].wheel = 0;
	}
}

static void AudioInit(wasm_exec_env_t exec, uint64_t *args)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t rate = args[0], channels = args[1];
	args[0] = UINT32_MAX;
	if (!app || rate != 44100 || (channels != 1 && channels != 2)) return;
	unsigned status = __atomic_load_n(&audio_status,__ATOMIC_ACQUIRE);
	if (audio_owner == app && status != AUDIO_FAILED)
	{
		args[0] = 0;
		return;
	}
	if (audio_owner || status != AUDIO_CLOSED) return;
	if (!audio_started)
	{
		audio_started = AddTask(&audio_task,AudioWorker,audio_stack,sizeof(audio_stack),-2) != 0;
		if (!audio_started) return;
	}
	audio_owner = app;
	audio_channels = channels;
	__atomic_store_n(&audio_read_pos,0,__ATOMIC_RELAXED);
	__atomic_store_n(&audio_write_pos,0,__ATOMIC_RELAXED);
	__atomic_store_n(&audio_status,AUDIO_OPENING,__ATOMIC_RELEASE);
	WakeAudio();
	args[0] = 0;
}

static void AudioWrite(wasm_exec_env_t exec, uint64_t *args)
{
	WasmAppContext *app = wasm_runtime_get_user_data(exec);
	uint32_t offset = args[0], bytes = args[1];
	args[0] = UINT32_MAX;
	if (!app || app != audio_owner || bytes % (2 * audio_channels) ||
		__atomic_load_n(&audio_status,__ATOMIC_ACQUIRE) == AUDIO_FAILED) return;
	if (!bytes) { args[0] = 0; return; }
	const uint8_t *pcm = GuestBytes(exec,offset,bytes);
	if (!pcm) return;
	uint32_t read = __atomic_load_n(&audio_read_pos,__ATOMIC_ACQUIRE);
	uint32_t write = __atomic_load_n(&audio_write_pos,__ATOMIC_RELAXED);
	unsigned frames = LV_MIN(bytes / (2 * audio_channels), (AUDIO_SAMPLES - (write - read)) / 2);
	for (unsigned i = 0; i < frames; ++i)
	{
		int16_t left, right;
		memcpy(&left,pcm,2);
		pcm += 2;
		right = left;
		if (audio_channels == 2)
		{
			memcpy(&right,pcm,2);
			pcm += 2;
		}
		audio_ring[(write + i * 2) % AUDIO_SAMPLES] = left;
		audio_ring[(write + i * 2 + 1) % AUDIO_SAMPLES] = right;
	}
	__atomic_store_n(&audio_write_pos,write + frames * 2,__ATOMIC_RELEASE);
	if (frames) WakeAudio();
	args[0] = frames * 2 * audio_channels;
}

static NativeSymbol imports[] = {
	{"wb_create_canvas_window", CreateCanvas, "(iiii)i", NULL},
	{"wb_blit", Blit, "(ii)", NULL},
	{"wb_get_keys", GetKeys, "()i", NULL},
	{"wb_next_key", NextKey, "()i", NULL},
	{"wb_get_mouse", GetMouse, "(iii)i", NULL},
	{"wb_get_wheel", GetWheel, "()i", NULL},
	{"wb_audio_init", AudioInit, "(ii)i", NULL},
	{"wb_audio_write", AudioWrite, "(ii)i", NULL},
};

#include "wb_wasi.inc"

bool wb_launch_wasm(DOSLibrary_t *dos, const char *path, int argc,
					const char *const *argv)
{
	if (!initialized)
	{
		if (!wasm_runtime_init()) { Report("Could not initialize WAMR"); return false; }
		if (!wasm_runtime_register_natives_raw("workbench",imports,
											   sizeof(imports)/sizeof(imports[0])) ||
			!wasm_runtime_register_natives_raw("wasi_snapshot_preview1",wasi_imports,
											   sizeof(wasi_imports)/sizeof(wasi_imports[0])))
		{
			wasm_runtime_destroy();
			Report("Could not register Workbench imports");
			return false;
		}
		initialized = true;
	}
	WasmAppContext *app = NULL;
	for (unsigned i = 0; i < MAX_WASM_APPS; ++i)
		if (!apps[i].binary) { app = &apps[i]; break; }
	if (!app) { Report("Close a WebAssembly app before opening another"); return false; }
	char error[160] = "Could not open the WebAssembly file";
	app->dos = dos;
	for (int i = 0; i < argc; ++i)
	{
		size_t size = strlen(argv[i]) + 1;
		if (size > sizeof(app->arguments) - app->arg_bytes)
		{
			lv_strlcpy(error,"WebAssembly arguments exceed the launch limit",sizeof(error));
			goto fail;
		}
		memcpy(app->arguments + app->arg_bytes,argv[i],size);
		app->arg_bytes += size;
		++app->argc;
	}
	DOSFile_t *file = dos->OpenFile(path,DOS_MODE_READ);
	if (!file) goto fail;
	int64_t length = dos->SeekFile(file,0,2);
	if (length >= 8 && length <= MAX_MODULE_BYTES && dos->SeekFile(file,0,0) == 0)
		app->binary = lv_malloc(length);
	int64_t used = 0;
	while (app->binary && used < length)
	{
		int64_t count = dos->ReadFile(file,app->binary + used,length - used);
		if (count <= 0) break;
		used += count;
	}
	dos->CloseFile(file);
	if (!app->binary || used != length || memcmp(app->binary,"\0asm",4))
	{
		lv_strlcpy(error,"Invalid, unreadable, or oversized WebAssembly file",sizeof(error));
		goto fail;
	}
	app->module = wasm_runtime_load(app->binary,length,error,sizeof(error));
	if (!app->module) goto fail;
	const InstantiationArgs limits = {WASM_STACK_SIZE,0,MAX_WASM_PAGES};
	app->instance = wasm_runtime_instantiate_ex(app->module,&limits,error,sizeof(error));
	if (!app->instance) goto fail;
	app->exec = wasm_runtime_create_exec_env(app->instance,WASM_STACK_SIZE);
	if (!app->exec)
	{
		lv_strlcpy(error,"Could not allocate the interpreter stack",sizeof(error));
		goto fail;
	}
	wasm_runtime_set_user_data(app->exec,app);
	DOSDirectory_t *directory = dos->OpenDir(preopen);
	if (directory)
	{
		app->preopened = true;
		dos->CloseDir(directory);
	}
	wasm_function_inst_t start = wasm_runtime_lookup_function(app->instance,"_start");
	if (!start) start = wasm_runtime_lookup_function(app->instance,"main");
	if (!start)
	{
		lv_strlcpy(error,"Application exports neither _start nor main",sizeof(error));
		goto fail;
	}
	if (wasm_func_get_param_count(start,app->instance) ||
		wasm_func_get_result_count(start,app->instance) > 1)
	{
		lv_strlcpy(error,"Entry point requires zero parameters and at most one result",sizeof(error));
		goto fail;
	}
	wasm_runtime_set_instruction_count_limit(app->exec,INIT_INSTRUCTIONS);
	app->wasi_io_left = 16384;
	uint32_t result[4] = {0};
	if (!wasm_runtime_call_wasm(app->exec,start,0,result))
	{
		bool success = app->exited && !app->exit_status;
		Trap(app);
		return success;
	}
	if (app->canvas && app->callback)
	{
		app->timer = lv_timer_create(Tick,16,app);
		if (!app->timer)
		{
			lv_strlcpy(error,"Could not schedule the application window",sizeof(error));
			goto fail;
		}
	}
	else Destroy(app);
	uart_puts("WASM: launched ");
	uart_puts(path);
	uart_puts("\r\n");
	return true;
fail:
	Destroy(app);
	Report(error);
	return false;
}
