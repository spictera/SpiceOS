#ifndef WB_WASM_HOST_H
#define WB_WASM_HOST_H
#include "libraries/dos_library.h"
#include <stdbool.h>
#include <stdint.h>

/* These entry points run on the Workbench UI task. */
bool wb_launch_wasm(DOSLibrary_t *dos, const char *path, int argc,
                    const char *const *argv);
bool WB_WasmKey(unsigned device, uint16_t code, int value);
bool WB_WasmPointer(int32_t x, int32_t y, uint16_t button, bool down);
bool WB_WasmScroll(int32_t x, int32_t y, int32_t steps);
void WB_WasmResetInput(void);
#endif
