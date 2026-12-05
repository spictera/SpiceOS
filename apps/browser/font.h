#ifndef BROWSER_FONT_H
#define BROWSER_FONT_H
#include "styled.h"
#include "lvgl.h"
int BrowserFontsPrepare(StyledPage *);
int BrowserFontsNext(char url[HTTP_URL_SIZE]);
void BrowserFontsLoaded(const HttpResult *,const char *);
const lv_font_t *BrowserFontForNode(const StyledNode *,int pixels,const lv_font_t *fallback);
int BrowserFontIsNative(const lv_font_t *);
void BrowserFontsClear(void);
void BrowserFontSetText(lv_obj_t *,const StyledNode *,const char *);
#endif
