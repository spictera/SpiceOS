/* QuickJS runs inside the guest and operates on the same LibDOM document used
 * by CSS. No quickjs-libc filesystem/process bindings are installed. */
#include "javascript.h"
#include "third_party/quickjs/quickjs.h"
#include "third_party/libdom/bindings/hubbub/parser.h"
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#ifdef __CHERI_PURE_CAPABILITY__
#include <devices/virtio.entropy/entropy.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#else
#include <unistd.h>
#endif
#include "dom_bootstrap.h"
#define JS_MEMORY_LIMIT (32u*1024u*1024u)
#define JS_SCRIPT_LIMIT 256

#ifndef BROWSER_JS_BUDGET_MS
	#define BROWSER_JS_BUDGET_MS 1500
#endif
#define JS_LARGE_MODULE_BYTES (1024u*1024u)
#define JS_MODULE_STARTUP_MS 4000u
#define JS_LARGE_MODULE_STARTUP_MS 10000u
#define WRAPPER_BUCKETS 1024
#define JS_DATA_REQUESTS 8

typedef struct ScriptDataRequest {
	char url[HTTP_URL_SIZE];
	HttpScriptHeaders headers;
	JSValue callback;
} ScriptDataRequest;

typedef struct NodeWrapper
{
	struct NodeWrapper *next;
	dom_node *node;
	JSValue value;
} NodeWrapper;

struct BrowserScripts {
	JSRuntime *runtime;
	JSContext *ctx;
	JSClassID node_class;
	dom_document *document;
	dom_node *current_script,*pending_script;
	NodeWrapper *wrapper_buckets[WRAPPER_BUCKETS];
	JSValue wrappers;
	unsigned wrapper_count;
	dom_node *scripts[JS_SCRIPT_LIMIT];
	unsigned count,next,deferred_count,deferred_next;
	dom_node *deferred[JS_SCRIPT_LIMIT];
	char page_url[HTTP_URL_SIZE],base[HTTP_URL_SIZE],source_url[HTTP_URL_SIZE];
	ScriptDataRequest data_requests[JS_DATA_REQUESTS];
	unsigned data_head,data_count;
	uint64_t deadline;int finished,dirty,interactive,timed_out;
};

extern void uart_puts(const char *);
static uint64_t Milliseconds(void)
{
	struct timespec t;
	clock_gettime(CLOCK_MONOTONIC,&t);
	return (uint64_t)t.tv_sec * 1000 + t.tv_nsec / 1000000;
}

/* Purecap parser frames need more space than host frames. Keep headroom for
 * exception handling and the native caller within the bounded UI task stack. */
static void Enter(BrowserScripts *s,unsigned milliseconds)
{
	size_t budget = 128u * 1024u;
#ifdef __CHERI_PURE_CAPABILITY__
	void *sp;
	__asm__ volatile("cmove %0, csp":"=C"(sp));
	size_t available=__builtin_cheri_address_get(sp)-__builtin_cheri_base_get(sp);
	size_t headroom = 16u * 1024u;
	if(available < headroom + budget) budget = available > headroom ? available - headroom : 1;
#endif
	JS_UpdateStackTop(s->runtime);
	JS_SetMaxStackSize(s->runtime,budget);
	s->deadline = Milliseconds() + milliseconds;
}

static int Interrupted(JSContext *ctx,void *opaque)
{
	(void)ctx;
	BrowserScripts *s = opaque;
	if(s->timed_out)return 1;
	if(Milliseconds() <= s->deadline)return 0;
	/* Stop only this document. Keep the DOM, including any completed
	 * mutations, and let normal link navigation continue. */
	s->timed_out = 1;
	s->finished = 1;
	return 1;
}

static dom_string *String(const char *text)
{
	dom_string *s = NULL;

	if(text)dom_string_create((const uint8_t *)text,strlen(text),&s);
	return s;
}

static int Name(dom_node *node,const char *text)
{
	dom_string *s = NULL;
	dom_node_get_node_name(node,&s);
	int yes=s && dom_string_byte_length(s) == strlen(text) && !strncasecmp(dom_string_data(s),text,strlen(text));
	dom_string_unref(s);

	return yes;
}
static dom_node_type Type(dom_node *node)
{
	dom_node_type type = 0;

	if(node)dom_node_get_node_type(node,&type);

	return type;
}

static void Dirty(BrowserScripts *s,dom_node *node)
{
	dom_node_ref(node);
	while(node)
	{
		if(node == (dom_node *)s->document)
		{
			s->dirty = 1;
			dom_node_unref(node);
			return;
		}
		dom_node *parent = NULL;
		dom_node_get_parent_node(node,&parent);
		dom_node_unref(node);
		node = parent;
	}
}

static char *Attribute(dom_node *node,const char *name)
{
	if(Type(node) != DOM_ELEMENT_NODE)return NULL;

	dom_string *key = String(name),*value=NULL;
	dom_element_get_attribute((dom_element *)node,key,&value);
	dom_string_unref(key);

	if(!value)return NULL;

	size_t n = dom_string_byte_length(value);
	char *text = malloc(n+1);

	if(text)
	{
		memcpy(text,dom_string_data(value),n);
		text[n]=0;
	}
	dom_string_unref(value);

	return text;
}

static JSValue FromString(JSContext *ctx,dom_string *s)
{
	JSValue value = s ? JS_NewStringLen(ctx,dom_string_data(s),dom_string_byte_length(s)) : JS_NULL;
	dom_string_unref(s);

	return value;
}

static void Finalize(JSRuntime *rt,JSValue value)
{
	BrowserScripts *s = JS_GetRuntimeOpaque(rt);
	dom_node *node = JS_GetOpaque(value,s->node_class);

	if(node)dom_node_unref(node);
}

static dom_node *Node(JSContext *ctx,JSValueConst value)
{
	BrowserScripts *s = JS_GetContextOpaque(ctx);
	return JS_GetOpaque2(ctx,value,s->node_class);
}

static JSValue Wrap(JSContext *ctx,dom_node *node)
{
	if(!node)return JS_NULL;

	BrowserScripts *s = JS_GetContextOpaque(ctx);

	/* Retain identity without rescanning every previously visited node. */
#ifdef __CHERI_PURE_CAPABILITY__
	size_t address = __builtin_cheri_address_get(node);
#else
	size_t address = (uintptr_t)node;
#endif
	unsigned bucket = ((address>>4)^(address>>14))&(WRAPPER_BUCKETS-1);
	for(NodeWrapper *entry = s->wrapper_buckets[bucket];entry;entry=entry->next)
		if(entry->node == node)return JS_DupValue(ctx,entry->value);

	NodeWrapper *entry = malloc(sizeof(*entry));

	if(!entry)return JS_ThrowOutOfMemory(ctx);

	JSValue value = JS_NewObjectClass(ctx,s->node_class);

	if(JS_IsException(value))
	{
		free(entry);
		return value;
	}

	dom_node_ref(node);
	JS_SetOpaque(value,node);

	if(JS_SetPropertyUint32(ctx,s->wrappers,s->wrapper_count,JS_DupValue(ctx,value)) < 0)
	{
		JS_FreeValue(ctx,value);
		free(entry);
		return JS_EXCEPTION;
	}
	s->wrapper_count++;
	entry->node  = node;
	entry->value = value;
	entry->next  = s->wrapper_buckets[bucket];
	s->wrapper_buckets[bucket] = entry;

	return value;
}

static JSValue Related(JSContext *ctx,dom_node *node)
{
	JSValue v = Wrap(ctx,node);
	dom_node_unref(node);
	return v;
}

enum{
	P_TEXT,
	P_NAME,
	P_TYPE,
	P_PARENT,
	P_FIRST,
	P_NEXT,
	P_CHILDREN,
	P_ID,
	P_CLASS,
	P_ROOT,
	P_BODY,
	P_HEAD,
	P_CURRENT_SCRIPT,
	P_HTML,
	P_OWNER,
	P_NAMESPACE
};

static JSValue GetNode(JSContext *ctx,JSValueConst self,int magic)
{
	dom_node *node = Node(ctx,self),*other=NULL;
	dom_string *str = NULL;

	if(!node)return JS_EXCEPTION;

	switch(magic)
	{
		case P_TEXT:
			dom_node_get_text_content(node,&str);
			return str ? FromString(ctx,str) : JS_NewString(ctx,"");
		case P_NAME:
			dom_node_get_node_name(node,&str);
			return FromString(ctx,str);
		case P_TYPE:
			{
				dom_node_type type;
				dom_node_get_node_type(node,&type);
				return JS_NewInt32(ctx,type);
			}
		case P_PARENT:
			dom_node_get_parent_node(node,&other);
			break;
		case P_OWNER:
			dom_node_get_owner_document(node,(dom_document **)&other);
			break;
		case P_NAMESPACE:
			dom_node_get_namespace(node,&str);
			return FromString(ctx,str);
		case P_FIRST:
			dom_node_get_first_child(node,&other);
			break;
		case P_NEXT:
			dom_node_get_next_sibling(node,&other);
			break;
		case P_ROOT:
			if(Type(node) != DOM_DOCUMENT_NODE)return JS_UNDEFINED;

			dom_document_get_document_element((dom_document *)node,(dom_element **)&other);
			break;
		case P_CURRENT_SCRIPT:
			return Type(node) == DOM_DOCUMENT_NODE ? Wrap(ctx,((BrowserScripts *)JS_GetContextOpaque(ctx))->current_script) : JS_UNDEFINED;
		case P_BODY:
			case P_HEAD:
				{
					if(Type(node) != DOM_DOCUMENT_NODE)return JS_UNDEFINED;

					dom_nodelist *list = NULL;
					str = String(magic==P_BODY?"body":"head");
					dom_document_get_elements_by_tag_name((dom_document *)node,str,&list);
					dom_string_unref(str);

					if(list)
					{
						dom_nodelist_item(list,0,&other);
						dom_nodelist_unref(list);
					}
					break;
				}
		case P_ID:
			case P_CLASS:
				{
					char *text = Attribute(node,magic == P_ID ? "id" : "class");
					JSValue v = JS_NewString(ctx,text?text:"");
					free(text);
					return v;
				}
		case P_CHILDREN:
			{
				JSValue array = JS_NewArray(ctx);
				dom_node_get_first_child(node,&other);
				uint32_t i = 0;
				while(other)
				{
					dom_node *next = NULL;
					JS_SetPropertyUint32(ctx,array,i++,Wrap(ctx,other));
					dom_node_get_next_sibling(other,&next);
					dom_node_unref(other);
					other = next;
				}
				return array;
			}
	}
	return Related(ctx,other);
}

static dom_exception SetHTML(dom_document *document,dom_node *node,const char *html,size_t length)
{
	dom_hubbub_parser_params params={
		.enc           = "UTF-8",
		.fix_enc       = true,
		.enable_script = false
	};
	dom_hubbub_parser *parser = NULL;
	dom_document_fragment *fragment = NULL;
	dom_hubbub_error error = dom_hubbub_fragment_parser_create(&params,document,&parser,&fragment);

	if(error != DOM_HUBBUB_OK)return DOM_NO_MEM_ERR;

	/* Hubbub produces a document-shaped tree in the fragment. Start in body
	 * mode so leading style and other head-capable tags remain fragment children. */

	static const uint8_t body[] = "<body>";
	error = dom_hubbub_parser_parse_chunk(parser,body,sizeof(body)-1);

	if(error == DOM_HUBBUB_OK && length) error = dom_hubbub_parser_parse_chunk(parser,(const uint8_t *)html,length);
	if(error == DOM_HUBBUB_OK) error = dom_hubbub_parser_completed(parser);

	dom_hubbub_parser_destroy(parser);

	if(error != DOM_HUBBUB_OK)
	{
		dom_node_unref(fragment);
		return DOM_SYNTAX_ERR;
	}

	dom_node *root = NULL,*source = NULL;
	dom_node_get_first_child((dom_node *)fragment,&root);

	if(root && Name(root,"html"))
	{
		dom_node_get_first_child(root,&source);
		while(source && !Name(source,"body"))
		{
			dom_node *next = NULL;
			dom_node_get_next_sibling(source,&next);
			dom_node_unref(source);
			source = next;
		}
	}
	else source = dom_node_ref((dom_node *)fragment);

	dom_node_unref(root);
	dom_exception result = DOM_NO_ERR;

	while(!result)
	{
		dom_node *child = NULL,*removed = NULL;
		dom_node_get_first_child(node,&child);
		if(!child) break;
		result = dom_node_remove_child(node,child,&removed);
		dom_node_unref(removed);
		dom_node_unref(child);
	}

	while(source && !result)
	{
		dom_node *child = NULL,*inserted = NULL;
		dom_node_get_first_child(source,&child);
		if(!child) break;
		result = dom_node_append_child(node,child,&inserted);
		dom_node_unref(inserted);dom_node_unref(child);
	}
	dom_node_unref(source);
	dom_node_unref(fragment);

	return result;
}

static JSValue SetNode(JSContext *ctx,JSValueConst self,JSValueConst value,int magic)
{
	dom_node *node = Node(ctx,self);

	if(!node)return JS_EXCEPTION;
	if(magic != P_TEXT && Type(node) != DOM_ELEMENT_NODE) return JS_ThrowTypeError(ctx,"element required");

	size_t length = 0;
	const char *text = JS_ToCStringLen(ctx,&length,value);

	if(!text)return JS_EXCEPTION;
	if(magic==P_HTML)
	{
		BrowserScripts *scripts = JS_GetContextOpaque(ctx);

		if(JS_IsNull(value)) length = 0;

		dom_exception error = length > 1024u * 1024u ? DOM_NO_MEM_ERR : SetHTML(scripts->document,node,text,length);
		JS_FreeCString(ctx,text);

		if(error)return JS_ThrowTypeError(ctx,"HTML fragment replacement failed (%d)",error);
		Dirty(scripts,node);

		return JS_UNDEFINED;
	}

	dom_string *str = String(text);
	dom_exception e;
	if(magic == P_TEXT) e = dom_node_set_text_content(node,str);
	else
	{
		dom_string *key = String(magic == P_ID ? "id" : "class");
		e = dom_element_set_attribute((dom_element *)node,key,str);
		dom_string_unref(key);
	}

	dom_string_unref(str);
	JS_FreeCString(ctx,text);

	if(!e) Dirty(JS_GetContextOpaque(ctx),node);

	return e ? JS_ThrowTypeError(ctx,"DOM mutation failed (%d)",e) : JS_UNDEFINED;
}

static JSValue Attr(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int magic)
{
	dom_node *node = Node(ctx,self);

	if(!node)return JS_EXCEPTION;
	if(Type(node) != DOM_ELEMENT_NODE)return JS_ThrowTypeError(ctx,"element required");
	if(!argc)return JS_ThrowTypeError(ctx,"attribute name required");

	const char *name = JS_ToCString(ctx,argv[0]);

	if(!name)return JS_EXCEPTION;

	dom_string *key = String(name),*value=NULL;
	JS_FreeCString(ctx,name);
	dom_exception e = DOM_NO_ERR;
	JSValue out = JS_UNDEFINED;

	if(magic == 0)
	{
		e = dom_element_get_attribute((dom_element *)node,key,&value);
		out = FromString(ctx,value);
	}
	if(magic == 1)
	{
		const char *text = JS_ToCString(ctx,argc > 1 ? argv[1] : JS_UNDEFINED);

		if(!text)
		{
			dom_string_unref(key);
			return JS_EXCEPTION;
		}
		value = String(text);
		JS_FreeCString(ctx,text);
		e = dom_element_set_attribute((dom_element *)node,key,value);
		dom_string_unref(value);
	}
	if(magic == 2)e = dom_element_remove_attribute((dom_element *)node,key);
	if(magic == 3)
	{
		bool yes = false;
		e = dom_element_has_attribute((dom_element *)node,key,&yes);
		out = JS_NewBool(ctx,yes);
	}

	dom_string_unref(key);

	if(!e && (magic == 1||magic == 2)) Dirty(JS_GetContextOpaque(ctx),node);
	if(e)
	{
		JS_FreeValue(ctx,out);
		return JS_ThrowTypeError(ctx,"attribute operation failed (%d)",e);
	}
	return out;
}

static JSValue Create(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int magic)
{
	(void)self;
	BrowserScripts *s = JS_GetContextOpaque(ctx);
	dom_node *node = NULL;
	dom_exception e;
	if(magic == 3)
	{
		e = dom_document_create_document_fragment(s->document,(dom_document_fragment **)&node);
	}
	else
	{
		int name_index = magic == 4 ? 1 : 0;
		const char *text = JS_ToCString(ctx,argc>name_index ? argv[name_index] : JS_UNDEFINED);

		if(!text)return JS_EXCEPTION;

		dom_string *str = String(text);
		JS_FreeCString(ctx,text);

		if(!str)return JS_ThrowOutOfMemory(ctx);
		if(magic == 4)
		{
			const char *ns = argc && !JS_IsNull(argv[0]) ? JS_ToCString(ctx,argv[0]) : NULL;
			if(argc && !JS_IsNull(argv[0]) && !ns)
			{
				dom_string_unref(str);
				return JS_EXCEPTION;
			}
			dom_string *space = ns && *ns ? String(ns) : NULL;
			int allocation_failed = ns && *ns && !space;

			if(ns)JS_FreeCString(ctx,ns);
			if(allocation_failed)
			{
				dom_string_unref(str);
				return JS_ThrowOutOfMemory(ctx);
			}

			e = dom_document_create_element_ns(s->document,space,str,(dom_element **)&node);
			dom_string_unref(space);
		}
		else if(magic == 2)
			e = dom_document_create_comment(s->document,str,(dom_comment **)&node);
		else if(magic == 1)
			e = dom_document_create_text_node(s->document,str,(dom_text **)&node);
		else 
			e = dom_document_create_element(s->document,str,(dom_element **)&node);

		dom_string_unref(str);
	}
	if(e) 
		return JS_ThrowTypeError(ctx,"node creation failed (%d)",e);
	return Related(ctx,node);
}

static JSValue Mutate(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int magic)
{
	dom_node *node = Node(ctx,self),*child = argc ? Node(ctx,argv[0]) : NULL,*result = NULL;

	if(!node || !child)
		return JS_EXCEPTION;
	dom_exception e;

	if(magic == 0)
		e = dom_node_append_child(node,child,&result);
	else if(magic == 1)
		e = dom_node_remove_child(node,child,&result);
	else
	{
		dom_node *before = argc > 1 && !JS_IsNull(argv[1]) ? Node(ctx,argv[1]) : NULL;
		e = dom_node_insert_before(node,child,before,&result);
	}
	if(e)
		return JS_ThrowTypeError(ctx,"tree mutation failed (%d)",e);

	Dirty(JS_GetContextOpaque(ctx),node);
	return Related(ctx,result);
}

/* A bounded preorder traversal, holding references only for the current path. */

static int Collect(BrowserScripts *s,dom_node *node,unsigned depth)
{
	if(depth > 512)return 0;
	if(Name(node,"script") && s->count < JS_SCRIPT_LIMIT)
	{
		dom_node_ref(node);
		s->scripts[s->count++] = node;
	}

	dom_node *child = NULL;
	dom_node_get_first_child(node,&child);
	while(child)
	{
		dom_node *next = NULL;
		Collect(s,child,depth + 1);
		dom_node_get_next_sibling(child,&next);
		dom_node_unref(child);
		child = next;
	}
	return 1;
}

static JSValue ByTag(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int magic)
{
	BrowserScripts *s = JS_GetContextOpaque(ctx);
	dom_node *node = Node(ctx,self);

	if(!node)
		return JS_EXCEPTION;

	const char *text = JS_ToCString(ctx,argc ? argv[0] : JS_UNDEFINED);

	if(!text)
		return JS_EXCEPTION;

	dom_string *str = String(text);
	JS_FreeCString(ctx,text);
	dom_node *one = NULL;
	dom_nodelist *list = NULL;

	if(magic == 0)
	{
		dom_document_get_element_by_id(s->document,str,(dom_element **)&one);
		dom_string_unref(str);
		return Related(ctx,one);
	}

	dom_node_type type;
	dom_node_get_node_type(node,&type);

	if(type == DOM_DOCUMENT_NODE)
		dom_document_get_elements_by_tag_name((dom_document *)node,str,&list);
	else if(type == DOM_ELEMENT_NODE)
		dom_element_get_elements_by_tag_name((dom_element *)node,str,&list);

	dom_string_unref(str);
	JSValue array = JS_NewArray(ctx);

	if(list)
	{
		uint32_t length = 0;
		dom_nodelist_get_length(list,&length);
		for(uint32_t i = 0;i < length;i++)
		{
			one=NULL;
			dom_nodelist_item(list,i,&one);
			JS_SetPropertyUint32(ctx,array,i,Related(ctx,one));
		}
		dom_nodelist_unref(list);
	}

	return array;
}

/* Walk native links once. JS supplies a precompiled selector predicate. */
static JSValue Query(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv,int mode)
{
	int first = mode & 1;
	const char *excluded = NULL;
	dom_string *required_attribute = NULL;
	dom_node *root = Node(ctx,self),*node = NULL;

	if(!root)
		return JS_EXCEPTION;
	if(mode >= 2)
	{
		excluded = JS_ToCString(ctx,argc ? argv[0] : JS_UNDEFINED);

		if(!excluded)
			return JS_EXCEPTION;
	}
	else if(!argc || !JS_IsFunction(ctx,argv[0]))
		return JS_ThrowTypeError(ctx,"selector predicate required");
	if(mode < 2 && argc > 1 && !JS_IsUndefined(argv[1]))
	{
		const char *name = JS_ToCString(ctx,argv[1]);

		if(!name)
			return JS_EXCEPTION;

		required_attribute = String(name);
		JS_FreeCString(ctx,name);

		if(!required_attribute)
			return JS_ThrowOutOfMemory(ctx);
	}

	JSValue result = first ? JS_NULL : JS_NewArray(ctx);

	if(JS_IsException(result))
	{
		JS_FreeCString(ctx,excluded);
		dom_string_unref(required_attribute);
		return result;
	}

	uint32_t count = 0;
	dom_node_get_first_child(root,&node);
	while(node)
	{
		bool candidate = Type(node) == DOM_ELEMENT_NODE;
		if(candidate && required_attribute)
		{
			if(dom_element_has_attribute((dom_element *)node,required_attribute,&candidate))
				candidate=true;
		}
		if(candidate)
		{
			JSValue wrapper = Wrap(ctx,node);

			if(JS_IsException(wrapper))
				goto fail;

			JSValue matched;
			if(excluded)
			{
				dom_string *name = NULL;
				dom_node_get_node_name(node,&name);
				int yes = 1;

				if(name)
					for(const char *part = excluded;*part;)
					{
						const char *end=strchr(part,',');
						size_t size = end ? (size_t)(end-part) : strlen(part);

						if(size == dom_string_byte_length(name) && !strncasecmp(part,dom_string_data(name),size))
						{
							yes = 0;
							break;
						}
						if(!end)break;

						part = end + 1;
					}

				dom_string_unref(name);
				matched = JS_NewBool(ctx,yes);
			}
			else matched = JS_Call(ctx,argv[0],JS_UNDEFINED,1,&wrapper);

			if(JS_IsException(matched))
			{
				JS_FreeValue(ctx,wrapper);
				goto fail;
			}

			int yes = JS_ToBool(ctx,matched);
			JS_FreeValue(ctx,matched);

			if(yes && first)
			{
				dom_node_unref(node);
				JS_FreeCString(ctx,excluded);
				dom_string_unref(required_attribute);
				return wrapper;
			}
			if(yes)
			{
				if(JS_SetPropertyUint32(ctx,result,count++,wrapper) < 0)
					goto fail;
			}
			else JS_FreeValue(ctx,wrapper);
  		}

		dom_node *next = NULL;
		dom_node_get_first_child(node,&next);

		if(next)
		{
			dom_node_unref(node);
			node = next;
			continue;
		}

		while(node && node != root)
		{
			dom_node_get_next_sibling(node,&next);

			if(next)break;

			dom_node *parent = NULL;
			dom_node_get_parent_node(node,&parent);
			dom_node_unref(node);
			node = parent;
		}

		dom_node_unref(node);
		node = next;
	}

	JS_FreeCString(ctx,excluded);
	dom_string_unref(required_attribute);
	return result;
fail:
	dom_node_unref(node);
	JS_FreeCString(ctx,excluded);
	dom_string_unref(required_attribute);
	JS_FreeValue(ctx,result);
	return JS_EXCEPTION;
}

static JSValue Console(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv)
{
	(void)self;
	uart_puts("Browser JavaScript:");
	for(int i = 0;i < argc;i++)
	{
		const char *text = JS_ToCString(ctx,argv[i]);

		if(text)
		{
			uart_puts(" ");
			uart_puts(text);
			JS_FreeCString(ctx,text);
		}
	}
	uart_puts("\r\n");
	return JS_UNDEFINED;
}

static int BrowserEntropy(uint8_t *bytes,size_t length)
{
	if(!length)return 0;
#ifdef __CHERI_PURE_CAPABILITY__

	IORequest_t request = {0};

	if(OpenDevice(VIRTIO_RNG_DRIVER_NAME,0,&request,0))return -1;

	int error = 0;
	while(length)
	{
		size_t count = length > VIRTIO_RNG_MAX_READ ? VIRTIO_RNG_MAX_READ : length;
		request.command = IO_CMD_READ;
		request.data    = bytes;
		request.length  = count;
		request.actual  = 0;

		if(DoIO(&request) || request.actual != count)
		{
			error = -1;
			break;
		}

		bytes += count;
		length -= count;
	}
	CloseDevice(&request);
	return error;
#else
	while(length)
	{
		size_t count = length > 256 ? 256 : length;

		if(getentropy(bytes,count))return -1;

		bytes += count;
		length -= count;
	}
	return 0;
#endif
}

static JSValue RandomValues(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv)
{
	(void)self;
	int type=argc ? JS_GetTypedArrayType(argv[0]) : -1;

	if(type < 0 || type > JS_TYPED_ARRAY_BIG_UINT64)
		return JS_ThrowTypeError(ctx,"Expected an integer typed array");

	size_t offset,length;
	JSValue buffer = JS_GetTypedArrayBuffer(ctx,argv[0],&offset,&length,NULL);

	if(JS_IsException(buffer))
		return buffer;

	size_t capacity;
	uint8_t *bytes = JS_GetArrayBuffer(ctx,&capacity,buffer);
	JSValue result;

	if(!bytes)result = JS_EXCEPTION;
	else if(offset > capacity || length > capacity-offset || JS_IsImmutableArrayBuffer(buffer))
		result = JS_ThrowTypeError(ctx,"Invalid writable typed array");
	else if(length > 65536)
		result = JS_ThrowRangeError(ctx,"Random array exceeds 65536 bytes");
	else if(BrowserEntropy(bytes + offset,length))
		result = JS_ThrowInternalError(ctx,"SpiceOS entropy unavailable");
	else 
		result = JS_DupValue(ctx,argv[0]);
	JS_FreeValue(ctx,buffer);
	return result;
}

static int RequestString(JSContext *ctx,JSValueConst value,char *out,size_t capacity)
{
	size_t length;
	const char *text = JS_ToCStringLen(ctx,&length,value);

	if(!text)return -1;

	bool valid = length < capacity && !memchr(text,0,length);

	if(valid)
		memcpy(out,text,length + 1);

	JS_FreeCString(ctx,text);

	if(!valid)
	{
		JS_ThrowTypeError(ctx,"Invalid request field");
		return -1;
	}
	return 0;
}

static JSValue QueueData(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv)
{
	(void)self;

	if(argc != 5 || !JS_IsFunction(ctx,argv[4]))return JS_ThrowTypeError(ctx,"Invalid request");

	BrowserScripts *s = JS_GetContextOpaque(ctx);

	if(s->data_count >= JS_DATA_REQUESTS)
		return JS_ThrowRangeError(ctx,"Too many pending browser requests");

	ScriptDataRequest request = {0};

	if(RequestString(ctx,argv[0],request.url,sizeof(request.url)) ||
		RequestString(ctx,argv[1],request.headers.app_id,sizeof(request.headers.app_id)) ||
		RequestString(ctx,argv[2],request.headers.anonymous_id,sizeof(request.headers.anonymous_id)) ||
		RequestString(ctx,argv[3],request.headers.origin_url,sizeof(request.headers.origin_url)))
		return JS_EXCEPTION;

	HttpURL parsed;

	if(HttpParseURL(request.url,&parsed))
		return JS_ThrowTypeError(ctx,"Invalid request URL");

	if(s->data_count>=JS_DATA_REQUESTS)
		return JS_ThrowRangeError(ctx,"Too many pending browser requests");

	request.callback = JS_DupValue(ctx,argv[4]);
	s->data_requests[(s->data_head+s->data_count)%JS_DATA_REQUESTS] = request;
	s->data_count++;
	return JS_UNDEFINED;
}

static JSValue ResolveURL(JSContext *ctx,JSValueConst self,int argc,JSValueConst *argv)
{
	(void)self;

	if(!argc)
		return JS_NULL;

	const char *reference = JS_ToCString(ctx,argv[0]);

	if(!reference)
		return JS_EXCEPTION;

	const char *base = argc > 1 && !JS_IsUndefined(argv[1]) ? JS_ToCString(ctx,argv[1]) : NULL;

	if(argc > 1 && !JS_IsUndefined(argv[1]) && !base)
	{
		JS_FreeCString(ctx,reference);
		return JS_EXCEPTION;
	}

	HttpURL parsed;
	char result[HTTP_URL_SIZE];
	JSValue value = JS_NULL;

	if(!HttpParseURL(reference,&parsed))
		value = JS_NewString(ctx,reference);
	else if(base && !HttpResolveURL(base,reference,result))
	{
		const char *hash = strchr(reference,'#');

		if(hash && !strchr(result,'#') && strlen(hash) < sizeof(result) - strlen(result))
			strcat(result,hash);

		value = JS_NewString(ctx,result);
	}

	if(base)
		JS_FreeCString(ctx,base);

	JS_FreeCString(ctx,reference);
	return value;
}

static const JSCFunctionListEntry functions[] = {
	JS_CGETSET_MAGIC_DEF("textContent",GetNode,SetNode,P_TEXT),
	JS_CGETSET_MAGIC_DEF("nodeName",GetNode,NULL,P_NAME),
	JS_CGETSET_MAGIC_DEF("tagName",GetNode,NULL,P_NAME),
	JS_CGETSET_MAGIC_DEF("nodeType",GetNode,NULL,P_TYPE),
	JS_CGETSET_MAGIC_DEF("parentNode",GetNode,NULL,P_PARENT),
	JS_CGETSET_MAGIC_DEF("firstChild",GetNode,NULL,P_FIRST),
	JS_CGETSET_MAGIC_DEF("nextSibling",GetNode,NULL,P_NEXT),
	JS_CGETSET_MAGIC_DEF("childNodes",GetNode,NULL,P_CHILDREN),
	JS_CGETSET_MAGIC_DEF("id",GetNode,SetNode,P_ID),
	JS_CGETSET_MAGIC_DEF("className",GetNode,SetNode,P_CLASS),
	JS_CGETSET_MAGIC_DEF("documentElement",GetNode,NULL,P_ROOT),
	JS_CGETSET_MAGIC_DEF("body",GetNode,NULL,P_BODY),
	JS_CGETSET_MAGIC_DEF("head",GetNode,NULL,P_HEAD),
	JS_CGETSET_MAGIC_DEF("currentScript",GetNode,NULL,P_CURRENT_SCRIPT),
	JS_CGETSET_MAGIC_DEF("ownerDocument",GetNode,NULL,P_OWNER),
	JS_CGETSET_MAGIC_DEF("namespaceURI",GetNode,NULL,P_NAMESPACE),
	JS_CGETSET_MAGIC_DEF("innerHTML",NULL,SetNode,P_HTML),
	JS_CFUNC_MAGIC_DEF("__queryExcludedTags",1,Query,2),
	JS_CFUNC_MAGIC_DEF("__queryAll",2,Query,0),
	JS_CFUNC_MAGIC_DEF("__queryFirst",2,Query,1),
	JS_CFUNC_MAGIC_DEF("getAttribute",1,Attr,0),
	JS_CFUNC_MAGIC_DEF("setAttribute",2,Attr,1),
	JS_CFUNC_MAGIC_DEF("removeAttribute",1,Attr,2),
	JS_CFUNC_MAGIC_DEF("hasAttribute",1,Attr,3),
	JS_CFUNC_MAGIC_DEF("createComment",1,Create,2),
	JS_CFUNC_MAGIC_DEF("createDocumentFragment",0,Create,3),
	JS_CFUNC_MAGIC_DEF("createElementNS",2,Create,4),
	JS_CFUNC_MAGIC_DEF("createElement",1,Create,0),
	JS_CFUNC_MAGIC_DEF("createTextNode",1,Create,1),
	JS_CFUNC_MAGIC_DEF("appendChild",1,Mutate,0),
	JS_CFUNC_MAGIC_DEF("removeChild",1,Mutate,1),
	JS_CFUNC_MAGIC_DEF("insertBefore",2,Mutate,2),
	JS_CFUNC_MAGIC_DEF("getElementById",1,ByTag,0),
	JS_CFUNC_MAGIC_DEF("getElementsByTagName",1,ByTag,1)
};

static void Error(BrowserScripts *s)
{
	JSValue error=JS_GetException(s->ctx);
	if(s->timed_out)
	{
		uart_puts("Browser: QuickJS time limit reached. Scripts stopped for this page.\r\n");
		JS_FreeValue(s->ctx,error);
		return;
	}
	const char *text=JS_ToCString(s->ctx,error);
	uart_puts("Browser: JavaScript exception: ");

	if(text)
	{
		uart_puts(text);
		JS_FreeCString(s->ctx,text);
	}

	uart_puts("\r\n");

	if(JS_IsObject(error))
	{
		JSValue stack = JS_GetPropertyStr(s->ctx,error,"stack");
		if(JS_IsException(stack))
		{
			JSValue nested = JS_GetException(s->ctx);
			JS_FreeValue(s->ctx,nested);
		}
		else if(JS_IsString(stack))
		{
			const char *trace = JS_ToCString(s->ctx,stack);
			if(trace)
			{
				uart_puts(trace);
				uart_puts("\r\n");
				JS_FreeCString(s->ctx,trace);
			}
		}
		
		JS_FreeValue(s->ctx,stack);
	}

	JS_FreeValue(s->ctx,error);
}

static void EvalScript(BrowserScripts *s,const char *source,size_t length,const char *name,int type)
{
	if(length > 4u * 1024u * 1024u)
		return;

	char *terminated = malloc(length+1);

	if(!terminated)
		return;

	memcpy(terminated,source,length);
	terminated[length] = 0;
	Enter(s,!strcmp(name,"spiceos:dom") || type == JS_EVAL_TYPE_MODULE ? 10000 : BROWSER_JS_BUDGET_MS);
	JSValue result = JS_Eval(s->ctx,terminated,length,name,type|(type == JS_EVAL_TYPE_MODULE ? JS_EVAL_FLAG_COMPILE_ONLY : 0));
	free(terminated);

	if(type == JS_EVAL_TYPE_MODULE && !JS_IsException(result))
	{
		JSValue metadata = JS_GetImportMeta(s->ctx,JS_VALUE_GET_PTR(result));

		if(JS_IsException(metadata) || JS_SetPropertyStr(s->ctx,metadata,"url",JS_NewString(s->ctx,name)) < 0)
		{
			JS_FreeValue(s->ctx,result);
			result = JS_EXCEPTION;
		}
		else
		{
			unsigned startup_ms = length >= JS_LARGE_MODULE_BYTES ? JS_LARGE_MODULE_STARTUP_MS : JS_MODULE_STARTUP_MS;
			Enter(s,startup_ms);
			result = JS_EvalFunction(s->ctx,result);
		}
		JS_FreeValue(s->ctx,metadata);
	}
	s->current_script = NULL;

	if(JS_IsException(result))
		Error(s);

	JSContext *ctx = NULL;
	for(unsigned i = 0;i < 1024 && !s->timed_out && JS_IsJobPending(s->runtime);i++)
	{
		int e = JS_ExecutePendingJob(s->runtime,&ctx);
		if(e < 0)
		{
			Error(s);
			break;
		}
	}

	if(!s->timed_out && type == JS_EVAL_TYPE_MODULE && JS_PromiseState(s->ctx,result) == JS_PROMISE_REJECTED)
	{
		JS_Throw(s->ctx,JS_PromiseResult(s->ctx,result));
		Error(s);
	}

	JS_FreeValue(s->ctx,result);
}

static void Eval(BrowserScripts *s,const char *source,size_t length,const char *name)
{
	EvalScript(s,source,length,name,JS_EVAL_TYPE_GLOBAL);
}

static int ScriptType(dom_node *node)
{
	char *type = Attribute(node,"type");
	int mode = -1;

	if(!type || !*type || !strcasecmp(type,"text/javascript") || !strcasecmp(type,"application/javascript"))
		mode=JS_EVAL_TYPE_GLOBAL;
	else if(!strcasecmp(type,"module"))
		mode = JS_EVAL_TYPE_MODULE;

	free(type);
	return mode;
}

BrowserScripts *BrowserScriptsCreate(dom_document *document,const char *page_url,const char *base)
{
	BrowserScripts *s=calloc(1,sizeof(*s));

	if(!s)return NULL;

	s->wrappers = JS_UNDEFINED;
	s->document = document;
	dom_node_ref(document);
	strcpy(s->page_url,page_url);
	strcpy(s->base,base);
	Collect(s,(dom_node *)document,0);

	if(!s->count)
	{
		s->finished = 1;
		return s;
	}

	s->runtime = JS_NewRuntime();

	if(!s->runtime)
	{
		BrowserScriptsDestroy(s);
		return NULL;
	}

	JS_SetRuntimeOpaque(s->runtime,s);
	JS_SetMemoryLimit(s->runtime,JS_MEMORY_LIMIT);
	JS_SetMaxStackSize(s->runtime,128*1024);
	JS_SetInterruptHandler(s->runtime,Interrupted,s);
	Enter(s,10000);
	s->ctx = JS_NewContext(s->runtime);

	if(!s->ctx)
	{
		BrowserScriptsDestroy(s);
		return NULL;
	}

	JS_SetContextOpaque(s->ctx,s);
	JS_NewClassID(s->runtime,&s->node_class);
	JSClassDef def={.class_name="Node",.finalizer = Finalize};
	JS_NewClass(s->runtime,s->node_class,&def);
	JSValue proto = JS_NewObject(s->ctx);
	JS_SetPropertyFunctionList(s->ctx,proto,functions,sizeof(functions)/sizeof(functions[0]));
	JS_SetClassProto(s->ctx,s->node_class,proto);
	s->wrappers = JS_NewArray(s->ctx);
 JSValue global=JS_GetGlobalObject(s->ctx);
	JS_SetPropertyStr(s->ctx,global,"document",Wrap(s->ctx,(dom_node *)document));
	JS_SetPropertyStr(s->ctx,global,"window",JS_DupValue(s->ctx,global));
	JS_SetPropertyStr(s->ctx,global,"self",JS_DupValue(s->ctx,global));
	JS_SetPropertyStr(s->ctx,global,"__nodePrototype",JS_GetClassProto(s->ctx,s->node_class));
	JS_SetPropertyStr(s->ctx,global,"__pageURL",JS_NewString(s->ctx,page_url));
	JS_SetPropertyStr(s->ctx,global,"__baseURL",JS_NewString(s->ctx,base));
	JS_SetPropertyStr(s->ctx,global,"__resolveURL",JS_NewCFunction(s->ctx,ResolveURL,"resolveURL",2));
	JS_SetPropertyStr(s->ctx,global,"__queueData",JS_NewCFunction(s->ctx,QueueData,"queueData",5));
	JSValue crypto = JS_NewObject(s->ctx);
	JS_SetPropertyStr(s->ctx,crypto,"getRandomValues",JS_NewCFunction(s->ctx,RandomValues,"getRandomValues",1));
	JS_SetPropertyStr(s->ctx,global,"crypto",crypto);
	JSValue console = JS_NewObject(s->ctx);
	const char *levels[] = {"log","warn","error","info","debug"};

	for(size_t i = 0;i < sizeof(levels) / sizeof(levels[0]);i++)
		JS_SetPropertyStr(s->ctx,console,levels[i],JS_NewCFunction(s->ctx,Console,levels[i],1));
	JS_SetPropertyStr(s->ctx,global,"console",console);
	JS_FreeValue(s->ctx,global);
	extern const char BrowserDOMBootstrap[];
	Eval(s,BrowserDOMBootstrap,strlen(BrowserDOMBootstrap),"spiceos:dom");
	return s;
}

static int SameOrigin(const char *a,const char *b)
{
	HttpURL first,second;
	return !HttpParseURL(a,&first) && !HttpParseURL(b,&second) && first.tls == second.tls && first.port == second.port && !strcasecmp(first.host,second.host);
}

static int ExecuteScript(BrowserScripts *s,dom_node *node,char url[HTTP_URL_SIZE])
{
	char *src = Attribute(node,"src");

	if(src && *src)
	{
		int e = HttpResolveURL(s->base,src,url);
		free(src);

		if(e)return 0;
		if(ScriptType(node) == JS_EVAL_TYPE_MODULE && !SameOrigin(s->page_url,url))
		{
			uart_puts("Browser: module requests require the document origin\r\n");
			return 0;
		}

		strcpy(s->source_url,url);
		s->pending_script=node;
		return 1;
	}

	free(src);
	dom_string *text = NULL;
	dom_node_get_text_content(node,&text);

	if(text)
	{
		int type = ScriptType(node);
		s->current_script = type == JS_EVAL_TYPE_GLOBAL ? node : NULL;
		EvalScript(s,dom_string_data(text),dom_string_byte_length(text),s->base,type);
		s->current_script = NULL;
		dom_string_unref(text);
	}
	return 0;
}

int BrowserScriptsNextBlocking(BrowserScripts *s,char url[HTTP_URL_SIZE])
{
	if(!s || s->finished)return 0;

	while(!s->timed_out && s->next < s->count)
	{
		dom_node *node = s->scripts[s->next++];
		int type = ScriptType(node);

		if(type < 0)continue;

		char *src = Attribute(node,"src"),*defer = Attribute(node,"defer"),*async = Attribute(node,"async");
	
		int postpone = type == JS_EVAL_TYPE_MODULE || (src && *src && (defer||async));
		free(src);
		free(defer);
		free(async);

		if(postpone)
		{
			s->deferred[s->deferred_count++] = node;
			continue;
		}
		if(ExecuteScript(s,node,url))return 1;
	}
	return 0;
}

int BrowserScriptsNext(BrowserScripts *s,char url[HTTP_URL_SIZE])
{
	if(!s||s->finished)return 0;
	if(BrowserScriptsNextBlocking(s,url))return 1;
	if(s->timed_out)return 0;
	if(!s->interactive)
	{
		const char ready[] = "document.readyState='interactive';";
		Eval(s,ready,sizeof(ready)-1,"spiceos:interactive");
		s->interactive = 1;
	}

	while(!s->timed_out && s->deferred_next < s->deferred_count)
		if(ExecuteScript(s,s->deferred[s->deferred_next++],url))
			return 1;

	if(s->timed_out)return 0;

	const char done[] = "document.dispatchEvent(new Event('DOMContentLoaded'));"
		"document.readyState='complete';"
		"window.dispatchEvent(new Event('load'));";
	Eval(s,done,sizeof(done)-1,"spiceos:load");
	s->finished = 1;
	return 0;
}

void BrowserScriptsLoaded(BrowserScripts *s,const char *source,size_t length,const char *final_url,int failed)
{
	if(!s||s->timed_out)return;

	int type = s->pending_script ? ScriptType(s->pending_script) : JS_EVAL_TYPE_GLOBAL;
	s->current_script = type == JS_EVAL_TYPE_GLOBAL ? s->pending_script : NULL;
	s->pending_script = NULL;

	if(!failed && type == JS_EVAL_TYPE_MODULE && final_url && !SameOrigin(s->page_url,final_url))
	{
		uart_puts("Browser: module redirects require the document origin\r\n");
		failed = 1;
	}
	if(!failed && length <= 4u * 1024u * 1024u && type >= 0)
		EvalScript(s,source,length,final_url?final_url:s->source_url,type);
	s->current_script = NULL;
}

void BrowserScriptsDestroy(BrowserScripts *s)
{
	if(!s)return;

	for(unsigned i = 0;i < s->count;i++)
		dom_node_unref(s->scripts[i]);
	if(s->ctx)
	{
		for(unsigned i=0;i<s->data_count;i++)
		JS_FreeValue(s->ctx,s->data_requests[(s->data_head+i)%JS_DATA_REQUESTS].callback);
		JS_FreeValue(s->ctx,s->wrappers);
		JS_FreeContext(s->ctx);
	}
	if(s->runtime)
		JS_FreeRuntime(s->runtime);

	for(unsigned i = 0;i < WRAPPER_BUCKETS;i++)
	{
		NodeWrapper *e = s->wrapper_buckets[i];
		while(e)
		{
			NodeWrapper *next = e->next;
			free(e);
			e = next;
		}
	}
	dom_node_unref(s->document);
	free(s);
}

int BrowserScriptsTimedOut(const BrowserScripts *s)
{
	return s && s->timed_out;
}

int BrowserScriptsActive(const BrowserScripts *s)
{
	return s && s->ctx && !s->timed_out;
}

static void Jobs(BrowserScripts *s)
{
	JSContext *ctx = NULL;
	for(unsigned i = 0;i < 1024 && !s->timed_out && JS_IsJobPending(s->runtime);i++)
		if(JS_ExecutePendingJob(s->runtime,&ctx)<0)
		{
			Error(s);
			break;
		}
}

int BrowserScriptsNextData(BrowserScripts *s,char url[HTTP_URL_SIZE])
{
	if(!s||s->timed_out||!s->data_count)return 0;
	if(url)strcpy(url,s->data_requests[s->data_head].url);
	return 1;
}

const HttpScriptHeaders *BrowserScriptsDataHeaders(const BrowserScripts *s)
{
	return s && !s->timed_out && s->data_count ? &s->data_requests[s->data_head].headers : NULL;
}

void BrowserScriptsDataLoaded(BrowserScripts *s,const HttpResult *result,const char *body)
{
	if(!s||s->timed_out||!s->data_count)return;

	JSContext *ctx = s->ctx;
	JSValue callback = s->data_requests[s->data_head].callback;
	s->data_head = (s->data_head+1)%JS_DATA_REQUESTS;s->data_count--;
	Enter(s,BROWSER_JS_BUDGET_MS);
	JSValue args[] = {
		JS_NewInt32(ctx,result->error ? 0 : result->status),
		JS_NewStringLen(ctx,body,result->error ? 0 : result->length),
		JS_NewString(ctx,result->error ? "" : result->content_type),
		JS_NewString(ctx,result->error ? "" : result->url)
	};
	bool failed = false;
	for(unsigned i = 0;i < 4;i++)
		if(JS_IsException(args[i]))failed = true;
	if(!failed)
	{
		JSValue value = JS_Call(ctx,callback,JS_UNDEFINED,4,args);
		failed = JS_IsException(value);JS_FreeValue(ctx,value);
	}
	if(failed)Error(s);

	for(unsigned i = 0;i < 4;i++)
		JS_FreeValue(ctx,args[i]);
	JS_FreeValue(ctx,callback);
	Jobs(s);
}

int BrowserScriptsPoll(BrowserScripts *s)
{
	if(!s||!s->ctx)return 0;
	if(s->timed_out)
	{
		int dirty = s->dirty;
		s->dirty = 0;
		return dirty;
	}
	Enter(s,100);
	JSContext *ctx = s->ctx;
	JSValue global = JS_GetGlobalObject(ctx),poll = JS_GetPropertyStr(ctx,global,"__spiceosTakeTimer");

	if(JS_IsFunction(ctx,poll))
	{
		JSValue callback = JS_Call(ctx,poll,global,0,NULL);

		if(JS_IsException(callback))
			Error(s);
		else if(JS_IsFunction(ctx,callback))
		{
			// Run one timer per UI tick so unrelated callbacks do not share a deadline.
			Enter(s,BROWSER_JS_BUDGET_MS);
			JSValue value=JS_Call(ctx,callback,JS_UNDEFINED,0,NULL);

			if(JS_IsException(value))
				Error(s);
			JS_FreeValue(ctx,value);
		}
		JS_FreeValue(ctx,callback);
	}
	JS_FreeValue(ctx,poll);
	JS_FreeValue(ctx,global);
	Enter(s,100);
	Jobs(s);
	int dirty = s->dirty;
	s->dirty = 0;
	return dirty;
}

int BrowserScriptsClick(BrowserScripts *s,dom_node *node)
{
	if(!BrowserScriptsActive(s)||!node)return 1;

	Enter(s,500);
	JSContext *ctx = s->ctx;
	JSValue global = JS_GetGlobalObject(ctx),constructor = JS_GetPropertyStr(ctx,global,"Event"),name = JS_NewString(ctx,"click"),options = JS_NewObject(ctx);
	JS_SetPropertyStr(ctx,options,"bubbles",JS_TRUE);
	JS_SetPropertyStr(ctx,options,"cancelable",JS_TRUE);
	JSValue args[] = {name,options},event = JS_CallConstructor(ctx,constructor,2,args),target = Wrap(ctx,node),dispatch = JS_GetPropertyStr(ctx,target,"dispatchEvent");
	int allowed = 1;

	if(!JS_IsException(event) && !JS_IsException(target))
	{
		JSValue result = JS_Call(ctx,dispatch,target,1,&event);

		if(JS_IsException(result))Error(s);
		else allowed = JS_ToBool(ctx,result);
		JS_FreeValue(ctx,result);
	}
	else Error(s);
	 JS_FreeValue(ctx,dispatch);
	JS_FreeValue(ctx,target);
	JS_FreeValue(ctx,event);
	JS_FreeValue(ctx,name);
	JS_FreeValue(ctx,options);
	JS_FreeValue(ctx,constructor);
	JS_FreeValue(ctx,global);
	Jobs(s);
	return allowed;
}
