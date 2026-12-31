/* Native retained LVGL desktop. No retained Aura scene graph. */
#include "lvgl_backend.h"
#include "spice_ui.h"
#include "src/core/lv_obj_event_private.h" /* LVGL 9.2 advanced icon hit-test payload. */
#include "keymap_preferences.h"
#include "file_associations.h"
#include "file_preview.h"
#include "native_icon.h"
#include "icon_layout.h"
#include "native_icon_assets.h"
#include "libraries/network_library.h"
#include "libraries/location_library.h"
#include "networking/settings.h"
#include "devices/platform.audio/audio.h"
#include <string.h>
#include "apps/browser/view.h"
#include "apps/whisper/voice.h"
#include "apps/whisper/gesture_prefs.h"
#include "apps/wasm/wb_wasm_host.h"
#include "services/gesture.h"
#include "apps/common/application.h"
#include "libraries/program_library.h"
#include "installer/package.h"
#include "libraries/dos_library.h"
#include "workbench/module.h"
#include "lvgl_icons.h"
#include <proto/exec.h>
#include <exec/execbase.h>
extern void uart_puts(const char *);

typedef struct DesktopWindow {
	lv_obj_t *frame, *title, *content;
	lv_obj_t *canvas, *title_label, *title_shadow;
	lv_obj_t *close_btn, *depth_btn, *zoom_btn, *mui_btn;
	lv_obj_t *restore_button, *saved_focus;
	lv_draw_buf_t *draw_buf;
	int32_t x, y, w, h;
	int maximized;
	int drag_x, drag_y, resize_x, resize_y, resize_w, resize_h;
	int dragging,resizing,geometry_pending;
	int pending_x,pending_y,pending_w,pending_h;
	uint32_t title_accent;
	bool title_valid;
	void (*on_close)(void);
	bool (*media_keys)(uint32_t, bool);
} DesktopWindow;

static int ScreenWidth(void)
{
	return lv_display_get_horizontal_resolution(NULL);
}

static int ScreenHeight(void)
{
	return lv_display_get_vertical_resolution(NULL);
}

static DesktopWindow browser, prefs, notes, web, mime_editor, app_windows[4];
static const Application *modplayer,*mp3player,*videoplayer,*luregame;
static DesktopWindow *application_window_override;
static void RequestApplication(unsigned index,const char *file);
static void OpenModPlayer(lv_event_t *);
static void OpenMp3Player(lv_event_t *);
static void OpenVideoPlayer(lv_event_t *);
static lv_obj_t *desktop, *dock, *menu, *file_list, *path_label, *status_label;
static lv_obj_t *minimized_windows;
static lv_obj_t *desktop_selected_icon;
static lv_obj_t *pref_panel, *note_text, *icons[6];
static lv_obj_t *trash_gadget,*files_up_button;
static WB_Associations *file_associations;
static DOSLibrary_t *dos;
static char path[64] = "/";

static uint32_t accent = 0x4a88d9, desktop_top = 0x212e46, desktop_bottom = 0x33284e;
static int radius = 6, shadows = 1;

/* MorphOS Ambient title curve drawing helper */
static void draw_morphos_title_curve(lv_obj_t * canvas, int32_t w, int32_t h)
{
	if(!canvas||w <= 0||h <= 0||h > 128)return;

	lv_draw_buf_t *buffer = lv_canvas_get_draw_buf(canvas);

	if(!buffer||w > (int32_t)buffer->header.w||h > (int32_t)buffer->header.h)return;

	uint32_t *pixels = (uint32_t *)buffer->data;
	unsigned stride = buffer->header.stride / 4;
	uint32_t blue[128];
	unsigned denominator = h > 1 ? (unsigned)h - 1 : 1;
	unsigned tr = (accent>>16)&255,tg = (accent>>8)&255,tb = accent&255;
	for(int y = 0;y < h;y++)
	{
		unsigned r = 238 - 54 * y / denominator,g = 242 - 48 * y / denominator,b = 247 - 38 * y / denominator;
		uint32_t silver = 0xff000000|(r<<16)|(g<<8)|b;
		for(int x = 0;x < w;x++) pixels[y*stride+x] = silver;
		r= tr - (tr - tr * 40 / 100) * y / denominator;
		g= tg - (tg - tg * 58 / 100) * y / denominator;
		b= tb - (tb - tb * 71 / 100) * y / denominator;
		blue[y] = 0xff000000|(r<<16)|(g<<8)|b;
	}

	/* Draw blue MorphOS wave curve column by column with cosine S-curve */
	int32_t curve_start_x = (int32_t)(w * 48 / 100);
	int32_t curve_end_x   = (int32_t)(w * 68 / 100);
	int32_t span = curve_end_x - curve_start_x;

	if (span < 1) span = 1;

	uint8_t bot_r = (tr * 40) / 100,bot_g = (tg * 58) / 100,bot_b = (tb * 71) / 100;

	for (int32_t x = 0; x < w; x++)
	{
		int32_t blue_bottom_y = h - 1;

		if (x >= curve_start_x && x <= curve_end_x)
		{
			int32_t angle = (x - curve_start_x) * 180 / span;
			int32_t factor = (32767 + lv_trigo_cos(angle)) / 2;
			blue_bottom_y = 4 + (int32_t)(((int64_t)(h - 5) * factor) / 32767);
		}
		else if (x > curve_end_x)
		{
			blue_bottom_y = 4;
		}

		if (blue_bottom_y >= h) blue_bottom_y = h - 1;

		for (int32_t y = 0; y <= blue_bottom_y; y++)
		{
			pixels[y*stride+x] = blue[y];
		}

		if (x >= curve_start_x - 2 && x <= curve_end_x + 2)
		{
			uint8_t dark_r = (bot_r * 6) / 10;
			uint8_t dark_g = (bot_g * 6) / 10;
			uint8_t dark_b = (bot_b * 6) / 10;
			pixels[blue_bottom_y*stride+x]=0xff000000|((uint32_t)dark_r<<16)|((uint32_t)dark_g<<8)|dark_b;
			if (blue_bottom_y + 1 < h)
			{
				uint8_t bg_r = (uint8_t)(238 - (blue_bottom_y * 54) / (h > 1 ? h - 1 : 1));
				uint8_t bg_g = (uint8_t)(242 - (blue_bottom_y * 48) / (h > 1 ? h - 1 : 1));
				uint8_t bg_b = (uint8_t)(247 - (blue_bottom_y * 38) / (h > 1 ? h - 1 : 1));
				uint8_t h_r = (uint8_t)((bg_r * 30 + 255 * 70) / 100);
				uint8_t h_g = (uint8_t)((bg_g * 30 + 255 * 70) / 100);
				uint8_t h_b = (uint8_t)((bg_b * 30 + 255 * 70) / 100);
				pixels[(blue_bottom_y+1)*stride+x]=0xff000000|((uint32_t)h_r<<16)|((uint32_t)h_g<<8)|h_b;
			}
		}
	}
	/* Invalidate once, rather than once per title pixel during resize. */
	lv_obj_invalidate(canvas);
}

/* Typisk MorphOS titelknapp (gadget): blå på kurvsidan, silvergrå till höger */
static lv_obj_t *create_morphos_gadget(lv_obj_t *parent, const char *symbol, bool is_blue_side, lv_event_cb_t callback, void *data)
{
	lv_obj_t *btn = lv_button_create(parent);
	lv_obj_set_size(btn, 22, 20);
	lv_obj_set_style_radius(btn, 3, 0);
	lv_obj_set_style_pad_all(btn, 0, 0);
	lv_obj_set_style_border_width(btn, 1, 0);
	lv_obj_set_style_shadow_width(btn, 0, 0);

	if (is_blue_side) 
	{
		lv_obj_set_style_bg_color(btn, lv_color_hex(0x3B76C4), 0);
		lv_obj_set_style_border_color(btn, lv_color_hex(0x163A70), 0);
		lv_obj_set_style_text_color(btn, lv_color_hex(0xFFFFFF), 0);
	} 
	else 
	{
		lv_obj_set_style_bg_color(btn, lv_color_hex(0xDCE2EC), 0);
		lv_obj_set_style_border_color(btn, lv_color_hex(0x7A8699), 0);
		lv_obj_set_style_text_color(btn, lv_color_hex(0x1E2633), 0);
	}

	lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(btn, lv_color_hex(0x8fb2ec), LV_STATE_PRESSED);
	lv_obj_set_style_outline_width(btn, 2, LV_STATE_FOCUS_KEY);
	lv_obj_set_style_outline_color(btn, lv_color_hex(accent), LV_STATE_FOCUS_KEY);
	lv_obj_t *lbl = lv_label_create(btn);
	lv_label_set_text(lbl, symbol);
	lv_obj_set_style_text_font(lbl, &lv_font_montserrat_14, 0);
	lv_obj_center(lbl);
	if (callback) lv_obj_add_event_cb(btn, callback, LV_EVENT_CLICKED, data);
	return btn;
}

static void RedrawTitle(DesktopWindow *w)
{
	if (!w->canvas || !w->frame) return;

	int32_t width = lv_obj_get_width(w->frame) - 4;
	int32_t height = lv_obj_get_height(w->title);

	if (width < 1 || height < 1) return;

	lv_draw_buf_t *buf = w->draw_buf;

	if(buf && w->title_valid && w->title_accent == accent && buf->header.w == width && buf->header.h == height)
		return;

	if (!buf || buf->header.w != width || buf->header.h != height) 
	{
		lv_draw_buf_t *new_buf = lv_draw_buf_create(width, height, LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO);

		if (!new_buf) return;

		w->draw_buf = new_buf;
		lv_canvas_set_draw_buf(w->canvas, new_buf);

		if (buf) lv_draw_buf_destroy(buf);

		lv_obj_set_size(w->canvas, width, height);
	}
	draw_morphos_title_curve(w->canvas, width, height);
	w->title_accent = accent;
	w->title_valid  = true;
}

static void TitleResize(lv_event_t *e)
{
	DesktopWindow *w = lv_event_get_user_data(e);
	lv_obj_set_height(w->content, lv_obj_get_height(w->frame) - 44);
	RedrawTitle(w);
}

/* Rasterized from the Desiree reference icons in desktop and dock order. */
enum { 
	DESIREE_SYS, 
	DESIREE_WORK, 
	DESIREE_SHELL, 
	DESIREE_NOTES, 
	DESIREE_FILES,
	DESIREE_WEB
};

extern const uint8_t wb_desiree_icon_pixels[6][48 * 48 * 4];
#define DESIREE_IMAGE(index) { \
	.header = { \
		.magic  = LV_IMAGE_HEADER_MAGIC, \
		.cf     = LV_COLOR_FORMAT_ARGB8888, \
		.w      = 48, \
		.h      = 48, \
		.stride = 48 * 4 }, \
	.data_size = sizeof(wb_desiree_icon_pixels[index]), \
	.data      = wb_desiree_icon_pixels[index] }

static const lv_image_dsc_t desiree_images[] = {
	DESIREE_IMAGE(DESIREE_SYS), 
	DESIREE_IMAGE(DESIREE_WORK), 
	DESIREE_IMAGE(DESIREE_SHELL),
	DESIREE_IMAGE(DESIREE_NOTES), 
	DESIREE_IMAGE(DESIREE_FILES),
	DESIREE_IMAGE(DESIREE_WEB)
};

#undef DESIREE_IMAGE

static const lv_image_dsc_t tool_image = {
	.header = {
		.magic  = LV_IMAGE_HEADER_MAGIC,
		.cf     = LV_COLOR_FORMAT_I8,
		.w      = 48,
		.h      = 48,
		.stride = 48
	},
	.data_size = sizeof(ambient_tool_pixels),
	.data      = (const uint8_t *)ambient_tool_pixels
};

static void OpenFiles(lv_event_t *e);
static void OpenPrefs(lv_event_t *e);
static void OpenNotes(lv_event_t *e);
static void HideMenu(void);
static void ReadDirectory(void);
static void PreviewFile(const char *target);
static void ApplyWindowGeometry(void);
static void Panel(int index);

static lv_obj_t *Box(lv_obj_t *parent, int w, int h, uint32_t color)
{
	lv_obj_t *o = lv_obj_create(parent);
	lv_obj_remove_style_all(o);
	lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_size(o, w, h);
	lv_obj_set_style_bg_color(o, lv_color_hex(color), 0);
	lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
	lv_obj_set_style_text_color(o, lv_color_hex(0x16283c), 0);
	return o;
}

static lv_obj_t *Label(lv_obj_t *parent, const char *text)
{
	lv_obj_t *o = lv_label_create(parent);
	lv_label_set_text(o, text);
	return o;
}

static lv_obj_t *Button(lv_obj_t *parent, const char *text, int w, lv_event_cb_t callback, void *data)
{
	lv_obj_t *o = lv_button_create(parent);
	lv_obj_remove_style_all(o);
	lv_obj_set_size(o, w, 26);
	lv_obj_set_style_radius(o, 3, 0);
	lv_obj_set_style_bg_color(o, lv_color_hex(0xf0f0f0), 0);
	lv_obj_set_style_bg_grad_color(o, lv_color_hex(0xb9b9b9), 0);
	lv_obj_set_style_bg_grad_dir(o, LV_GRAD_DIR_VER, 0);
	lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(o, 1, 0);
	lv_obj_set_style_border_color(o, lv_color_hex(0x6b6b6b), 0);
	lv_obj_set_style_text_color(o, lv_color_hex(0x16283c), 0);
	lv_obj_set_style_bg_color(o, lv_color_hex(0x8fb2ec), LV_STATE_PRESSED);
	lv_obj_set_style_outline_width(o, 2, LV_STATE_FOCUS_KEY);
	lv_obj_set_style_outline_color(o, lv_color_hex(accent), LV_STATE_FOCUS_KEY);
	lv_obj_t *label = Label(o, text);
	lv_obj_center(label);

	if (callback) lv_obj_add_event_cb(o, callback, LV_EVENT_CLICKED, data);

	return o;
}

static void GlassSurface(lv_obj_t *object, bool dark)
{
	lv_obj_set_style_bg_color(object, lv_color_hex(dark ? 0x425f83 : 0xf2f8ff), 0);
	lv_obj_set_style_bg_grad_color(object, lv_color_hex(dark ? 0x12253e : 0xbad0e6), 0);
	lv_obj_set_style_bg_grad_dir(object, LV_GRAD_DIR_VER, 0);
	lv_obj_set_style_bg_opa(object, LV_OPA_80, 0);
	lv_obj_set_style_border_color(object, lv_color_hex(dark ? 0x94b9dd : 0xffffff), 0);
	lv_obj_set_style_border_opa(object, LV_OPA_60, 0);
	lv_obj_set_style_border_width(object, 1, 0);
}

static lv_obj_t *GlassButton(lv_obj_t *parent, const char *text, int width,
	lv_event_cb_t callback)
{
	lv_obj_t *button = Button(parent, text, width, callback, NULL);
	GlassSurface(button, false);
	lv_obj_set_style_radius(button, 6, 0);
	lv_obj_set_style_bg_color(button, lv_color_hex(0x9fcaff), LV_STATE_PRESSED);
	lv_obj_set_style_bg_color(button, lv_color_hex(0xffffff), LV_STATE_FOCUS_KEY);
	return button;
}

static void WindowStyle(DesktopWindow *w)
{
	if (!w->frame) return;

	lv_obj_set_style_radius(w->frame, radius, 0);
	lv_obj_set_style_shadow_width(w->frame, shadows ? 18 : 0, 0);
	lv_obj_set_style_shadow_opa(w->frame, LV_OPA_40, 0);
	/* Clipping the entire child tree makes LVGL report MASKED during
	 * cover checks, disabling occlusion culling even for an opaque movie. */
	lv_obj_set_style_clip_corner(w->frame, false, 0);
	lv_obj_set_style_radius(w->title,radius>2?radius-2:0,0);
	lv_obj_set_style_clip_corner(w->title,true,0);
	lv_obj_set_style_border_width(w->frame, 2, 0);
	lv_obj_set_style_border_color(w->frame, lv_color_hex(0x2B4C7E), 0);
	lv_obj_set_style_bg_color(w->frame, lv_color_hex(0xC8D0DC), 0);
	lv_obj_set_style_bg_color(w->content, lv_color_hex(0xE2E6EC), 0);
	lv_obj_set_style_border_width(w->content, 1, 0);
	lv_obj_set_style_border_color(w->content, lv_color_hex(0x8894A6), 0);
	lv_obj_set_style_radius(w->content, 2, 0);

	if (w == &browser)
	{
		lv_obj_set_style_bg_color(w->frame, lv_color_hex(0x293c61), 0);
		lv_obj_set_style_border_color(w->frame, lv_color_hex(0x617eaa), 0);
		lv_obj_set_style_bg_color(w->title, lv_color_hex(0x426aa2), 0);
		lv_obj_set_style_bg_grad_color(w->title, lv_color_hex(0x2e4f82), 0);
		lv_obj_set_style_bg_grad_dir(w->title, LV_GRAD_DIR_VER, 0);
		lv_obj_set_style_bg_color(w->content, lv_color_hex(0x1f2940), 0);
		lv_obj_set_style_border_color(w->content, lv_color_hex(0x182136), 0);
		lv_obj_set_style_text_color(w->content, lv_color_hex(0xe6eefb), 0);
	}

	if(w == &prefs || w == &mime_editor)
	{
		spiceos_style_title(w->title);
		spiceos_style_bevel(w->content,false);
	}
	RedrawTitle(w);
}

static void ApplyAppearance(void)
{
	lv_obj_set_style_bg_color(desktop, lv_color_hex(desktop_top), 0);
	lv_obj_set_style_bg_grad_color(desktop, lv_color_hex(desktop_bottom), 0);
	lv_obj_set_style_bg_grad_dir(desktop, LV_GRAD_DIR_VER, 0);
	WindowStyle(&browser); 
	WindowStyle(&prefs); 
	WindowStyle(&notes); 
	WindowStyle(&mime_editor);
}

static void RaiseDock(void)
{
	lv_obj_move_foreground(dock);
	if (minimized_windows) lv_obj_move_foreground(minimized_windows);
}

static void Raise(lv_event_t *e)
{
	DesktopWindow *w = lv_event_get_user_data(e);
	lv_obj_move_foreground(w->frame);
	RaiseDock();

	if (menu) lv_obj_move_foreground(menu);
}

static void Close(lv_event_t *e)
{
	DesktopWindow *window = lv_event_get_user_data(e);

	if(window->on_close) window->on_close();

	DesktopWindow *w = lv_event_get_user_data(e);
	lv_obj_add_flag(w->frame, LV_OBJ_FLAG_HIDDEN);
}

static void RemoveRestoreButton(DesktopWindow *window)
{
	if (!window->restore_button) return;
	lv_obj_delete(window->restore_button);
	window->restore_button = NULL;
	if (!lv_obj_get_child_count(minimized_windows))
		lv_obj_add_flag(minimized_windows,LV_OBJ_FLAG_HIDDEN);
}

static void ShowWindow(DesktopWindow *window)
{
	lv_obj_remove_flag(window->frame,LV_OBJ_FLAG_HIDDEN);
	lv_obj_move_foreground(window->frame);
	RemoveRestoreButton(window);
	if (window->saved_focus && lv_obj_is_valid(window->saved_focus))
		lv_group_focus_obj(window->saved_focus);
	window->saved_focus = NULL;
	RaiseDock();
}

static int WindowBottom(DesktopWindow *w,int margin)
{
	/* The dock stays in front of the window, including after maximize. */
	if(w == &web && BrowserViewWebKitEnabled() && dock && !lv_obj_has_flag(dock,LV_OBJ_FLAG_HIDDEN))
		return ScreenHeight() - lv_obj_get_height(dock) - 12;
	return ScreenHeight() - margin;
}

static void Maximize(lv_event_t *e)
{
	DesktopWindow *w = lv_event_get_user_data(e);
	if (!w->maximized)
	{
		w->x = lv_obj_get_x(w->frame);
		w->y = lv_obj_get_y(w->frame);
		w->w = lv_obj_get_width(w->frame);
		w->h = lv_obj_get_height(w->frame);
		lv_obj_set_pos(w->frame, 0, 28);
		lv_obj_set_size(w->frame, ScreenWidth(), WindowBottom(w,48)-28);
	}
	else
	{
		lv_obj_set_pos(w->frame, w->x, w->y);
		lv_obj_set_size(w->frame, w->w, w->h);
	}
	w->maximized = !w->maximized;
}

static DesktopWindow *window_grab;

void WB_DesktopWindowRelease(void)
{
	if (!window_grab) return;
	window_grab->dragging = window_grab->resizing = 0;
	window_grab = NULL;
}

static void DragStart(lv_event_t *e)
{
	DesktopWindow *w = lv_event_get_user_data(e);
	int32_t x,y;
	int down;
	WB_LVGLPointer(&x,&y,&down);

	if (!down || w->maximized) return;

	WB_DesktopWindowRelease();
	window_grab = w;
	w->dragging = 1;
	w->drag_x = x - lv_obj_get_x(w->frame);
	w->drag_y = y - lv_obj_get_y(w->frame);
	Raise(e);
}

static void ResizeStart(lv_event_t *e)
{
	DesktopWindow *w = lv_event_get_user_data(e);
	int32_t x,y;
	int down;
	WB_LVGLPointer(&x,&y,&down);

	if (!down || w->maximized) return;

	WB_DesktopWindowRelease();
	window_grab = w;
	w->resizing = 1;
	w->resize_x = x;
	w->resize_y = y;
	w->resize_w = lv_obj_get_width(w->frame);
	w->resize_h = lv_obj_get_height(w->frame);
	Raise(e);
}

void WB_DesktopWindowMotion(int32_t pointer_x, int32_t pointer_y)
{
	DesktopWindow *w = window_grab;
	if (!w) return;
	if (w->maximized || lv_obj_has_flag(w->frame,LV_OBJ_FLAG_HIDDEN))
	{
		WB_DesktopWindowRelease();
		return;
	}

	int x = lv_obj_get_x(w->frame), y = lv_obj_get_y(w->frame);
	int width = lv_obj_get_width(w->frame), height = lv_obj_get_height(w->frame);

	if (w->dragging)
	{
		int max_x = LV_MAX(0,ScreenWidth() - width);
		int max_y = LV_MAX(28,ScreenHeight() - 48 - LV_MIN(height,180));
		int next_x = LV_CLAMP(0,pointer_x - w->drag_x,max_x);
		int next_y = LV_CLAMP(28,pointer_y - w->drag_y,max_y);
		int queued = w->geometry_pending & 1;

		if (next_x == (queued ? w->pending_x : x) && next_y == (queued ? w->pending_y : y)) return;

		w->pending_x = next_x;
		w->pending_y = next_y;
		w->geometry_pending |= 1;
	}
	else
	{
		int min_width = LV_MIN(280,ScreenWidth() - x);
		int min_height = LV_MIN(180,ScreenHeight() - 48 - y);
		int next_w = LV_CLAMP(LV_MAX(1,min_width),w->resize_w + pointer_x - w->resize_x, LV_MAX(1,ScreenWidth() - x));
		int next_h = LV_CLAMP(LV_MAX(1,min_height),w->resize_h + pointer_y - w->resize_y, LV_MAX(1,ScreenHeight() - 48 - y));
		int queued = w->geometry_pending & 2;

		if (next_w == (queued ? w->pending_w : width) && next_h == (queued ? w->pending_h : height)) return;

		w->pending_w = next_w;
		w->pending_h = next_h;
		w->geometry_pending |= 2;
	}
	WB_LVGLRequestFrame();
}

static void RestoreMinimized(lv_event_t *e)
{
	ShowWindow(lv_event_get_user_data(e));
}

static void Minimize(lv_event_t *e)
{
	DesktopWindow *window = lv_event_get_user_data(e);
	if (window->restore_button) return;
	if (!minimized_windows)
	{
		minimized_windows = Box(desktop,LV_MIN(486,ScreenWidth()-16),36,0x26304a);
		lv_obj_align_to(minimized_windows,dock,LV_ALIGN_OUT_TOP_MID,0,-4);
		lv_obj_set_flex_flow(minimized_windows,LV_FLEX_FLOW_ROW);
		lv_obj_set_scroll_dir(minimized_windows,LV_DIR_HOR);
		lv_obj_add_flag(minimized_windows,LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_style_pad_column(minimized_windows,5,0);
		lv_obj_set_style_pad_all(minimized_windows,5,0);
	}
	window->restore_button = Button(minimized_windows,lv_label_get_text(window->title_label),
	                                LV_MIN(180,ScreenWidth()-32),RestoreMinimized,window);
	lv_obj_t *label = lv_obj_get_child(window->restore_button,0);
	lv_obj_set_width(label,lv_pct(95));
	lv_label_set_long_mode(label,LV_LABEL_LONG_DOT);
	lv_obj_set_style_text_align(label,LV_TEXT_ALIGN_CENTER,0);
	lv_group_t *group = lv_group_get_default();
	for (lv_obj_t *item = lv_group_get_focused(group); item; item = lv_obj_get_parent(item))
		if (item == window->frame)
		{
			window->saved_focus = lv_group_get_focused(group);
			break;
		}
	lv_obj_remove_flag(minimized_windows,LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_flag(window->frame,LV_OBJ_FLAG_HIDDEN);
	if (window->saved_focus) lv_group_focus_obj(window->restore_button);
	RaiseDock();
}

static void Window(DesktopWindow *w, const char *title, int x, int y, int width, int height)
{
	if (w->frame)
	{
		ShowWindow(w);
		return;
	}

	w->frame = Box(desktop, width, height, 0xc4c4c4);
	lv_obj_set_pos(w->frame, x, y);
	lv_obj_set_style_border_color(w->frame, lv_color_hex(0x3a3a3a), 0);
	lv_obj_set_style_border_width(w->frame, 1, 0);
	lv_obj_add_event_cb(w->frame, Raise, LV_EVENT_PRESSED, w);
	w->title = Box(w->frame, lv_pct(100), 28, 0xD6DCE5);
	lv_obj_add_flag(w->title, LV_OBJ_FLAG_CLICKABLE | LV_OBJ_FLAG_PRESS_LOCK);
	lv_obj_add_event_cb(w->title, DragStart, LV_EVENT_PRESSED, w);

	/* Canvas som ritar den blå banankurvan i titelradens bakgrund */

	if(w != &prefs && w != &mime_editor && w != &browser)
		w->draw_buf = lv_draw_buf_create(width - 4, 28, LV_COLOR_FORMAT_XRGB8888, LV_STRIDE_AUTO);
	if (w->draw_buf) 
	{
		w->canvas = lv_canvas_create(w->title);
		lv_canvas_set_draw_buf(w->canvas, w->draw_buf);
		lv_obj_align(w->canvas, LV_ALIGN_TOP_LEFT, 0, 0);
		lv_obj_clear_flag(w->canvas, LV_OBJ_FLAG_CLICKABLE);
	}

	/* Stäng-knapp till vänster, på den blå kurvan */

	lv_obj_t *b = create_morphos_gadget(w->title, LV_SYMBOL_CLOSE, true, Close, w);
	lv_obj_align(b, LV_ALIGN_LEFT_MID, 5, 0);

	/* Fönstertitel med vit text och mörk skugga */

	w->title_shadow = Label(w->title, title);
	lv_obj_set_style_text_color(w->title_shadow, lv_color_hex(0x0E2447), 0);
	lv_obj_align(w->title_shadow, LV_ALIGN_LEFT_MID, 35, 1);
	w->title_label = Label(w->title, title);
	lv_obj_set_style_text_color(w->title_label, lv_color_white(), 0);
	lv_obj_align(w->title_label, LV_ALIGN_LEFT_MID, 34, 0);

	/* Högerställda gadgets: zoom (maximera) och djup (minimera) */

	b = create_morphos_gadget(w->title, LV_SYMBOL_PLUS, false, Maximize, w);
	lv_obj_align(b, LV_ALIGN_RIGHT_MID, -30, 2);
	b = create_morphos_gadget(w->title, LV_SYMBOL_MINUS, false, Minimize, w);
	lv_obj_align(b, LV_ALIGN_RIGHT_MID, -5, 2);
	w->content = Box(w->frame, lv_pct(100), lv_pct(100), 0xf4f4f4);
	lv_obj_set_style_height(w->content, lv_pct(100), 0);
	lv_obj_set_y(w->content, 28);

	/* Content fills frame minus title and lower resize strip via calc size. */

	lv_obj_set_height(w->content, height - 44);
	lv_obj_t *grip = Button(w->frame, "/", 18, NULL, NULL);
	lv_obj_set_height(grip, 14);
	lv_obj_add_flag(grip,LV_OBJ_FLAG_PRESS_LOCK);
	lv_obj_align(grip, LV_ALIGN_BOTTOM_RIGHT, 0, 0);
	lv_obj_add_event_cb(grip, ResizeStart, LV_EVENT_PRESSED, w);
	lv_obj_add_event_cb(w->frame, TitleResize, LV_EVENT_SIZE_CHANGED, w);
	WindowStyle(w);
	RaiseDock();
}

static lv_obj_t *ApplicationWindow(const char *title,int width,int height,void (*on_close)(void))
{
	if(application_window_override)
	{
		DesktopWindow *w = application_window_override;
		application_window_override = NULL;
		lv_obj_clean(w->content);
		w->on_close = on_close;

		return w->content;
	}
	for(unsigned i=0;i<4;i++)if(!app_windows[i].frame)
	{
		if(width > ScreenWidth()-32)   width  = ScreenWidth()  - 32;
		if(height > ScreenHeight()-80) height = ScreenHeight() - 80;

		Window(&app_windows[i],title,100,64,width,height);
		app_windows[i].on_close=on_close;

		return app_windows[i].content;
	}
	return NULL;
}

static void ShowApplicationWindow(lv_obj_t *content)
{
	for(unsigned i=0;i<4;i++)
		if(app_windows[i].content==content)
		{
			ShowWindow(&app_windows[i]);
			return;
		}
}


static int Suffix(const char *text,const char *extension);

static const char *ApplicationMimeType(const char *path)
{
	const WB_Association *a = WB_AssociationsFind(file_associations,path);
	return a ? a->mime : Suffix(path,"wasm") ? "application/wasm" : "application/octet-stream";
}

static const char *ApplicationFileHandler(const char *path)
{
	const WB_Association *a = WB_AssociationsFind(file_associations,path);
	return a ? a->program : Suffix(path,"wasm") ? "WasmRun" : NULL;
}

static lv_obj_t *media_overlay, *fullscreen_canvas;
static bool (*media_key_handler)(uint32_t, bool);

typedef struct {
	lv_obj_t *canvas;
	const uint32_t *pixels;
	unsigned width, height;
	lv_draw_buf_t *buffer;
} CanvasView;
static CanvasView canvas_views[4];

static CanvasView *FindCanvasView(lv_obj_t *canvas)
{
	for (unsigned i = 0; i < sizeof(canvas_views)/sizeof(canvas_views[0]); ++i)
		if (canvas_views[i].canvas == canvas) return &canvas_views[i];
	return NULL;
}

static uint16_t media_columns[3840];

static void FitVideo(lv_obj_t *viewport, lv_obj_t *canvas)
{
	CanvasView *view = FindCanvasView(canvas);
	if (!view) return;
	if (!view->pixels) return;

	int width = lv_obj_get_content_width(viewport), height = lv_obj_get_content_height(viewport);

	if (width < 1 || height < 1 || width > (int)(sizeof(media_columns)/sizeof(media_columns[0]))) return;

	unsigned w = (unsigned)width, h = (unsigned)height;

	if (w * view->height > h * view->width) w = LV_MAX(1u,h * view->width / view->height);
	else h = LV_MAX(1u,w * view->height / view->width);

	if (!view->buffer || view->buffer->header.w != w || view->buffer->header.h != h)
	{
		lv_draw_buf_t *buffer = lv_draw_buf_create(w,h,LV_COLOR_FORMAT_XRGB8888,LV_STRIDE_AUTO);

		if (!buffer) return;

		lv_draw_buf_t *previous = view->buffer;
		view->buffer = buffer;
		lv_canvas_set_draw_buf(canvas,buffer);
		lv_obj_center(canvas);

		if (previous) lv_draw_buf_destroy(previous);

	}

	for (unsigned x = 0; x < w; x++) media_columns[x] = x * view->width / w;

	unsigned last_y = ~0u;
	uint32_t *previous_row = NULL;
	for (unsigned y = 0; y < h; y++)
	{
		unsigned source_y = y * view->height / h;
		uint32_t *destination = (uint32_t *)(view->buffer->data + y * view->buffer->header.stride);
		const uint32_t *source = view->pixels + source_y * view->width;

		if (source_y == last_y) memcpy(destination,previous_row,w * sizeof(*destination));
		else if (w == view->width) memcpy(destination,source,w * sizeof(*destination));
		else
			for (unsigned x = 0; x < w; x++) destination[x] = source[media_columns[x]];

		last_y = source_y;
		previous_row = destination;
	}
	lv_obj_invalidate(canvas);
}

static void ApplicationVideoPresent(lv_obj_t *canvas, const uint32_t *pixels, unsigned width, unsigned height)
{
	CanvasView *view = FindCanvasView(canvas);
	if (!view) return;
	view->pixels = pixels;
	view->width = width;
	view->height = height;
	FitVideo(lv_obj_get_parent(canvas),canvas);
}

static void VideoViewportResize(lv_event_t *event)
{
	lv_obj_t *viewport = lv_event_get_current_target(event);
	lv_obj_t *canvas = lv_event_get_user_data(event);
	if (lv_obj_get_parent(canvas) == viewport) FitVideo(viewport, canvas);
}

static void ApplicationVideoView(lv_obj_t *viewport, lv_obj_t *canvas, bool fullscreen)
{
	if (!FindCanvasView(canvas))
	{
		CanvasView *slot = FindCanvasView(NULL);
		if (!slot) return;
		slot->canvas = canvas;
		lv_obj_add_event_cb(viewport, VideoViewportResize, LV_EVENT_SIZE_CHANGED, canvas);
	}
	if (fullscreen)
	{
		if (fullscreen_canvas && fullscreen_canvas != canvas && media_key_handler)
			media_key_handler(LV_KEY_ESC,false);
		fullscreen_canvas = canvas;
		media_key_handler = NULL;
		for (unsigned i = 0; i < sizeof(app_windows)/sizeof(app_windows[0]); ++i)
		{
			if (app_windows[i].content)
			{
				lv_obj_t *ancestor = viewport;
				while (ancestor && ancestor != app_windows[i].content) ancestor = lv_obj_get_parent(ancestor);
				if (ancestor)
				{
					media_key_handler = app_windows[i].media_keys;
					break;
				}
			}
		}
		if (!media_overlay)
		{
			media_overlay = Box(lv_layer_top(), lv_pct(100), lv_pct(100), 0);
			lv_obj_add_flag(media_overlay, LV_OBJ_FLAG_CLICKABLE);
		}
		lv_obj_remove_flag(media_overlay, LV_OBJ_FLAG_HIDDEN);
		lv_obj_set_parent(canvas, media_overlay);
	}
	else
	{
		if (lv_obj_get_parent(canvas) != viewport) lv_obj_set_parent(canvas, viewport);
		if (fullscreen_canvas == canvas)
		{
			fullscreen_canvas = NULL;
			media_key_handler = NULL;
			lv_obj_add_flag(media_overlay, LV_OBJ_FLAG_HIDDEN);
		}
	}
	lv_obj_update_layout(canvas);
	FitVideo(lv_obj_get_parent(canvas), canvas);
}

static void ApplicationMediaKeys(lv_obj_t *content, bool (*handler)(uint32_t, bool))
{
	for (unsigned i = 0; i < sizeof(app_windows)/sizeof(app_windows[0]); ++i)
		if (app_windows[i].content == content) app_windows[i].media_keys = handler;
}

static bool GestureNavigateDrawer(uint32_t key);

static DesktopWindow *FrontWindow(void)
{
	DesktopWindow *windows[] = { &browser, &prefs, &notes, &web, &mime_editor,
		&app_windows[0], &app_windows[1], &app_windows[2], &app_windows[3] };
	DesktopWindow *front = NULL;
	for (unsigned i = 0; i < sizeof(windows) / sizeof(windows[0]); ++i)
	{
		DesktopWindow *window = windows[i];
		if (window->frame && !lv_obj_has_flag(window->frame, LV_OBJ_FLAG_HIDDEN) &&
			(!front || lv_obj_get_index(window->frame) > lv_obj_get_index(front->frame)))
			front = window;
	}
	return front;
}

/* The allowlist entry for the application currently in front, or GA_COUNT
 * when the front window is not one of the listed applications. */
static unsigned FrontGestureApp(void)
{
	if (media_overlay && !lv_obj_has_flag(media_overlay, LV_OBJ_FLAG_HIDDEN) && media_key_handler)
	{
		for (unsigned i = 0; i < sizeof(app_windows) / sizeof(app_windows[0]); ++i)
			if (app_windows[i].media_keys == media_key_handler)
				return GestureAppForTitle(app_windows[i].title_label ?
					lv_label_get_text(app_windows[i].title_label) : NULL);
	}
	DesktopWindow *front = FrontWindow();
	if (!front || !front->title_label) return GA_COUNT;
	return GestureAppForTitle(lv_label_get_text(front->title_label));
}

static bool DispatchMediaKey(uint32_t key, bool repeat, bool gesture)
{
	if (media_overlay && !lv_obj_has_flag(media_overlay, LV_OBJ_FLAG_HIDDEN) && media_key_handler)
		return media_key_handler(key, repeat);
	if (menu && !lv_obj_has_flag(menu, LV_OBJ_FLAG_HIDDEN)) return false;

	DesktopWindow *front = FrontWindow();
	if (gesture && front == &browser) return GestureNavigateDrawer(key);
	if (!front || !front->media_keys) return false;

	lv_obj_t *focused = lv_group_get_focused(lv_group_get_default());

	if (!gesture && focused && lv_obj_has_class(focused, &lv_textarea_class)) return false;
	return front->media_keys(key, repeat);
}

bool WB_DesktopKey(uint32_t key, bool repeat)
{
	if(BrowserViewKey(key))return true;
	return DispatchMediaKey(key, repeat, false);
}

static lv_obj_t *application_pointer_canvas;

static bool ApplicationCanvasPointer(lv_obj_t *canvas,int32_t *x,int32_t *y,int *down)
{
	application_pointer_canvas = canvas;
	WB_LVGLPointer(x,y,down);
	if (!canvas || (fullscreen_canvas && fullscreen_canvas != canvas))
	{
		WB_LVGLHideCursor(false);
		return false;
	}
	lv_point_t point = {*x,*y};
	lv_obj_t *layer = fullscreen_canvas == canvas ? media_overlay : lv_screen_active();
	bool inside = lv_indev_search_obj(layer,&point) == canvas;
	WB_LVGLHideCursor(inside);
	if (!inside) return false;
	lv_area_t area;
	lv_obj_get_coords(canvas,&area);
	*x -= area.x1;
	*y -= area.y1;
	CanvasView *view = FindCanvasView(canvas);
	if (view && view->width && view->height)
	{
		*x = *x * view->width / lv_area_get_width(&area);
		*y = *y * view->height / lv_area_get_height(&area);
	}
	if (*down)
	{
		lv_group_t *group = lv_group_get_default();
		if (!lv_obj_get_group(canvas)) lv_group_add_obj(group,canvas);
		if (lv_group_get_focused(group) != canvas) lv_group_focus_obj(canvas);
	}
	if (WB_LVGLRightButton()) *down |= 2;
	return true;
}

static const ApplicationHost application_host = {
	.version       = APPLICATION_ABI,
	.size          = sizeof(ApplicationHost),
	.window        = ApplicationWindow,
	.show_window   = ShowApplicationWindow,
	.log           = uart_puts,
	.mime_type     = ApplicationMimeType,
	.file_handler  = ApplicationFileHandler,
	.video_view    = ApplicationVideoView,
	.media_keys    = ApplicationMediaKeys,
	.video_present = ApplicationVideoPresent,
	.canvas_pointer = ApplicationCanvasPointer,
	.ui = {
#define APP_UI_EXPORT(name) .name = name,
		APPLICATION_UI_FUNCTIONS(APP_UI_EXPORT)
#undef APP_UI_EXPORT
	}
};

static void OpenModPlayer(lv_event_t *event)
{(void)event;HideMenu();RequestApplication(0,NULL);}


static void OpenMp3Player(lv_event_t *event)
{(void)event;HideMenu();RequestApplication(1,NULL);}

static void OpenVideoPlayer(lv_event_t *event)
{(void)event;HideMenu();RequestApplication(2,NULL);}



static void OpenWeb(lv_event_t *e)
{
	(void)e;
	HideMenu();
	uart_puts("Workbench: opening SpiceNet\r\n");
	Window(&web,"SpiceNet",72,48,ScreenWidth()-88,WindowBottom(&web,52)-48);
	BrowserViewCreate(web.content);
}

static Task_t voice_task = {.tc_Name = "VoiceControl"};
static _Alignas(65536) uint8_t voice_stack[65536];
static unsigned voice_enabled, voice_event, voice_failed, gesture_requested, mic_events, first_clap;
static lv_obj_t *voice_badge, *mic_indicator, *camera_indicator;
static bool mic_ready, mic_seen, mic_signal, mic_sounded, camera_failed;
static uint32_t mic_last_sound;
static uint32_t voice_badge_start;

/* Set by the whisper worker just before VOICE_COMMAND; the Preferences record
 * maps it to the desktop action to execute. */
static unsigned voice_command;
static VoicePrefsRecord voice_prefs;
static unsigned voice_prefs_loaded, voice_prefs_file_ok;

/* Gesture Control preferences: enable the camera gestures, decide whether
 * voice control may start the camera, restrict gestures to listed
 * applications and bind each gesture to a task. */
static GesturePrefsRecord gesture_prefs;
static unsigned gesture_prefs_loaded, gesture_prefs_file_ok;

static int VoiceEnabled(void)
{
	/* The microphone never runs unless the user enabled voice control in
	 * Preferences; turning the switch off also silences an active session. */
	if (!voice_prefs.enabled) return VOICE_OFF;
	return __atomic_load_n(&voice_enabled,__ATOMIC_ACQUIRE);
}


static unsigned VoiceCommandGet(void)
{
	return __atomic_load_n(&voice_command,__ATOMIC_ACQUIRE);
}

static void VoiceSetCommand(unsigned command)
{
	__atomic_store_n(&voice_command,command,__ATOMIC_RELEASE);
}

static void VoiceNotify(enum VoiceEvent event)
{
	if (event == VOICE_DOUBLE_CLAP) __atomic_store_n(&gesture_requested,1,__ATOMIC_RELEASE);
	else if (event == VOICE_FIRST_CLAP) __atomic_store_n(&first_clap,1,__ATOMIC_RELEASE);
	else if (event == VOICE_MIC_QUIET || event == VOICE_MIC_SOUND || event == VOICE_MIC_SILENT)
		__atomic_fetch_or(&mic_events,event == VOICE_MIC_SOUND ? 7u :
			event == VOICE_MIC_QUIET ? 3u : 1u,__ATOMIC_RELEASE);
	else if (event == VOICE_DECODING)
	{
		unsigned empty = 0;
		__atomic_compare_exchange_n(&voice_event,&empty,event,false,__ATOMIC_RELEASE,__ATOMIC_RELAXED);
	}
	else __atomic_store_n(&voice_event,event,__ATOMIC_RELEASE);
}

static void VoiceWorker(void)
{
	static const VoiceHost host = {VoiceEnabled,VoiceNotify,VoiceCommandGet};
	ProgramLibrary_t *program = (ProgramLibrary_t *)OpenLibrary(PROGRAM_LIBRARY_NAME,PROGRAM_LIBRARY_VERSION);
	if(program)
	{
		int error;
		int (*entry)(int,char **) = program->Load("/System/whisper",&error);
		CloseLibrary(&program->library);
		if(entry) entry(0,(char **)&host);
	}
	VoiceNotify(VOICE_UNAVAILABLE);
}

static void VoiceBadge(const char *message)
{
	if(!voice_badge)
	{
		voice_badge = lv_label_create(lv_layer_top());
		lv_obj_set_style_bg_opa(voice_badge,LV_OPA_COVER,0);
		lv_obj_set_style_pad_all(voice_badge,12,0);
		lv_obj_set_style_radius(voice_badge,8,0);
		lv_obj_set_style_text_color(voice_badge,lv_color_hex(0xffffff),0);
		lv_obj_align(voice_badge,LV_ALIGN_TOP_MID,0,46);
	}
	lv_obj_set_style_bg_color(voice_badge,lv_color_hex(0x285bb0),0);
	lv_label_set_text(voice_badge,message);
	lv_obj_remove_flag(voice_badge,LV_OBJ_FLAG_HIDDEN);
	lv_obj_move_foreground(voice_badge);
	voice_badge_start = lv_tick_get();
}

static void EndVoiceFlash(lv_timer_t *timer)
{
	lv_obj_delete(lv_timer_get_user_data(timer));
}

static void VoiceFlash(void)
{
	lv_obj_t *flash = Box(lv_layer_top(),lv_pct(100),lv_pct(100),0x326cf0);
	lv_obj_remove_flag(flash,LV_OBJ_FLAG_CLICKABLE);
	lv_obj_remove_flag(flash,LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(flash,LV_OPA_30,0);
	lv_timer_t *timer = lv_timer_create(EndVoiceFlash,120,flash);
	if(timer) lv_timer_set_repeat_count(timer,1);
	else lv_obj_delete(flash);
}

static GestureService gestures;
static uint32_t gesture_start;
static bool gesture_manual, gesture_hand_seen;
#define GESTURE_WAIT_MS 15000u
#define GESTURE_ACTIVE_MS 30000u
static bool ChangeMasterVolume(enum VoiceEvent action);

/* Map a recognized speaking gesture back to its Preferences row. */
static unsigned GestureIdForAction(GestureAction action)
{
	switch (action)
	{
		case GESTURE_PREVIOUS:    return GS_LEFT_SWIPE;
		case GESTURE_NEXT:        return GS_RIGHT_SWIPE;
		case GESTURE_CAST:        return GS_UP_SWIPE;
		case GESTURE_UNCAST:      return GS_DOWN_SWIPE;
		case GESTURE_PLAY_PAUSE:  return GS_PALM;
		case GESTURE_MUTE:        return GS_FIST;
		case GESTURE_LOUDER:      return GS_CLOCKWISE;
		case GESTURE_QUIETER:     return GS_ANTICLOCKWISE;
		default:                  return GS_COUNT;
	}
}

/* Run one gesture task. `gesture` is the triggered GestureId (for the camera
 * cast toggle message); `spoken` is a voice-command swipe. */
static const char *RunGestureTask(unsigned task, unsigned gesture, bool spoken)
{
	switch (task)
	{
		case GT_PREVIOUS:
			return DispatchMediaKey(APP_MEDIA_PREVIOUS,false,true) ?
				"Previous item" : "No previous item in the front window";
		case GT_NEXT:
			return DispatchMediaKey(APP_MEDIA_NEXT,false,true) ?
				"Next item" : "No next item in the front window";
		case GT_PLAY_PAUSE:
			return DispatchMediaKey(APP_MEDIA_PLAY_PAUSE,false,true) ?
				"Playback toggled" : "No active player";
		case GT_VOLUME_UP:
		case GT_VOLUME_DOWN:
		case GT_MUTE:
			return ChangeMasterVolume(task == GT_MUTE ? VOICE_MUTE :
				task == GT_VOLUME_UP ? VOICE_VOLUME_UP : VOICE_VOLUME_DOWN) ?
				(task == GT_MUTE ? "Audio muted" :
				 task == GT_VOLUME_UP ? "Volume up" : "Volume down") : "Audio output unavailable";
		case GT_CAST_ON:
		case GT_CAST_OFF:
			if (!gestures.open) return "Start gestures before changing casting";
			if (!GestureMirror(&gestures,task == GT_CAST_ON))
				return "Casting requires a configured external display";
			return task == GT_CAST_ON ? "External display on" : "External display off";
		case GT_OPEN_BROWSER:
			OpenWeb(NULL);
			return "Opening SpiceNet";
		case GT_OPEN_NOTEPAD:
			OpenNotes(NULL);
			return "Opening Notepad";
		case GT_STOP_GESTURES:
			GestureStop(&gestures);
			camera_failed = false;
			gesture_manual = false;
			return "Camera off";
		default:
			return NULL;
	}
}

static void HandleGesture(GestureAction action, bool spoken)
{
	unsigned gesture = GestureIdForAction(action);
	if (gesture >= GS_COUNT) return;
	const char *label = GestureName(gesture);
	const char *message;
	if (!spoken)
	{
		/* The camera gestures only act when enabled in Preferences and, for an
		 * allowlist, when the front window is a listed application. */
		if (!gesture_prefs.enabled) return;
		if (!GestureAppAllowed(FrontGestureApp(), &gesture_prefs))
		{
			uart_puts("GestureControl: ");
			uart_puts(label);
			uart_puts(" ignored · application not in the gesture list\r\n");
			return;
		}
	}
	/* Spoken swipes and camera gestures both follow the Preferences mapping; a
	 * fresh record resolves to the built-in task. */
	unsigned task = GestureTaskFor(gesture, &gesture_prefs);
	message = RunGestureTask(task, gesture, spoken);
	if (!message) return;
	uart_puts(spoken ? "VoiceControl: " : "GestureControl: ");
	uart_puts(label);
	uart_puts(" -> ");
	uart_puts(message);
	uart_puts("\r\n");
	VoiceBadge(message);
}

static void SetVoiceIndicator(lv_obj_t *label, const char *text)
{
	if (label && strcmp(lv_label_get_text(label),text))
		lv_label_set_text(label,text);
}

static void RefreshVoiceIndicators(void)
{
	const char *mic = "Mic off";
	if (voice_failed) mic = "Mic error";
	else if (VoiceEnabled())
	{
		if (!mic_ready) mic = "Mic starting";
		else if (!mic_seen) mic = "Mic no input";
		else if (!mic_signal) mic = "Mic silent";
		else if (mic_sounded && lv_tick_elaps(mic_last_sound) < 900) mic = "Mic sound";
		else mic = "Mic listening";
	}
	SetVoiceIndicator(mic_indicator,mic);
	const char *camera = camera_failed ? "Cam error" : "Cam off";
	if (gestures.open)
	{
		static const char *const hand[] = {
			[CAMERA_HAND_UNKNOWN] = "Cam live",
			[CAMERA_HAND_MISSING] = "Cam no hand",
			[CAMERA_HAND_TRACKED] = "Cam hand",
			[CAMERA_HAND_POINTING] = "Cam pointing",
			[CAMERA_HAND_PALM] = "Cam palm",
			[CAMERA_HAND_FIST] = "Cam fist"
		};
		camera = gestures.calibrated ? hand[gestures.hand_status] : "Cam waiting";
	}
	SetVoiceIndicator(camera_indicator,camera);
}

static void StartGestureCamera(bool manual)
{
	camera_failed = false;
	if (gestures.open)
	{
		VoiceBadge("Gesture camera already active");
		return;
	}
	/* Gesture control is opt-in via Preferences. The top-bar Cam button is a
	 * manual override; voice/clap starts require the Voice link option. */
	if (!manual && !gesture_prefs.enabled)
	{
		uart_puts("GestureControl: disabled in Preferences\r\n");
		VoiceBadge("Enable Gesture control in Preferences first");
		return;
	}
	if (GestureStart(&gestures))
	{
		gesture_manual = manual;
		gesture_hand_seen = false;
		gesture_start = lv_tick_get();
		VoiceBadge("Waiting for camera");
	}
	else
	{
		camera_failed = true;
		uart_puts("GestureControl: could not open camera.device\r\n");
		VoiceBadge("Gesture camera unavailable");
	}
}

static void ToggleGestureCamera(lv_event_t *event)
{
	(void)event;
	HideMenu();
	if (gestures.open)
	{
		GestureStop(&gestures);
		camera_failed = false;
		uart_puts("GestureControl: camera stopped from the top bar\r\n");
		VoiceBadge("Camera off");
	}
	else
	{
		uart_puts("GestureControl: camera requested from the top bar\r\n");
		StartGestureCamera(true);
	}
	RefreshVoiceIndicators();
}

/* Run the desktop action bound to a recognized voice command. Shared by the
 * live voice path and the Preferences test buttons. */
static void ExecuteVoiceAction(unsigned action)
{
	if (action == VOA_NONE) return;
	if (action == VOA_OPEN_BROWSER || action == VOA_OPEN_NOTEPAD)
	{
		if(media_overlay && !lv_obj_has_flag(media_overlay,LV_OBJ_FLAG_HIDDEN) && media_key_handler)
			media_key_handler(LV_KEY_ESC,false);
		if(action == VOA_OPEN_NOTEPAD)
		{
			OpenNotes(NULL);
			uart_puts("VoiceControl: open notepad\r\n");
			VoiceBadge("Opening Notepad");
		}
		else
		{
			OpenWeb(NULL);
			uart_puts("VoiceControl: open browser\r\n");
			VoiceBadge("Opening SpiceNet");
		}
		return;
	}
	if (action == VOA_VOLUME_UP || action == VOA_VOLUME_DOWN ||
		action == VOA_MUTE || action == VOA_UNMUTE)
	{
		enum VoiceEvent volume = action == VOA_VOLUME_UP ? VOICE_VOLUME_UP :
			action == VOA_VOLUME_DOWN ? VOICE_VOLUME_DOWN :
			action == VOA_MUTE ? VOICE_MUTE : VOICE_UNMUTE;
		const char *message = action == VOA_VOLUME_UP ? "Volume up" :
			action == VOA_VOLUME_DOWN ? "Volume down" :
			action == VOA_MUTE ? "Audio muted" : "Audio unmuted";
		if (ChangeMasterVolume(volume))
		{
			uart_puts("VoiceControl: ");
			uart_puts(message);
			uart_puts("\r\n");
			VoiceBadge(message);
		}
		else VoiceBadge("Audio output unavailable");
		return;
	}
	if (action == VOA_PLAY_PAUSE)
	{
		VoiceBadge(DispatchMediaKey(APP_MEDIA_PLAY_PAUSE,false,true) ?
			"Playback toggled" : "No active media player");
		return;
	}
	if (action == VOA_STOP_GESTURES)
	{
		GestureStop(&gestures);
		camera_failed = false;
		uart_puts("GestureControl: camera stopped by voice command\r\n");
		VoiceBadge("Camera off");
		return;
	}
	if (action == VOA_START_GESTURES)
	{
		if (!gesture_prefs.enabled || !gesture_prefs.voice_link)
		{
			uart_puts("GestureControl: voice activation disabled in Preferences\r\n");
			VoiceBadge("Voice cannot start gestures · enable the link in Preferences");
			return;
		}
		uart_puts("GestureControl: voice activation requested\r\n");
		StartGestureCamera(false);
		return;
	}
	if (action >= VOA_SWIPE_LEFT && action <= VOA_SWIPE_DOWN)
	{
		static const GestureAction direction[] = {
			GESTURE_PREVIOUS,GESTURE_NEXT,GESTURE_CAST,GESTURE_UNCAST
		};
		HandleGesture(direction[action - VOA_SWIPE_LEFT],true);
	}
}

static void VoiceTimer(lv_timer_t *timer)
{
	(void)timer;
	unsigned event = __atomic_exchange_n(&voice_event,0,__ATOMIC_ACQ_REL);
	unsigned requested = __atomic_exchange_n(&gesture_requested,0,__ATOMIC_ACQ_REL);
	unsigned input = __atomic_exchange_n(&mic_events,0,__ATOMIC_ACQ_REL);
	unsigned single = __atomic_exchange_n(&first_clap,0,__ATOMIC_ACQ_REL);
	if (input && VoiceEnabled())
	{
		if (!mic_seen) uart_puts("VoiceControl: microphone receiving samples\r\n");
		mic_seen = true;
		if (input & 2)
		{
			if (!mic_signal) uart_puts("VoiceControl: microphone signal detected\r\n");
			mic_signal = true;
		}
		if (input & 4)
		{
			mic_sounded = true;
			mic_last_sound = lv_tick_get();
		}
	}
	if (gestures.open)
	{
		uint32_t limit = gestures.calibrated ? GESTURE_ACTIVE_MS : GESTURE_WAIT_MS;
		if (lv_tick_elaps(gesture_start) >= limit)
		{
			camera_failed = !gestures.calibrated;
			bool no_hand = gestures.host_recognition && !gesture_hand_seen && !camera_failed;
			GestureStop(&gestures);
			uart_puts(camera_failed ? "GestureControl: timed out waiting for a camera frame\r\n" :
				no_hand ? "GestureControl: camera session ended without a detected hand\r\n" :
				"GestureControl: camera session ended\r\n");
			VoiceBadge(camera_failed ? "Camera received no frames" :
				no_hand ? "No hand detected · check camera framing" :
				"Gesture session ended · click Cam to restart");
		}
		else
		{
			unsigned calibrated = gestures.calibrated;
			GestureAction action = GesturePoll(&gestures);
			if (!calibrated && gestures.calibrated)
			{
				gesture_start = lv_tick_get();
				uart_puts(gestures.host_recognition ? "GestureControl: first camera frame received (MediaPipe)\r\n" :
					"GestureControl: first camera frame received (guest recognizer)\r\n");
				VoiceBadge("Camera live · gestures active for 30 seconds");
			}
			if (!gesture_hand_seen && gestures.hand_status >= CAMERA_HAND_TRACKED)
			{
				gesture_hand_seen = true;
				uart_puts("GestureControl: MediaPipe is tracking a hand\r\n");
			}
			HandleGesture(action,false);
		}
	}
	if(event == VOICE_UNAVAILABLE)
	{
		if (!gesture_manual) GestureStop(&gestures);
		voice_failed = 1;
		__atomic_store_n(&voice_enabled,0,__ATOMIC_RELEASE);
		VoiceBadge("Voice control unavailable");
	}
	else if (event == VOICE_HOST_UNAVAILABLE && VoiceEnabled() == VOICE_SPEECH)
	{
		__atomic_store_n(&voice_enabled,VOICE_OFF,__ATOMIC_RELEASE);
		uart_puts("VoiceControl: host speech unavailable\r\n");
		VoiceBadge("Host speech unavailable · check the feeder terminal");
	}
	else if (event == VOICE_MODEL_UNAVAILABLE && VoiceEnabled() == VOICE_SPEECH)
	{
		__atomic_store_n(&voice_enabled,VOICE_OFF,__ATOMIC_RELEASE);
		VoiceBadge("Speech model unavailable. Clap Gestures is available.");
	}
	else if(VoiceEnabled())
	{
		if(event == VOICE_READY)
		{
			mic_ready = true;
			uart_puts("VoiceControl: ready\r\n");
			VoiceBadge(VoiceEnabled() == VOICE_CLAPS ? "Clap twice for gestures" : "Say Hey Spice, Hi Spice or Okay Spice");
		}
		if(event == VOICE_WAKE)
		{
			WB_DesktopInput();
			VoiceFlash();
			uart_puts("VoiceControl: wake phrase recognized\r\n");
			VoiceBadge("Spice heard you · say a command");
			lv_obj_set_style_bg_color(voice_badge,lv_color_hex(0x326cf0),0);
		}
		if(event == VOICE_COMMAND)
		{
			unsigned command = VoiceCommandGet();
			unsigned action = VoiceActionFor(command,&voice_prefs);
			if(action == VOA_NONE)
			{
				uart_puts("VoiceControl: command disabled in Preferences\r\n");
				VoiceBadge("That voice command is disabled");
			}
			else ExecuteVoiceAction(action);
		}
		if (event == VOICE_DECODING)
		{
			uart_puts("VoiceControl: decoding speech\r\n");
			VoiceBadge("Checking speech…");
		}
		if (event == VOICE_WAKE_MISSED)
		{
			uart_puts("VoiceControl: wake phrase not recognized\r\n");
			VoiceBadge("Wake phrase not recognized · say Hey Spice or Okay Spice");
		}
		if (event == VOICE_RETRY_COMMAND)
		{
			uart_puts("VoiceControl: command unclear; still listening\r\n");
			VoiceBadge("Command unclear · try again");
		}
		if (event == VOICE_COMMAND_MISSED)
			VoiceBadge("Command not recognized · say Hey Spice to try again");
		if(event == VOICE_IDLE && voice_badge) lv_obj_add_flag(voice_badge,LV_OBJ_FLAG_HIDDEN);
		if (single && !requested && !gestures.open)
		{
			uart_puts("GestureControl: first clap detected\r\n");
			VoiceBadge("Clap detected · clap twice to activate camera");
		}
		if (requested && VoiceEnabled() == VOICE_CLAPS && !gestures.open)
		{
			if (!gesture_prefs.voice_link)
			{
				uart_puts("GestureControl: double clap ignored · voice link disabled\r\n");
				VoiceBadge("Voice cannot start gestures · enable the link in Preferences");
			}
			else
			{
				uart_puts("GestureControl: double clap detected\r\n");
				StartGestureCamera(false);
			}
		}
	}
	RefreshVoiceIndicators();
	if(voice_badge && !lv_obj_has_flag(voice_badge,LV_OBJ_FLAG_HIDDEN) && lv_tick_elaps(voice_badge_start) >= 7000u)
		lv_obj_add_flag(voice_badge,LV_OBJ_FLAG_HIDDEN);
}

static void VoiceStop(void)
{
	__atomic_store_n(&voice_enabled,0,__ATOMIC_RELEASE);
	if (!gesture_manual) GestureStop(&gestures);
	camera_failed = false;
	RefreshVoiceIndicators();
}

static void ToggleVoice(lv_event_t *e)
{
	unsigned mode = lv_event_get_user_data(e) ? VOICE_CLAPS : VOICE_SPEECH;
	HideMenu();
	static bool started;
	if (!voice_prefs.enabled)
	{
		uart_puts("VoiceControl: disabled in Preferences\r\n");
		VoiceBadge("Enable Voice control in Preferences first");
		return;
	}
	if(VoiceEnabled() == (int)mode)
	{
		__atomic_store_n(&voice_enabled,0,__ATOMIC_RELEASE);
		if (!gesture_manual) GestureStop(&gestures);
		camera_failed = false;
		RefreshVoiceIndicators();
		VoiceBadge("Microphone off");
		return;
	}
	if(voice_failed)
	{
		VoiceBadge("Voice control unavailable");
		return;
	}
	mic_ready = mic_seen = mic_signal = mic_sounded = false;
	__atomic_store_n(&mic_events,0,__ATOMIC_RELEASE);
	__atomic_store_n(&voice_enabled,mode,__ATOMIC_RELEASE);
	RefreshVoiceIndicators();
	if(!started)
	{
		started = AddTask(&voice_task,VoiceWorker,voice_stack,sizeof(voice_stack),1);
		if(!started)
		{
			__atomic_store_n(&voice_enabled,0,__ATOMIC_RELEASE);
			RefreshVoiceIndicators();
			VoiceBadge("Voice control unavailable");
			return;
		}
		VoiceBadge("Starting voice control…");
	}
	else VoiceBadge(VoiceEnabled() == VOICE_CLAPS ? "Clap twice for gestures" : "Say Hey Spice, Hi Spice or Okay Spice");
}

static void Geometry(lv_event_t *e)
{
	DesktopWindow *w = lv_event_get_user_data(e);
	lv_obj_set_height(w->content, lv_obj_get_height(w->frame) - 44);
}

static void HideMenu(void)
{
	if (menu) lv_obj_add_flag(menu, LV_OBJ_FLAG_HIDDEN);
}

static void Up(lv_event_t *e)
{
	(void)e;
	size_t n = lv_strlen(path);
	while (n > 1 && path[n - 1] != '/') path[--n] = 0;
	if (n > 1) path[n - 1] = 0;
	ReadDirectory();
}

static int JoinPath(char *out, size_t size, const char *name)
{
	int n = lv_snprintf(out, size, "%s%s%s", path, lv_strcmp(path,"/") ? "/" : "", name);
	return n >= 0 && (size_t)n < size;
}

static void OpenEntry(const SpiceFSFileInfo_t *entry)
{
	char target[64];
	if (!JoinPath(target, sizeof(target), entry->name))
	{
		lv_label_set_text(status_label, "Path exceeds filesystem limit");
		return;
	}

	if(!entry->is_directory)
	{
		const WB_Association *association = WB_AssociationsFind(file_associations,target);
		const char *program = association ? association->program : entry->name;
		if (!strcasecmp(program,"LureGame"))
		{
			RequestApplication(3,NULL);
			return;
		}
		if (association ? (!strcasecmp(association->mime,"application/wasm") ||
			!strcasecmp(program,"WasmRun")) : Suffix(target,"wasm"))
		{
			const char *args[] = {target};
			wb_launch_wasm(dos,target,1,args);
			return;
		}

		if(!strcasecmp(program,"VideoPlayer")||!strcasecmp(program,"/VideoPlayer"))
		{
			RequestApplication(2,association ? target : NULL);
			return;
		}
		if(!strcasecmp(program,"MP3Player")||!strcasecmp(program,"/MP3Player"))
		{
			RequestApplication(1,association ? target : NULL);
			return;
		}
		if(!strcasecmp(program,"MODPlayer")||!strcasecmp(program,"/MODPlayer"))
		{
			RequestApplication(0,association ? target : NULL);
			return;
		}
		if(association && strcasecmp(program,"Notes"))
		{
			lv_label_set_text(status_label,"Associated program is not an installed Workbench application.");
			return;
		}
	}

	if (entry->is_directory)
	{
		lv_strlcpy(path, target, sizeof(path));
		ReadDirectory();
	}
	else
	{
		OpenNotes(NULL);
		PreviewFile(target);
	}
}

static int Suffix(const char *text,const char *extension)
{
	const char *dot = strrchr(text,'.');

	if(!dot)return 0;

	dot++;
	while(*dot && *extension)
	{
		unsigned a = *dot++,b = *extension++;

		if(a >= 'A' && a <= 'Z') a += 32;
		if(a != b)return 0;
	}
	return !*dot && !*extension;
}

typedef struct FileIconData {
	lv_image_dsc_t image;
	uint32_t pixels[1024];
} FileIconData;

static const lv_image_dsc_t *default_file_icons[] = {
	&native_unknown_image,
	&native_drawer_image,
	&native_text_image,
	&native_mod_image,
	&native_audio_image,
	&native_video_image,
	&native_picture_image,
	&native_archive_image,
	&native_document_image,
	&native_web_image,
	&native_program_image,
	&native_trash_image
};

static const lv_image_dsc_t *FileIcon(const SpiceFSFileInfo_t *entry)
{
	if(entry->is_directory)return !strcmp(path,"/") && !strcmp(entry->name,"Trash") ? default_file_icons[11] : default_file_icons[1];

	const WB_Association *a = WB_AssociationsFind(file_associations,entry->name);
	const char *mime = a ? a->mime : "";

	if(!strcmp(mime,"audio/x-mod")||!strcmp(mime,"audio/mod")||Suffix(entry->name,"mod")) 
		return default_file_icons[3];
	if(!strncmp(mime,"audio/",6)||Suffix(entry->name,"mp3")||Suffix(entry->name,"wav")||Suffix(entry->name,"ogg"))
		return default_file_icons[4];
	if(!strncmp(mime,"video/",6)||Suffix(entry->name,"mpg")||Suffix(entry->name,"mpeg")||Suffix(entry->name,"avi")||Suffix(entry->name,"mp4"))
		return default_file_icons[5];
	if(!strncmp(mime,"image/",6)||Suffix(entry->name,"png")||Suffix(entry->name,"jpg")||Suffix(entry->name,"jpeg")||Suffix(entry->name,"gif")||Suffix(entry->name,"iff"))
		return default_file_icons[6];
	if(!strcmp(mime,"application/zip")||!strcmp(mime,"application/gzip")||!strcmp(mime,"application/x-lha")||!strcmp(mime,"application/x-tar")||Suffix(entry->name,"zip")||Suffix(entry->name,"lha")||Suffix(entry->name,"lzh")||Suffix(entry->name,"gz")||Suffix(entry->name,"tar"))
		return default_file_icons[7];
	if(!strcmp(mime,"text/html")||Suffix(entry->name,"html")||Suffix(entry->name,"htm"))
		return default_file_icons[9];
	if(!strcmp(mime,"application/pdf")||!strcmp(mime,"application/msword")||!strncmp(mime,"application/vnd.",16)||Suffix(entry->name,"pdf")||Suffix(entry->name,"odt")||Suffix(entry->name,"doc"))
		return default_file_icons[8];
	if(!strncmp(mime,"text/",5)||Suffix(entry->name,"txt")||Suffix(entry->name,"md")||Suffix(entry->name,"c")||Suffix(entry->name,"h")||Suffix(entry->name,"prefs"))
		return default_file_icons[2];
	if(!strcmp(mime,"application/wasm")||Suffix(entry->name,"wasm")||
		!strcmp(mime,"application/x-executable")||!strcmp(mime,"application/x-elf")||Suffix(entry->name,"bin")||!strcmp(entry->name,"MODPlayer")||!strcmp(entry->name,"MP3Player")||!strcmp(entry->name,"VideoPlayer")||!strcmp(entry->name,"Workbench"))
		return default_file_icons[10];
	return default_file_icons[0];
}

static void DockAddFile(const char *fullpath);
#include "async_drawer.inc"
#include "spice_shell.inc"

static void ApplyGeometryChange(DesktopWindow *w)
{
	unsigned pending = w->geometry_pending;
	w->geometry_pending = 0;
	if (!w->frame) return;
	if (pending & 1) lv_obj_set_pos(w->frame,w->pending_x,w->pending_y);
	if (pending & 2) lv_obj_set_size(w->frame,w->pending_w,w->pending_h);
}

static void ApplyWindowGeometry(void)
{
	DesktopWindow *windows[] = {
		&browser, &prefs, &mime_editor, &notes, &web, &move_dialog,
		&app_windows[0], &app_windows[1], &app_windows[2], &app_windows[3]
	};
	for (unsigned i = 0; i < sizeof(windows) / sizeof(windows[0]); ++i)
		ApplyGeometryChange(windows[i]);
	for (unsigned i = 0; i < SHELL_WINDOW_COUNT; ++i)
		ApplyGeometryChange(&shell_sessions[i].window);

	if (browser.frame)
	{
		wb_window_geometry[0] = lv_obj_get_x(browser.frame);
		wb_window_geometry[1] = lv_obj_get_y(browser.frame);
		wb_window_geometry[2] = lv_obj_get_width(browser.frame);
		wb_window_geometry[3] = lv_obj_get_height(browser.frame);
		wb_window_geometry[4] = browser.dragging | (browser.resizing << 1) |
			(lv_obj_has_flag(browser.frame,LV_OBJ_FLAG_HIDDEN) << 2);
	}
}

static void Refresh(lv_event_t *e)
{
	(void)e; ReadDirectory();
}

static void OpenPlace(lv_event_t *event)
{
	const char *target = lv_event_get_user_data(event);
	lv_strlcpy(path, target, sizeof(path));
	ReadDirectory();
}

static void FilePlaces(lv_obj_t *parent)
{
	lv_obj_t *places = Box(parent, 130, lv_pct(100), 0x182237);
	lv_obj_set_flex_flow(places, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(places, 8, 0);
	lv_obj_set_style_pad_row(places, 4, 0);
	lv_obj_t *heading = Label(places, "Locations");
	lv_obj_set_style_text_color(heading, lv_color_hex(0x9baed0), 0);
	static const struct { const char *label, *target; } locations[] = {
		{ "SYS:", "/" }, { "System", "/System" }, { "Trash", "/Trash" }
	};
	for (unsigned i = 0; i < sizeof(locations) / sizeof(locations[0]); i++)
	{
		lv_obj_t *button = Button(places, locations[i].label, 112, OpenPlace,
			(void *)locations[i].target);
		lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
		lv_obj_set_style_bg_opa(button, LV_OPA_30, LV_STATE_PRESSED);
		lv_obj_set_style_border_width(button, 0, 0);
		lv_obj_set_style_text_color(button, lv_color_hex(0xe6eefb), 0);
		lv_obj_align(lv_obj_get_child(button, 0), LV_ALIGN_LEFT_MID, 6, 0);
	}
}

static void OpenFiles(lv_event_t *e)
{
	(void)e;
	HideMenu();
	int exists = browser.frame != NULL;
	bool wide = ScreenWidth() >= 1000 && ScreenHeight() >= 600;
	int width = wide ? ScreenWidth() * 57 / 100 : LV_MIN(448, ScreenWidth() - 32);
	int height = wide ? ScreenHeight() * 72 / 100 : LV_MIN(318, ScreenHeight() - 72);
	Window(&browser, "Desiree", wide ? ScreenWidth() * 38 / 100 : LV_MIN(96, ScreenWidth() - width),
		wide ? ScreenHeight() * 14 / 100 : 56, width, height);
	if(exists)return;
	lv_obj_add_event_cb(browser.frame, Geometry, LV_EVENT_SIZE_CHANGED, &browser);
	lv_obj_set_flex_flow(browser.content, LV_FLEX_FLOW_COLUMN);
	lv_obj_t *toolbar = Box(browser.content, lv_pct(100), 32, 0xc4d6e6);
	GlassSurface(toolbar, true);
	lv_obj_set_style_radius(toolbar, 5, 0);
	lv_obj_set_style_pad_column(toolbar, 4, 0);
	lv_obj_set_style_pad_hor(toolbar, 4, 0);
	lv_obj_set_flex_flow(toolbar, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(toolbar, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	files_up_button=GlassButton(toolbar, "Up", 42, Up);
	GlassButton(toolbar, "Move to...", 80, MoveToDialog);
	GlassButton(toolbar, "Refresh", 66, Refresh);
	path_label = Label(toolbar, path);
	lv_obj_set_flex_grow(path_label, 1);
	lv_label_set_long_mode(path_label, LV_LABEL_LONG_DOT);
	lv_obj_set_style_bg_color(path_label, lv_color_hex(0x121b2d), 0);
	lv_obj_set_style_text_color(path_label, lv_color_hex(0xe6eefb), 0);
	lv_obj_set_style_bg_opa(path_label, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(path_label, 4, 0);
	lv_obj_set_style_pad_all(path_label, 4, 0);
	lv_obj_t *body = Box(browser.content, lv_pct(100), 0, 0x202a41);
	lv_obj_set_flex_grow(body, 1);
	lv_obj_set_flex_flow(body, LV_FLEX_FLOW_ROW);
	if (wide) FilePlaces(body);
	file_list = Box(body, 0, lv_pct(100), 0x202a41);
	lv_obj_set_flex_grow(file_list, 1);
	lv_obj_set_layout(file_list, LV_LAYOUT_NONE);
	lv_obj_set_style_pad_all(file_list, 4, 0);
	lv_obj_set_style_pad_row(file_list, 3, 0);
	lv_obj_add_flag(file_list, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_scroll_dir(file_list, LV_DIR_ALL);
	lv_obj_add_flag(file_list,LV_OBJ_FLAG_PRESS_LOCK);
	lv_obj_add_event_cb(file_list,GridBackground,LV_EVENT_ALL,NULL);
	status_label = Label(browser.content, "");
	lv_obj_set_width(status_label, lv_pct(100));
	lv_label_set_long_mode(status_label, LV_LABEL_LONG_DOT);
	ReadDirectory();
}

static void OpenSystem(lv_event_t *event)
{
	int exists = browser.frame != NULL;
	lv_strlcpy(path,"/",sizeof(path));
	OpenFiles(event);

	if(exists) ReadDirectory();
}

static void OpenTrash(lv_event_t *event)
{
	int exists = browser.frame != NULL;
	lv_strlcpy(path,"/Trash",sizeof(path));
	OpenFiles(event);

	if(exists) ReadDirectory();
}

static void OpenNotes(lv_event_t *e)
{
	WB_LVGLBusy();
	(void)e; 
	HideMenu();
	int exists = notes.frame != NULL;
	Window(&notes, "Notes / file preview", 160, 208, 350, 208);

	if (exists) return;

	lv_obj_add_event_cb(notes.frame, Geometry, LV_EVENT_SIZE_CHANGED, &notes);
	lv_obj_set_flex_flow(notes.content, LV_FLEX_FLOW_COLUMN);
	Label(notes.content, "Editable scratchpad (not saved)");
	note_text = lv_textarea_create(notes.content);
	lv_obj_set_width(note_text, lv_pct(100));
	lv_obj_set_flex_grow(note_text, 1);
	lv_obj_set_style_bg_opa(note_text, LV_OPA_COVER, 0);
	lv_obj_set_style_bg_color(note_text, lv_color_white(), 0);
	lv_obj_set_style_pad_all(note_text, 6, 0);

	/* File previews are already bounded. A textarea character limit forces
	 * LVGL to insert/reflow every character instead of setting text in bulk. */

	lv_textarea_set_max_length(note_text, 0);
	lv_textarea_set_text(note_text, "Welcome to Workbench.\n\nDrag a title bar to move a window.\nUse the lower right handle to resize.\nOpen Files or Preferences from the dock.");
}

static void Theme(lv_event_t *e)
{
	static const uint32_t accents[] = {0x3c7fbe, 0x427d66, 0x695b9d, 0x4b5563};
	static const uint32_t tops[] = {0x27456f, 0x1c4941, 0x3c2d61, 0x303945};
	uint32_t index = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
	accent = accents[index]; desktop_top = tops[index];
	ApplyAppearance();
}

static void Radius(lv_event_t *e)
{
	radius = lv_slider_get_value(lv_event_get_target(e));
	ApplyAppearance();
}

static void Shadows(lv_event_t *e)
{
	shadows = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
	ApplyAppearance();
}

static void DesktopIcons(lv_event_t *e)
{
	int on = lv_obj_has_state(lv_event_get_target(e), LV_STATE_CHECKED);
	for (unsigned i = 0; i < sizeof(icons) / sizeof(icons[0]); i++)
	{
		if (on) lv_obj_remove_flag(icons[i], LV_OBJ_FLAG_HIDDEN);
		else lv_obj_add_flag(icons[i], LV_OBJ_FLAG_HIDDEN);
	}
}

static void Wallpaper(lv_event_t *e)
{
	static const uint32_t colors[] = {0x27456f, 0x153d34, 0x46325e, 0x404040};
	desktop_top = colors[(uintptr_t)lv_event_get_user_data(e)];
	ApplyAppearance();
}

static void Toggle(lv_obj_t *parent, const char *text, int value, lv_event_cb_t callback)
{
	lv_obj_t *o = lv_checkbox_create(parent);
	lv_checkbox_set_text(o, text);
	lv_obj_set_style_pad_all(o, 5, 0);
	lv_obj_set_style_pad_column(o, 6, 0);
	lv_obj_set_style_bg_color(o, lv_color_white(), LV_PART_INDICATOR);
	lv_obj_set_style_bg_color(o, lv_color_hex(accent), LV_PART_INDICATOR | LV_STATE_CHECKED);
	lv_obj_set_style_bg_image_src(o, LV_SYMBOL_OK, LV_PART_INDICATOR | LV_STATE_CHECKED);
	lv_obj_set_style_text_color(o, lv_color_white(), LV_PART_INDICATOR | LV_STATE_CHECKED);
	lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_INDICATOR);
	lv_obj_set_style_border_width(o, 1, LV_PART_INDICATOR);
	lv_obj_set_style_border_color(o, lv_color_hex(0x333333), LV_PART_INDICATOR);
	if (value) lv_obj_add_state(o, LV_STATE_CHECKED);
	lv_obj_add_event_cb(o, callback, LV_EVENT_VALUE_CHANGED, NULL);
}

static void SelectKeymap(lv_event_t *event)
{
	lv_obj_t *dropdown = lv_event_get_target(event);
	unsigned index = lv_dropdown_get_selected(dropdown);
	if(index >= KEYMAP_COUNT)return;
	lv_obj_t *status = lv_event_get_user_data(event);
	int saved = WB_KeymapSetLayout((KeymapLayout)index);
	lv_label_set_text(status,saved ? "Saved for your user account." : "Applied for this session.");
}

static void SelectPanel(lv_event_t *e)
{
	Panel((int)(uintptr_t)lv_event_get_user_data(e));
}

static char associations_path[64];
static lv_obj_t *association_extension,*association_mime,*association_program,*association_status;
static lv_obj_t *association_feedback,*association_list,*association_filter,*association_edit,*association_remove;
static lv_obj_t *association_selected_row;
static const WB_Association *association_selected,*association_editing;
static WB_Associations *association_draft;
static int AssociationsIdentify(void)
{
	MessagePort_t *port = CreateMsgPort();

	if(!port)return 0;

	port->capture_sender_credentials = 1;
	Message_t message = {0};
	uint64_t user,group,app;
	int ok = PutMsg(port,&message) && GetMsg(port) == &message && GetMessageCredentials(&message,&user,&group,&app);
	DeleteMsgPort(port);

	if(ok)lv_snprintf(associations_path,sizeof(associations_path),"/ENVARC/sys/filetypes-%llu.prefs",(unsigned long long)user);
	return ok;
}

static void AssociationsLoad(void)
{
	file_associations = WB_AssociationsParse(WB_DefaultAssociations);

	if(!dos||!AssociationsIdentify())return;

	DOSFile_t *file = dos->OpenFile(associations_path,DOS_MODE_READ);

	if(!file)return;

	int64_t n = dos->SeekFile(file,0,2);

	if(n >= 0 && (uint64_t)n < SIZE_MAX)
	{
		char *text = lv_malloc((size_t)n + 1);

		if(text)
		{
			dos->SeekFile(file,0,0);
			size_t used = 0;
			while(used < (size_t)n)
			{
				int64_t got = dos->ReadFile(file,text + used,n - used);

				if(got <= 0) break;

				used += got;
			}
			text[used] = 0;
			WB_Associations *loaded = used == (size_t)n ? WB_AssociationsParse(text) : NULL;

			if(loaded)
			{
				WB_AssociationsFree(file_associations);
				file_associations = loaded;
			}
			lv_free(text);
		}
	}
	dos->CloseFile(file);
}

static void AssociationFieldStyle(lv_obj_t *field)
{
	lv_obj_set_style_bg_color(field,lv_color_white(),0);
	lv_obj_set_style_bg_opa(field,LV_OPA_COVER,0);
	lv_obj_set_style_border_width(field,1,0);
	lv_obj_set_style_border_color(field,lv_color_hex(0x8894a6),0);
	lv_obj_set_style_radius(field,2,0);
	lv_obj_set_style_pad_left(field,4,0);
	lv_obj_set_style_pad_right(field,4,0);
}

static const char *association_programs[] = {
	"MODPlayer",
	"MP3Player",
	"VideoPlayer",
	"Notes"
};

static const WB_Associations *VisibleAssociations(void)
{
	return association_draft ? association_draft : file_associations;
}

static void HideMIMEEditor(void)
{
	association_editing = NULL;
	if(mime_editor.frame) lv_obj_add_flag(mime_editor.frame, LV_OBJ_FLAG_HIDDEN);
}

static void ResetMIMESelection(void)
{
	association_selected = NULL;
	association_selected_row = NULL;
}

static void CancelMIMEChanges(void)
{
	HideMIMEEditor();
	ResetMIMESelection();
	WB_AssociationsFree(association_draft);
	association_draft = NULL;
}

static void SelectAssociation(lv_event_t *event)
{
	if(association_selected_row) lv_obj_remove_state(association_selected_row, LV_STATE_CHECKED);

	association_selected_row = lv_event_get_target(event);
	association_selected = lv_event_get_user_data(event);
	lv_obj_add_state(association_selected_row, LV_STATE_CHECKED);
	lv_obj_remove_state(association_edit, LV_STATE_DISABLED);
	lv_obj_remove_state(association_remove, LV_STATE_DISABLED);
}

static void UpdateAssociation(int remove)
{
	const WB_Association *original = remove ? association_selected : association_editing;
	const char *previous = original ? original->extension : NULL;
	const char *extension = remove ? previous : lv_textarea_get_text(association_extension);
	const char *mime = remove ? "" : lv_textarea_get_text(association_mime);
	lv_obj_t *status = remove ? association_feedback : association_status;

	if(!extension)return;
	if(*extension == '.')extension++;
	if(!*extension)
	{
		lv_label_set_text(status,"Enter a file extension, such as mp3.");
		return;
	}

	const char *program = remove ? "" : association_programs[lv_dropdown_get_selected(association_program)];
	const WB_Associations *current = VisibleAssociations();
	size_t capacity = (current ? lv_strlen(current->text) : 0) +
	                  lv_strlen(extension) + lv_strlen(mime) + lv_strlen(program) + 128;
	char *text = lv_malloc(capacity);
	if(!text)
	{
		lv_label_set_text(status,"Not enough memory.");
		return;
	}
	size_t used = 0;
	for(const WB_Association *entry = current ? current->head : NULL; entry; entry = entry->next)
	{
		if(!strcasecmp(extension,entry->extension) ||
		   (!remove && previous && !strcasecmp(previous,entry->extension))) continue;
		used += lv_snprintf(text+used,capacity-used,"%s\t%s\t%s\n",entry->extension,entry->mime,entry->program);
	}
	if(!remove)
		used += lv_snprintf(text+used,capacity-used,"%s\t%s\t%s\n",extension,mime,program);
	text[used] = 0;
	WB_Associations *draft = WB_AssociationsParse(text);
	lv_free(text);
	if(!draft)
	{
		lv_label_set_text(status,"Enter an extension, a MIME type such as audio/mpeg, and an application.");
		return;
	}

	ResetMIMESelection();
	WB_AssociationsFree(association_draft);
	association_draft = draft;
	HideMIMEEditor();
	Panel(5);
	lv_label_set_text(association_feedback,"Pending changes");
}

static void ConfirmAssociation(lv_event_t *event)
{
	(void)event;
	UpdateAssociation(0);
}

static void RemoveAssociation(lv_event_t *event)
{
	(void)event;
	UpdateAssociation(1);
}

static void CommitMIMEChanges(lv_event_t *event)
{
	int save = lv_event_get_user_data(event) != NULL;
	if(save)
	{
		const WB_Associations *set = VisibleAssociations();
		const char *text = set ? set->text : "";
		if(!dos || !associations_path[0] || dos->library.version < DOS_REPLACE_LIBRARY_VERSION)
		{
			lv_label_set_text(association_feedback,"Saving is unavailable.");
			return;
		}
		dos->CreateDir("/ENVARC");
		dos->CreateDir("/ENVARC/sys");
		if(dos->ReplaceFile(associations_path,text,lv_strlen(text)) != DOS_OK)
		{
			lv_label_set_text(association_feedback,"Could not save MIME types.");
			return;
		}
		uart_puts("Workbench: file associations saved\r\n");
	}
	if(association_draft)
	{
		WB_AssociationsFree(file_associations);
		file_associations = association_draft;
		association_draft = NULL;
	}
	Panel(5);
	lv_label_set_text(association_feedback,save ? "Saved for your user account." : "Applied for this session.");
}

static void CancelMIMEPanel(lv_event_t *event)
{
	(void)event;
	CancelMIMEChanges();
	lv_obj_add_flag(prefs.frame, LV_OBJ_FLAG_HIDDEN);
}

static lv_obj_t *PreferenceGroupIn(lv_obj_t *parent,const char *title)
{
	lv_obj_t *group = Box(parent, lv_pct(100), LV_SIZE_CONTENT, 0xebeff4);
	lv_obj_set_flex_flow(group, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_border_width(group, 1, 0);
	spiceos_style_bevel(group,false);
	lv_obj_set_style_pad_all(group, 8, 0);
	lv_obj_set_style_pad_row(group, 6, 0);

	lv_obj_t *heading = Label(group, title);
	lv_obj_set_width(heading, lv_pct(100));
	lv_obj_set_style_text_color(heading, lv_color_hex(0x17395a), 0);
	lv_obj_set_style_border_color(heading, lv_color_hex(0x777777), 0);
	lv_obj_set_style_border_width(heading, 1, 0);
	lv_obj_set_style_border_side(heading, LV_BORDER_SIDE_BOTTOM, 0);
	lv_obj_set_style_pad_bottom(heading, 3, 0);
	return group;
}

static lv_obj_t *PreferenceGroup(const char *title)
{
	return PreferenceGroupIn(pref_panel,title);
}

static lv_obj_t *PreferenceRow(lv_obj_t *parent, const char *name)
{
	lv_obj_t *row = Box(parent, lv_pct(100), LV_SIZE_CONTENT, 0xebeff4);
	lv_obj_set_style_bg_opa(row, LV_OPA_TRANSP, 0);
	lv_obj_set_flex_flow(row, LV_FLEX_FLOW_ROW_WRAP);
	lv_obj_set_flex_align(row, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_set_style_pad_column(row, 6, 0);
	lv_obj_set_style_pad_row(row, 4, 0);
	if(name) lv_obj_set_width(Label(row, name), 90);
	return row;
}

static lv_obj_t *MIMEField(lv_obj_t *group,const char *name,const char *placeholder)
{
	lv_obj_t *row = PreferenceRow(group,name);
	lv_obj_t *field = lv_textarea_create(row);
	lv_textarea_set_one_line(field,true);
	lv_textarea_set_placeholder_text(field,placeholder);
	lv_obj_set_width(field,180);
	AssociationFieldStyle(field);
	return field;
}

static void OpenMIMEEditor(lv_event_t *event)
{
	const WB_Association *entry = lv_event_get_user_data(event) ? association_selected : NULL;
	if(lv_event_get_user_data(event) && !entry)return;
	association_editing = entry;
	if(!entry && association_selected_row)
	{
		lv_obj_remove_state(association_selected_row, LV_STATE_CHECKED);
		ResetMIMESelection();
		lv_obj_add_state(association_edit, LV_STATE_DISABLED);
		lv_obj_add_state(association_remove, LV_STATE_DISABLED);
	}

	int exists = mime_editor.frame != NULL;
	int width = ScreenWidth() - 32;
	int height = ScreenHeight() - 64;
	Window(&mime_editor,"SpiceOS - MIME Editor",16,40,width > 440 ? 440 : width,height > 318 ? 318 : height);
	if(!exists)
	{
		lv_obj_add_event_cb(mime_editor.frame, Geometry, LV_EVENT_SIZE_CHANGED, &mime_editor);
		lv_obj_set_flex_flow(mime_editor.content, LV_FLEX_FLOW_COLUMN);
		lv_obj_set_style_pad_all(mime_editor.content, 10, 0);
		lv_obj_set_style_pad_row(mime_editor.content, 8, 0);
		lv_obj_add_flag(mime_editor.content, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_scroll_dir(mime_editor.content, LV_DIR_VER);
	}
	lv_obj_clean(mime_editor.content);
	lv_obj_scroll_to(mime_editor.content,0,0,LV_ANIM_OFF);

	const lv_image_dsc_t *icon = &native_document_image;
	if(entry)
	{
		if(!strncasecmp(entry->mime,"video/",6))icon = &native_video_image;
		else if(!strncasecmp(entry->mime,"audio/",6))icon = &native_audio_image;
		else if(!strncasecmp(entry->mime,"image/",6))icon = &native_picture_image;
	}
	lv_obj_t *preview = Box(mime_editor.content,lv_pct(100),40,0xffffff);
	spiceos_style_bevel(preview,true);
	lv_obj_t *image = lv_image_create(preview);
	lv_image_set_src(image,icon);
	lv_obj_center(image);

	lv_obj_t *type = PreferenceGroupIn(mime_editor.content,"File Type");
	association_mime = MIMEField(type,"MIME type","audio/mpeg");
	association_extension = MIMEField(type,"Extension","mp3");

	lv_obj_t *actions = PreferenceGroupIn(mime_editor.content,"Actions");
	lv_obj_t *row = PreferenceRow(actions,"Application");
	association_program = lv_dropdown_create(row);
	lv_dropdown_set_options(association_program,"MODPlayer\nMP3Player\nVideoPlayer\nNotes");
	AssociationFieldStyle(association_program);
	lv_obj_t *program_list = lv_dropdown_get_list(association_program);
	lv_obj_set_style_bg_color(program_list,lv_color_white(),0);
	lv_obj_set_style_bg_opa(program_list,LV_OPA_COVER,0);
	Label(row,"Double-click");

	row = PreferenceRow(mime_editor.content,NULL);
	Button(row,"OK",92,ConfirmAssociation,NULL);
	Button(row,"Cancel",92,Close,&mime_editor);
	association_status = Label(mime_editor.content,"");
	lv_obj_set_width(association_status,lv_pct(100));

	if(entry)
	{
		lv_textarea_set_text(association_extension,entry->extension);
		lv_textarea_set_text(association_mime,entry->mime);
		for(unsigned i = 0;i < sizeof(association_programs)/sizeof(association_programs[0]);i++)
			if(!strcasecmp(entry->program,association_programs[i]))
				lv_dropdown_set_selected(association_program,i);
	}
}

static int MIMEContains(const char *text,const char *filter)
{
	size_t length = lv_strlen(filter);
	if(!length)return 1;
	for(; *text; text++)
		if(!strncasecmp(text,filter,length))return 1;
	return 0;
}

static int MIMEVisible(const WB_Association *entry,const char *filter)
{
	return MIMEContains(entry->mime,filter) || MIMEContains(entry->extension,filter) ||
	       MIMEContains(entry->program,filter);
}

static int SameMIMEGroup(const WB_Association *a,const WB_Association *b)
{
	size_t length = strchr(a->mime,'/') - a->mime;
	return (size_t)(strchr(b->mime,'/') - b->mime) == length &&
	       !strncasecmp(a->mime,b->mime,length);
}

static lv_obj_t *FlatSelectionRow(lv_obj_t *parent,int height,lv_event_cb_t callback,void *data)
{
	lv_obj_t *row = lv_button_create(parent);
	lv_obj_remove_style_all(row);
	lv_obj_set_size(row,lv_pct(100),height);
	lv_obj_set_style_bg_opa(row,LV_OPA_COVER,LV_STATE_CHECKED);
	lv_obj_set_style_bg_color(row,lv_color_hex(0x4a6b82),LV_STATE_CHECKED);
	lv_obj_set_style_text_color(row,lv_color_white(),LV_STATE_CHECKED);
	lv_obj_set_style_outline_width(row,1,LV_STATE_FOCUS_KEY);
	lv_obj_set_style_outline_color(row,lv_color_hex(0x17395a),LV_STATE_FOCUS_KEY);

	if(callback)lv_obj_add_event_cb(row,callback,LV_EVENT_CLICKED,data);

	return row;
}

static void ToggleMIMEGroup(lv_event_t *event)
{
	lv_obj_t *body = lv_event_get_user_data(event);
	lv_obj_t *heading = lv_event_get_current_target(event);
	lv_obj_t *marker = lv_obj_get_user_data(heading);
	int expand = lv_obj_has_flag(body,LV_OBJ_FLAG_HIDDEN);

	if(expand)lv_obj_remove_flag(body,LV_OBJ_FLAG_HIDDEN);
	else lv_obj_add_flag(body,LV_OBJ_FLAG_HIDDEN);

	lv_label_set_text(marker,expand ? "-" : "+");
}

static void RefreshMIMEList(lv_event_t *event)
{
	(void)event;
	ResetMIMESelection();
	lv_obj_clean(association_list);
	lv_obj_scroll_to_y(association_list,0,LV_ANIM_OFF);
	lv_obj_add_state(association_edit, LV_STATE_DISABLED);
	lv_obj_add_state(association_remove, LV_STATE_DISABLED);

	const WB_Associations *set = VisibleAssociations();
	const char *filter = lv_textarea_get_text(association_filter);
	for(const WB_Association *entry = set ? set->head : NULL; entry; entry = entry->next)
	{
		if(!MIMEVisible(entry,filter))continue;
		const WB_Association *earlier = set->head;
		while(earlier != entry && !(SameMIMEGroup(earlier,entry) && MIMEVisible(earlier,filter)))
			earlier = earlier->next;
		if(earlier != entry)continue;

		lv_obj_t *heading = FlatSelectionRow(association_list,22,NULL,NULL);
		size_t major_length = strchr(entry->mime,'/') - entry->mime;
		int expanded = *filter || (major_length == 5 && !strncasecmp(entry->mime,"video",5));
		lv_obj_t *disclosure = Box(heading,12,12,0xb5b5b5);
		lv_obj_remove_flag(disclosure,LV_OBJ_FLAG_CLICKABLE);
		lv_obj_set_style_border_width(disclosure,1,0);
		lv_obj_set_style_border_color(disclosure,lv_color_hex(0x474747),0);
		lv_obj_align(disclosure,LV_ALIGN_LEFT_MID,6,0);
		lv_obj_t *marker = Label(disclosure,expanded ? "-" : "+");
		lv_obj_center(marker);
		lv_obj_set_user_data(heading,marker);
		lv_obj_t *title = Label(heading,"");
		lv_label_set_text_fmt(title,"%.*s",(int)major_length,entry->mime);
		lv_obj_align(title,LV_ALIGN_LEFT_MID,23,0);

		lv_obj_t *body = Box(association_list,lv_pct(100),LV_SIZE_CONTENT,0xffffff);
		lv_obj_set_style_bg_opa(body,LV_OPA_TRANSP,0);
		lv_obj_set_flex_flow(body,LV_FLEX_FLOW_COLUMN);
		if(!expanded)lv_obj_add_flag(body,LV_OBJ_FLAG_HIDDEN);
		lv_obj_add_event_cb(heading,ToggleMIMEGroup,LV_EVENT_CLICKED,body);

		for(const WB_Association *item = entry; item; item = item->next)
		{
			if(!SameMIMEGroup(item,entry) || !MIMEVisible(item,filter))continue;

			const int row_height = 20;
			lv_obj_t *row = FlatSelectionRow(body,row_height,SelectAssociation,(void *)item);
			const WB_Association *next = item->next;
			while(next && (!SameMIMEGroup(next,entry) || !MIMEVisible(next,filter))) next = next->next;
			lv_obj_t *stem = Box(row,1,next ? row_height : row_height / 2 + 1,0x505050);
			lv_obj_remove_flag(stem,LV_OBJ_FLAG_CLICKABLE);
			lv_obj_align(stem,LV_ALIGN_TOP_LEFT,12,0);
			lv_obj_t *branch = Box(row,11,1,0x505050);
			lv_obj_remove_flag(branch,LV_OBJ_FLAG_CLICKABLE);
			lv_obj_align(branch,LV_ALIGN_LEFT_MID,12,0);
			lv_obj_t *subtype = Label(row,strchr(item->mime,'/')+1);
			lv_obj_set_width(subtype,135);
			lv_label_set_long_mode(subtype,LV_LABEL_LONG_DOT);
			lv_obj_align(subtype,LV_ALIGN_LEFT_MID,28,0);
			lv_obj_t *name = Label(row,item->extension);
			lv_obj_set_width(name,128);
			lv_label_set_long_mode(name,LV_LABEL_LONG_DOT);
			lv_obj_align(name,LV_ALIGN_LEFT_MID,172,0);
		}
	}
	if(!lv_obj_get_child_count(association_list))Label(association_list,"No matching MIME types.");
}

static void RestoreMIMEDefaults(lv_event_t *event)
{
	(void)event;
	WB_Associations *draft = WB_AssociationsParse(WB_DefaultAssociations);
	if(!draft)
	{
		lv_label_set_text(association_feedback,"Not enough memory.");
		return;
	}
	HideMIMEEditor();
	ResetMIMESelection();
	WB_AssociationsFree(association_draft);
	association_draft = draft;
	Panel(5);
}

static void MIMEPanel(void)
{
	lv_obj_t *database = PreferenceGroup("MIME Types Database");
	lv_obj_t *columns = PreferenceRow(database,NULL);
	lv_obj_set_width(Label(columns,"Type"),166);
	Label(columns,"Name");
	association_list = Box(database,lv_pct(100),102,0xffffff);
	lv_obj_set_flex_flow(association_list,LV_FLEX_FLOW_COLUMN);
	lv_obj_add_flag(association_list,LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_scroll_dir(association_list,LV_DIR_VER);
	lv_obj_set_style_border_width(association_list,1,0);
	spiceos_style_bevel(association_list,true);

	lv_obj_t *row = PreferenceRow(database,NULL);
	association_filter = lv_textarea_create(row);
	lv_textarea_set_one_line(association_filter,true);
	lv_textarea_set_placeholder_text(association_filter,"Filter...");
	lv_obj_set_width(association_filter,110);
	AssociationFieldStyle(association_filter);
	lv_obj_add_event_cb(association_filter,RefreshMIMEList,LV_EVENT_VALUE_CHANGED,NULL);
	Button(row,"Add",48,OpenMIMEEditor,NULL);
	association_edit = Button(row,"Edit",48,OpenMIMEEditor,(void *)1);
	association_remove = Button(row,"Remove",65,RemoveAssociation,NULL);
	RefreshMIMEList(NULL);

	row = PreferenceRow(pref_panel,NULL);
	lv_obj_set_flex_align(row,LV_FLEX_ALIGN_SPACE_BETWEEN,LV_FLEX_ALIGN_CENTER,LV_FLEX_ALIGN_CENTER);
	Button(row,"Save",82,CommitMIMEChanges,(void *)1);
	Button(row,"Use",82,CommitMIMEChanges,NULL);
	Button(row,"Cancel",82,CancelMIMEPanel,NULL);
	Button(pref_panel,"Restore defaults",115,RestoreMIMEDefaults,NULL);
	association_feedback = Label(pref_panel,association_draft ? "Pending changes" : "");
	lv_obj_set_width(association_feedback,lv_pct(100));
}

#include "desktop_settings.inc"

static bool ChangeMasterVolume(enum VoiceEvent action)
{
	if (MixerCall(AUDIO_CMD_GET_MASTER,0,0)) return false;
	uint64_t gain = mixer.offset, muted = mixer.length;
	const unsigned step = 6554;
	if (action == VOICE_MUTE) muted = 1;
	else if (action == VOICE_UNMUTE) muted = 0;
	else if (action == VOICE_VOLUME_UP)
	{
		gain = gain + step > 65536 ? 65536 : gain + step;
		muted = 0;
	}
	else gain = gain < step ? 0 : gain - step;
	if (MixerCall(AUDIO_CMD_SET_MASTER,gain,muted)) return false;
	RefreshStatus(NULL);
	return true;
}


static void VideoPlayerPanel(void)
{
	lv_obj_t *playback = PreferenceGroup("Video Playback");
	Label(PreferenceRow(playback, "Format"), "MPEG-1 (.mpg, .mpeg)");
	Label(PreferenceRow(playback, "Viewport"), "Aspect-preserving preview");
	Label(PreferenceRow(playback, "Audio output"), "44.1 kHz stereo");
	Button(playback, "Open Video Player", 146, OpenVideoPlayer, NULL);

	lv_obj_t *controls = PreferenceGroup("Playlist and Transport");
	lv_obj_set_width(Label(controls,
		"Add or remove clips, then play, pause, resume or stop in Video Player. "
		"Use its volume slider to adjust playback."), lv_pct(100));
}

static void MusicPlayerPanel(void)
{
	lv_obj_t *players = PreferenceGroup("Music Players");
	lv_obj_t *row = PreferenceRow(players, "MP3 audio");
	Button(row, "Open MP3 Player", 146, OpenMp3Player, NULL);
	row = PreferenceRow(players, "Tracker modules");
	Button(row, "Open MOD Player", 146, OpenModPlayer, NULL);

	lv_obj_t *playback = PreferenceGroup("Playlist and Output");
	Label(PreferenceRow(playback, "Audio output"), "44.1 kHz stereo");
	lv_obj_set_width(Label(playback,
		"Each player has its own playlist and volume control. "
		"Stop one player before starting playback in another."), lv_pct(100));
}

static void BluetoothPanel(void)
{
	lv_obj_t *adapter = PreferenceGroup("Bluetooth Adapter");
	lv_obj_set_width(Label(adapter, "Bluetooth support is unavailable in this build."), lv_pct(100));

	lv_obj_t *devices = PreferenceRow(pref_panel,NULL);
	lv_obj_t *paired = Box(devices,0,98,0xffffff);
	lv_obj_t *nearby = Box(devices,0,98,0xffffff);
	lv_obj_t *lists[] = {paired,nearby};
	for(unsigned i = 0; i < sizeof(lists)/sizeof(lists[0]); i++)
	{
		lv_obj_set_flex_grow(lists[i],1);
		lv_obj_set_flex_flow(lists[i],LV_FLEX_FLOW_COLUMN);
		lv_obj_set_style_pad_all(lists[i],8,0);
		lv_obj_set_style_pad_row(lists[i],8,0);
		spiceos_style_bevel(lists[i],true);
	}
	Label(paired,"Paired Devices");
	Label(paired,"Unavailable");
	Label(nearby,"Available Nearby");
	Label(nearby,"Scanning unavailable");
}

static lv_obj_t *blanker_overlay;
static uint32_t blanker_delay_ms, last_desktop_input;
static unsigned wheel_lines = 3;

int WB_DesktopInput(void)
{
	last_desktop_input = lv_tick_get();
	if(!blanker_overlay || lv_obj_has_flag(blanker_overlay,LV_OBJ_FLAG_HIDDEN))return 0;
	lv_obj_add_flag(blanker_overlay,LV_OBJ_FLAG_HIDDEN);
	WB_LVGLRequestFrame();
	return 1;
}

int WB_DesktopWheelStep(void)
{
	return (int)wheel_lines * 8;
}

static void ShowBlanker(lv_event_t *event)
{
	(void)event;
	if(!blanker_overlay)
	{
		blanker_overlay = Box(lv_layer_top(),lv_pct(100),lv_pct(100),0);
		lv_obj_remove_flag(blanker_overlay,LV_OBJ_FLAG_CLICKABLE);
	}
	lv_obj_remove_flag(blanker_overlay,LV_OBJ_FLAG_HIDDEN);
	lv_obj_move_foreground(blanker_overlay);
	WB_LVGLRequestFrame();
}

static void BlankerTimer(lv_timer_t *timer)
{
	(void)timer;
	if(blanker_delay_ms && lv_tick_elaps(last_desktop_input) >= blanker_delay_ms &&
	   (!blanker_overlay || lv_obj_has_flag(blanker_overlay,LV_OBJ_FLAG_HIDDEN)))
		ShowBlanker(NULL);
}

static void SetBlankerDelay(lv_event_t *event)
{
	static const uint32_t delays[] = {0,60000,300000,900000};
	unsigned choice = lv_dropdown_get_selected(lv_event_get_target(event));
	if(choice < sizeof(delays)/sizeof(delays[0]))blanker_delay_ms = delays[choice];
	last_desktop_input = lv_tick_get();
}

static void SetWheelLines(lv_event_t *event)
{
	wheel_lines = lv_dropdown_get_selected(lv_event_get_target(event)) + 1;
}

static lv_obj_t *PreferenceDropdown(lv_obj_t *group,const char *title,const char *options,unsigned selected)
{
	lv_obj_t *row = PreferenceRow(group,title);
	lv_obj_t *dropdown = lv_dropdown_create(row);
	lv_dropdown_set_options(dropdown,options);
	lv_dropdown_set_selected(dropdown,selected);
	lv_obj_set_width(dropdown,180);
	AssociationFieldStyle(dropdown);
	lv_obj_set_style_bg_color(lv_dropdown_get_list(dropdown),lv_color_white(),0);
	lv_obj_set_style_bg_opa(lv_dropdown_get_list(dropdown),LV_OPA_COVER,0);
	return dropdown;
}

static void KeyboardPreferences(void)
{
	lv_obj_t *group = PreferenceGroup("Keymap / Layout");
	char names[512];
	size_t used = 0;
	for(unsigned i = 0;i < KEYMAP_COUNT;i++)
	{
		int length = lv_snprintf(names+used,sizeof(names)-used,"%s%s",i ? "\n" : "",
		                         KeymapLayoutName((KeymapLayout)i));
		if(length < 0 || (size_t)length >= sizeof(names)-used)return;
		used += (size_t)length;
	}
	lv_obj_t *dropdown = PreferenceDropdown(group,"Layout",names,WB_KeymapLayout());
	lv_obj_t *status = Label(group,"");
	lv_obj_set_width(status,lv_pct(100));
	lv_obj_add_event_cb(dropdown,SelectKeymap,LV_EVENT_VALUE_CHANGED,status);

	group = PreferenceGroup("Test Box");
	lv_obj_t *test = lv_textarea_create(group);
	lv_obj_set_size(test,lv_pct(100),48);
	lv_textarea_set_placeholder_text(test,"Type here to test the layout");
	AssociationFieldStyle(test);
}

enum { 
	PREF_SCREEN = 13, 
	PREF_BLANKER, 
	PREF_INPUT, 
	PREF_SYSTEM, 
	PREF_VOICE, 
	PREF_GESTURE 
};

static void ScreenPreferences(void)
{
	lv_obj_t *group = PreferenceGroup("Public Screens");
	Label(PreferenceRow(group,"Active screen"),"Workbench");
	lv_obj_t *mode = Label(PreferenceRow(group,"Mode"),"");
	lv_label_set_text_fmt(mode,"%d x %d, 32-bit",ScreenWidth(),ScreenHeight());
}

static void BlankerPreferences(void)
{
	lv_obj_t *group = PreferenceGroup("Blanker / Screen Saver");
	unsigned choice = blanker_delay_ms == 900000 ? 3 : blanker_delay_ms == 300000 ? 2 :
	                  blanker_delay_ms ? 1 : 0;
	lv_obj_t *delay = PreferenceDropdown(group,"Blank delay","Off\n1 minute\n5 minutes\n15 minutes",choice);
	lv_obj_add_event_cb(delay,SetBlankerDelay,LV_EVENT_VALUE_CHANGED,NULL);
	Button(group,"Test Blanker",116,ShowBlanker,NULL);
}

static void InputSubject(lv_event_t *event)
{
	lv_obj_t *dropdown = lv_event_get_target(event);
	lv_obj_t *content = lv_event_get_user_data(event);
	unsigned index = lv_dropdown_get_selected(dropdown);
	for(unsigned i=0;i<lv_obj_get_child_count(content);i++)
	{
		lv_obj_t *section = lv_obj_get_child(content,i);
		if(i == index)lv_obj_remove_flag(section,LV_OBJ_FLAG_HIDDEN);
		else lv_obj_add_flag(section,LV_OBJ_FLAG_HIDDEN);
	}
}

static lv_obj_t *SubjectContainer(void)
{
	lv_obj_t *content = Box(pref_panel,lv_pct(100),LV_SIZE_CONTENT,0xdcdcdc);
	lv_obj_set_flex_flow(content,LV_FLEX_FLOW_COLUMN);
	return content;
}

static void InputPreferences(void)
{
	lv_obj_t *dropdown = PreferenceDropdown(PreferenceGroup("Input & Typography"),"Subject","Mouse\nKeyboard\nFont",0);
	lv_obj_t *content = SubjectContainer();
	lv_obj_t *mouse = PreferenceGroupIn(content,"Buttons & Wheel");
	lv_obj_t *wheel = PreferenceDropdown(mouse,"Wheel lines","1\n2\n3\n4\n5\n6",wheel_lines-1);
	lv_obj_add_event_cb(wheel,SetWheelLines,LV_EVENT_VALUE_CHANGED,NULL);
	lv_obj_t *keyboard_group = PreferenceGroupIn(content,"Keyboard");
	Button(keyboard_group,"Keyboard layout",130,SelectPanel,(void *)4);
	lv_obj_add_flag(keyboard_group,LV_OBJ_FLAG_HIDDEN);
	lv_obj_t *font = PreferenceGroupIn(content,"Fonts");
	Label(PreferenceRow(font,"Workbench UI"),"Workbench 12");
	Label(PreferenceRow(font,"Symbols"),"Montserrat 14");
	lv_obj_add_flag(font,LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_event_cb(dropdown,InputSubject,LV_EVENT_VALUE_CHANGED,content);
}

/* Voice Control preferences: choose the desktop action run by each
 * recognized command phrase. The phrase table and defaults are shared with
 * the whisper service through apps/whisper/voice.h. */
static lv_obj_t *voice_action_dropdowns[VC_COUNT];
static lv_obj_t *voice_status_label, *voice_enable_switch;

static void VoiceDropdownChanged(lv_event_t *event)
{
	(void)event;
	if (voice_status_label)
		lv_label_set_text(voice_status_label, "Changes apply when saved.");
}

static void ApplyVoicePrefs(lv_event_t *event)
{
	(void)event;
	VoicePrefsRecord updated;
	VoiceDefaultPrefs(&updated);
	for (unsigned command = 1; command < VC_COUNT; ++command)
	{
		lv_obj_t *dropdown = voice_action_dropdowns[command];
		if (!dropdown) continue;
		unsigned action = lv_dropdown_get_selected(dropdown);
		updated.action[command - 1] = (uint8_t)(action < VOA_COUNT ? action : VOA_NONE);
	}
	updated.enabled = voice_enable_switch && lv_obj_has_state(voice_enable_switch, LV_STATE_CHECKED);
	bool was_enabled = voice_prefs.enabled != 0;
	voice_prefs = updated;
	if (was_enabled && !voice_prefs.enabled) VoiceStop();
	int saved = VoicePrefsSave();
	if (voice_status_label)
		lv_label_set_text(voice_status_label, saved ?
			"Voice preferences saved for this user." :
			"Applied for this session; saving failed.");
	uart_puts("Workbench: voice preferences applied\r\n");
}

static void ResetVoicePrefs(lv_event_t *event)
{
	(void)event;
	bool was_enabled = voice_prefs.enabled != 0;
	VoiceDefaultPrefs(&voice_prefs);
	if (was_enabled) VoiceStop();
	VoicePrefsSave();
	if (voice_enable_switch) lv_obj_remove_state(voice_enable_switch, LV_STATE_CHECKED);
	for (unsigned command = 1; command < VC_COUNT; ++command)
		if (voice_action_dropdowns[command])
			lv_dropdown_set_selected(voice_action_dropdowns[command],
				VoiceDefaultAction(command));
	if (voice_status_label)
		lv_label_set_text(voice_status_label, "Defaults restored and saved.");
}

static void TestVoiceAction(lv_event_t *event)
{
	unsigned command = (unsigned)(uintptr_t)lv_event_get_user_data(event);
	if (command < 1 || command >= VC_COUNT) return;
	/* Test what the row's dropdown currently shows, including unsaved
	 * changes, so the user can try a binding before saving it. */
	unsigned action = VoiceActionFor(command, &voice_prefs);
	if (voice_action_dropdowns[command])
		action = lv_dropdown_get_selected(voice_action_dropdowns[command]);
	ExecuteVoiceAction(action);
}

static void VoicePreferences(void)
{
	uart_puts("Workbench: voice control panel opened\r\n");
	lv_obj_t *mode = PreferenceGroup("Voice Control");
	voice_enable_switch = SettingSwitch(mode, "Enable voice control", voice_prefs.enabled);
	lv_obj_set_width(Label(mode,
		"Voice control stays off until this option is enabled. The microphone "
		"button in the top bar only starts listening when it is on."), lv_pct(100));

	lv_obj_t *bindings = PreferenceGroup("Command to Action");
	char actions[VOA_COUNT * 24];
	size_t used = 0;
	actions[0] = 0;
	for (unsigned action = 0; action < VOA_COUNT; ++action)
	{
		int length = lv_snprintf(actions + used, sizeof(actions) - used, "%s%s",
			action ? "\n" : "", VoiceActionName(action));
		if (length < 0 || (size_t)length >= sizeof(actions) - used) break;
		used += (size_t)length;
	}

	for (unsigned command = 1; command < VC_COUNT; ++command)
	{
		lv_obj_t *row = PreferenceRow(bindings, VoiceCommandPhrase(command));
		lv_obj_t *dropdown = lv_dropdown_create(row);
		lv_dropdown_set_options(dropdown, actions);
		lv_dropdown_set_selected(dropdown, VoiceActionFor(command, &voice_prefs));
		lv_obj_set_width(dropdown, 160);
		AssociationFieldStyle(dropdown);
		lv_obj_set_style_bg_color(lv_dropdown_get_list(dropdown), lv_color_white(), 0);
		lv_obj_set_style_bg_opa(lv_dropdown_get_list(dropdown), LV_OPA_COVER, 0);
		lv_obj_add_event_cb(dropdown, VoiceDropdownChanged, LV_EVENT_VALUE_CHANGED, NULL);
		voice_action_dropdowns[command] = dropdown;
		Button(row, "Test", 52, TestVoiceAction, (void *)(uintptr_t)command);
	}

	lv_obj_t *buttons = PreferenceRow(pref_panel, NULL);
	Button(buttons, "Save", 92, ApplyVoicePrefs, NULL);
	Button(buttons, "Reset defaults", 130, ResetVoicePrefs, NULL);
	voice_status_label = Label(pref_panel,
		voice_prefs_file_ok ? "Saved preferences loaded." :
		"Using built-in defaults; changes are per user.");
	lv_obj_set_width(voice_status_label, lv_pct(100));
}

/* Gesture Control preferences: enable the camera gestures, link them to voice
 * control, restrict them to listed applications and bind each gesture to a
 * task. The gesture and task tables live in apps/whisper/gesture_prefs.h. */
static lv_obj_t *gesture_task_dropdowns[GS_COUNT];
static lv_obj_t *gesture_status_label, *gesture_enable_switch, *gesture_voice_switch;
static lv_obj_t *gesture_apps_only_switch, *gesture_app_switches[GA_COUNT];

static void GestureDropdownChanged(lv_event_t *event)
{
	(void)event;
	if (gesture_status_label)
		lv_label_set_text(gesture_status_label, "Changes apply when saved.");
}

static void ApplyGesturePrefs(lv_event_t *event)
{
	(void)event;
	GesturePrefsRecord updated;
	GestureDefaultPrefs(&updated);
	for (unsigned gesture = 0; gesture < GS_COUNT; ++gesture)
	{
		lv_obj_t *dropdown = gesture_task_dropdowns[gesture];
		if (!dropdown) continue;
		unsigned task = lv_dropdown_get_selected(dropdown);
		updated.task[gesture] = (uint8_t)(task < GT_COUNT ? task : GT_NONE);
	}
	updated.app_mask = 0;
	for (unsigned app = 0; app < GA_COUNT; ++app)
		if (gesture_app_switches[app] &&
		    lv_obj_has_state(gesture_app_switches[app], LV_STATE_CHECKED))
			updated.app_mask |= (uint8_t)(1u << app);
	updated.enabled = gesture_enable_switch &&
		lv_obj_has_state(gesture_enable_switch, LV_STATE_CHECKED);
	updated.voice_link = gesture_voice_switch &&
		lv_obj_has_state(gesture_voice_switch, LV_STATE_CHECKED);
	updated.apps_only = gesture_apps_only_switch &&
		lv_obj_has_state(gesture_apps_only_switch, LV_STATE_CHECKED);
	bool was_enabled = gesture_prefs.enabled != 0;
	gesture_prefs = updated;
	/* Turning gesture control off ends an active camera session. */
	if (was_enabled && !gesture_prefs.enabled && gestures.open && !gesture_manual)
	{
		GestureStop(&gestures);
		camera_failed = false;
		uart_puts("GestureControl: disabled in Preferences; camera stopped\r\n");
	}
	int saved = GesturePrefsSave();
	if (gesture_status_label)
		lv_label_set_text(gesture_status_label, saved ?
			"Gesture preferences saved for this user." :
			"Applied for this session; saving failed.");
	uart_puts("Workbench: gesture preferences applied\r\n");
}

static void ResetGesturePrefs(lv_event_t *event)
{
	(void)event;
	GestureDefaultPrefs(&gesture_prefs);
	GesturePrefsSave();
	if (gesture_enable_switch) lv_obj_remove_state(gesture_enable_switch, LV_STATE_CHECKED);
	if (gesture_voice_switch) lv_obj_add_state(gesture_voice_switch, LV_STATE_CHECKED);
	if (gesture_apps_only_switch) lv_obj_remove_state(gesture_apps_only_switch, LV_STATE_CHECKED);
	for (unsigned app = 0; app < GA_COUNT; ++app)
		if (gesture_app_switches[app]) lv_obj_add_state(gesture_app_switches[app], LV_STATE_CHECKED);
	for (unsigned gesture = 0; gesture < GS_COUNT; ++gesture)
		if (gesture_task_dropdowns[gesture])
			lv_dropdown_set_selected(gesture_task_dropdowns[gesture],
				GestureDefaultTask(gesture));
	if (gesture_status_label)
		lv_label_set_text(gesture_status_label, "Defaults restored and saved.");
}

static void TestGestureTask(lv_event_t *event)
{
	unsigned gesture = (unsigned)(uintptr_t)lv_event_get_user_data(event);
	if (gesture >= GS_COUNT) return;
	/* Exercise the task the row's dropdown currently shows, including an
	 * unsaved change, so a binding can be tried before saving it. */
	unsigned task = GestureTaskFor(gesture, &gesture_prefs);
	if (gesture_task_dropdowns[gesture])
		task = lv_dropdown_get_selected(gesture_task_dropdowns[gesture]);
	const char *message = RunGestureTask(task, gesture, true);
	if (!message) return;
	uart_puts("GestureControl: test ");
	uart_puts(GestureName(gesture));
	uart_puts(" -> ");
	uart_puts(message);
	uart_puts("\r\n");
	VoiceBadge(message);
}

static void GesturePreferences(void)
{
	uart_puts("Workbench: gesture control panel opened\r\n");
	lv_obj_t *mode = PreferenceGroup("Gesture Control");
	gesture_enable_switch = SettingSwitch(mode, "Enable gesture control", gesture_prefs.enabled);
	gesture_voice_switch = SettingSwitch(mode, "Voice control can start the camera", gesture_prefs.voice_link);
	lv_obj_set_width(Label(mode,
		"Gesture control stays off until this option is enabled. The Cam button in "
		"the top bar can still start the camera manually. When the voice link is on, "
		"a voice command or double clap can start the camera and act on gestures."), lv_pct(100));

	lv_obj_t *apps = PreferenceGroup("Applications");
	gesture_apps_only_switch = SettingSwitch(apps, "Only listed applications", gesture_prefs.apps_only);
	for (unsigned app = 0; app < GA_COUNT; ++app)
	{
		lv_obj_t *checkbox = SettingSwitch(apps, GestureAppName(app),
			gesture_prefs.app_mask & (1u << app));
		gesture_app_switches[app] = checkbox;
	}

	lv_obj_t *bindings = PreferenceGroup("Gesture to Task");
	char tasks[GT_COUNT * 24];
	size_t used = 0;
	tasks[0] = 0;
	for (unsigned task = 0; task < GT_COUNT; ++task)
	{
		int length = lv_snprintf(tasks + used, sizeof(tasks) - used, "%s%s",
			task ? "\n" : "", GestureTaskName(task));
		if (length < 0 || (size_t)length >= sizeof(tasks) - used) break;
		used += (size_t)length;
	}
	for (unsigned gesture = 0; gesture < GS_COUNT; ++gesture)
	{
		lv_obj_t *row = PreferenceRow(bindings, GestureName(gesture));
		lv_obj_t *dropdown = lv_dropdown_create(row);
		lv_dropdown_set_options(dropdown, tasks);
		lv_dropdown_set_selected(dropdown, GestureTaskFor(gesture, &gesture_prefs));
		lv_obj_set_width(dropdown, 160);
		AssociationFieldStyle(dropdown);
		lv_obj_set_style_bg_color(lv_dropdown_get_list(dropdown), lv_color_white(), 0);
		lv_obj_set_style_bg_opa(lv_dropdown_get_list(dropdown), LV_OPA_COVER, 0);
		lv_obj_add_event_cb(dropdown, GestureDropdownChanged, LV_EVENT_VALUE_CHANGED, NULL);
		gesture_task_dropdowns[gesture] = dropdown;
		Button(row, "Test", 52, TestGestureTask, (void *)(uintptr_t)gesture);
	}

	lv_obj_t *buttons = PreferenceRow(pref_panel, NULL);
	Button(buttons, "Save", 92, ApplyGesturePrefs, NULL);
	Button(buttons, "Reset defaults", 130, ResetGesturePrefs, NULL);
	gesture_status_label = Label(pref_panel,
		gesture_prefs_file_ok ? "Saved preferences loaded." :
		"Using built-in defaults; changes are per user.");
	lv_obj_set_width(gesture_status_label, lv_pct(100));
}

static void SystemPreferences(void)
{
	lv_obj_t *dropdown = PreferenceDropdown(PreferenceGroup("System & Locale"),"Subject",
		"Keyboard\nLocale\nTime\nStorage\nUsers\nHosts\nSystem Log",0);
	lv_obj_t *content = SubjectContainer();
	lv_obj_t *group = PreferenceGroupIn(content,"Keyboard");
	Button(group,"Keyboard layout",130,SelectPanel,(void *)4);
	group = PreferenceGroupIn(content,"Locale");
	Label(group,"Workbench language: English");
	Label(PreferenceRow(group,"Keymap"),KeymapLayoutName(WB_KeymapLayout()));
	lv_obj_add_flag(group,LV_OBJ_FLAG_HIDDEN);
	group = PreferenceGroupIn(content,"Time");
	Label(group,"Clock and network time settings are unavailable.");
	lv_obj_add_flag(group,LV_OBJ_FLAG_HIDDEN);
	group = PreferenceGroupIn(content,"Storage");
	Label(group,"System volume: SpiceFS");
	Button(group,"Open System volume",155,OpenSystem,NULL);
	lv_obj_add_flag(group,LV_OBJ_FLAG_HIDDEN);
	group = PreferenceGroupIn(content,"Users");
	const char *account = strrchr(associations_path,'-');
	lv_obj_t *user = Label(group,"Account ID unavailable.");
	if(account)lv_label_set_text_fmt(user,"Account ID: %.*s",(int)(strchr(account,'.')-account-1),account+1);
	lv_obj_add_flag(group,LV_OBJ_FLAG_HIDDEN);
	group = PreferenceGroupIn(content,"Hosts");
	Label(group,"Host lookups use the configured DNS server.");
	Button(group,"Network settings",135,SelectPanel,(void *)6);
	lv_obj_add_flag(group,LV_OBJ_FLAG_HIDDEN);
	group = PreferenceGroupIn(content,"System Log");
	Label(group,"Destination: serial console");
	lv_obj_add_flag(group,LV_OBJ_FLAG_HIDDEN);
	lv_obj_add_event_cb(dropdown,InputSubject,LV_EVENT_VALUE_CHANGED,content);
}

static const struct {
	const char *name;
	const char *icon;
} preference_subjects[] = {
	{"Appearance",   LV_SYMBOL_SETTINGS},
	{"Backgrounds",  LV_SYMBOL_IMAGE},
	{"Window",       LV_SYMBOL_COPY},
	{"Icon Display", LV_SYMBOL_LIST},
	{"Keyboard",     LV_SYMBOL_KEYBOARD},
	{"MIME Types",   LV_SYMBOL_FILE},
	{"Network",      LV_SYMBOL_WIFI},
	{"Sound",        LV_SYMBOL_VOLUME_MAX},
	{"Location",     LV_SYMBOL_GPS},
	{"Video Player", LV_SYMBOL_VIDEO},
	{"Music Player", LV_SYMBOL_AUDIO},
	{"Bluetooth",    LV_SYMBOL_BLUETOOTH},
	{"About",        LV_SYMBOL_HOME},
	{"Screen",       LV_SYMBOL_IMAGE},
	{"Blanker",      LV_SYMBOL_EYE_CLOSE},
	{"Input & Type", LV_SYMBOL_KEYBOARD},
	{"System",       LV_SYMBOL_SETTINGS},
	{"Voice Control",LV_SYMBOL_AUDIO},
	{"Gesture Control",LV_SYMBOL_VIDEO},
};

static lv_obj_t *preference_rows[sizeof(preference_subjects)/sizeof(preference_subjects[0])];

static void Panel(int index)
{
	WB_LVGLBusy();
	for(unsigned i = 0; i < sizeof(preference_rows)/sizeof(preference_rows[0]); i++)
	{
		if(i == (unsigned)index) lv_obj_add_state(preference_rows[i], LV_STATE_CHECKED);
		else lv_obj_remove_state(preference_rows[i], LV_STATE_CHECKED);
	}
	lv_obj_scroll_to_view(preference_rows[index], LV_ANIM_OFF);
	net_address_label = net_mask_label = net_status_label = NULL;
	HideMIMEEditor();
	ResetMIMESelection();
	lv_obj_clean(pref_panel);
	lv_obj_scroll_to(pref_panel,0,0,LV_ANIM_OFF);

	if (index == 0)
	{
		lv_obj_t *group = PreferenceGroup("Appearance");
		lv_obj_t *row = PreferenceRow(group, "Theme");
		static const char *names[] = {"Ambient blue", "Forest", "Violet", "Graphite"};
		for (uintptr_t i = 0; i < 4; i++) Button(row, names[i], 96, Theme, (void *)i);
		Label(group, "Changes apply immediately for this session.");
	}
	else if (index == 1)
	{
		lv_obj_t *group = PreferenceGroup("Desktop Backdrop");
		Label(group, "Color");
		lv_obj_t *row = PreferenceRow(group, NULL);
		static const char *names[] = {"Navy", "Forest", "Violet", "Graphite"};
		for(uintptr_t i = 0; i < 4; i++) Button(row, names[i], 74, Wallpaper, (void *)i);
	}
	else if (index == 2)
	{
		lv_obj_t *group = PreferenceGroup("Window Appearance");
		Toggle(group, "Window shadows", shadows, Shadows);
		lv_obj_t *row = PreferenceRow(group, "Corner radius");
		lv_obj_t *o = lv_slider_create(row);
		lv_obj_set_size(o, 180, 16);
		lv_obj_set_style_bg_opa(o, LV_OPA_COVER, 0);
		lv_obj_set_style_bg_color(o, lv_color_hex(0xb2b2b2), 0);
		lv_obj_set_style_bg_opa(o, LV_OPA_COVER, LV_PART_KNOB);
		lv_obj_set_style_bg_color(o, lv_color_hex(accent), LV_PART_KNOB);
		lv_obj_set_style_pad_all(o, 4, LV_PART_KNOB);
		lv_slider_set_range(o, 0, 12); lv_slider_set_value(o, radius, LV_ANIM_OFF);
		lv_obj_add_event_cb(o, Radius, LV_EVENT_VALUE_CHANGED, NULL);
	}
	else if(index == 3)
	{
		lv_obj_t *group = PreferenceGroup("Desktop Icons");
		Toggle(group, "Show desktop icons", !lv_obj_has_flag(icons[0], LV_OBJ_FLAG_HIDDEN), DesktopIcons);
	}
	else if(index  == 6)
	{
		NetworkPanel();
	}
	else if(index == 7)
	{
		AudioPanel();
	}
	else if(index == 8)
	{
		LocationPanel();
	}
	else if(index == 9)
	{
		VideoPlayerPanel();
	}
	else if(index == 10)
	{
		MusicPlayerPanel();
	}
	else if(index == 11)
	{
		BluetoothPanel();
	}
	else if(index == 5)
	{
		MIMEPanel();
	}

	else if(index == 4)
		KeyboardPreferences();
	else if(index == PREF_SCREEN)
		ScreenPreferences();
	else if(index == PREF_BLANKER)
		BlankerPreferences();
	else if(index == PREF_INPUT)
		InputPreferences();
	else if(index == PREF_SYSTEM)
		SystemPreferences();
	else if(index == PREF_VOICE)
		VoicePreferences();
	else if(index == PREF_GESTURE)
		GesturePreferences();
	else
	{
		lv_obj_t *group = PreferenceGroup("Workbench for ExecSG");
		Label(group, "LVGL 9.2.2 / CHERI RISC-V\n\nNative LVGL widgets and software drawing.\nVirtio GPU, mouse and keyboard.\n\nTab moves focus; Enter activates.\nAppearance is session-only; keyboard layout is saved per user.");
	}
}

static void OpenPrefs(lv_event_t *e)
{
	WB_LVGLBusy();
	(void)e;
	HideMenu();
	int exists = prefs.frame != NULL;
	Window(&prefs, "SpiceOS - Settings", 80, 72, 490, 328);
	if(exists)
	{
		if(lv_obj_has_state(preference_rows[5], LV_STATE_CHECKED))
		{
			lv_obj_scroll_to_y(lv_obj_get_parent(preference_rows[5]),0,LV_ANIM_OFF);
			Panel(5);
		}
		return;
	}
	prefs.on_close = CancelMIMEChanges;

	lv_obj_add_event_cb(prefs.frame, Geometry, LV_EVENT_SIZE_CHANGED, &prefs);
	lv_obj_set_flex_flow(prefs.content, LV_FLEX_FLOW_ROW);
	lv_obj_t *sidebar = Box(prefs.content, 122, lv_pct(100), 0xc4c4c4);
	spiceos_style_bevel(sidebar,true);
	lv_obj_set_flex_flow(sidebar, LV_FLEX_FLOW_COLUMN);
	lv_obj_add_flag(sidebar, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_pad_all(sidebar, 6, 0);
	lv_obj_set_style_pad_row(sidebar, 3, 0);
	lv_obj_set_scroll_dir(sidebar, LV_DIR_VER);
	lv_obj_set_scrollbar_mode(sidebar, LV_SCROLLBAR_MODE_AUTO);
	lv_obj_set_style_width(sidebar, 3, LV_PART_SCROLLBAR);
	lv_obj_set_style_bg_color(sidebar, lv_color_hex(0x7c8fa3), LV_PART_SCROLLBAR);
	lv_obj_set_style_bg_opa(sidebar, LV_OPA_COVER, LV_PART_SCROLLBAR);
	for(uintptr_t i = 0; i < sizeof(preference_rows)/sizeof(preference_rows[0]); i++)
	{
		lv_obj_t *row = FlatSelectionRow(sidebar,24,SelectPanel,(void *)i);
		lv_obj_set_width(row,108);
		preference_rows[i] = row;
		lv_obj_t *label = Label(row,preference_subjects[i].name);
		lv_obj_align(label, LV_ALIGN_LEFT_MID, 25, 0);
		lv_obj_t *icon = Label(row, preference_subjects[i].icon);
		lv_obj_set_style_text_font(icon, &lv_font_montserrat_14, 0);
		lv_obj_align(icon, LV_ALIGN_LEFT_MID, 6, 0);
	}
	pref_panel = Box(prefs.content, 0, lv_pct(100), 0xdcdcdc);
	lv_obj_set_flex_grow(pref_panel, 1);
	lv_obj_set_flex_flow(pref_panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(pref_panel, 12, 0);
	lv_obj_set_style_pad_row(pref_panel, 10, 0);
	lv_obj_add_flag(pref_panel, LV_OBJ_FLAG_SCROLLABLE);
	Panel(0);
}

static void Menu(lv_event_t *e)
{
	(void)e;
	if (lv_obj_has_flag(menu, LV_OBJ_FLAG_HIDDEN))
	{
		lv_obj_set_pos(menu, 4, 28);
		lv_obj_remove_flag(menu, LV_OBJ_FLAG_HIDDEN);
		lv_obj_move_foreground(menu);
	}
	else HideMenu();
}

static int DockIndexUnder(int32_t x, int32_t y);
static void DockShowMenu(int32_t x, int32_t y, int index);
static void DockAddTile(const char *text, const lv_image_dsc_t *icon, lv_event_cb_t action, bool wide);
static void DockHoverClear(void);
void WB_DesktopContext(int32_t x, int32_t y)
{
	lv_point_t point = {x,y};
	if (application_pointer_canvas &&
	    (!fullscreen_canvas || fullscreen_canvas == application_pointer_canvas) &&
	    lv_indev_search_obj(fullscreen_canvas == application_pointer_canvas ? media_overlay :
	                        lv_screen_active(),&point) == application_pointer_canvas) return;
	int index = DockIndexUnder(x, y);
	if (index >= 0) { DockShowMenu(x, y, index); return; }
	if (x > 466) x = 466;
	if (y > 338) y = 338;
	lv_obj_set_pos(menu, x, y);
	lv_obj_remove_flag(menu, LV_OBJ_FLAG_HIDDEN);
	lv_obj_move_foreground(menu);
}

static lv_obj_t *dock_menu;
static int dock_menu_index = -1;
static lv_obj_t *dock_hover;
static void Background(lv_event_t *e)
{
	(void)e;
	if(desktop_selected_icon)lv_obj_set_style_bg_opa(desktop_selected_icon,LV_OPA_TRANSP,0);desktop_selected_icon=NULL;
	HideMenu();
	if (dock_menu) lv_obj_add_flag(dock_menu, LV_OBJ_FLAG_HIDDEN);
	dock_menu_index = -1;
}

typedef struct DesktopIconAction 
{
	lv_event_cb_t callback;
	uint32_t tick;
	int armed;
	const char *name;
	const lv_image_dsc_t *icon;
	int drag_start_x, drag_start_y;
	int dragging;
} DesktopIconAction;

static lv_obj_t *desktop_drag_ghost;
static DesktopIconAction *desktop_drag_candidate;
static int desk_drag_x, desk_drag_y;

static void DesktopDragFinish(int dock)
{
	DesktopIconAction *action = desktop_drag_candidate;
	if (action && action->dragging && dock)
		DockAddTile(action->name, action->icon, action->callback,
			ScreenWidth() >= 1000 && ScreenHeight() >= 600);
	if (desktop_drag_ghost)
	{
		lv_obj_delete(desktop_drag_ghost);
		desktop_drag_ghost = NULL;
	}
	if (action) action->dragging = 0;
	desktop_drag_candidate = NULL;
	if (dock) WB_LVGLRequestFrame();
}

static void DesktopDragPoll(lv_timer_t *timer)
{
	(void)timer;
	DesktopIconAction *action = desktop_drag_candidate;
	if (!action) return;
	int x, y, down;
	WB_LVGLPointer(&x, &y, &down);
	if (!down)
	{
		DesktopDragFinish(action->dragging && DockIndexUnder(x, y) >= 0);
		return;
	}
	if (!action->dragging)
	{
		int dx = x - desk_drag_x, dy = y - desk_drag_y;
		if (dx * dx + dy * dy < 100) return;
		action->dragging = 1;
		desktop_drag_ghost = Box(lv_layer_top(), 64, 64, 0x26304a);
		lv_obj_set_style_radius(desktop_drag_ghost, 8, 0);
		lv_obj_set_style_opa(desktop_drag_ghost, LV_OPA_70, 0);
		lv_obj_remove_flag(desktop_drag_ghost, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_t *img = lv_image_create(desktop_drag_ghost);
		lv_image_set_src(img, action->icon);
		lv_image_set_scale(img, 224);
		lv_obj_center(img);
	}
	if (desktop_drag_ghost)
	{
		lv_obj_set_pos(desktop_drag_ghost, x - 32, y - 32);
		lv_obj_move_foreground(desktop_drag_ghost);
		lv_obj_set_style_bg_color(desktop_drag_ghost,
			lv_color_hex(DockIndexUnder(x, y) >= 0 ? 0x287c38 : 0x26304a), 0);
		WB_LVGLRequestFrame();
	}
}

static void DesktopDragStart(lv_event_t *event)
{
	DesktopIconAction *action = lv_event_get_user_data(event);
	int x, y, down;
	WB_LVGLPointer(&x, &y, &down);
	if (!down) return;
	desktop_drag_candidate = action;
	desk_drag_x = x;
	desk_drag_y = y;
	action->dragging = 0;
}

static void DesktopIconClick(lv_event_t *event)
{
	DesktopIconAction *action = lv_event_get_user_data(event);
	lv_obj_t *object = lv_event_get_current_target(event);
	uint32_t now = WB_LVGLInputTime();
	int activate = desktop_selected_icon == object && action->armed && (uint32_t)(now - action->tick) <= 500;
	lv_indev_t *input = lv_indev_active();

	/* The dedicated WebKit desktop launches SpiceNet like its dock tile. */
	if(action->callback == OpenWeb && BrowserViewWebKitEnabled())activate = 1;
	if(input && lv_indev_get_type(input) == LV_INDEV_TYPE_KEYPAD)activate = 1;
	if(desktop_selected_icon && desktop_selected_icon != object)
		lv_obj_set_style_bg_opa(desktop_selected_icon,LV_OPA_TRANSP,0);

	desktop_selected_icon = object;
	lv_obj_set_style_bg_color(object,lv_color_hex(0x537fab),0);
	lv_obj_set_style_bg_opa(object,LV_OPA_50,0);
	action->tick = now;action->armed = !activate;

	if(activate && action->callback) action->callback(event);
}

static lv_obj_t *DesktopIcon(const char *text, const lv_image_dsc_t *source, int y, lv_event_cb_t callback)
{
	lv_obj_t *o = lv_button_create(desktop);
	lv_obj_remove_style_all(o);
	lv_obj_set_pos(o, 8, y); lv_obj_set_size(o, 80, 76);
	lv_obj_t *image = lv_image_create(o); lv_image_set_src(image, source);
	lv_obj_align(image, LV_ALIGN_TOP_MID, 0, 0);
	lv_obj_t *label = Label(o, text);
	lv_obj_set_style_text_color(label, lv_color_white(), 0);
	lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, 0);
	DesktopIconAction *action=lv_malloc(sizeof(*action));

	if(action)
	{
		*action = (DesktopIconAction) {.callback = callback, .name = text, .icon = source};
		lv_obj_add_event_cb(o,DesktopIconClick,LV_EVENT_CLICKED,action);
		lv_obj_add_event_cb(o,DesktopDragStart,LV_EVENT_PRESSED,action);
	}
	return o;
}

static void DrawDesktopTraces(lv_event_t *event)
{
	lv_layer_t *layer = lv_event_get_layer(event);
	int width = ScreenWidth(), height = ScreenHeight();
	lv_draw_line_dsc_t line;
	lv_draw_line_dsc_init(&line);
	line.width = 2;
	line.opa = LV_OPA_20;
	for (int side = 0; side < 2; side++)
	{
		line.color = lv_color_hex(side ? 0xb694ea : 0x8daed6);
		int edge = side ? width - 1 : 0;
		int direction = side ? -1 : 1;
		for (int trace = 0; trace < 6; trace++)
		{
			int y = height * (side ? 72 : 42) / 100 + trace * LV_MAX(7, height / 45);
			int knee = edge + direction * width * (4 + trace * 2) / 100;
			int diagonal = width / 35;
			lv_point_precise_t points[] = {
				{edge, y}, {knee, y}, {knee + direction * diagonal, y - diagonal},
				{knee + direction * width / 6, y - diagonal}
			};
			for (unsigned i = 1; i < sizeof(points) / sizeof(points[0]); i++)
			{
				line.p1 = points[i - 1];
				line.p2 = points[i];
				lv_draw_line(layer, &line);
			}
		}
	}
}

static void SparkMark(lv_obj_t *parent, int size, bool glow)
{
	lv_obj_t *orb = Box(parent, size, size, 0xe9242f);
	lv_obj_center(orb);
	lv_obj_remove_flag(orb, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_set_style_bg_grad_color(orb, lv_color_hex(0xba101d), 0);
	lv_obj_set_style_bg_grad_dir(orb, LV_GRAD_DIR_VER, 0);
	lv_obj_set_style_radius(orb, LV_RADIUS_CIRCLE, 0);
	lv_obj_set_style_border_width(orb, LV_MAX(1, size / 28), 0);
	lv_obj_set_style_border_color(orb, lv_color_hex(0xfff7f5), 0);

	if (glow)
	{
		lv_obj_set_style_shadow_color(orb, lv_color_hex(0xff3037), 0);
		lv_obj_set_style_shadow_opa(orb, LV_OPA_80, 0);
		lv_obj_set_style_shadow_width(orb, size / 3, 0);
	}

	int tile = size * 28 / 100;
	lv_obj_t *upper = Box(orb, tile, tile, 0xfffaf7);
	lv_obj_align(upper, LV_ALIGN_CENTER, -tile / 2, -tile / 2);
	lv_obj_remove_flag(upper, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_t *lower = Box(orb, tile, tile, 0xfffaf7);
	lv_obj_align(lower, LV_ALIGN_CENTER, tile / 2, tile / 2);
	lv_obj_remove_flag(lower, LV_OBJ_FLAG_CLICKABLE);
}

static void SplashLabel(lv_obj_t *parent, const char *text, const lv_font_t *font,
	uint32_t color, int center_y)
{
	lv_obj_t *label = Label(parent, text);
	lv_obj_set_style_text_font(label, font, 0);
	lv_obj_set_style_text_color(label, lv_color_hex(color), 0);
	lv_obj_align(label, LV_ALIGN_CENTER, 0, center_y - ScreenHeight() / 2);
}

static lv_obj_t *SparkSplash(void)
{
	int height = ScreenHeight();
	int size = LV_MIN(210, LV_MIN(ScreenWidth() / 4, height * 27 / 100));
	lv_obj_t *splash = Box(lv_layer_top(), ScreenWidth(), height, 0x231941);
	lv_obj_set_style_bg_grad_color(splash, lv_color_hex(0x2b214a), 0);
	lv_obj_set_style_bg_grad_dir(splash, LV_GRAD_DIR_VER, 0);
	int glow_extent = size + size * 2 / 3;
	lv_obj_t *mark = Box(splash, glow_extent, glow_extent, 0x231941);
	lv_obj_set_style_bg_opa(mark, LV_OPA_TRANSP, 0);
	lv_obj_align(mark, LV_ALIGN_CENTER, 0, -height / 10);
	SparkMark(mark, size, true);
	const lv_font_t *title = ScreenWidth() >= 1000 ? &lv_font_montserrat_48 :
		ScreenWidth() >= 480 ? &lv_font_montserrat_32 : &lv_font_montserrat_20;
	SplashLabel(splash, "Spictera Spark", title, 0xfffaf9, height * 61 / 100);
	SplashLabel(splash, "CHERI-RISC-V Pure-Cap",
		ScreenWidth() >= 1000 ? &lv_font_montserrat_20 : &lv_font_montserrat_14, 0xb7a7dd, height * 69 / 100);
	SplashLabel(splash, "Starting Workbench",
		ScreenWidth() >= 1000 ? &lv_font_montserrat_24 : &lv_font_montserrat_16, 0xfffaf9, height * 81 / 100);
	lv_refr_now(NULL);
	return splash;
}

#define DOCK_MAX_TILES 10
#define DOCK_LABEL_SIZE 24
typedef struct DockEntry
{
	lv_obj_t *obj;
	const lv_image_dsc_t *icon;
	lv_event_cb_t action;
	char label[DOCK_LABEL_SIZE];
	char file_path[64];
} DockEntry;
static DockEntry dock_entries[DOCK_MAX_TILES];
static unsigned dock_count;
static void DockOpenFilePath(const char *fullpath);
static void DockHoverClear(void)
{
	if (!dock_hover) return;
	lv_obj_set_style_bg_opa(dock_hover, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(dock_hover, 0, 0);
	dock_hover = NULL;
}

static void DockHoverSet(lv_obj_t *tile)
{
	if (tile == dock_hover) return;
	DockHoverClear();
	dock_hover = tile;
	lv_obj_set_style_bg_color(tile, lv_color_hex(0x9fcaff), 0);
	lv_obj_set_style_bg_opa(tile, LV_OPA_40, 0);
	lv_obj_set_style_border_color(tile, lv_color_hex(0xd0e6ff), 0);
	lv_obj_set_style_border_width(tile, 1, 0);
}

static void DockHoverTick(lv_timer_t *timer)
{
	(void)timer;
	if (!dock || lv_obj_has_flag(dock, LV_OBJ_FLAG_HIDDEN))
	{
		DockHoverClear();
		return;
	}
	int x, y, down;
	WB_LVGLPointer(&x, &y, &down);
	if (down)
	{
		DockHoverClear();
		return;
	}
	lv_point_t point = { x, y };
	lv_obj_t *under = lv_indev_search_obj(dock, &point);
	lv_obj_t *tile = NULL;
	for (lv_obj_t *o = under; o && o != dock; o = lv_obj_get_parent(o))
	{
		for (unsigned i = 0; i < dock_count; i++)
			if (dock_entries[i].obj == o) { tile = o; break; }
		if (tile) break;
	}
	if (tile) DockHoverSet(tile);
	else DockHoverClear();
}

static void DockRelayout(void)
{
	if (!dock || !dock_count) return;
	int total = lv_obj_get_width(dock) - 12 - 4 * (int)(dock_count - 1);
	if (total <= 0) return;
	int width = total / (int)dock_count;
	if (width > 92) width = 92;
	if (width < 40) width = 40;
	for (unsigned i = 0; i < dock_count; i++)
	{
		lv_obj_t *tile = dock_entries[i].obj;
		if (!tile) continue;
		lv_obj_set_width(tile, width);
		lv_obj_t *label = lv_obj_get_child(tile, 0);
		if (label) lv_obj_set_width(label, width - 6);
	}
	WB_LVGLRequestFrame();
}

static void DockRemoveAt(unsigned index)
{
	if (index >= dock_count) return;
	lv_obj_t *obj = dock_entries[index].obj;
	if (dock_hover == obj) dock_hover = NULL;
	for (unsigned i = index; i + 1 < dock_count; i++)
		dock_entries[i] = dock_entries[i + 1];
	dock_count--;
	if (obj) lv_obj_delete(obj);
	DockRelayout();
}

static void DockMenuRemove(lv_event_t *event)
{
	(void)event;
	if (dock_menu_index >= 0) DockRemoveAt((unsigned)dock_menu_index);
	dock_menu_index = -1;
	if (dock_menu) lv_obj_add_flag(dock_menu, LV_OBJ_FLAG_HIDDEN);
	WB_LVGLRequestFrame();
}

static void DockMenuOpen(lv_event_t *event)
{
	(void)event;
	if (dock_menu_index < 0 || (unsigned)dock_menu_index >= dock_count) return;
	DockEntry entry = dock_entries[dock_menu_index];
	dock_menu_index = -1;
	if (dock_menu) lv_obj_add_flag(dock_menu, LV_OBJ_FLAG_HIDDEN);
	if (entry.file_path[0]) DockOpenFilePath(entry.file_path);
	else if (entry.action) entry.action(NULL);
}

static void DockShowMenu(int32_t x, int32_t y, int index)
{
	if (!dock_menu)
	{
		dock_menu = Box(lv_layer_top(), 168, 66, 0xf2f8ff);
		lv_obj_set_style_radius(dock_menu, 6, 0);
		lv_obj_set_style_border_width(dock_menu, 1, 0);
		lv_obj_set_style_border_color(dock_menu, lv_color_hex(0x94b9dd), 0);
		lv_obj_set_style_pad_all(dock_menu, 4, 0);
		lv_obj_set_style_pad_row(dock_menu, 4, 0);
		lv_obj_set_flex_flow(dock_menu, LV_FLEX_FLOW_COLUMN);
		Button(dock_menu, "Open", 160, DockMenuOpen, NULL);
		Button(dock_menu, "Remove from toolbar", 160, DockMenuRemove, NULL);
	}
	dock_menu_index = index;
	if (menu) lv_obj_add_flag(menu, LV_OBJ_FLAG_HIDDEN);
	lv_obj_set_pos(dock_menu, x, y > 70 ? y - 70 : y + 24);
	lv_obj_remove_flag(dock_menu, LV_OBJ_FLAG_HIDDEN);
	lv_obj_move_foreground(dock_menu);
	WB_LVGLRequestFrame();
}

static void DockTile(const char *text, int width, const lv_image_dsc_t *icon, lv_event_cb_t action, bool wide)
{
	if (dock_count >= DOCK_MAX_TILES) return;
	lv_obj_t *button = Button(dock, text, width, action, NULL);
	lv_obj_set_height(button, wide ? 64 : 48);
	lv_obj_set_style_radius(button, 6, 0);
	lv_obj_set_style_bg_opa(button, LV_OPA_TRANSP, 0);
	lv_obj_set_style_bg_opa(button, LV_OPA_40, LV_STATE_PRESSED);
	lv_obj_set_style_bg_grad_dir(button, LV_GRAD_DIR_NONE, 0);
	lv_obj_set_style_border_width(button, 0, 0);
	lv_obj_t *label = lv_obj_get_child(button, 0);
	lv_obj_set_style_text_color(label, lv_color_hex(0xf0f5ff), 0);
	lv_obj_set_style_text_font(label, wide ? &lv_font_montserrat_14 : &wb_font_12, 0);
	lv_obj_set_width(label, width - 6);
	lv_label_set_long_mode(label, LV_LABEL_LONG_DOT);
	lv_obj_set_style_text_align(label, LV_TEXT_ALIGN_CENTER, 0);
	lv_obj_align(label, LV_ALIGN_BOTTOM_MID, 0, wide ? -3 : -1);

	lv_obj_t *image = lv_image_create(button);
	lv_image_set_src(image, icon);
	lv_image_set_scale(image, wide ? 224 : 128);
	lv_obj_align(image, LV_ALIGN_TOP_MID, 0, wide ? 3 : 1);

	DockEntry *entry = &dock_entries[dock_count++];
	entry->obj = button;
	entry->icon = icon;
	entry->action = action;
	entry->file_path[0] = 0;
	lv_snprintf(entry->label, sizeof(entry->label), "%s", text);
	DockRelayout();
}

static void DockAddTile(const char *text, const lv_image_dsc_t *icon, lv_event_cb_t action, bool wide)
{
	for (unsigned i = 0; i < dock_count; i++)
		if (dock_entries[i].action == action && !strcmp(dock_entries[i].label, text))
			return; /* already in the toolbar */
	DockTile(text, wide ? 92 : 60, icon, action, wide);
}

static void DockOpenFilePath(const char *fullpath)
{
	if (!fullpath || !fullpath[0]) return;
	const char *slash = strrchr(fullpath, '/');
	if (!slash) return;
	char saved[64];
	lv_strlcpy(saved, path, sizeof(saved));
	size_t n = (size_t)(slash - fullpath);
	if (!n) lv_strlcpy(path, "/", sizeof(path));
	else
	{
		if (n >= sizeof(path)) n = sizeof(path) - 1;
		memcpy(path, fullpath, n);
		path[n] = 0;
	}
	SpiceFSFileInfo_t info;
	memset(&info, 0, sizeof(info));
	lv_strlcpy(info.name, slash + 1, sizeof(info.name));
	info.is_directory = 0;
	OpenEntry(&info);
	lv_strlcpy(path, saved, sizeof(path));
}

static void DockFileOpen(lv_event_t *event)
{
	if (!event) return;
	lv_obj_t *button = lv_event_get_current_target(event);
	for (unsigned i = 0; i < dock_count; i++)
	{
		if (dock_entries[i].obj == button)
		{
			DockOpenFilePath(dock_entries[i].file_path);
			return;
		}
	}
}

static void DockAddFile(const char *fullpath)
{
	if (!fullpath || !fullpath[0]) return;
	if (strlen(fullpath) >= sizeof(dock_entries[0].file_path)) return;
	for (unsigned i = 0; i < dock_count; i++)
		if (dock_entries[i].file_path[0] && !strcmp(dock_entries[i].file_path, fullpath)) return;
	if (dock_count >= DOCK_MAX_TILES) return;
	const char *slash = strrchr(fullpath, '/');
	const char *name = slash ? slash + 1 : fullpath;
	SpiceFSFileInfo_t info;
	memset(&info, 0, sizeof(info));
	lv_strlcpy(info.name, name, sizeof(info.name));
	info.is_directory = 0;
	bool wide = ScreenWidth() >= 1000 && ScreenHeight() >= 600;
	unsigned index = dock_count;
	DockTile(name, wide ? 92 : 86, FileIcon(&info), DockFileOpen, wide);
	if (dock_count > index)
		lv_strlcpy(dock_entries[index].file_path, fullpath, sizeof(dock_entries[index].file_path));
}

static int DockIndexUnder(int32_t x, int32_t y)
{
	if (!dock || lv_obj_has_flag(dock, LV_OBJ_FLAG_HIDDEN)) return -1;
	lv_point_t point = { x, y };
	lv_obj_t *under = lv_indev_search_obj(dock, &point);
	for (lv_obj_t *o = under; o && o != dock; o = lv_obj_get_parent(o))
		for (unsigned i = 0; i < dock_count; i++)
			if (dock_entries[i].obj == o) return (int)i;
	return -1;
}

#include "consent_prompt.inc"

void WB_DesktopCreate(void)
{
	lv_obj_t *splash = SparkSplash();
	uint32_t splash_start = lv_tick_get();
	last_desktop_input = lv_tick_get();
	lv_timer_create(BlankerTimer,250,NULL);
	dos = (DOSLibrary_t *)OpenLibrary(DOS_LIBRARY_NAME, DOS_LIBRARY_VERSION);
	if (dos && dos->library.version >= DOS_CONSENT_LIBRARY_VERSION)
		lv_timer_create(PollConsent, 350, NULL);
	AssociationsLoad();
	FileWorkerStart();
	SystemSettingsLoad();
	desktop = lv_screen_active();
	lv_obj_remove_style_all(desktop);
	lv_obj_remove_flag(desktop, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_text_font(desktop, &wb_font_12, 0);
	lv_obj_set_style_bg_opa(desktop, LV_OPA_COVER, 0);
	lv_obj_add_flag(desktop, LV_OBJ_FLAG_CLICKABLE);
	lv_obj_add_event_cb(desktop, Background, LV_EVENT_CLICKED, NULL);
	lv_obj_add_event_cb(desktop, DrawDesktopTraces, LV_EVENT_DRAW_MAIN, NULL);
	bool wide = ScreenWidth() >= 1000 && ScreenHeight() >= 600;
	lv_obj_t *bar = Box(desktop, ScreenWidth(), 28, 0x283651);
	GlassSurface(bar, true);
	lv_obj_t *brand = Button(bar, wide ? "Spictera Spice" : "Workbench", wide ? 154 : 96, Menu, NULL);
	lv_obj_set_style_bg_opa(brand, LV_OPA_TRANSP, 0);
	lv_obj_set_style_bg_opa(brand, LV_OPA_30, LV_STATE_PRESSED);
	lv_obj_set_style_border_width(brand, 0, 0);
	lv_obj_set_style_text_color(brand, lv_color_white(), 0);

	if (wide)
	{
		lv_obj_t *badge = Box(brand, 20, 20, 0);
		lv_obj_set_style_bg_opa(badge, LV_OPA_TRANSP, 0);
		lv_obj_remove_flag(badge, LV_OBJ_FLAG_CLICKABLE);
		lv_obj_align(badge, LV_ALIGN_LEFT_MID, 7, 0);
		SparkMark(badge, 20, false);
		lv_obj_align(lv_obj_get_child(brand, 0), LV_ALIGN_LEFT_MID, 36, 0);
	}
	lv_obj_t *shell_button = GlassButton(bar, "SpiceShell", 86, OpenShell);
	lv_obj_align(shell_button, LV_ALIGN_LEFT_MID, wide ? 318 : 101, 0);

	if (wide)
	{
		lv_obj_t *workspace = Label(bar, "Desiree Workspace");
		lv_obj_set_style_text_color(workspace, lv_color_hex(0xe8e7fa), 0);
		lv_obj_align(workspace, LV_ALIGN_LEFT_MID, 166, 0);
	}

	lv_timer_create(VoiceTimer,50,NULL);
	CreateStatusIndicators(bar);
	if (ScreenWidth() >= 480)
	{
		lv_obj_t *camera_button = GlassButton(bar,"Cam off",94,ToggleGestureCamera);
		lv_obj_align(camera_button,LV_ALIGN_RIGHT_MID,-124,0);
		camera_indicator = lv_obj_get_child(camera_button,0);
		/* Top-bar listening button: only starts the microphone when the user
		 * has enabled Voice control in Preferences. */
		lv_obj_t *mic_button = GlassButton(bar,"Mic off",84,ToggleVoice);
		lv_obj_align(mic_button,LV_ALIGN_RIGHT_MID,-224,0);
		mic_indicator = lv_obj_get_child(mic_button,0);
	}

	icons[0] = DesktopIcon("SYS:", &desiree_images[DESIREE_SYS], 42, OpenSystem);
	icons[1] = DesktopIcon("Files", &desiree_images[DESIREE_WORK], wide ? 42 : 130, OpenFiles);
	icons[2] = DesktopIcon("Preferences", &tool_image, wide ? 140 : 218, OpenPrefs);
	icons[5] = DesktopIcon("SpiceShell", &desiree_images[DESIREE_SHELL], wide ? 140 : 386, OpenShell);

	if (wide)
	{
		lv_obj_set_pos(icons[0], 34, 62);
		lv_obj_set_pos(icons[1], 198, 62);
		lv_obj_set_pos(icons[2], 34, 190);
		lv_obj_set_pos(icons[5], 198, 190);
		for (unsigned i = 0; i < sizeof(icons) / sizeof(icons[0]); i++)
		{
			if (!icons[i]) continue;

			lv_obj_t *image = lv_obj_get_child(icons[i], 0);
			lv_image_set_scale(image, 416);
			lv_obj_set_size(icons[i], 114, 98);
			lv_obj_align(image, LV_ALIGN_TOP_MID, 0, 12);
			lv_obj_set_style_text_font(lv_obj_get_child(icons[i], 1), &lv_font_montserrat_16, 0);
		}
	}
	else if (ScreenHeight() < 475) lv_obj_set_pos(icons[5], 84, 42);

	bool compact_dock = ScreenWidth() < 486;
	dock = Box(desktop, wide ? 676 : compact_dock ? 314 : 486, wide ? 84 : ScreenHeight() < 360 ? 40 : 62, 0x26304a);
	lv_obj_align(dock, LV_ALIGN_BOTTOM_MID,
		wide || compact_dock ? 0 : LV_MIN(44, (ScreenWidth() - 486) / 2), -4);
	GlassSurface(dock, true);
	lv_obj_set_style_bg_color(dock, lv_color_hex(0x5b6986), 0);
	lv_obj_set_style_bg_grad_color(dock, lv_color_hex(0x252b44), 0);
	lv_obj_set_style_border_color(dock, lv_color_hex(0xb2bcdb), 0);
	lv_obj_set_style_shadow_width(dock, 8, 0);
	lv_obj_set_style_shadow_opa(dock, LV_OPA_40, 0);
	lv_obj_set_style_pad_hor(dock, 6, 0);
	lv_obj_set_style_pad_column(dock, 4, 0);
	lv_obj_set_style_radius(dock, 10, 0);
	lv_obj_set_flex_flow(dock, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(dock, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
	lv_obj_add_flag(dock, LV_OBJ_FLAG_OVERFLOW_VISIBLE);
	lv_timer_create(DockHoverTick, 60, NULL);
	lv_timer_create(DesktopDragPoll, 40, NULL);
	const char *preferences = compact_dock ? "Prefs" : "Preferences";
	int files_width = wide ? 92 : compact_dock ? 52 : 86;
	int notes_width = wide ? 92 : compact_dock ? 52 : 86;
	int prefs_width = wide ? 92 : compact_dock ? 52 : 86;
	int shell_width = wide ? 92 : compact_dock ? 70 : 86;
	int web_width = wide ? 92 : compact_dock ? 56 : 86;

	if (ScreenHeight() >= 360)
	{
		DockTile("Files", files_width, &desiree_images[DESIREE_FILES], OpenFiles, wide);
		DockTile("Notes", notes_width, &desiree_images[DESIREE_NOTES], OpenNotes, wide);
		DockTile(preferences, prefs_width, &tool_image, OpenPrefs, wide);
		DockTile("SpiceShell", shell_width, &desiree_images[DESIREE_SHELL], OpenShell, wide);
		DockTile("SpiceNet", web_width, &desiree_images[DESIREE_WEB], OpenWeb, wide);
	}
	else
	{
		GlassButton(dock, "Files", files_width, OpenFiles);
		GlassButton(dock, "Notes", notes_width, OpenNotes);
		GlassButton(dock, preferences, prefs_width, OpenPrefs);
		GlassButton(dock, "SpiceShell", shell_width, OpenShell);
		GlassButton(dock, "SpiceNet", web_width, OpenWeb);
	}

	menu = Box(desktop, 174, 364, 0xd8d8d8);
	GlassSurface(menu, false);
	lv_obj_set_style_radius(menu, 8, 0);
	lv_obj_set_flex_flow(menu, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(menu, 7, 0); lv_obj_set_style_pad_row(menu, 8, 0);
	Button(menu, "Open Files", 158, OpenFiles, NULL);
	Button(menu, "Notes", 158, OpenNotes, NULL);
	Button(menu, "Preferences", 158, OpenPrefs, NULL);
	Button(menu, "SpiceNet", 158, OpenWeb, NULL);
	Button(menu, "MOD Player", 158, OpenModPlayer, NULL);
	Button(menu, "MP3 Player", 158, OpenMp3Player, NULL);
	Button(menu, "Video Player", 158, OpenVideoPlayer, NULL);
	Button(menu, "SpiceShell", 158, OpenShell, NULL);
	Button(menu, "Voice Control", 158, ToggleVoice, NULL);
	Button(menu, "Clap Gestures", 158, ToggleVoice, (void *)1);
	lv_obj_set_style_max_height(menu, ScreenHeight() - 30, 0);
	lv_obj_add_flag(menu, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_scroll_dir(menu, LV_DIR_VER);
	icons[3] = DesktopIcon("SpiceNet", &desiree_images[DESIREE_WEB], 306, OpenWeb);
	trash_gadget = DesktopIcon("Trash",&native_trash_image,ScreenHeight()-84,OpenTrash);
	lv_obj_set_x(trash_gadget,ScreenWidth()-88);
	icons[4] = trash_gadget;
	HideMenu();
	ApplyAppearance();
	OpenFiles(NULL);

	if (!wide) OpenNotes(NULL);

	FileRequest(FILE_DEFAULTS,"/ENVARC/sys");
	uint32_t elapsed = lv_tick_elaps(splash_start);

	if (elapsed < 650)
	{
		static volatile uint32_t splash_wait;
		uint64_t now;
		__asm__ volatile("rdtime %0" : "=r"(now));
		WaitWordUntil(&splash_wait, 0, now + (650 - elapsed) * 10000u);
	}

	lv_obj_delete(splash);

	/* Start the dedicated browser desktop without requiring a pointer grab.
	 * Resolve the dock height before placing the first browser window. */
	if(BrowserViewAutoStart())
	{
		lv_obj_update_layout(dock);
		OpenWeb(NULL);
	}
}
