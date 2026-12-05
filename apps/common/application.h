#ifndef SPICEOS_APPLICATION_H
#define SPICEOS_APPLICATION_H
#include "lvgl.h"
#include <stdint.h>
#define APPLICATION_ABI 1

enum { 
	APP_MEDIA_PREVIOUS = 0x10000, 
	APP_MEDIA_NEXT, 
	APP_MEDIA_PLAY_PAUSE 
};

#define APPLICATION_UI_FUNCTIONS(X) \
	X(lv_obj_create) \
	X(lv_button_create) \
	X(lv_label_create) \
	X(lv_label_set_text) \
	X(lv_label_set_text_fmt) \
	X(lv_textarea_create) \
	X(lv_textarea_set_one_line) \
	X(lv_textarea_set_text) \
	X(lv_textarea_get_text) \
	X(lv_textarea_set_max_length) \
	X(lv_textarea_set_placeholder_text) \
	X(lv_obj_set_size) \
	X(lv_obj_set_width) \
	X(lv_obj_set_height) \
	X(lv_obj_set_pos) \
	X(lv_obj_align) \
	X(lv_obj_set_flex_flow) \
	X(lv_obj_set_flex_grow) \
	X(lv_obj_set_style_pad_all) \
	X(lv_obj_set_style_pad_row) \
	X(lv_obj_set_style_pad_column) \
	X(lv_obj_set_style_bg_color) \
	X(lv_obj_set_style_bg_opa) \
	X(lv_obj_set_style_text_color) \
	X(lv_obj_set_style_border_width) \
	X(lv_obj_set_style_border_color) \
	X(lv_obj_set_style_radius) \
	X(lv_obj_add_event_cb) \
	X(lv_obj_clean) \
	X(lv_obj_add_flag) \
	X(lv_obj_remove_flag) \
	X(lv_obj_move_foreground) \
	X(lv_event_get_user_data) \
	X(lv_event_get_target) \
	X(lv_timer_create) \
	X(lv_slider_create) \
	X(lv_slider_set_range) \
	X(lv_slider_set_value) \
	X(lv_slider_get_value) \
	X(lv_color_hex) \
	X(lv_pct) X(lv_snprintf) \
	X(lv_canvas_create) X(lv_canvas_set_buffer) X(lv_obj_invalidate) \
	X(lv_obj_get_parent) X(lv_obj_has_flag)

typedef struct ApplicationUI {
	#define APP_UI_FIELD(name) __typeof__(&name) name;
		APPLICATION_UI_FUNCTIONS(APP_UI_FIELD)
	#undef APP_UI_FIELD
} ApplicationUI;

typedef struct ApplicationHost {
	unsigned version,size;
	lv_obj_t   *(*window)      (const char *title,int width,int height,void (*on_close)(void));
	void        (*show_window) (lv_obj_t *content);
	void        (*log)         (const char *);
	ApplicationUI ui;
	const char *(*mime_type)   (const char *path);
	const char *(*file_handler)(const char *path);
	void (*video_view)(lv_obj_t *viewport, lv_obj_t *canvas, bool fullscreen);
	void (*media_keys)(lv_obj_t *content, bool (*handler)(uint32_t key, bool repeat));
	void (*video_present)(lv_obj_t *canvas, const uint32_t *pixels, unsigned width, unsigned height);
	/* Canvas-local coordinates and button bits (left 1, right 2). */
	bool (*canvas_pointer)(lv_obj_t *canvas, int32_t *x, int32_t *y, int *buttons);
} ApplicationHost;

typedef struct Application {
	unsigned version;
	void (*show)     (void);
	void (*open_file)(const char *path);
	void (*stop)     (void);
} Application;

typedef const Application *(*ApplicationEntry)(const ApplicationHost *);

#endif
