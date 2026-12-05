#ifndef BROWSER_STYLED_H
#define BROWSER_STYLED_H
#include "http.h"
#include "css_variables.h"
#include "grid.h"
#include <dom/dom.h>
#include <libcss/libcss.h>
typedef struct StyledNode StyledNode;
typedef struct StyledSheet StyledSheet;
typedef struct StyledPage {
	dom_document *document;
	StyledNode *root,*nodes;
	StyledSheet *sheets,*last_sheet;
	css_select_ctx *selection;
	css_unit_ctx units;
	css_media media;
	char url[HTTP_URL_SIZE],base[HTTP_URL_SIZE],title[128];
	unsigned node_count,sheet_count,failed_sheets;
	int error,plain_view;
} StyledPage;
struct StyledNode {
	StyledNode *parent,*first,*last,*next,*previous,*all_next;
	StyledPage *page;
	dom_node *dom;
	dom_node_type type;
	lwc_string *name,*id,**classes;
	uint32_t class_count;
	char *text;
	struct StyledAttribute *attributes;
	css_computed_style *style;
	css_stylesheet *inline_style;
	void *css_data,*view;
	BrowserVariables *variables[CSS_PSEUDO_ELEMENT_COUNT];
	BrowserGrid *grid[CSS_PSEUDO_ELEMENT_COUNT];
	StyledNode *before,*after;
	int has_text,generated;
	unsigned pseudo_kind;
};
struct StyledSheet {
	StyledSheet *next;
	css_stylesheet *sheet;
	StyledSheet *parent;
	char url[HTTP_URL_SIZE];
	char *source,*media;
	size_t length;
	int external,loaded,registered,ua;
};
StyledPage *StyledPageCreate(const char *,size_t,const char *,int width,int height);
void StyledPageDestroy(StyledPage *);
int StyledPageRefresh(StyledPage *);
/* Next external CSS (including imports); NULL means style selection can run. */
StyledSheet *StyledPageNextSheet(StyledPage *);
int StyledPageLoadSheet(StyledPage *,StyledSheet *,const char *,size_t,const char *final_url,int failed);
int StyledPageSelect(StyledPage *,int width,int height);
char *StyledAttr(const StyledNode *,const char *); /* caller frees; missing => NULL */
int StyledName(const StyledNode *,const char *);
int StyledPixels(const StyledNode *,css_fixed,css_unit,int percent_base);
#endif
