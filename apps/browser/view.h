#ifndef BROWSER_VIEW_H
#define BROWSER_VIEW_H
#include "lvgl.h"
/* Frontend is currently hosted by the single Workbench LVGL task. */
void BrowserViewCreate(lv_obj_t *parent);
void BrowserViewNavigate(const char *url);
#endif
