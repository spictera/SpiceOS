#ifndef WORKBENCH_WASM_H
#define WORKBENCH_WASM_H
#include <stdint.h>

enum {
	WB_KEY_UP     = 1u << 0, 
	WB_KEY_DOWN   = 1u << 1, 
	WB_KEY_LEFT   = 1u << 2,
	WB_KEY_RIGHT  = 1u << 3, 
	WB_KEY_ENTER  = 1u << 4, 
	WB_KEY_SPACE  = 1u << 5,
	WB_KEY_ESCAPE = 1u << 6, 
	WB_KEY_Z      = 1u << 7, 
	WB_KEY_X      = 1u << 8,
	WB_KEY_A      = 1u << 9, 
	WB_KEY_B      = 1u << 10,
};

#ifdef __wasm__
	#define WB_IMPORT(name) __attribute__((import_module("workbench"), import_name(#name)))
	WB_IMPORT(wb_create_canvas_window)
	int32_t wb_create_canvas_window(const char *title, int32_t width, int32_t height, uint32_t tick_callback);
	WB_IMPORT(wb_blit) void wb_blit(const uint32_t *pixels, uint32_t bytes);
	WB_IMPORT(wb_get_keys) uint32_t wb_get_keys(void);
	/* One WB_KEY bit per press, or zero when there is no queued press. */
	WB_IMPORT(wb_next_key) uint32_t wb_next_key(void);
	WB_IMPORT(wb_get_mouse)
	int32_t wb_get_mouse(int32_t *x, int32_t *y, uint32_t *buttons);
	WB_IMPORT(wb_get_wheel) int32_t wb_get_wheel(void);
	WB_IMPORT(wb_audio_init) int32_t wb_audio_init(int32_t rate, int32_t channels);
	WB_IMPORT(wb_audio_write) int32_t wb_audio_write(const int16_t *samples, uint32_t bytes);
	#undef WB_IMPORT
	#endif
#endif
