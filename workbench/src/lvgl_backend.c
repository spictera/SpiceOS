#include "lvgl_backend.h"
#include "src/misc/lv_text_private.h" /* LVGL keypad text uses packed UTF-8. */
#include "keymap_preferences.h"
#include "apps/wasm/wb_wasm_host.h"
#include "libraries/display_library.h"
#include "wb.h"
#include "dirty_rects.h"
#include <exec/execbase.h>
#include <proto/exec.h>

static int interactive_frame_pending;
void WB_LVGLRequestFrame(void)
{
	interactive_frame_pending = 1;
}

static DisplayLibrary_t *transport;
static uint32_t *framebuffer, width, height;
static unsigned back_resource;
static WB_Damage previous_damage;
static uint32_t draw_bytes;
static lv_indev_t *pointer, *keyboard;
static lv_obj_t *software_cursor;
static bool cursor_hidden;
static lv_indev_data_t mouse;
static bool right_button;
static uint32_t input_event_timestamp;

void WB_LVGLPointer(int32_t *x,int32_t *y,int *down)
{
	*x=mouse.point.x;
	*y=mouse.point.y;
	*down=mouse.state == LV_INDEV_STATE_PRESSED;
}

bool WB_LVGLRightButton(void)
{
	return right_button;
}

void WB_LVGLHideCursor(bool hide)
{
	if (__atomic_exchange_n(&cursor_hidden,hide,__ATOMIC_ACQ_REL) == hide) return;
	if (!software_cursor) return;
	if (hide) lv_obj_add_flag(software_cursor,LV_OBJ_FLAG_HIDDEN);
	else lv_obj_remove_flag(software_cursor,LV_OBJ_FLAG_HIDDEN);
}

uint32_t WB_LVGLInputTime(void)
{
	return input_event_timestamp;
}

static lv_indev_data_t key;
static KeymapState keymaps[4];
static uint32_t pressed_keys[4][256];
static uint8_t active_key_device;
static uint16_t active_key_code;
static WB_Damage damage;

/* Complete-frame coordinates for display diagnostics and input regression tests. */
static volatile struct {
	int32_t x,y;
	uint32_t state,serial;
} presented_pointer;

typedef struct PointerMotion {
	int64_t relative[2];
	int32_t absolute[2];
	unsigned absolute_axes;
} PointerMotion;

static PointerMotion direct_motion[VIRTIO_INPUT_MAX_DEVICES];

static int AccumulateMotion(PointerMotion *motion,const VirtioInputEvent_t *event)
{
	if(event->code > 1)return 0;
	unsigned axis = event->code;
	if(event->type == 2)
		motion->relative[axis] += event->value;
	else if(event->type == 3)
	{
		motion->absolute[axis] = event->value;
		motion->absolute_axes |= 1u << axis;
	}
	else return 0;
	return 1;
}

static void CommitMotion(PointerMotion *motion,int32_t *x,int32_t *y)
{
	/* QEMU virtio-tablet advertises a 0..0x7fff range on both axes. */
	int32_t *position[] = {x,y};
	const int32_t extent[] = {width,height};
	for(unsigned axis = 0;axis < 2;axis++)
	{
		int64_t next = (int64_t)*position[axis] + motion->relative[axis];
		if(motion->absolute_axes & (1u << axis))
			next = ((int64_t)motion->absolute[axis] * extent[axis] + 0x3fff) / 0x7fff;
		*position[axis] = next < 0 ? 0 : next >= extent[axis] ? extent[axis]-1 : next;
	}
	*motion = (PointerMotion){0};
}

#include "lvgl_input_worker.inc"

static uint32_t Tick(void)
{
	uint64_t ticks;
	__asm__ volatile("rdtime %0" : "=r"(ticks));
	return ticks / 10000;
}

void WB_LVGLPanic(const char *file, int line)
{
	uart_puts("LVGL assertion: ");
	uart_puts(file);
	char text[32];
	lv_snprintf(text, sizeof(text), ":%d\r\n", line);
	uart_puts(text);
	for (;;) __asm__ volatile("wfi");
}

static void Flush(lv_display_t *display, const lv_area_t *area, uint8_t *pixels)
{
	/* XRGB8888 is little-endian B,G,R,X, matching virtio's framebuffer. */
	int32_t w = lv_area_get_width(area), h = lv_area_get_height(area);
	if (area->x1 < 0 || area->y1 < 0 || area->x2 >= (int32_t)width || area->y2 >= (int32_t)height)
		WB_LVGLPanic(__FILE__, __LINE__);

	/* Draw into persistent guest staging. The visible host resource stays
	 * untouched until all transfers into the back resource have completed. */

	(void)w;
	(void)h;
	WB_DamageAdd(&damage,(WB_DamageRect)
		{
			area->x1,
			area->y1,
			area->x2,
			area->y2
		}
	);

	if (lv_display_flush_is_last(display))
	{
		unsigned index = back_resource;
		(void)pixels;
		WB_Damage uploads = damage;

		/* The inactive host snapshot missed the previous frame damage.
		 * Refresh it as well before flipping to the completed resource. */

		for(unsigned i = 0;i < previous_damage.count;i++)
			WB_DamageAdd(&uploads,previous_damage.rects[i]);
		for(unsigned i = 0;i < uploads.count;i++)
		{
			WB_DamageRect r = uploads.rects[i];
			if(transport->StageRect(index,r.x1,r.y1,r.x2-r.x1+1,r.y2-r.y1+1))
				WB_LVGLPanic(__FILE__,__LINE__);
		}

		WB_DamageRect visible = damage.rects[0];
		for(unsigned i = 1;i < damage.count;i++)
			visible = WB_DamageUnion(visible,damage.rects[i]);

		if(transport->Flip(index,visible.x1,visible.y1,visible.x2 - visible.x1 + 1,visible.y2 - visible.y1 + 1))
			WB_LVGLPanic(__FILE__,__LINE__);

		WB_DesktopPresented();
		previous_damage = damage;
		back_resource ^= 1;

		presented_pointer.x     = mouse.point.x;
		presented_pointer.y     = mouse.point.y;
		presented_pointer.state = mouse.state;
		presented_pointer.serial++;
		damage.count = 0;
	}
	lv_display_flush_ready(display);
}

static void ReadPointer(lv_indev_t *indev, lv_indev_data_t *data)
{

	(void)indev;
	data->point = mouse.point;
	data->state = mouse.state;
}

static void ReadKeyboard(lv_indev_t *indev, lv_indev_data_t *data)
{
	(void)indev;
	data->key = key.key;
	data->state = key.state;
}

void WB_KeymapApplyLayout(KeymapLayout layout)
{
	for(unsigned i=0;i<4;i++)
		KeymapInit(&keymaps[i],layout);
}

static uint32_t KeyCode(uint32_t code)
{
	switch(code)
	{
		case KEYMAP_TAB:       return LV_KEY_NEXT;
		case KEYMAP_ENTER:     return LV_KEY_ENTER;
		case KEYMAP_BACKSPACE: return LV_KEY_BACKSPACE;
		case KEYMAP_ESCAPE:    return LV_KEY_ESC;
		case KEYMAP_UP:        return LV_KEY_UP;
		case KEYMAP_DOWN:      return LV_KEY_DOWN;
		case KEYMAP_LEFT:      return LV_KEY_LEFT;
		case KEYMAP_RIGHT:     return LV_KEY_RIGHT;
		case KEYMAP_HOME:      return LV_KEY_HOME;
		case KEYMAP_END:       return LV_KEY_END;
		case KEYMAP_DELETE:    return LV_KEY_DEL;
		default:               return lv_text_unicode_to_encoded(code);
	}
}

static int pointer_changed;
static void CommitPointer(uint8_t device)
{
	if(asynchronous_input)return;
	int32_t x = mouse.point.x,y = mouse.point.y;
	CommitMotion(&direct_motion[device],&x,&y);
	pointer_changed |= x != mouse.point.x || y != mouse.point.y;
	mouse.point = (lv_point_t){x,y};
}

static void FlushPointer(void)
{
	if(pointer_changed)
	{
		WB_WasmPointer(mouse.point.x,mouse.point.y,0,false);
		WB_DesktopInput();
		if (mouse.state == LV_INDEV_STATE_PRESSED)
			WB_DesktopWindowMotion(mouse.point.x,mouse.point.y);
		lv_indev_read(pointer);
		pointer_changed = 0;
	}
}

static void Input(const VirtioInputEvent_t *e)
{
	if (e->device_index >= 4) return;
	uint8_t d = e->device_index;
	if((e->type == 1 && e->value == 1) || (e->type == 2 && e->code == 8))
		if(WB_DesktopInput())return;
	if(e->type == 0 && e->code == 3)
	{
		/* Explicit input loss: cancel grabs instead of retaining stale down
		 * state. Never infer a release from elapsed time alone. */

		WB_DesktopWindowRelease();
		WB_WasmResetInput();
		lv_indev_reset(pointer,NULL);
		mouse.state = LV_INDEV_STATE_RELEASED;
		right_button = false;
		pointer_changed = 0;
		lv_indev_read(pointer);
		lv_indev_reset(keyboard,NULL);
		key.state = LV_INDEV_STATE_RELEASED;
		lv_indev_read(keyboard);

		for(unsigned i = 0;i < 4;i++)
		{
			direct_motion[i] = (PointerMotion){0};
			for(unsigned k = 0;k < 256;k++) pressed_keys[i][k] = 0;
			KeymapLayout layout = keymaps[i].layout;
			KeymapInit(&keymaps[i],layout);
		}
		return;
	}
	if (!asynchronous_input && AccumulateMotion(&direct_motion[d],e))return;
	if (e->type == 0 && e->code == 0)
	{
		/* Keep the newest position; replaying every historical move causes
		 * repeated layout work and can hide the release behind a long drag. */
		CommitPointer(d);
	}
	else if (e->type == 1 && e->code == 272)
	{
		CommitPointer(d);FlushPointer(); /* Motion precedes its button edge. */
		if (!e->value) WB_DesktopWindowRelease();
		mouse.state = e->value ? LV_INDEV_STATE_PRESSED : LV_INDEV_STATE_RELEASED;
		lv_indev_read(pointer); /* Preserve each edge, even inside one input burst. */
		WB_WasmPointer(mouse.point.x,mouse.point.y,e->code,e->value != 0);
	}
	else if (e->type == 1 && (e->code == 273 || e->code == 274))
	{
		CommitPointer(d);FlushPointer();
		if (e->code == 273) right_button = e->value != 0;
		if (!WB_WasmPointer(mouse.point.x,mouse.point.y,e->code,e->value != 0) &&
			e->code == 273 && e->value == 1)
			WB_DesktopContext(mouse.point.x, mouse.point.y);
	}
	else if (e->type == 2 && e->code == 8)
	{
		CommitPointer(d);FlushPointer();
		if (WB_WasmScroll(mouse.point.x,mouse.point.y,e->value)) return;
		lv_obj_t *obj = lv_indev_search_obj(lv_screen_active(), &mouse.point);
		while (obj && !lv_obj_has_flag(obj, LV_OBJ_FLAG_SCROLLABLE)) 
			obj = lv_obj_get_parent(obj);
		if (obj) lv_obj_scroll_by(obj, 0, e->value * WB_DesktopWheelStep(), LV_ANIM_OFF);
	}
	else if(e->type==1&&e->code<256)
	{
		if (WB_WasmKey(d,e->code,e->value)) return;
		uint32_t output[2];unsigned count=KeymapTranslate(&keymaps[d],e->code,e->value,output);
		if(e->value)
		{
			if(e->value == 1)pressed_keys[d][e->code] = 0;
			for(unsigned i = 0;i < count;i++)
			{
				if (WB_DesktopKey(KeyCode(output[i]), e->value == 2)) continue;
				/* LVGL tracks one active key. End it before another press,
				 * including overlapping physical keys and device repeats. */
				if(key.state == LV_INDEV_STATE_PRESSED)
				{
					key.state = LV_INDEV_STATE_RELEASED;
					lv_indev_read(keyboard);
				}
				key.key   = KeyCode(output[i]);
				key.state = LV_INDEV_STATE_PRESSED;
				lv_indev_read(keyboard);
				pressed_keys[d][e->code] = key.key;
				active_key_device = d;
				active_key_code   = e->code;
				if(i + 1 < count)
				{
					key.state =LV_INDEV_STATE_RELEASED;
					lv_indev_read(keyboard);
				}
			}
		}
		else if(pressed_keys[d][e->code])
		{
			if(active_key_device == d && active_key_code == e->code)
			{
				key.key   = pressed_keys[d][e->code];
				key.state = LV_INDEV_STATE_RELEASED;
				lv_indev_read(keyboard);
			}
			pressed_keys[d][e->code] = 0;
		}
	}
}
int WB_LVGLInitialize(void)
{
	transport = (DisplayLibrary_t *)OpenLibrary(DISPLAY_LIBRARY_NAME, DISPLAY_LIBRARY_VERSION);

	if (!transport) 
	{ 
		uart_puts("Workbench: display.library not found\r\n"); 
		return -1; 
	}

	framebuffer = transport->FrameBuffer(&width, &height);
	size_t bytes = (size_t)width * height * sizeof(uint32_t);

	if (!framebuffer || width < 320 || height < 240 || width > 3840 || height > 2160 ||
		!__builtin_cheri_tag_get(framebuffer) ||
		__builtin_cheri_length_get(framebuffer) - __builtin_cheri_offset_get(framebuffer) < bytes) {
		char detail[160];
		lv_snprintf(detail,sizeof(detail),"Workbench framebuffer: %u x %u, tag %u, length %lu, offset %lu\r\n",width,height,
			(unsigned)__builtin_cheri_tag_get(framebuffer),(unsigned long)__builtin_cheri_length_get(framebuffer),
			(unsigned long)__builtin_cheri_offset_get(framebuffer));
		uart_puts(detail);return -1;
	}

	lv_init();
	WB_KeymapLoad();
	lv_tick_set_cb(Tick);
	lv_group_set_default(lv_group_create());
	lv_display_t *display = lv_display_create(width, height);

	if (!display) return -1;

	lv_display_set_color_format(display, LV_COLOR_FORMAT_XRGB8888);
	draw_bytes = bytes;
	/* Single CPU staging image, two independent host scanout resources:
	 * draw directly without LVGL copying damage between full CPU buffers. */
	lv_display_set_buffers(display,framebuffer,NULL,draw_bytes,LV_DISPLAY_RENDER_MODE_DIRECT);

	lv_display_set_flush_cb(display, Flush);
	pointer = lv_indev_create();
	lv_indev_set_type(pointer, LV_INDEV_TYPE_POINTER);
	lv_indev_set_read_cb(pointer, ReadPointer);
	mouse.point = (lv_point_t){(int32_t)width/2,(int32_t)height/2};
	keyboard = lv_indev_create();
	lv_indev_set_type(keyboard, LV_INDEV_TYPE_KEYPAD);
	lv_indev_set_read_cb(keyboard, ReadKeyboard);
	lv_indev_set_group(keyboard, lv_group_get_default());
	/* Cursor is an LVGL object: no save/restore race with framebuffer updates. */
	static const uint16_t outline[16] = {0x8000,0xc000,0xa000,0x9000,0x8800,0x8400,0x8200,0x8100,0x8080,0x8040,0x8240,0x9240,0x8a40,0x0440,0x0240,0x0180};
	static const uint16_t fill[16] = {0,0,0x4000,0x6000,0x7000,0x7800,0x7c00,0x7e00,0x7f00,0x7f80,0x7d80,0x6d80,0x7580,0x0380,0x0180,0};
	static _Alignas(16) uint8_t cursor_data[16 + 64];
	static const lv_image_dsc_t cursor_image = {
		.header = {
			.magic  = LV_IMAGE_HEADER_MAGIC,
			.cf     = LV_COLOR_FORMAT_I2,
			.w      = 16,
			.h      = 16,
			.stride = 4
		},
		.data_size = sizeof(cursor_data),
		.data      = cursor_data
	};
	((uint32_t *)cursor_data)[1] = 0xff000000;
	((uint32_t *)cursor_data)[2] = 0xff50b8ff;
	for (int y = 0; y < 16; y++) for (int x = 0; x < 16; x++)
	{
		int bit = 1u << (15 - x);
		unsigned index = outline[y] & bit ? 1 : fill[y] & bit ? 2 : 0;
		cursor_data[16 + y * 4 + x / 4] |= index << (6 - (x % 4) * 2);
	}
	asynchronous_input=StartPointerWorker();
	lv_obj_t *cursor = asynchronous_input ? NULL : lv_image_create(lv_layer_sys());
	software_cursor = cursor;

	if(cursor)
	{
		lv_image_set_src(cursor, &cursor_image);
		lv_obj_remove_flag(cursor, LV_OBJ_FLAG_CLICKABLE);
		lv_indev_set_cursor(pointer, cursor);
	}
	lv_indev_read(pointer);
	return 0;
}

void WB_LVGLRun(void)
{
	lv_refr_now(NULL);
	uart_puts("Workbench: LVGL first frame presented\r\n");
	for (;;)
	{
		for (int n = 0; n < 1024; n++)
		{
			VirtioInputEvent_t event;
			if(asynchronous_input)
			{
				WB_InputPacket packet;

				if(!PopInput(&packet)) break;

				event = packet.event;
				input_event_timestamp = packet.timestamp;

				if((event.type == 0 && (event.code == 0||event.code == 3))||(event.type == 1 && (event.code == 272||event.code == 273)))
				{
					pointer_changed |= mouse.point.x != packet.x||mouse.point.y != packet.y;
					mouse.point = (lv_point_t){packet.x,packet.y};
				}
			}
			else if(transport->PollInput(&event) <= 0) break;
			if(!asynchronous_input) input_event_timestamp=Tick();

			Input(&event);
		}
		FlushPointer();
		WB_DesktopPump();
		lv_timer_handler();
		if(interactive_frame_pending)
		{
			interactive_frame_pending=0;
			lv_refr_now(NULL);
		}

		__atomic_store_n(&ui_busy_since,0,__ATOMIC_RELEASE);
		wb_input_diagnostics[0]++;
		/* Block this task between input/timer polls. WFI would retain its
		 * scheduler slot and leave other runnable tasks waiting for a tick. */
		static volatile uint32_t idle_word;
		uint64_t now;__asm__ volatile("rdtime %0":"=r"(now));
		WaitWordUntil(&idle_word,0,now+100000);
	}
}
