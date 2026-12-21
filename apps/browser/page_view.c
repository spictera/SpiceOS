/* LVGL box bridge for the retained DOM and LibCSS computed styles. The browser
 * UI owns these objects; networking and image decoding remain on the worker. */
#include "page_view.h"
#include "styled.h"
#include "font.h"
#include "javascript.h"
static BrowserScripts *scripts;
static int scripts_finished,blocking_finished,fonts_finished,fonts_dirty;
#include "document.h"
#include "view.h"
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
typedef struct PageImage {
	struct PageImage *next;
	StyledNode *node;
	lv_obj_t *holder,*image;
	BrowserBitmap *bitmap;
	lv_image_dsc_t descriptor;
	char *src,*fallback;
	int background,used_fallback,done,borrowed;
} PageImage;

typedef struct PageStyleResponse {
	struct PageStyleResponse *next;
	char requested_url[HTTP_URL_SIZE],final_url[HTTP_URL_SIZE];
	size_t length;
	char body[];
} PageStyleResponse;

enum {
	PAGE_STYLE_CACHE_LIMIT   = 2 * 1024 * 1024,
	PAGE_STYLE_CACHE_ENTRIES = 32
};

static PageStyleResponse *style_responses;
static size_t cached_style_bytes;
static unsigned cached_styles;
static StyledPage *current;
static StyledSheet *active_sheet;
static PageImage *images,*last_image,*active_image;
static lv_obj_t *viewport;
static int drawn,selected,select_failed,plain_view;
static lv_font_t fonts[6];
extern void uart_puts(const char *);

static int IsFlex(const css_computed_style *s)
{
	unsigned d = css_computed_display(s,false);
	return d == CSS_DISPLAY_FLEX || d == CSS_DISPLAY_INLINE_FLEX;
}

static const lv_font_t *Font(const StyledNode *n)
{
	css_fixed value;
	css_unit unit;
	css_computed_font_size(n->style,&value,&unit);
	int pixels = StyledPixels(n,value,unit,16);
	unsigned i = pixels <= 14 ? 0 : pixels <= 17 ? 1 : pixels <= 22 ? 2 : pixels <= 28 ? 3 : pixels <= 40 ? 4 : 5;
	return BrowserFontForNode(n,pixels,&fonts[i]);
}

static BrowserGrid *GridStyle(const StyledNode *n)
{
return n->generated ? n->parent->grid[n->pseudo_kind] : n->grid[CSS_PSEUDO_ELEMENT_NONE];
}

static int IsGrid(const css_computed_style *s)
{
	unsigned d = css_computed_display(s,false);
	return d == CSS_DISPLAY_GRID || d == CSS_DISPLAY_INLINE_GRID;
}

static lv_grid_align_t GridAlign(const char *value)
{
	if(!value)return LV_GRID_ALIGN_STRETCH;
	while(*value == ' ')value++;
	if(!strncmp(value,"center",6))return LV_GRID_ALIGN_CENTER;
	if(!strncmp(value,"end",3)||!strncmp(value,"flex-end",8))return LV_GRID_ALIGN_END;
	if(!strncmp(value,"start",5)||!strncmp(value,"flex-start",10))return LV_GRID_ALIGN_START;
	return LV_GRID_ALIGN_STRETCH;
}

static int GridFree(const unsigned char *occupied,int col,int row,int cols,int rows,int span_col,int span_row)
{
	if(col < 0 || row < 0 || col + span_col > cols || row + span_row > rows) return 0;
	for(int y = row;y < row + span_row;y++)
		for(int x = col;x < col + span_col;x++)
			if(occupied[y*BROWSER_GRID_TRACKS+x])return 0;
	return 1;
}

static void ApplyGrid(lv_obj_t *obj,StyledNode *n)
{
	BrowserGrid *grid = GridStyle(n);

	if(!grid)
	{
		grid = calloc(1,sizeof(*grid));

		if(!grid)return;

		n->grid[CSS_PSEUDO_ELEMENT_NONE]=grid;
	}

	lv_obj_update_layout(viewport);
	css_fixed v;
	css_unit unit;
	int em = Font(n)->line_height,rem=16;
	int width = lv_obj_get_content_width(obj),height=-1;

	if(css_computed_height(n->style,&v,&unit) == CSS_HEIGHT_SET) height = lv_obj_get_content_height(obj);

	int column_gap = lv_obj_get_style_pad_column(obj,0),row_gap=lv_obj_get_style_pad_row(obj,0);

	if(grid->value[GRID_GAP])
	{
		int32_t gaps[2];
		int count = BrowserGridTracks(grid->value[GRID_GAP],width,0,em,rem,gaps,2);
		if(count)
		{
			row_gap = gaps[0] < 0 ? 0 : gaps[0];
			column_gap = count > 1 ? gaps[1] : row_gap;
			lv_obj_set_style_pad_row(obj,row_gap,0);
			lv_obj_set_style_pad_column(obj,column_gap,0);
		}
 	}

	int columns = BrowserGridTracks(grid->value[GRID_COLUMNS],width,column_gap,em,rem,grid->columns,BROWSER_GRID_TRACKS);

	if((int)grid->area_columns>columns)
	{
		for(int i = columns;i < (int)grid->area_columns;i++) grid->columns[i]=-1;
		columns = (int)grid->area_columns;
	}
	if(columns < 1)
	{
		columns = 1;
		grid->columns[0] = width;
	}

	int explicit_rows = BrowserGridTracks(grid->value[GRID_ROWS],height,row_gap,em,rem,grid->rows,BROWSER_GRID_ROWS);

	if((int)grid->area_rows>explicit_rows)
	{
		for(int i = explicit_rows;i < (int)grid->area_rows;i++)
			grid->rows[i]=-1;
		explicit_rows=(int)grid->area_rows;
	}

	unsigned child_count = lv_obj_get_child_count(obj);
	int rows = explicit_rows;
	unsigned char occupied[BROWSER_GRID_TRACKS*BROWSER_GRID_ROWS]={0};
	const char *flow = grid->value[GRID_FLOW];
	int dense = flow && strstr(flow,"dense"),by_column=flow&&strstr(flow,"column");

	if(by_column && rows < 1)rows = 1;

	int explicit_columns = columns;

	for(unsigned i = 0;i < child_count;i++)
	{
		StyledNode *item = lv_obj_get_user_data(lv_obj_get_child(obj,i));
		BrowserGrid *style=item && item->type == DOM_ELEMENT_NODE ? GridStyle(item) : NULL;
		int span = 1,end_span = 1,col = BrowserGridLine(style ? style->value[GRID_COLUMN_START] : NULL,(unsigned)explicit_columns,&span);
		int end = BrowserGridLine(style ? style->value[GRID_COLUMN_END] : NULL,(unsigned)explicit_columns,&end_span);

		if(end_span > span) span = end_span;

		int needed = col >= 0 ? col + span : span;

		if(end > needed) needed = end;
		if(needed > columns && needed <= BROWSER_GRID_TRACKS) columns = needed;
	}
	if(by_column && rows > 0)
	{
		unsigned needed =(child_count + (unsigned)rows  -1) / (unsigned)rows;

		if(needed > (unsigned)columns && needed <= BROWSER_GRID_TRACKS) columns = (int)needed;
	}

	int32_t auto_column[1];
	int has_auto_column = BrowserGridTracks(grid->value[GRID_AUTO_COLUMNS],width,column_gap,em,rem,auto_column,1);

	for(int x = explicit_columns;x < columns;x++) grid->columns[x] = has_auto_column?auto_column[0]:-1;
	int cursor_col = 0,cursor_row = 0;

	/* Explicitly positioned items reserve their cells before auto-placement. */

	for(unsigned pass = 0;pass < 2;pass++)
		for(unsigned i = 0;i < child_count;i++)
		{
			lv_obj_t *child = lv_obj_get_child(obj,i);
			StyledNode *item = lv_obj_get_user_data(child);

			if(lv_obj_has_flag(child,LV_OBJ_FLAG_FLOATING)||lv_obj_has_flag(child,LV_OBJ_FLAG_HIDDEN))continue;

			BrowserGrid *style = item && item->type == DOM_ELEMENT_NODE ? GridStyle(item) : NULL;
			int span_col = 1,span_row = 1,end_span = 1;
			int col = BrowserGridLine(style  ?style->value[GRID_COLUMN_START] : NULL,(unsigned)columns,&span_col);
			int row = BrowserGridLine(style ? style->value[GRID_ROW_START] : NULL,(unsigned)(explicit_rows > 0 ? explicit_rows : 1),&span_row);

			if(style) BrowserGridAreaPosition(grid,style->value[GRID_ROW_START],&col,&row,&span_col,&span_row);

			int end = BrowserGridLine(style ? style->value[GRID_COLUMN_END] : NULL,(unsigned)columns,&end_span);

			if(end >= 0)
			{
				if(col >= 0)span_col = end > col ? end-col : 1;
				else col = end-span_col;
			}
			else if(end_span > 1)span_col = end_span;

			end = BrowserGridLine(style ? style->value[GRID_ROW_END] : NULL,(unsigned)(explicit_rows > 0 ? explicit_rows : 1),&end_span);
			if(end >= 0)
			{
				if(row >= 0) span_row = end > row ? end - row : 1;
				else row = end - span_row;
			}
			else if(end_span > 1)span_row = end_span;

			if(span_col > columns)span_col = columns;
			if(span_row > BROWSER_GRID_ROWS)span_row = BROWSER_GRID_ROWS;

			int explicit_item = col >= 0 && row >= 0;

			if((pass == 0) != explicit_item)continue;
			if(!explicit_item)
			{
				int start = dense ? 0 : (by_column ? cursor_col * (rows ? rows : 1) + cursor_row : cursor_row * columns + cursor_col);
				int found = 0;

				for(int k = start;k < BROWSER_GRID_TRACKS * BROWSER_GRID_ROWS;k++)
				{
					int x = by_column ? k / (rows ? rows : 1) : k % columns,y = by_column ? k % (rows ? rows : 1) : k / columns;
					if(col >= 0) x = col;
					if(row >= 0) y = row;
					if(GridFree(occupied,x,y,columns,BROWSER_GRID_ROWS,span_col,span_row))
					{
						col = x;
						row = y;
						found = 1;
						break;
					}
				}
				if(!found)continue;
			}

			if(col < 0 || row < 0|| col + span_col > columns || row + span_row > BROWSER_GRID_ROWS)continue;

			for(int y = row;y < row + span_row;y++)
				for(int x = col;x < col + span_col;x++)
					occupied[y * BROWSER_GRID_TRACKS + x] = 1;

			if(row + span_row > rows)rows = row + span_row;
			if(!explicit_item)
			{
				if(by_column)
				{
					cursor_col = col;
					cursor_row = row + span_row;
					if(cursor_row >= rows)
					{
						cursor_row = 0;
						cursor_col++;
					}
				}
				else
				{
					cursor_col = col + span_col;
					cursor_row = row;

					if(cursor_col >= columns)
					{
						cursor_col = 0;
						cursor_row++;
					}
				}
			}

			const char *justify = style ? style->value[GRID_JUSTIFY_SELF] : NULL;

			if(!justify || !strncmp(justify,"auto",4)) justify = grid->value[GRID_JUSTIFY_ITEMS];

			lv_grid_align_t xalign = GridAlign(justify),yalign = LV_GRID_ALIGN_STRETCH;

			if(item && item->style)
			{
				if(css_computed_width(item->style,&v,&unit) == CSS_WIDTH_SET && xalign == LV_GRID_ALIGN_STRETCH)
					xalign = LV_GRID_ALIGN_START;
				if(css_computed_height(item->style,&v,&unit) == CSS_HEIGHT_SET)	
					yalign = LV_GRID_ALIGN_START;

				unsigned align = css_computed_align_self(item->style);

				if(align == CSS_ALIGN_SELF_AUTO)
					align=css_computed_align_items(n->style);

				if(align == CSS_ALIGN_SELF_CENTER)
					yalign = LV_GRID_ALIGN_CENTER;
				else if(align == CSS_ALIGN_SELF_FLEX_END)
					yalign = LV_GRID_ALIGN_END;
				else if(align == CSS_ALIGN_SELF_FLEX_START)
					yalign = LV_GRID_ALIGN_START;
			}

			lv_obj_set_grid_cell(child,xalign,col,span_col,yalign,row,span_row);
		}
		if(grid->value[GRID_COLUMNS] && strstr(grid->value[GRID_COLUMNS],"auto-fit"))
		{
			unsigned used = 0;
			for(unsigned y = 0;y < (unsigned)rows;y++)
				for(unsigned x = 0;x < (unsigned)columns;x++)
					if(occupied[y * BROWSER_GRID_TRACKS+x] && x + 1 > used)
						used = x + 1;

			if(used && used < (unsigned)columns)
			{
				int count = BrowserGridTracks(grid->value[GRID_COLUMNS],width,column_gap,em,rem,grid->columns,used);
				if(count > 0) columns = count;
			}
		}

		if(rows < 1) rows = 1;

		int32_t automatic[1];
		int auto_count = BrowserGridTracks(grid->value[GRID_AUTO_ROWS],height,row_gap,em,rem,automatic,1);

		for(int y = explicit_rows;y < rows;y++) 
			grid->rows[y] = auto_count ? automatic[0] : -1;
		for(int x = 0;x < columns;x++)
			if(grid->columns[x] < 0)
				grid->columns[x] = LV_GRID_CONTENT;

		for(int y = 0;y < rows;y++)
			if(grid->rows[y] < 0)
				grid->rows[y] = LV_GRID_CONTENT;

		grid->columns[columns] = LV_GRID_TEMPLATE_LAST;
		grid->rows[rows]       = LV_GRID_TEMPLATE_LAST;
		grid->column_count     = columns;
		grid->row_count        = rows;
		lv_obj_set_grid_dsc_array(obj,grid->columns,grid->rows);
		lv_obj_set_grid_align(obj,LV_GRID_ALIGN_START,LV_GRID_ALIGN_START);
}

static int Length(const StyledNode *n,css_fixed length,css_unit unit,int base)
{
	return unit == CSS_UNIT_PCT ? lv_pct(FIXTOINT(length)) : StyledPixels(n,length,unit,base);
}

static lv_color_t Color(css_color c)
{
	return lv_color_hex(c&0xffffff);
}

static lv_flex_align_t Justify(unsigned value)
{
	switch(value)
	{
		case CSS_JUSTIFY_CONTENT_CENTER:
			return LV_FLEX_ALIGN_CENTER;
		case CSS_JUSTIFY_CONTENT_FLEX_END:
			return LV_FLEX_ALIGN_END;
		case CSS_JUSTIFY_CONTENT_SPACE_BETWEEN:
			return LV_FLEX_ALIGN_SPACE_BETWEEN;
		case CSS_JUSTIFY_CONTENT_SPACE_AROUND:
			return LV_FLEX_ALIGN_SPACE_AROUND;
		case CSS_JUSTIFY_CONTENT_SPACE_EVENLY:
			return LV_FLEX_ALIGN_SPACE_EVENLY;
		default:
			return LV_FLEX_ALIGN_START;
	}
}

static lv_flex_align_t Align(unsigned value)
{
	switch(value)
	{
		case CSS_ALIGN_ITEMS_CENTER:
			return LV_FLEX_ALIGN_CENTER;
		case CSS_ALIGN_ITEMS_FLEX_END:
			return LV_FLEX_ALIGN_END;
		default:
			return LV_FLEX_ALIGN_START;
	}
}

static void Apply(lv_obj_t *obj,StyledNode *n,int text)
{
	const css_computed_style *s=n->style;
	css_fixed v;
	css_unit u;
	css_color color;
	lv_obj_remove_style_all(obj);
	lv_obj_remove_flag(obj,LV_OBJ_FLAG_SCROLLABLE);
	const lv_font_t *font=Font(n);
	lv_obj_set_style_text_font(obj,font,0);

	if(css_computed_color(s,&color) == CSS_COLOR_COLOR)
		lv_obj_set_style_text_color(obj,Color(color),0);
	if(css_computed_background_color(s,&color) == CSS_BACKGROUND_COLOR_COLOR)
	{
		lv_obj_set_style_bg_color(obj,Color(color),0);
		lv_obj_set_style_bg_opa(obj,color>>24,0);
	}
	unsigned decoration = css_computed_text_decoration(s);
	lv_obj_set_style_text_decor(obj,(decoration&CSS_TEXT_DECORATION_UNDERLINE?LV_TEXT_DECOR_UNDERLINE:0)|(decoration&CSS_TEXT_DECORATION_LINE_THROUGH?LV_TEXT_DECOR_STRIKETHROUGH:0),0);
	unsigned align = css_computed_text_align(s);
	lv_obj_set_style_text_align(obj,align == CSS_TEXT_ALIGN_CENTER ? LV_TEXT_ALIGN_CENTER : align == CSS_TEXT_ALIGN_RIGHT ? LV_TEXT_ALIGN_RIGHT:LV_TEXT_ALIGN_LEFT,0);

	if(css_computed_opacity(s,&v) == CSS_OPACITY_SET)
		lv_obj_set_style_opa(obj,(int64_t)v*255/(1<<CSS_RADIX_POINT),0);
	if(css_computed_visibility(s) != CSS_VISIBILITY_VISIBLE)
		lv_obj_set_style_opa(obj,LV_OPA_TRANSP,0);

	int font_height = font->line_height;
	css_fixed font_value;
	css_unit font_unit;
	css_computed_font_size(s,&font_value,&font_unit);
	int css_size = StyledPixels(n,font_value,font_unit,16);
	unsigned line = css_computed_line_height(s,&v,&u);

	if(!BrowserFontIsNative(font) && line == CSS_LINE_HEIGHT_NUMBER)
		lv_obj_set_style_text_line_space(obj,((int64_t)v*css_size>>CSS_RADIX_POINT)-font_height,0);
	else if(!BrowserFontIsNative(font) && line == CSS_LINE_HEIGHT_DIMENSION)
		lv_obj_set_style_text_line_space(obj,StyledPixels(n,v,u,font_height)-font_height,0);
	if(text)
	{
		lv_obj_set_width(obj,LV_SIZE_CONTENT);
		lv_obj_set_style_max_width(obj,lv_pct(100),0);
		return;
	}

	int width = lv_obj_get_content_width(viewport),height = lv_obj_get_content_height(viewport);
	unsigned display = css_computed_display(s,n->parent == NULL);
	int flex_child = n->parent && n->parent->style && (IsFlex(n->parent->style)||IsGrid(n->parent->style));
	int inline_box =! flex_child && (display == CSS_DISPLAY_INLINE||display == CSS_DISPLAY_INLINE_BLOCK||display == CSS_DISPLAY_INLINE_FLEX);
	unsigned parent_direction = flex_child ? css_computed_flex_direction(n->parent->style) : CSS_FLEX_DIRECTION_COLUMN;
	int row_child = flex_child && (parent_direction == CSS_FLEX_DIRECTION_ROW||parent_direction == CSS_FLEX_DIRECTION_ROW_REVERSE);
	lv_obj_set_size(obj,inline_box||row_child ? LV_SIZE_CONTENT : lv_pct(100),LV_SIZE_CONTENT);

	if(css_computed_width(s,&v,&u) == CSS_WIDTH_SET)
		lv_obj_set_width(obj,Length(n,v,u,width));
	else if(inline_box && !StyledName(n,"img"))
	{
		dom_string *value = NULL;
		dom_node_get_text_content(n->dom,&value);
		int natural = value ? lv_text_get_width((const char *)dom_string_data(value),dom_string_byte_length(value),Font(n),0) : 0;
		dom_string_unref(value);

		if(natural < 1)natural = 1;
		if(natural > width)natural = width;

		lv_obj_set_width(obj,natural);
	}

	if(css_computed_height(s,&v,&u)    ==  CSS_HEIGHT_SET)
		lv_obj_set_height(obj,Length(n,v,u,height));
	if(css_computed_min_width(s,&v,&u)  == CSS_MIN_WIDTH_SET)
		lv_obj_set_style_min_width(obj,Length(n,v,u,width),0);
	if(css_computed_max_width(s,&v,&u)  == CSS_MAX_WIDTH_SET)
		lv_obj_set_style_max_width(obj,Length(n,v,u,width),0);
	if(css_computed_min_height(s,&v,&u) == CSS_MIN_HEIGHT_SET)
		lv_obj_set_style_min_height(obj,Length(n,v,u,height),0);
	if(css_computed_max_height(s,&v,&u) == CSS_MAX_HEIGHT_SET)
		lv_obj_set_style_max_height(obj,Length(n,v,u,height),0);
#define SIDE(side) \
	if(css_computed_padding_##side(s,&v,&u)==CSS_PADDING_SET)lv_obj_set_style_pad_##side(obj,StyledPixels(n,v,u,width),0); \
	if(css_computed_margin_##side(s,&v,&u)==CSS_MARGIN_SET)lv_obj_set_style_margin_##side(obj,StyledPixels(n,v,u,width),0)
	SIDE(top);SIDE(bottom);SIDE(left);SIDE(right);
#undef SIDE
	/* LVGL exposes one border width/color for the complete box. */
	if(css_computed_border_top_width(s,&v,&u) == CSS_BORDER_WIDTH_WIDTH && css_computed_border_top_style(s) != CSS_BORDER_STYLE_NONE)
	{
		lv_obj_set_style_border_width(obj,StyledPixels(n,v,u,width),0);
		css_computed_border_top_color(s,&color);
		lv_obj_set_style_border_color(obj,Color(color),0);
	}
	if(css_computed_column_gap(s,&v,&u) == CSS_COLUMN_GAP_SET)
		lv_obj_set_style_pad_column(obj,StyledPixels(n,v,u,width),0);
	if(css_computed_row_gap(s,&v,&u) == CSS_ROW_GAP_SET)
		lv_obj_set_style_pad_row(obj,StyledPixels(n,v,u,width),0);
	if(IsFlex(s))
	{
		unsigned direction = css_computed_flex_direction(s),wrap = css_computed_flex_wrap(s);
		lv_flex_flow_t flow = direction == CSS_FLEX_DIRECTION_COLUMN ? LV_FLEX_FLOW_COLUMN : direction == CSS_FLEX_DIRECTION_COLUMN_REVERSE ? LV_FLEX_FLOW_COLUMN_REVERSE : direction == CSS_FLEX_DIRECTION_ROW_REVERSE ? LV_FLEX_FLOW_ROW_REVERSE : LV_FLEX_FLOW_ROW;
		if(wrap!=CSS_FLEX_WRAP_NOWRAP)
			flow|=LV_FLEX_WRAP;
		lv_obj_set_flex_flow(obj,flow);
		lv_obj_set_flex_align(obj,Justify(css_computed_justify_content(s)),Align(css_computed_align_items(s)),LV_FLEX_ALIGN_START);
	}
	else lv_obj_set_flex_flow(obj,display==CSS_DISPLAY_TABLE_ROW?LV_FLEX_FLOW_ROW:LV_FLEX_FLOW_COLUMN);
	if(css_computed_flex_grow(s,&v)==CSS_FLEX_GROW_SET&&v>0)
		lv_obj_set_flex_grow(obj,FIXTOINT(v)>255?255:FIXTOINT(v)?FIXTOINT(v):1);
	if(css_computed_position(s)==CSS_POSITION_ABSOLUTE||css_computed_position(s)==CSS_POSITION_FIXED)
	{
		lv_obj_add_flag(obj,LV_OBJ_FLAG_FLOATING);
		if(css_computed_left(s,&v,&u)==CSS_LEFT_SET)lv_obj_set_x(obj,Length(n,v,u,width));
		if(css_computed_top(s,&v,&u)==CSS_TOP_SET)lv_obj_set_y(obj,Length(n,v,u,height));
	}
	css_computed_clip_rect clip;
	if(css_computed_clip(s,&clip)==CSS_CLIP_RECT&&!clip.left_auto&&!clip.right_auto&&!clip.top_auto&&!clip.bottom_auto&&clip.right<=clip.left&&clip.bottom<=clip.top)lv_obj_add_flag(obj,LV_OBJ_FLAG_HIDDEN);
}

static char *Href(StyledNode *n)
{
	for(;n;n=n->parent)
		if(StyledName(n,"a"))return StyledAttr(n,"href");
	return NULL;
}

static void Link(lv_event_t *e)
{
	if(lv_event_get_code(e)!=LV_EVENT_CLICKED)return;

	StyledNode *n=lv_event_get_user_data(e);

	if(!current->plain_view&&!BrowserScriptsClick(scripts,n->type==DOM_TEXT_NODE?n->parent->dom:n->dom))return;

	char *href=Href(n);

	if(!href)return;

	char url[HTTP_URL_SIZE];

	if(strchr(href,':'))BrowserViewNavigate(href);
	else if(!strncmp(current->base,"file:",5))
	{
		size_t used;
		if(href[0]=='/')
		{
			memcpy(url,"file:",5);
			used=5;
		}
		else
		{
			used=strlen(current->base);
			while(used>5&&current->base[used-1]!='/')used--;
			memcpy(url,current->base,used);
		}
		if(strlen(href)<sizeof(url)-used)
		{
			memcpy(url+used,href,strlen(href)+1);
			BrowserViewNavigate(url);
		}
	}
	else if(!HttpResolveURL(current->base,href,url))BrowserViewNavigate(url);
	free(href);
}

static void LinkObject(lv_obj_t *obj,StyledNode *n)
{
	char *href=Href(n);
	if(href||BrowserScriptsActive(scripts))
	{
		lv_obj_add_flag(obj,LV_OBJ_FLAG_CLICKABLE);
		lv_obj_add_event_cb(obj,Link,LV_EVENT_CLICKED,n);
	}
	else lv_obj_remove_flag(obj,LV_OBJ_FLAG_CLICKABLE);free(href);
}

static char *Text(const char *raw,int preserve)
{
	if(!raw)return NULL;

	char *s=malloc(strlen(raw)+1);

	if(!s)return NULL;

	size_t n=0;
	int space=0;
	for(const unsigned char *p=(const unsigned char *)raw;*p;p++)
	{
		if(!preserve&&isspace(*p))
		{
			space=1;
			continue;
		}
		if(space)
		{
			s[n++]=' ';
			space=0;
		}
		s[n++]=*p;
	}
	if(space)s[n++]=' ';

	s[n]=0;

	return s;
}

static int OnlySpace(const char *s)
{
	if(!s)return 1;

	for(;*s;s++)
		if(!isspace((unsigned char)*s))return 0;

	return 1;
}

static PageImage *AddImage(StyledNode *n,lv_obj_t *holder,int background,const char *src,const char *fallback)
{
	if(!src||!*src)return NULL;

	PageImage *image=calloc(1,sizeof(*image));

	if(!image)return NULL;

	image->src=strdup(src);
	image->fallback=fallback?strdup(fallback):NULL;
	image->node=n;
	image->holder=holder;
	image->background=background;

	if(!image->src)
	{
		free(image->fallback);
		free(image);
		return NULL;
	}
	if(last_image)last_image->next=image;
	else images=image;

	last_image=image;

	return image;
}

static void ImageSources(StyledNode *n,char src[HTTP_URL_SIZE],char fallback[HTTP_URL_SIZE])
{
	char *source=StyledAttr(n,"data-src");

	if(!source)source=StyledAttr(n,"data-lazy-src");
	if(!source)source=StyledAttr(n,"src");

	char *set=StyledAttr(n,"data-srcset");

	if(!set)set=StyledAttr(n,"data-lazy-srcset");
	if(!set)set=StyledAttr(n,"srcset");

	src[0]=fallback[0]=0;

	if(source&&strlen(source)<HTTP_URL_SIZE)strcpy(src,source);
	if(set)BrowserImageSelectSource(src,(const unsigned char *)set,strlen(set));
	if(source&&strlen(source)<HTTP_URL_SIZE&&strcmp(source,src))strcpy(fallback,source);

	free(source);free(set);
}

static void DrawNode(StyledNode *,lv_obj_t *,unsigned);
static void DrawChildren(StyledNode *n,lv_obj_t *obj,unsigned depth)
{
	int flex = IsFlex(n->style)||IsGrid(n->style),has_block = 0;
	for(StyledNode *c=n->first;c;c=c->next)
		if(c->style)
		{
			unsigned display = css_computed_display(c->style,false);

			if(display != CSS_DISPLAY_INLINE && display != CSS_DISPLAY_INLINE_BLOCK && display != CSS_DISPLAY_INLINE_FLEX && display != CSS_DISPLAY_NONE)
				has_block=1;
		}
	lv_obj_t *inline_group = NULL;
	for(unsigned phase = 0;phase < 3;phase++)
		for(StyledNode *c = phase == 0 ? n->before : phase == 1 ? n->first : n->after;c;c = phase == 1 ? c->next : NULL)
		{
			if(c->type == DOM_TEXT_NODE && OnlySpace(c->text) && (has_block||flex))
				continue;
			int inlined = c->type == DOM_TEXT_NODE||(c->style && (css_computed_display(c->style,false) == CSS_DISPLAY_INLINE||css_computed_display(c->style,false) == CSS_DISPLAY_INLINE_BLOCK));
			if(!flex && inlined)
			{
				if(!inline_group)
				{
					inline_group = lv_obj_create(obj);
					lv_obj_remove_style_all(inline_group);
					lv_obj_remove_flag(inline_group,LV_OBJ_FLAG_SCROLLABLE|LV_OBJ_FLAG_CLICKABLE);
					lv_obj_set_size(inline_group,lv_pct(100),LV_SIZE_CONTENT);
					lv_obj_set_flex_flow(inline_group,LV_FLEX_FLOW_ROW_WRAP);
				}
				DrawNode(c,inline_group,depth+1);
			}
			else
			{
				inline_group = NULL;
				DrawNode(c,obj,depth+1);
			}
		}
}

static void DrawNode(StyledNode *n,lv_obj_t *parent,unsigned depth)
{
	if(depth > 256)return;
	if(n->type == DOM_TEXT_NODE)
	{
		if(!n->parent||!n->parent->style||!n->text)return;

		unsigned white = css_computed_white_space(n->parent->style);
		char *text = Text(n->text,white == CSS_WHITE_SPACE_PRE||white == CSS_WHITE_SPACE_PRE_WRAP);

		if(!text||!*text)
		{
			free(text);
			return;
		}

		lv_obj_t *label = lv_label_create(parent);
		lv_obj_set_user_data(label,n);
		Apply(label,n->parent,1);
		BrowserFontSetText(label,n->parent,text);
		free(text);
		LinkObject(label,n);
		n->view = label;

		return;
	}
	if(n->type != DOM_ELEMENT_NODE||!n->style||css_computed_display(n->style,n->parent == NULL) == CSS_DISPLAY_NONE)return;

	/* Inline elements contribute styled text to the surrounding line flow. */
	/* Replaced images paint even when display:inline. Direct children of a
	 * flex container are flex items, so their own box must also be retained. */

	if(css_computed_display(n->style,false) == CSS_DISPLAY_INLINE && !StyledName(n,"img") &&
		!(n->parent && n->parent->style && (IsFlex(n->parent->style)||IsGrid(n->parent->style)))){
		n->view = parent;
		if(n->before)
			DrawNode(n->before,parent,depth+1);
		if(n->generated)
		{
			lv_obj_t *label = lv_label_create(parent);
			Apply(label,n,1);
			BrowserFontSetText(label,n,n->text?n->text:"");
			LinkObject(label,n);

			return;
		}

		for(StyledNode *child=n->first;child;child=child->next)
			DrawNode(child,parent,depth+1);

		if(n->after)
			DrawNode(n->after,parent,depth+1);
		return;
	}

	if(StyledName(n,"br"))
	{
		lv_obj_t *space=lv_obj_create(parent);
		lv_obj_remove_style_all(space);
		lv_obj_set_size(space,lv_pct(100),
		Font(n)->line_height);

		return;
	}

	lv_obj_t *obj = lv_obj_create(parent);
	lv_obj_set_user_data(obj,n);
	n->view=obj;
	Apply(obj,n,0);
	LinkObject(obj,n);

	if(StyledName(n,"img"))
	{
		char src[HTTP_URL_SIZE],fallback[HTTP_URL_SIZE];
		ImageSources(n,src,fallback);
		css_fixed v;
		css_unit u;

		if(css_computed_width(n->style,&v,&u)!=CSS_WIDTH_SET)
			lv_obj_set_width(obj,64);
		if(css_computed_height(n->style,&v,&u)!=CSS_HEIGHT_SET)
			lv_obj_set_height(obj,24);
		AddImage(n,obj,0,src,fallback);
		char *alt = StyledAttr(n,"alt");
		lv_obj_t *label = lv_label_create(obj);
		lv_label_set_text(label,alt?alt:"Loading image...");
		lv_obj_set_width(label,lv_pct(100));
		free(alt);

		return;
	}

	lwc_string *background = NULL;

	if(css_computed_background_image(n->style,&background) == CSS_BACKGROUND_IMAGE_IMAGE && background)
	{
		char *src = malloc(lwc_string_length(background) + 1);

		if(src)
		{
			memcpy(src,lwc_string_data(background),lwc_string_length(background));
			src[lwc_string_length(background)] = 0;
			AddImage(n,obj,1,src,NULL);
			free(src);
		}
	}
	if(n->generated)
	{
		lv_obj_t *label = lv_label_create(obj);
		Apply(label,n,1);
		BrowserFontSetText(label,n,n->text?n->text:"");
		LinkObject(label,n);
	}
	else DrawChildren(n,obj,depth);

	if(IsGrid(n->style))ApplyGrid(obj,n);
}

static void Clear(void)
{
	if(viewport)lv_obj_clean(viewport);
	for(PageImage *image = images;image;)
	{
		PageImage *next = image->next;
		lv_image_cache_drop(&image->descriptor);

		if(!image->borrowed)
			BrowserImageFree(image->bitmap);

		free(image->src);
		free(image->fallback);
		free(image);

		image = next;
	}

	images = last_image = active_image = NULL;
	BrowserScriptsDestroy(scripts);
	scripts = NULL;
	BrowserFontsClear();
	StyledPageDestroy(current);
	current = NULL;
	active_sheet = NULL;

	while(style_responses)
	{
		PageStyleResponse *next = style_responses->next;
		free(style_responses);
		style_responses = next;
	}
	cached_style_bytes = cached_styles = 0;
}

void BrowserPageClear(lv_obj_t *target)
{
	Clear();
	/* A native start page may precede the first HTML document. Track its
	 * container so the next navigation also releases native controls. */
	viewport = target;
	lv_obj_set_style_pad_all(target,0,0);
	lv_obj_set_style_pad_row(target,0,0);
	lv_obj_scroll_to_y(target,0,LV_ANIM_OFF);
}

int BrowserPageSet(lv_obj_t *target,const char *html,size_t length,const char *url)
{
	lv_obj_set_style_pad_all(target,0,0);
	lv_obj_set_style_pad_row(target,0,0);
	lv_obj_update_layout(target);
	int w = lv_obj_get_content_width(target),h = lv_obj_get_content_height(target);
	StyledPage *page = StyledPageCreate(html,length,url,w,h);

	if(!page)return 0;

	Clear();
	viewport = target;
	current = page;
	drawn = selected = select_failed = 0;
	page->plain_view = plain_view;

	if(!plain_view)
		scripts = BrowserScriptsCreate(page->document,page->url,page->base);

	scripts_finished = blocking_finished=plain_view;
	fonts_finished = fonts_dirty = 0;
	const lv_font_t *sources[] = {
		&lv_font_montserrat_14,
		&lv_font_montserrat_16,
		&lv_font_montserrat_20,
		&lv_font_montserrat_24,
		&lv_font_montserrat_32,
		&lv_font_montserrat_48
	};

	for(unsigned i=0;i<6;i++)
	{
		fonts[i] = *sources[i];
		fonts[i].fallback = LV_FONT_DEFAULT;
	}
	return 1;
}

static void ImageSize(PageImage *image)
{
	StyledNode *n = image->node;
	css_fixed v;
	css_unit u;
	int w = image->bitmap->width,h = image->bitmap->height;
	int parent_width = lv_obj_get_content_width(lv_obj_get_parent(image->holder));

	if(parent_width < 1)parent_width = lv_obj_get_content_width(viewport);

	int explicit_height = css_computed_height(n->style,&v,&u) == CSS_HEIGHT_SET;

	if(explicit_height) h = StyledPixels(n,v,u,lv_obj_get_content_height(viewport));

	int explicit_width = css_computed_width(n->style,&v,&u) == CSS_WIDTH_SET;

	if(explicit_width) w = StyledPixels(n,v,u,parent_width);
	else if(explicit_height) w = (int64_t)image->bitmap->width * h / image->bitmap->height;

	if(css_computed_max_width(n->style,&v,&u) == CSS_MAX_WIDTH_SET)
	{
		int max = StyledPixels(n,v,u,parent_width);
		if(w>max)w=max;
	}
	if(w > parent_width)w = parent_width;
	if(w < 1)w = 1;
	if(!explicit_height) h = (int64_t)image->bitmap->height * w / image->bitmap->width;
	if(h < 1) h = 1;

	lv_obj_set_size(image->holder,w,h);
	lv_obj_set_size(image->image,w,h);
	lv_image_set_inner_align(image->image,LV_IMAGE_ALIGN_STRETCH);
}

static void ShowImage(PageImage *image,BrowserBitmap *bitmap,int borrowed)
{
	image->bitmap     = bitmap;
	image->borrowed   = borrowed;image->done=1;
	image->descriptor = (lv_image_dsc_t){
		.header = {
			.magic  = LV_IMAGE_HEADER_MAGIC,
			.cf     = LV_COLOR_FORMAT_ARGB8888,
			.w      = bitmap->width,
			.h      = bitmap->height,
			.stride = bitmap->width*4
		},
		.data_size = bitmap->width * bitmap->height * 4,
		.data      = bitmap->pixels
	};

	if(image->background)
	{
		lv_obj_set_style_bg_image_src(image->holder,&image->descriptor,0);
		lv_obj_set_style_bg_image_tiled(image->holder,css_computed_background_repeat(image->node->style)!=CSS_BACKGROUND_REPEAT_NO_REPEAT,0);
	}
	else
	{
		lv_obj_clean(image->holder);
		image->image = lv_image_create(image->holder);
		lv_image_set_src(image->image,&image->descriptor);
		lv_obj_remove_flag(image->image,LV_OBJ_FLAG_CLICKABLE);
		ImageSize(image);
	}

	uart_puts("Browser: displayed image ");
	uart_puts(image->used_fallback?image->fallback:image->src);
	uart_puts("\r\n");
}

static const PageStyleResponse *CachedStyle(const char *url)
{
	for(const PageStyleResponse *entry=style_responses;entry;entry=entry->next)
		if(!strcmp(entry->requested_url,url))return entry;
	return NULL;
}

static void CacheStyle(const char *url,const HttpResult *result,const char *body)
{
	if(cached_styles >= PAGE_STYLE_CACHE_ENTRIES||result->length>PAGE_STYLE_CACHE_LIMIT-cached_style_bytes|| CachedStyle(url))
		return;
	PageStyleResponse *entry = malloc(sizeof(*entry) + result->length);

	if(!entry)return;

	strcpy(entry->requested_url,url);
	strcpy(entry->final_url,result->url);
	entry->length = result->length;
	memcpy(entry->body,body,entry->length);
	entry->next = style_responses;
	style_responses = entry;
	cached_style_bytes += entry->length;
	cached_styles++;
}

int BrowserPageNext(char url[HTTP_URL_SIZE])
{
	if(!current||select_failed)return PAGE_RESOURCE_ERROR;
	if(!blocking_finished)
	{
		if(BrowserScriptsNextBlocking(scripts,url))
			return PAGE_RESOURCE_SCRIPT;
		blocking_finished = 1;

		if(BrowserScriptsPoll(scripts) && !StyledPageRefresh(current))
		{
			select_failed = 1;
			return PAGE_RESOURCE_ERROR;
		}
	}
	while((active_sheet=StyledPageNextSheet(current)))
	{
		const PageStyleResponse *entry = CachedStyle(active_sheet->url);

		if(!entry)
		{
			strcpy(url,active_sheet->url);
			return PAGE_RESOURCE_CSS;
		}
		if(!StyledPageLoadSheet(current,active_sheet,entry->body,entry->length,entry->final_url,0))
		{
			select_failed = 1;
			return PAGE_RESOURCE_ERROR;
		}
	}
	if(!selected)
	{
		int w = lv_obj_get_content_width(viewport),h = lv_obj_get_content_height(viewport);
		uart_puts("Browser: selecting page styles\r\n");

		if(!StyledPageSelect(current,w,h))
		{
			select_failed = 1;
			return PAGE_RESOURCE_ERROR;
		}
		BrowserFontsPrepare(current);
		selected = 1;
	}
	if(!drawn)
	{
		uart_puts("Browser: building page layout\r\n");
		lv_obj_set_style_pad_all(viewport,0,0);
		lv_obj_set_style_pad_row(viewport,0,0);
		DrawNode(current->root,viewport,0);
		lv_obj_update_layout(viewport);
		lv_obj_scroll_to_y(viewport,0,LV_ANIM_OFF);
		drawn = 1;
		uart_puts("Browser: rendered ");uart_puts(current->url);
		uart_puts(" with NetSurf Hubbub, LibDOM and LibCSS\r\n");
	}

	/* Paint fallback text before waiting for optional web fonts or deferred JS. */

	if(!fonts_finished)
	{
		if(BrowserFontsNext(url))return PAGE_RESOURCE_FONT;
		fonts_finished = 1;
		if(fonts_dirty)
		{
			lv_obj_clean(viewport);
			for(PageImage *image=images;image;)
			{
				PageImage *next = image->next;
				lv_image_cache_drop(&image->descriptor);
				if(!image->borrowed)BrowserImageFree(image->bitmap);

				free(image->src);
				free(image->fallback);
				free(image);image=next;
			}
			images = last_image = active_image = NULL;
			drawn = 0;
			fonts_dirty = 0;

			return BrowserPageNext(url);
		}
	}
	if(!scripts_finished)
	{
		if(BrowserScriptsNext(scripts,url))return PAGE_RESOURCE_SCRIPT;
		scripts_finished = 1;
		if(BrowserPagePollScripts())return BrowserPageNext(url);
	}
	if(!current->plain_view&&BrowserScriptsNextData(scripts,url))return PAGE_RESOURCE_DATA;
	for(PageImage *image=images;image;image=image->next)
	{
		if(image->done)continue;
		for(PageImage *cached=images;cached!=image;cached=cached->next)
			if(cached->bitmap && !strcmp(cached->src,image->src) && !strcmp(cached->fallback?cached->fallback:"",image->fallback?image->fallback:""))
			{
				image->used_fallback = cached->used_fallback;
				ShowImage(image,cached->bitmap,1);
				break;
			}

		if(image->done)continue;

		const char *src = image->used_fallback?image->fallback:image->src;

		if(!HttpResolveURL(current->base,src,url))
		{
			active_image = image;
			return PAGE_RESOURCE_IMAGE;
		}
		image->done = 1;
	}
	return PAGE_RESOURCE_DONE;
}

int BrowserPageStartData(const char *url)
{
	const HttpScriptHeaders *headers=BrowserScriptsDataHeaders(scripts);
	return current&&headers&&BrowserFetchDataStart(url,current->url,headers);
}
void BrowserPageResourceDone(int kind,const HttpResult *result,const char *body,BrowserBitmap *bitmap)
{
	if(kind==PAGE_RESOURCE_DATA){
		BrowserScriptsDataLoaded(scripts,result,body);
		BrowserImageFree(bitmap);
		return;
	}
	if(kind == PAGE_RESOURCE_SCRIPT)
	{
		BrowserScriptsLoaded(scripts,body,result->length,result->url,result->error!=0);
		BrowserImageFree(bitmap);
		return;
	}
	if(kind == PAGE_RESOURCE_FONT)
	{
		BrowserFontsLoaded(result,body);

		if(!result->error)fonts_dirty = 1;

		BrowserImageFree(bitmap);
		return;
	}
	if(kind == PAGE_RESOURCE_CSS)
	{
		if(current && active_sheet)
		{
			if(!result->error)
				CacheStyle(active_sheet->url,result,body);
			StyledPageLoadSheet(current,active_sheet,body,result->length,result->url,result->error!=0);
		}
		BrowserImageFree(bitmap);
		return;
	}

	PageImage *image = active_image;

	if(!image)
	{
		BrowserImageFree(bitmap);
		return;
	}
	if(!result->error && bitmap)
	{
		ShowImage(image,bitmap,0);
		return;
	}

	BrowserImageFree(bitmap);

	if(!image->used_fallback && image->fallback && *image->fallback)
	{
		image->used_fallback = 1;
		return;
	}

	image->done = 1;

	if(!image->background)
	{
		lv_obj_t *label = lv_obj_get_child(image->holder,0);

		if(label)
		{
			char *alt = StyledAttr(image->node,"alt");
			lv_label_set_text_fmt(label,"Image unavailable: %s",alt?alt:image->src);
			free(alt);
		}
	}
	uart_puts("Browser: image failed ");
	uart_puts(image->src);
	uart_puts("\r\n");
}

const char *BrowserPageTitle(void)
{
	return current?current->title:"";
}

int BrowserPageScriptsTimedOut(void)
{
	return BrowserScriptsTimedOut(scripts);
}

int BrowserPageDrawn(void)
{
	return drawn;
}

static void InvalidatePageLayout(void)
{
	lv_obj_clean(viewport);
	for(PageImage *image=images;image;)
	{
		PageImage *next = image->next;
		lv_image_cache_drop(&image->descriptor);

		if(!image->borrowed)
			BrowserImageFree(image->bitmap);
		free(image->src);
		free(image->fallback);
		free(image);
		image = next;
	}
	images = last_image = active_image = NULL;
	BrowserFontsClear();
	active_sheet = NULL;
	drawn = selected = fonts_finished = fonts_dirty = 0;
}

int BrowserPageTogglePlainView(void)
{
	if(!current||!drawn||select_failed)return -1;

	InvalidatePageLayout();
	plain_view = current->plain_view = !plain_view;

	if(!plain_view&&!scripts)
	{
		scripts = BrowserScriptsCreate(current->document,current->url,current->base);
		scripts_finished = blocking_finished = 0;
	}
	return plain_view;
}

int BrowserPagePollScripts(void)
{
	if(!current||!drawn||!scripts_finished||current->plain_view)return 0;
	if(!BrowserScriptsPoll(scripts))return BrowserScriptsNextData(scripts,NULL);
	InvalidatePageLayout();
	if(!StyledPageRefresh(current))select_failed = 1;

	return 1;
}
