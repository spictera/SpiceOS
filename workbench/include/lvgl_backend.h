#ifndef WB_LVGL_BACKEND_H
#define WB_LVGL_BACKEND_H
#include "lvgl.h"
int WB_LVGLInitialize(void);
void WB_LVGLRun(void);
void WB_LVGLRequestFrame(void);
void WB_LVGLBusy(void);
uint32_t WB_LVGLInputTime(void);
void WB_LVGLPointer(int32_t *x,int32_t *y,int *down);
bool WB_LVGLRightButton(void);
void WB_LVGLHideCursor(bool hide);
int WB_DesktopInput(void);
int WB_DesktopWheelStep(void);
void WB_DesktopCreate(void);
void WB_DesktopPump(void);
void WB_DesktopWindowMotion(int32_t x, int32_t y);
void WB_DesktopWindowRelease(void);
bool WB_DesktopKey(uint32_t key, bool repeat);
void WB_DesktopPresented(void);
void WB_DesktopContext(int32_t x, int32_t y);
#endif
