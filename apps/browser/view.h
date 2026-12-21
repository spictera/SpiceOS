#ifndef BROWSER_VIEW_H
#define BROWSER_VIEW_H
#include "lvgl.h"
/* Frontend is currently hosted by the single Workbench LVGL task. */
int BrowserViewAutoStart(void);
int BrowserViewWebKitEnabled(void);
int BrowserViewKey(uint32_t key);
void BrowserViewCreate(lv_obj_t *parent);
void BrowserViewNavigate(const char *url);
#endif
