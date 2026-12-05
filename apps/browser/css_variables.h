#ifndef BROWSER_CSS_VARIABLES_H
#define BROWSER_CSS_VARIABLES_H
#include <libcss/libcss.h>
typedef struct BrowserVariables BrowserVariables;
BrowserVariables *BrowserVariablesCreate(BrowserVariables *parent);
void BrowserVariablesDestroy(BrowserVariables *);
css_error BrowserVariablesSet(BrowserVariables *,lwc_string *,lwc_string *,css_origin,uint32_t,bool);
css_error BrowserVariablesExpand(BrowserVariables *,lwc_string *,lwc_string **);
#endif
