/* Retained HTML5 DOM and genuine LibCSS parsing, selection and inheritance. */
#include "styled.h"
#include "../../third_party/libdom/bindings/hubbub/parser.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <stdio.h>

extern void uart_puts(const char *);

static void CssError(const char *stage,int code,StyledNode *node)
{
	char text[180];
	snprintf(text,sizeof(text),"Browser: CSS error %s code %d node %.*s\r\n",stage,code,node && node->name?(int)lwc_string_length(node->name):0,node && node->name?lwc_string_data(node->name):"");
	uart_puts(text);
}

static css_select_handler handlers;
static char *Copy(const char *s,size_t n)
{
	char *p = malloc(n + 1);
	if(p)
	{
		memcpy(p,s,n);
		p[n] = 0;
	}
	return p;
}

static char *DomCopy(dom_string *s)
{
	return s ? Copy((const char *)dom_string_data(s),dom_string_byte_length(s)) : NULL;
}

typedef struct StyledAttribute {
	struct StyledAttribute *next;
	char *value;
	size_t length;
	char name[];
} StyledAttribute;

/* The retained document has no script-driven mutations. Cache both present
 * and missing attributes so selector matching does not allocate per probe. */

static const char *CachedAttr(StyledNode *n,const char *name,size_t length)
{
	if(!n||n->type != DOM_ELEMENT_NODE)return NULL;

	for(StyledAttribute *a = n->attributes;a;a=a->next)
		if(a->length == length && !memcmp(a->name,name,length)) return a->value;

	dom_string *key = NULL,*value = NULL;

	if(dom_string_create((const uint8_t *)name,length,&key) != DOM_NO_ERR)
	{
		n->page->error = 1;
		return NULL;
	}

	dom_exception error = dom_element_get_attribute(n->dom,key,&value);
	dom_string_unref(key);

	if(error != DOM_NO_ERR)
	{
		dom_string_unref(value);
		n->page->error = 1;
		return NULL;
	}

	char *result = DomCopy(value);
	int failed = value && !result;
	dom_string_unref(value);
	StyledAttribute *a = length <= SIZE_MAX  -sizeof(*a) - 1 ? malloc(sizeof(*a) + length + 1) : NULL;

	if(!a||failed)
	{
		free(a);
		free(result);
		n->page->error = 1;
		return NULL;
	}

	a->next   = n->attributes;
	a->value  = result;
	a->length = length;
	memcpy(a->name,name,length);
	a->name[length] = 0;
	n->attributes = a;

	return result;
}

char *StyledAttr(const StyledNode *n,const char *name)
{
	const char *value = CachedAttr((StyledNode *)n,name,strlen(name));
	return value ? Copy(value,strlen(value)) : NULL;
}

int StyledName(const StyledNode *n,const char *name)
{
	return n && n->name && strlen(name) == lwc_string_length(n->name) && !strncasecmp(name,lwc_string_data(n->name),strlen(name));
}

static int Equal(lwc_string *a,lwc_string *b,int caseless)
{
	bool match = false;
	if(a && b)
	{
		if(caseless)lwc_string_caseless_isequal(a,b,&match);
		else lwc_string_isequal(a,b,&match);
	}
	return match;
}

static StyledNode *ElementParent(StyledNode *n)
{
	n =n ? n->parent : NULL;
	while(n && n->type != DOM_ELEMENT_NODE) n = n->parent;
	return n;
}

static StyledNode *ElementPrevious(StyledNode *n)
{
	n = n ? n->previous : NULL;
	while(n && n->type != DOM_ELEMENT_NODE) n = n->previous;
	return n;
}

static StyledNode *ElementNext(StyledNode *n)
{
	n = n ? n->next : NULL;
	while(n && n->type != DOM_ELEMENT_NODE) n = n->next;
	return n;
}

static css_error NodeName(void *pw,void *node,css_qname *q)
{
	(void)pw;
	StyledNode *n = node;
	q->ns   = NULL;
	q->name = lwc_string_ref(n->name);

	return CSS_OK;
}

static css_error NodeId(void *pw,void *node,lwc_string **id)
{
	(void)pw;
	StyledNode *n = node;
	*id = n->id ? lwc_string_ref(n->id) : NULL;

	return CSS_OK;
}

static css_error NodeClasses(void *pw,void *node,lwc_string ***classes,uint32_t *count)
{
	(void)pw;
	StyledNode *n = node;
	*classes = n->classes;
	*count = n->class_count;

	for(uint32_t i = 0;i < n->class_count;i++) lwc_string_ref(n->classes[i]);

	return CSS_OK;
}

static css_error Parent(void *pw,void *node,void **out)
{
	(void)pw;
	*out = ElementParent(node);
	return CSS_OK;
}

static css_error Previous(void *pw,void *node,void **out)
{
	(void)pw;
	*out = ElementPrevious(node);
	return CSS_OK;
}

static css_error NamedParent(void *pw,void *node,const css_qname *q,void **out)
{
	(void)pw;
	StyledNode *n = ElementParent(node);
	*out = n && Equal(n->name,q->name,1) ? n : NULL;

	return CSS_OK;
}

static css_error NamedAncestor(void *pw,void *node,const css_qname *q,void **out)
{
	(void)pw;
	StyledNode *n = ElementParent(node);
	while(n && !Equal(n->name,q->name,1)) n = ElementParent(n);
	*out=n;

	return CSS_OK;
}
static css_error NamedPrevious(void *pw,void *node,const css_qname *q,void **out)
{
	(void)pw;
	StyledNode *n = ElementPrevious(node);
	*out=n && Equal(n->name,q->name,1) ? n : NULL;

	return CSS_OK;
}

static css_error NamedAnyPrevious(void *pw,void *node,const css_qname *q,void **out)
{
	(void)pw;
	StyledNode *n = ElementPrevious(node);
	while(n && !Equal(n->name,q->name,1)) n = ElementPrevious(n);
	*out = n;

	return CSS_OK;
}

static css_error HasName(void *pw,void *node,const css_qname *q,bool *match)
{
	(void)pw;
	*match = Equal(((StyledNode *)node)->name,q->name,1);

	return CSS_OK;
}

static css_error HasId(void *pw,void *node,lwc_string *id,bool *match)
{
	(void)pw;
	*match = Equal(((StyledNode *)node)->id,id,0);
	return CSS_OK;
}

static css_error HasClass(void *pw,void *node,lwc_string *name,bool *match)
{
	(void)pw;
	StyledNode *n = node;
	*match = false;
	for(uint32_t i = 0;i < n->class_count;i++)
		if(Equal(n->classes[i],name,0)) *match = true;

	return CSS_OK;
}

static const char *AttrValue(void *node,const css_qname *q)
{
	return CachedAttr(node,lwc_string_data(q->name),lwc_string_length(q->name));
}

static css_error HasAttribute(void *pw,void *node,const css_qname *q,bool *match)
{
	(void)pw;
	*match = AttrValue(node,q) != NULL;

	return CSS_OK;
}

static css_error AttrMatch(void *node,const css_qname *q,lwc_string *wanted,bool *match,unsigned kind)
{
	const char *value = AttrValue(node,q);
	*match = false;

	if(!value) return CSS_OK;

	const char *needle = lwc_string_data(wanted);
	size_t n = lwc_string_length(wanted),len = strlen(value);

	if(!kind)*match = len == n &&! memcmp(value,needle,n);
	else if(n && len >= n)
	{
		if(kind == 1) *match = !memcmp(value,needle,n) && (len == n||value[n] == '-');
		else if(kind == 2)
		{
			for(size_t i = 0;i + n <= len;i++)
				if((!i||isspace((unsigned char)value[i-1])) && !memcmp(value + i,needle,n) && (i + n == len||isspace((unsigned char)value[i + n])))*match = true;
		}
		else if(kind == 3)*match = !memcmp(value,needle,n);
		else if(kind == 4)*match = !memcmp(value+len-n,needle,n);
		else for(size_t i = 0;i + n <= len;i++)
			if(!memcmp(value + i,needle,n))*match = true;
	}
	return CSS_OK;
}

#define ATTR_FN(name,kind) static css_error name(void *pw,void *n,const css_qname *q,lwc_string *v,bool *m){(void)pw;return AttrMatch(n,q,v,m,kind);}
ATTR_FN(AttrEqual,0) ATTR_FN(AttrDash,1) ATTR_FN(AttrIncludes,2) ATTR_FN(AttrPrefix,3) ATTR_FN(AttrSuffix,4) ATTR_FN(AttrSubstring,5)
static css_error IsRoot(void *pw,void *node,bool *match)
{
	(void)pw;
	*match = !ElementParent(node);

	return CSS_OK;
}

static css_error CountSiblings(void *pw,void *node,bool same,bool after,int32_t *count)
{
	(void)pw;
	StyledNode *original = node,*n = node;
	*count = 0;
	while((n = after ? ElementNext(n) : ElementPrevious(n))) 
		if(!same||Equal(n->name,original->name,1))
			(*count)++;
	return CSS_OK;
}

static css_error IsEmpty(void *pw,void *node,bool *match)
{
	(void)pw;
	StyledNode *n = node;
	*match = !n->has_text;
	for(n = n->first;n;n=n->next)
		if(n->type == DOM_ELEMENT_NODE) *match = false;

	return CSS_OK;
}

static css_error IsLink(void *pw,void *node,bool *match)
{
	(void)pw;
	*match = StyledName(node,"a") && CachedAttr(node,"href",4);

	return CSS_OK;
}

static css_error False(void *pw,void *node,bool *match)
{
	(void)pw;
	(void)node;
	*match = false;

	return CSS_OK;
}

static css_error HasDisabled(void *pw,void *node,bool *match)
{
	(void)pw;
	*match = CachedAttr(node,"disabled",8) != NULL;

	return CSS_OK;
}

static css_error IsEnabled(void *pw,void *node,bool *match)
{
	HasDisabled(pw,node,match);
	*match = !*match && (StyledName(node,"input")||StyledName(node,"button")||StyledName(node,"select")||StyledName(node,"textarea"));

	return CSS_OK;
}

static css_error IsChecked(void *pw,void *node,bool *match)
{
	(void)pw;
	*match = CachedAttr(node,"checked",7) != NULL;

	return CSS_OK;
}

static css_error IsLang(void *pw,void *node,lwc_string *lang,bool *match)
{
	(void)pw;
	*match = false;
	for(StyledNode *n = node;n;n=ElementParent(n))
	{
		const char *value = CachedAttr(n,"lang",4);
		if(value)
		{
			size_t len = lwc_string_length(lang);
			*match = strlen(value) >= len && !strncasecmp(value,lwc_string_data(lang),len) && (!value[len]||value[len] == '-');
			break;
		}
	}
	return CSS_OK;
}

static css_error Hints(void *pw,void *node,uint32_t *count,css_hint **hints)
{
	(void)pw;
	*count = 0;
	*hints = NULL;

	if(!StyledName(node,"img"))return CSS_OK;

	css_hint values[2];
	const char *names[] = {"width","height"};
	for(unsigned i = 0;i < 2;i++)
	{
		char *value = StyledAttr(node,names[i]);

		if(value)
		{
			char *end;
			long v = strtol(value,&end,10);

			if(v > 0 && v <= 16384 && !*end)
			{
				values[*count] = (css_hint) {
					.prop        = i ? CSS_PROP_HEIGHT : CSS_PROP_WIDTH,
					.status      = CSS_WIDTH_SET,
					.data.length = {
						.value = INTTOFIX(v),
						.unit  = CSS_UNIT_PX
					}
				};
				(*count)++;
			}
			free(value);
		}
	}

	if(*count)
	{
		*hints = malloc(*count * sizeof(css_hint));

		if(!*hints)return CSS_NOMEM;

		memcpy(*hints,values,*count * sizeof(css_hint));
	}
	return CSS_OK;
}

static css_error Defaults(void *pw,uint32_t prop,css_hint *hint)
{
	(void)pw;
	memset(hint,0,sizeof(*hint));

	if(prop == CSS_PROP_COLOR)
	{
		hint->status     = CSS_COLOR_COLOR;
		hint->data.color = 0xff172536;
	}
	else if(prop == CSS_PROP_FONT_FAMILY)hint->status = CSS_FONT_FAMILY_SANS_SERIF;
	else if(prop == CSS_PROP_QUOTES)hint->status = CSS_QUOTES_NONE;
	else if(prop != CSS_PROP_VOICE_FAMILY)return CSS_INVALID;

	return CSS_OK;
}

static css_error SetData(void *pw,void *node,void *data)
{
	(void)pw;
	((StyledNode *)node)->css_data = data;

	return CSS_OK;
}

static css_error GetData(void *pw,void *node,void **data)
{
	(void)pw;
	*data = ((StyledNode *)node)->css_data;

	return CSS_OK;
}

static css_select_handler handlers={
	.handler_version              = CSS_SELECT_HANDLER_VERSION_1,
	.node_name                    = NodeName,
	.node_classes                 = NodeClasses,
	.node_id                      = NodeId,
	.named_ancestor_node          = NamedAncestor,
	.named_parent_node            = NamedParent,
	.named_sibling_node           = NamedPrevious,
	.named_generic_sibling_node   = NamedAnyPrevious,
	.parent_node                  = Parent,
	.sibling_node                 = Previous,
	.node_has_name                = HasName,
	.node_has_class               = HasClass,
	.node_has_id                  = HasId,
	.node_has_attribute           = HasAttribute,
	.node_has_attribute_equal     = AttrEqual,
	.node_has_attribute_dashmatch = AttrDash,
	.node_has_attribute_includes  = AttrIncludes,
	.node_has_attribute_prefix    = AttrPrefix,
	.node_has_attribute_suffix    = AttrSuffix,
	.node_has_attribute_substring = AttrSubstring,
	.node_is_root                 = IsRoot,
	.node_count_siblings          = CountSiblings,	
	.node_is_empty                = IsEmpty,
	.node_is_link                 = IsLink,
	.node_is_visited              = False,
	.node_is_hover                = False,
	.node_is_active               = False,
	.node_is_focus                = False,
	.node_is_enabled              = IsEnabled,
	.node_is_disabled             = HasDisabled,
	.node_is_checked              = IsChecked,
	.node_is_target               = False,
	.node_is_lang                 = IsLang,
	.node_presentational_hint     = Hints,
	.ua_default_for_property      = Defaults,
	.set_libcss_node_data         = SetData,
	.get_libcss_node_data         = GetData
};

static css_error Resolve(void *pw,const char *base,lwc_string *relative,lwc_string **absolute)
{
	(void)pw;
	char url[HTTP_URL_SIZE],*rel = Copy(lwc_string_data(relative),lwc_string_length(relative));

	if(!rel)return CSS_NOMEM;

	int e = HttpResolveURL(base,rel,url);
	free(rel);

	if(e)
	{
		*absolute = lwc_string_ref(relative);

		return CSS_OK;
	}

	return lwc_intern_string(url,strlen(url),absolute) == lwc_error_ok?CSS_OK:CSS_NOMEM;
}

static css_stylesheet *ParseSheet(const char *source,size_t length,const char *url,int inlined)
{
	int trace = !inlined && length >= 65536;

	if(trace)
	{
		char text[HTTP_URL_SIZE+100];
		snprintf(text,sizeof(text),"Browser: parsing stylesheet %s (%lu bytes)\r\n",url,(unsigned long)length);
		uart_puts(text);
	}

	css_stylesheet *sheet = NULL;
	css_stylesheet_params params = {
		.params_version = CSS_STYLESHEET_PARAMS_VERSION_1,
		.level          = CSS_LEVEL_3,
		.charset        = "UTF-8",
		.url            = url,
		.title          = "",
		.inline_style   = inlined,
		.resolve        = Resolve
	};

	if(css_stylesheet_create(&params,&sheet) != CSS_OK)return NULL;

	css_error e = CSS_OK;

	for(size_t at = 0;at < length && (e == CSS_OK||e == CSS_NEEDDATA);)
	{
		size_t n = length - at;
		if(n > 4096)n = 4096;

		e = css_stylesheet_append_data(sheet,(const uint8_t *)source + at,n);
		at += n;

		if(trace && (at%262144 == 0||at == length))
		{
			char text[100];
			snprintf(text,sizeof(text),"Browser: stylesheet parsed %lu/%lu bytes\r\n",(unsigned long)at,(unsigned long)length);
			uart_puts(text);
		}
	}
	if(e == CSS_OK|| e == CSS_NEEDDATA)e = css_stylesheet_data_done(sheet);
	if(e != CSS_OK && e != CSS_IMPORTS_PENDING)
	{
		CssError("parsing",e,NULL);
		css_stylesheet_destroy(sheet);
		return NULL;
	}
	if(trace)uart_puts("Browser: stylesheet parsing complete\r\n");
	return sheet;
}

static StyledSheet *NewSheet(StyledPage *page)
{
	if(page->sheet_count >= 128)
	{
		page->failed_sheets++;
		return NULL;
	}

	StyledSheet *sheet = calloc(1,sizeof(*sheet));

	if(!sheet)
	{
		page->error = 1;
		return NULL;
	}

	if(page->last_sheet)page->last_sheet->next = sheet;
	else page->sheets = sheet;

	page->last_sheet = sheet;
	page->sheet_count++;

	return sheet;
}

static StyledNode *BuildNode(StyledPage *page,dom_node *dom,StyledNode *parent,unsigned depth)
{
	if(depth > 256||page->node_count >= 20000)
	{
		page->error = 1;
		return NULL;
	}

	StyledNode *n = calloc(1,sizeof(*n));

	if(!n)
	{
		page->error = 1;
		return NULL;
	}

	n->dom      = dom_node_ref(dom);
	n->parent   = parent;
	n->page     = page;
	n->all_next = page->nodes;
	page->nodes = n;
	page->node_count++;

	dom_node_get_node_type(dom,&n->type);

	if(n->type == DOM_ELEMENT_NODE)
	{
		dom_string *tag = NULL;
		dom_node_get_node_name(dom,&tag);
		char *name = DomCopy(tag);
		dom_string_unref(tag);

		if(!name)
		{
			page->error = 1;
			return n;
		}

		for(char *p = name;*p;p++)*p = tolower((unsigned char)*p);

		lwc_intern_string(name,strlen(name),&n->name);
		free(name);
		char *id = StyledAttr(n,"id");

		if(id && *id)lwc_intern_string(id,strlen(id),&n->id);

		free(id);
		char *classes = StyledAttr(n,"class");

		if(classes)
		{
			size_t words = 0;
			for(char *p = classes;*p;)
			{
				while(isspace((unsigned char)*p))p++;
				if(!*p)break;

				words++;
				while(*p && !isspace((unsigned char)*p))p++;
			}

			n->classes = calloc(words?words:1,sizeof(lwc_string *));

			if(!n->classes)page->error = 1;
			else for(char *p=classes;*p;)
			{
				while(isspace((unsigned char)*p))p++;
				if(!*p)break;

				char *start = p;

				while(*p && !isspace((unsigned char)*p))p++;

				if(lwc_intern_string(start,p-start,&n->classes[n->class_count]) == lwc_error_ok)
					n->class_count++;
			}
			free(classes);
		}
		if(StyledName(n,"base"))
		{
			char *href = StyledAttr(n,"href");
			char url[HTTP_URL_SIZE];

			if(href && !HttpResolveURL(page->url,href,url))
				strcpy(page->base,url);

			free(href);
		}
		if(StyledName(n,"title"))
		{
			dom_string *title = NULL;
			dom_node_get_text_content(dom,&title);

			if(title)
			{
				size_t len = dom_string_byte_length(title);

				if(len >= sizeof(page->title)) len = sizeof(page->title) - 1;

				memcpy(page->title,dom_string_data(title),len);
				page->title[len] = 0;
				dom_string_unref(title);
			}
		}
		if(StyledName(n,"style"))
		{
			dom_string *text = NULL;
			dom_node_get_text_content(dom,&text);
			StyledSheet *sheet = NewSheet(page);

			if(sheet)
			{
				sheet->source = DomCopy(text);
				sheet->length = text ? dom_string_byte_length(text) : 0;
				strcpy(sheet->url,page->base);
				sheet->loaded = 1;
				sheet->media  = StyledAttr(n,"media");
			}
			dom_string_unref(text);
		}
		else if(StyledName(n,"link"))
		{
			char *rel = StyledAttr(n,"rel"),*href = StyledAttr(n,"href"),*disabled = StyledAttr(n,"disabled");

			if(rel && href && !disabled && !strcasecmp(rel,"stylesheet"))
			{
				char url[HTTP_URL_SIZE];

				if(!HttpResolveURL(page->base,href,url))
				{
					StyledSheet *sheet = NewSheet(page);

					if(sheet)
					{
						strcpy(sheet->url,url);
						sheet->external = 1;
						sheet->media    = StyledAttr(n,"media");
					}
				}
			}
			free(disabled);
			free(rel);
			free(href);
		}
	}
	else if(n->type == DOM_TEXT_NODE)
	{
		dom_string *value = NULL;
		dom_node_get_node_value(dom,&value);

		if(value && dom_string_byte_length(value))
		{
			if(parent)parent->has_text = 1;
			if(!StyledName(parent,"script") && !StyledName(parent,"style")) n->text = DomCopy(value);
		}
		dom_string_unref(value);
	}
	if(!StyledName(n,"script") && !StyledName(n,"style"))
	{
		dom_node *child = NULL;	
		dom_node_get_first_child(dom,&child);
		while(child)
		{
			StyledNode *c = BuildNode(page,child,n,depth+1);

			if(c)
			{
				if(n->last)
				{
					n->last->next = c;
					c->previous = n->last;
				}
			else n->first = c;

			n->last = c;
		}
			dom_node *next = NULL;
			dom_node_get_next_sibling(child,&next);
			dom_node_unref(child);
			child = next;

			if(page->error)
			{
				dom_node_unref(child);
				break;
			}
		}
	}
	return n;
}

static const char ua[]=
"html,body,div,section,article,aside,main,header,footer,nav,p,figure,figcaption,blockquote,form,ul,ol,dl,dt,dd,pre{display:block}"
"head,script,style,link,meta,title,template,noscript,svg,[hidden]{display:none}"
"html{color:#172536;font:16px sans-serif;quotes:\"\\201c\" \"\\201d\" \"\\2018\" \"\\2019\"}body{margin:8px;background-color:white}"
"p,figure,blockquote,pre,ul,ol,dl{margin-top:1em;margin-bottom:1em}ul,ol{padding-left:24px}li{display:list-item}"
"h1,h2,h3,h4,h5,h6{display:block;font-weight:bold;margin-top:.67em;margin-bottom:.67em}h1{font-size:2em}h2{font-size:1.5em}h3{font-size:1.17em}"
"a{color:#1659b6;text-decoration:underline}img{display:inline-block;max-width:100%;height:auto}pre{white-space:pre-wrap}b,strong{font-weight:bold}"
"table{display:table}tr{display:table-row}td,th{display:table-cell;padding:2px}button,input,select,textarea{display:inline-block}hr{display:block;height:1px;background-color:#aaa}";
StyledPage *StyledPageCreate(const char *html,size_t length,const char *url,int width,int height)
{
	StyledPage *page = calloc(1,sizeof(*page));

	if(!page)return NULL;
	if(strlen(url) >= sizeof(page->url))
	{
		free(page);
		return NULL;
	}

	strcpy(page->url,url);
	strcpy(page->base,url);

	dom_hubbub_parser *parser = NULL;
	dom_hubbub_parser_params params = {
		.enc           = "UTF-8",
		.fix_enc       = true,
		.enable_script = false
	};

	if(dom_hubbub_parser_create(&params,&parser,&page->document) != DOM_HUBBUB_OK)
	{
		free(page);
		return NULL;
	}

	dom_hubbub_error e = DOM_HUBBUB_OK;

	for(size_t at = 0;at < length && e == DOM_HUBBUB_OK;)
	{
		size_t n = length - at;

		if(n > 4096) n = 4096;

		e = dom_hubbub_parser_parse_chunk(parser,(const uint8_t *)html + at,n);
		at += n;
	}

	if(e == DOM_HUBBUB_OK)e = dom_hubbub_parser_completed(parser);

	dom_hubbub_parser_destroy(parser);

	if(e != DOM_HUBBUB_OK)
	{
		StyledPageDestroy(page);
		return NULL;
	}

	StyledSheet *sheet = NewSheet(page);

	if(!sheet)
	{
		StyledPageDestroy(page);
		return NULL;
	}

	sheet->source = Copy(ua,sizeof(ua)-1);
	sheet->length = sizeof(ua)-1;
	sheet->loaded = 1;
	sheet->ua     = 1;

	strcpy(sheet->url,url);
	dom_element *root = NULL;
	dom_document_get_document_element(page->document,&root);

	if(root)
	{
		page->root = BuildNode(page,(dom_node *)root,NULL,0);
		dom_node_unref(root);
	}

	page->units.viewport_width    = INTTOFIX(width);
	page->units.viewport_height   = INTTOFIX(height);
	page->units.font_size_default = INTTOFIX(16);
	page->units.font_size_minimum = INTTOFIX(6);
	page->units.device_dpi        = INTTOFIX(96);

	if(page->error||!page->root)
	{
		StyledPageDestroy(page);
		return NULL;
	}

	return page;
}

static void Imports(StyledPage *page,StyledSheet *sheet)
{
	if(!sheet->sheet)return;

	lwc_string *url = NULL;

	if(css_stylesheet_next_pending_import(sheet->sheet,&url) == CSS_OK)
	{
		for(StyledSheet *s = page->sheets;s;s=s->next)
			if(s->parent == sheet && !s->registered)
			{
				lwc_string_unref(url);
				return;
			}

		StyledSheet *child = NewSheet(page);

		if(child)
		{
			child->parent = sheet;
			size_t n = lwc_string_length(url);

			if(n < HTTP_URL_SIZE)
			{
				memcpy(child->url,lwc_string_data(url),n);
				child->url[n]   = 0;
				child->external = 1;

				for(StyledSheet *ancestor = sheet;ancestor;ancestor=ancestor->parent)
					if(!strcmp(ancestor->url,child->url))
					{
						child->loaded = 1;
						break;
					}
			}
			else
			{
				child->loaded = 1;
				page->failed_sheets++;
			}
		}
		lwc_string_unref(url);
	}
}

StyledSheet *StyledPageNextSheet(StyledPage *page)
{
	for(StyledSheet *s=page->sheets;s;s=s->next)
	{
		if(page->plain_view && !s->ua)continue;
		if(!s->loaded)return s;
		if(!s->sheet)
		{
			s->sheet=ParseSheet(s->source?s->source:"",s->length,s->url,0);

			/* LibCSS owns its parsed data. Release the input before loading
			 * another sheet, or before attempting recovery after an error. */

			free(s->source);s->source=NULL;
			if(!s->sheet&&!s->ua)
			{
				char text[HTTP_URL_SIZE+160];
				snprintf(text,sizeof(text),"Browser: ignoring failed stylesheet %s (%lu bytes)\r\n",s->url,(unsigned long)s->length);
				uart_puts(text);
				page->failed_sheets++;
				/* An empty sheet also resolves a failed @import for its parent. */
				s->sheet=ParseSheet("",0,s->url,0);
			}
		}

		if(!s->sheet)
		{
			CssError("sheet",CSS_INVALID,NULL);

			page->error = 1;
			return NULL;
		}
		
		if(s->parent&&!s->registered)
		{
			css_stylesheet_register_import(s->parent->sheet,s->sheet);s->registered=1;Imports(page,s->parent);
		}
		Imports(page,s);
	}
	return NULL;
}

int StyledPageLoadSheet(StyledPage *page,StyledSheet *sheet,const char *data,size_t length,const char *final_url,int failed)
{
	if(!page||!sheet||sheet->loaded)return 0;

	sheet->loaded = 1;

	if(failed)
	{
		page->failed_sheets++;
		length = 0;
		data = "";
	}

	sheet->source = Copy(data,length);
	sheet->length = length;

	if(final_url && strlen(final_url) < HTTP_URL_SIZE) strcpy(sheet->url,final_url);

	return sheet->source != NULL;
}

static BrowserVariables *NodeVariables(StyledNode *n,css_pseudo_element pseudo)
{
	if(!n->variables[pseudo])
	{
		BrowserVariables *parent = NULL;

		if(pseudo != CSS_PSEUDO_ELEMENT_NONE)
		{
			parent = NodeVariables(n,CSS_PSEUDO_ELEMENT_NONE);

			if(!parent)return NULL;
		}
		else 
		{
			StyledNode *p = n->parent;
			while(p && p->type != DOM_ELEMENT_NODE)p = p->parent;

			if(p)
			{
				parent = NodeVariables(p,CSS_PSEUDO_ELEMENT_NONE);
				if(!parent)return NULL;
			}
		}
		n->variables[pseudo] = BrowserVariablesCreate(parent);
	}
	return n->variables[pseudo];
}

static css_error SetVariable(void *pw,void *node,css_pseudo_element pseudo,lwc_string *name,lwc_string *value,css_origin origin,uint32_t specificity,bool important)
{
	(void)pw;
	BrowserVariables *vars = NodeVariables(node,pseudo);
	return vars ? BrowserVariablesSet(vars,name,value,origin,specificity,important) : CSS_NOMEM;
}

static css_error SubstituteVariable(void *pw,void *node,css_pseudo_element pseudo,lwc_string *value,lwc_string **result)
{
	(void)pw;
	BrowserVariables *vars = NodeVariables(node,pseudo);
	return vars ? BrowserVariablesExpand(vars,value,result) : CSS_NOMEM;
}

static css_error NativeProperty(void *pw,void *node,css_pseudo_element pseudo,lwc_string *name,lwc_string *raw,css_origin origin,uint32_t specificity,bool important)
{
	StyledNode *n = node;
	lwc_string *value = NULL;
	css_error error = SubstituteVariable(pw,node,pseudo,raw,&value);

	if(error != CSS_OK && error!= CSS_INVALID)return error;

	size_t length = lwc_string_length(name);

	if(length >= 64)
	{
		lwc_string_unref(value);
		return CSS_OK;
	}

	char property[64];
	for(size_t i = 0;i < length;i++)
	{
		char c = lwc_string_data(name)[i];
		property[i] = c >= 'A' && c <= 'Z' ? c + 32 : c;
	}
	property[length] = 0;
	const char *tokens = value ? lwc_string_data(value) : "initial";
	char *copy = malloc((value ? lwc_string_length(value) : 7) + 1);

	if(!copy)
	{
		lwc_string_unref(value);
		return CSS_NOMEM;
	}

	size_t size = value ? lwc_string_length(value) : 7;

	for(size_t i = 0;i < size;i++)
	{
		char c = tokens[i];
		copy[i] = c >= 'A' && c <= 'Z' ? c + 32 : c;
	}
	copy[size] = 0;
	error = BrowserGridSet(&n->grid[pseudo],property,copy,origin,specificity,important);

	if(error == CSS_INVALID)
	{
		int has_var = 0;
		const char *source = lwc_string_data(raw);
		size_t raw_size = lwc_string_length(raw);

		for(size_t i = 0;i + 4 <= raw_size;i++)
			if((source[i] == 'v'||source[i] == 'V') && (source[i + 1] == 'a'||source[i + 1] == 'A') && (source[i + 2] == 'r'||source[i + 2] == 'R') && source[i + 3] == '(')
			{
				has_var = 1;
				break;
			}
		error = has_var ? BrowserGridSet(&n->grid[pseudo],property,"initial",origin,specificity,important) : CSS_OK;
	}
	free(copy);
	lwc_string_unref(value);

	return error;
}

static const css_variable_handler variable_handlers = {
	SetVariable,
	SubstituteVariable,
	NativeProperty
};

typedef struct ContentCounter {
	lwc_string *name;
	int value;
	unsigned depth;
} ContentCounter;

typedef struct ContentState {
	ContentCounter counters[128];
	unsigned count,quote;
} ContentState;

static int CounterEqual(lwc_string *a,lwc_string *b)
{
	bool equal = false;
	return lwc_string_isequal(a,b,&equal) == lwc_error_ok && equal;
}

static int CounterIndex(ContentState *state,lwc_string *name)
{
	for(unsigned i = state->count;i>0;i--)
		if(CounterEqual(state->counters[i-1].name,name))
			return (int)i-1;

	return -1;
}

static int ApplyCounters(StyledNode *node,ContentState *state,unsigned depth)
{
	const css_computed_counter *list = NULL;
	css_computed_counter_reset(node->style,&list);

	for(unsigned i = 0;list && list[i].name;i++)
	{
		int index = CounterIndex(state,list[i].name);

		if(index<0||state->counters[index].depth != depth)
		{
			if(state->count == 128)return 0;
			index = (int)state->count++;
		}
		state->counters[index] = (ContentCounter)
		{
			list[i].name,
			FIXTOINT(list[i].value),depth
		};
	}
	css_computed_counter_increment(node->style,&list);
	for(unsigned i=0;list && list[i].name;i++)
	{
		int index = CounterIndex(state,list[i].name);
		if(index<0)
		{
			if(state->count == 128)return 0;
			index = (int)state->count++;
			state->counters[index] = (ContentCounter){
				list[i].name,
				0,
				depth
			};
		}
		int64_t next = (int64_t)state->counters[index].value + FIXTOINT(list[i].value);
		state->counters[index].value = next > 1000000000 ? 1000000000 : next < -1000000000?-1000000000 : (int)next;
	}
	return 1;
}

static void FormatCounter(int value,unsigned style,char out[64])
{
	/* LibCSS content items retain list-style bytecodes, whose values are
	 * one below the public computed list-style-type enumeration. */

	style++;
	if((style == CSS_LIST_STYLE_TYPE_LOWER_ALPHA||style == CSS_LIST_STYLE_TYPE_UPPER_ALPHA||style == CSS_LIST_STYLE_TYPE_LOWER_LATIN||style == CSS_LIST_STYLE_TYPE_UPPER_LATIN) && value > 0)
	{
		char reverse[32];
		unsigned size = 0;
		char base = style == CSS_LIST_STYLE_TYPE_UPPER_ALPHA||style == CSS_LIST_STYLE_TYPE_UPPER_LATIN ? 'A' : 'a';

		while(value && size < sizeof(reverse))
		{
			value--;
			reverse[size++] = (char)(base + value % 26);
			value /= 26;
		}
		for(unsigned i = 0;i < size;i++)
			out[i] = reverse[size - 1 - i];
		out[size] = 0;

		return;
	}
	if((style == CSS_LIST_STYLE_TYPE_LOWER_ROMAN||style == CSS_LIST_STYLE_TYPE_UPPER_ROMAN) && value > 0 && value < 4000)
	{
		static const unsigned values[] = { 1000,900,500,400,100,90,50,40,10,9,5,4,1};
		static const char *letters[] = {"M","CM","D","CD","C","XC","L","XL","X","IX","V","IV","I"};
		unsigned size = 0;

		for(unsigned i = 0;i < 13;i++)
			while(value >= (int)values[i])
			{
				for(const char *s = letters[i];*s;s++)
					out[size++] = style == CSS_LIST_STYLE_TYPE_LOWER_ROMAN ? *s + 32 : *s;

				value -= (int)values[i];
			}

		out[size] = 0;

		return;
	}
	if(style == CSS_LIST_STYLE_TYPE_DECIMAL_LEADING_ZERO && value >= 0 && value < 10) snprintf(out,64,"0%d",value);
	else snprintf(out,64,"%d",value);
}

static int MaterializePseudo(StyledNode *node,ContentState *state)
{
	StyledNode *origin = node->parent;
	const css_computed_content_item *items = NULL;
	css_computed_content(node->style,&items);
	free(node->text);
	node->text = NULL;

	if(!items)return 1;

	char *text = NULL;
	size_t length = 0;
	lwc_string **quotes = NULL;
	css_computed_quotes(node->style,&quotes);

	for(const css_computed_content_item *item=items;item->type;item++)
	{
		const char *piece = "";
		size_t size = 0;
		char *attribute = NULL;

		if(item->type == CSS_COMPUTED_CONTENT_STRING)
		{
			piece = lwc_string_data(item->data.string);
			size = lwc_string_length(item->data.string);
		}
		else if(item->type == CSS_COMPUTED_CONTENT_ATTR)
		{
			lwc_string *name = item->data.attr;
			char *key = malloc(lwc_string_length(name)+1);

			if(!key)
			{
				free(text);
				return 0;
			}
			memcpy(key,lwc_string_data(name),lwc_string_length(name));
			key[lwc_string_length(name)] = 0;
			attribute = StyledAttr(origin,key);
			free(key);

			if(attribute)
			{
				piece = attribute;
				size=strlen(piece);
			}
		}
		else if(item->type == CSS_COMPUTED_CONTENT_OPEN_QUOTE||item->type == CSS_COMPUTED_CONTENT_CLOSE_QUOTE)
		{
			int opening = item->type == CSS_COMPUTED_CONTENT_OPEN_QUOTE;

			if(!opening && state->quote)state->quote--;

			unsigned pairs = 0;
			while(quotes && quotes[pairs*2] && quotes[pairs*2+1])pairs++;

			if(pairs)
			{
				unsigned level = state->quote < pairs ? state->quote : pairs - 1;
				lwc_string *q = quotes[level * 2 + !opening];
				piece = lwc_string_data(q);
				size = lwc_string_length(q);
			}

			if(opening)state->quote++;
		}
		else if(item->type == CSS_COMPUTED_CONTENT_NO_OPEN_QUOTE)state->quote++;
		else if(item->type == CSS_COMPUTED_CONTENT_NO_CLOSE_QUOTE && state->quote)state->quote--;
		if(item->type == CSS_COMPUTED_CONTENT_COUNTER||item->type == CSS_COMPUTED_CONTENT_COUNTERS)
		{
			lwc_string *name = item->type == CSS_COMPUTED_CONTENT_COUNTER ? item->data.counter.name : item->data.counters.name;
			int index = CounterIndex(state,name);
			unsigned formatting = item->type == CSS_COMPUTED_CONTENT_COUNTER ? item->data.counter.style : item->data.counters.style;
			char values[4096];
			size_t used = 0;
			int printed = 0;

			for(unsigned i = 0;i < state->count;i++)
				if(CounterEqual(state->counters[i].name,name) && (item->type == CSS_COMPUTED_CONTENT_COUNTERS||(int)i==index))
				{
					if(printed && item->type == CSS_COMPUTED_CONTENT_COUNTERS)
					{
						size_t sep = lwc_string_length(item->data.counters.sep);
						if(sep > sizeof(values) - used - 1)
						{
							free(text);
							return 0;
						}
						memcpy(values+used,lwc_string_data(item->data.counters.sep),sep);
						used += sep;
					}
					char number[64];
					FormatCounter(state->counters[i].value,formatting,number);
					size_t size = strlen(number);

					if(size > sizeof(values) - used - 1)
					{
						free(text);
						return 0;
					}
					memcpy(values + used,number,size);
					used += size;
					printed = 1;
				}

			if(!printed)
			{
				strcpy(values,"0");
				used = 1;
			}
			values[used] = 0;
			attribute = strdup(values);

			if(!attribute)
			{
				free(text);
				return 0;
			}
			piece = attribute;
			size = used;
		}
		if(size > 65536 - length)
		{
			free(attribute);
			free(text);

			return 0;
		}
		char *next = realloc(text,length + size + 1);

		if(!next)
		{
			free(attribute);
			free(text);

			return 0;
		}
		text = next;
		memcpy(text+length,piece,size);
		length += size;
		text[length] = 0;
		free(attribute);
	}
	node->text = text ? text : strdup("");

	return node->text != NULL;
}

static int SelectPseudo(StyledPage *page,StyledNode *origin,css_select_results *result,unsigned kind,StyledNode **slot)
{
	if(*slot)
	{
		css_computed_style_destroy((*slot)->style);
		(*slot)->style = NULL;
		free((*slot)->text);
		(*slot)->text = NULL;
	}

	css_computed_style *partial = result->styles[kind];
	const css_computed_content_item *items = NULL;

	if(!partial||css_computed_content(partial,&items) != CSS_CONTENT_SET||!items)return 1;
	if(!*slot)
	{
		StyledNode *node = calloc(1,sizeof(*node));

		if(!node)return 0;

		node->parent      = origin;
		node->page        = page;
		node->dom         = dom_node_ref(origin->dom);
		node->type        = DOM_ELEMENT_NODE;
		node->generated   = 1;
		node->pseudo_kind = kind;
		const char *name = kind == CSS_PSEUDO_ELEMENT_BEFORE ? "::before" : "::after";

		if(lwc_intern_string(name,strlen(name),&node->name) != lwc_error_ok)
		{
			dom_node_unref(node->dom);
			free(node);
			return 0;
		}
		node->all_next = page->nodes;
		page->nodes    = node;
		*slot = node;
	}

	StyledNode *node = *slot;

	if(css_computed_style_compose(origin->style,partial,&page->units,&node->style) != CSS_OK)return 0;
	return 1;
}

static int SelectElement(StyledPage *page,StyledNode *n,const css_computed_style *parent)
{
	if(n->type == DOM_ELEMENT_NODE)
	{
		for(unsigned i = 0;i < CSS_PSEUDO_ELEMENT_COUNT;i++)
		{
			BrowserVariablesDestroy(n->variables[i]);
			n->variables[i] = NULL;
			BrowserGridDestroy(n->grid[i]);
			n->grid[i] = NULL;
		}

		if(n->css_data)
		{
			css_libcss_node_data_handler(&handlers,CSS_NODE_DELETED,page,n,NULL,n->css_data);
			n->css_data = NULL;
		}

		css_computed_style_destroy(n->style);
		n->style = NULL;

		if(!page->plain_view && !n->inline_style)
		{
			char *inline_css = StyledAttr(n,"style");

			if(inline_css)
			{
				n->inline_style = ParseSheet(inline_css,strlen(inline_css),page->base,1);
				free(inline_css);
			}
		}
		css_select_results *result = NULL;
		css_error selection = css_select_style_with_variables(page->selection,n,&page->units,&page->media,page->plain_view ? NULL : n->inline_style,&handlers,page,&variable_handlers,&result);

		if(selection != CSS_OK)
		{
			CssError("selecting",selection,n);
			return 0;
		}

		if(page->error)
		{
			css_select_results_destroy(result);
			return 0;
		}

		css_computed_style *child = result->styles[CSS_PSEUDO_ELEMENT_NONE];

		if(parent)
		{
			css_error composed = css_computed_style_compose(parent,child,&page->units,&n->style);

			if(composed != CSS_OK)
			{
				CssError("composing",composed,n);
				css_select_results_destroy(result);
				return 0;
			}
		}
		else
		{
			n->style = child;
			result->styles[CSS_PSEUDO_ELEMENT_NONE] = NULL;
			page->units.root_style = n->style;
		}
		if(!SelectPseudo(page,n,result,CSS_PSEUDO_ELEMENT_BEFORE,&n->before)||!SelectPseudo(page,n,result,CSS_PSEUDO_ELEMENT_AFTER,&n->after))
		{
			css_select_results_destroy(result);
			return 0;
		}
		css_select_results_destroy(result);
	}
	return 1;
}

/* Walk the retained DOM without one selector caller frame per ancestor. */
static int SelectTree(StyledPage *page,StyledNode *root)
{
	for(StyledNode *n = root;n;)
	{
		if(n->type == DOM_ELEMENT_NODE)
		{
			StyledNode *parent = n->parent;
			while(parent && parent->type != DOM_ELEMENT_NODE) parent = parent->parent;
			if(!SelectElement(page,n,parent?parent->style:NULL))return 0;
		}
		if(n->first)
		{
			n = n->first;
			continue;
		}

		while(n != root && !n->next) n = n->parent;

		if(n == root)break;
		n = n->next;
	}
	return 1;
}

static int MaterializeContent(StyledNode *node,ContentState *state,unsigned depth)
{
	if(!node||!node->style)return 1;
	if(css_computed_display(node->style,false) == CSS_DISPLAY_NONE)return 1;
	if(!ApplyCounters(node,state,depth)) return 0;
	if(node->before&&node->before->style && css_computed_display(node->before->style,false) != CSS_DISPLAY_NONE)
	{
		if(!ApplyCounters(node->before,state,depth+1)||!MaterializePseudo(node->before,state))return 0;
	}
	for(StyledNode *child = node->first;child;child=child->next)
		if(child->type == DOM_ELEMENT_NODE && !MaterializeContent(child,state,depth  +1))return 0;

	if(node->after && node->after->style && css_computed_display(node->after->style,false) != CSS_DISPLAY_NONE)
	{
		if(!ApplyCounters(node->after,state,depth+1)||!MaterializePseudo(node->after,state))return 0;
	}
	while(state->count&&state->counters[state->count-1].depth>depth)state->count--;
	return 1;
}

int StyledPageSelect(StyledPage *page,int width,int height)
{
	if(!page||page->error||StyledPageNextSheet(page)||page->error)return 0;
	if(page->selection)css_select_ctx_destroy(page->selection);

	page->selection = NULL;
	css_error created = css_select_ctx_create(&page->selection);

	if(created != CSS_OK)
	{
		CssError("context",created,NULL);
		return 0;
	}

	for(StyledSheet *s = page->sheets;s;s=s->next)
		if(!s->parent && (!page->plain_view||s->ua) && css_select_ctx_append_sheet(page->selection,s->sheet,s->ua ? CSS_ORIGIN_UA : CSS_ORIGIN_AUTHOR,s->media) != CSS_OK)
		{
			CssError("attaching",CSS_INVALID,NULL);
			return 0;
		}

	page->units.viewport_width  = INTTOFIX(width);
	page->units.viewport_height = INTTOFIX(height);
	page->units.root_style      = NULL;

	if(page->media.prefers_color_scheme)lwc_string_unref(page->media.prefers_color_scheme);

	page->media = (css_media) {
		.type         = CSS_MEDIA_SCREEN,
		.width        = INTTOFIX(width),
		.height       = INTTOFIX(height),
		.aspect_ratio = FDIV(INTTOFIX(width),INTTOFIX(height?height:1)),
		.color        = INTTOFIX(8),
		.resolution = {
			.value = INTTOFIX(96),
			.unit = CSS_UNIT_PX
		},
		.scripting = CSS_MEDIA_SCRIPTING_NONE
	};

	lwc_intern_string("light",5,&page->media.prefers_color_scheme);

	if(!SelectTree(page,page->root))return 0;

	ContentState *content = calloc(1,sizeof(*content));

	if(!content)return 0;

	int ok = MaterializeContent(page->root,content,0);
	free(content);

	return ok;
}

int StyledPixels(const StyledNode *node,css_fixed value,css_unit unit,int percent_base)
{
	if(unit==CSS_UNIT_PCT)return (int)(((int64_t)value*percent_base)/(100*(1<<CSS_RADIX_POINT)));
	return FIXTOINT(css_unit_len2css_px(node?node->style:NULL,node?&node->page->units:NULL,value,unit));
}

static void ClearPageStyles(StyledPage *page)
{
	if(!page)return;

	for(StyledNode *n=page->nodes;n;)
	{
		StyledNode *next = n->all_next;

		if(n->css_data)css_libcss_node_data_handler(&handlers,CSS_NODE_DELETED,page,n,NULL,n->css_data);

		for(unsigned i = 0;i < CSS_PSEUDO_ELEMENT_COUNT;i++)
		{
			BrowserVariablesDestroy(n->variables[i]);
			BrowserGridDestroy(n->grid[i]);
		}
		css_computed_style_destroy(n->style);

		if(n->inline_style)css_stylesheet_destroy(n->inline_style);

		lwc_string_unref(n->name);
		lwc_string_unref(n->id);

		for(uint32_t i = 0;i < n->class_count;i++)lwc_string_unref(n->classes[i]);
		for(StyledAttribute *a = n->attributes;a;)
		{
			StyledAttribute *next = a->next;
			free(a->value);
			free(a);
			a=next;
		}
		free(n->classes);
		free(n->text);
		dom_node_unref(n->dom);
		free(n);
		n = next;
	}

	if(page->selection)css_select_ctx_destroy(page->selection);

	/* Imported stylesheets remain client-owned after registration. */
	for(StyledSheet *s = page->sheets;s;)
	{
		StyledSheet *next = s->next;

		if(s->sheet)css_stylesheet_destroy(s->sheet);

		free(s->source);
		free(s->media);
		free(s);
		s = next;
	}

	lwc_string_unref(page->media.prefers_color_scheme);
	page->media.prefers_color_scheme = NULL;
	page->nodes      = page->root = NULL;
	page->sheets     = page->last_sheet = NULL;
	page->selection  = NULL;
	page->node_count = page->sheet_count = page->failed_sheets = 0;
	page->error      = 0;
}

int StyledPageRefresh(StyledPage *page)
{
	if(!page)return 0;

	ClearPageStyles(page);
	StyledSheet *sheet = NewSheet(page);

	if(!sheet)return 0;

	sheet->source = Copy(ua,sizeof(ua) - 1);
	sheet->length = sizeof(ua) - 1;
	sheet->loaded = 1;
	sheet->ua     = 1;

	strcpy(sheet->url,page->url);
	dom_element *root = NULL;
	dom_document_get_document_element(page->document,&root);

	if(root)
	{
		page->root = BuildNode(page,(dom_node *)root,NULL,0);
		dom_node_unref(root);}
		return page->root && !page->error;
}
void StyledPageDestroy(StyledPage *page)
{
	if(page)
	{
		ClearPageStyles(page);
		dom_node_unref(page->document);
		free(page);
	}
}
