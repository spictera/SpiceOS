/* Freestanding libc bridge for DOM/CSS parsing and the image worker. */
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <stdarg.h>
#include "allocator_stats.h"

#ifdef BROWSER_ALLOCATOR_HOST_TEST
	extern void *BrowserTestAllocVec(size_t);
	extern int BrowserTestFreeVec(void *);
	#define AllocVec(n,flags) BrowserTestAllocVec(n)
	#define FreeVec(p) BrowserTestFreeVec(p)
	#ifndef MEMF_ANY
		#define MEMF_ANY 0u
	#endif
#else
	#include <proto/exec.h>
	#include <exec/execbase.h>
	#include <exec/memory.h>
#endif

typedef struct __attribute__((aligned(16))) Allocation {
	size_t bytes,capacity;
	struct Allocation *next;
	void *allocation;
} Allocation;

enum { 
	CACHE_QUANTUM = 16, 
	CACHE_MAX     = 2048, 
	CACHE_BINS    = CACHE_MAX / CACHE_QUANTUM, 
	CACHE_LIMIT   = 8 
};

static Allocation *cached[CACHE_BINS];
static unsigned cached_count[CACHE_BINS],cache_lock;
typedef uint64_t RuntimeWord __attribute__((may_alias));
extern void uart_puts(const char *);
int errno;

static int CacheTryLock(void)
{
	/* Never spin: the owner may be a preempted task on this same hart.
	 * Contention simply bypasses this optional cache and uses Exec. */
	return __atomic_exchange_n(&cache_lock,1,__ATOMIC_ACQUIRE)==0;
}

static void CacheUnlock(void)
{
	__atomic_store_n(&cache_lock,0,__ATOMIC_RELEASE);
}

static void Clear(void *p,size_t n)
{
	volatile unsigned char *d=p;
	while(n && ((uintptr_t)d&7))
	{
		*d++ = 0;
		n--;
	}
	while(n>=8)
	{
		*(volatile RuntimeWord *) d = 0;
		d += 8;
		n -= 8;
	}
	while(n--)
		*d++=0;
}

static void Release(Allocation *a)
{
	/* Exec validates the exact allocation capability on release. */
	if(!FreeVec(a->allocation))uart_puts("Browser: allocation release rejected\r\n");
}

static void Trim(void)
{
	for(unsigned i = 0;i < CACHE_BINS;i++)
	{
		if(!CacheTryLock())return;

		Allocation *a = cached[i];
		cached[i] = NULL;
		cached_count[i] = 0;
		CacheUnlock();

		while(a)
		{
			Allocation *next = a->next;
			Release(a);
			a = next;
		}
	}
}

static void *Allocate(size_t n)
{
	/* At most eight blocks per size class: about 1 MiB of cached payload.
	 * Return this reserve to Exec if an underlying allocation fails. */
	size_t capacity = n && n <= CACHE_MAX ? (n + CACHE_QUANTUM - 1)&~(size_t)(CACHE_QUANTUM-1) : n;

	if (capacity > SIZE_MAX-sizeof(Allocation)) return NULL;

	Allocation *a = NULL;

	if(capacity && capacity <= CACHE_MAX && CacheTryLock())
	{
		unsigned i = capacity/CACHE_QUANTUM-1;
		a = cached[i];

		if(a)
		{
			cached[i] = a->next;
			cached_count[i]--;
		}

		CacheUnlock();
		if(a)Clear(a+1,capacity);
	}
	if(!a) a = AllocVec(capacity+sizeof(*a),MEMF_ANY);
	if(!a)
	{
		Trim();
		capacity = n;
		a = AllocVec(capacity+sizeof(*a),MEMF_ANY);
	}
	if(!a)return NULL;
	a->bytes      = n;
	a->capacity   = capacity;
	a->next       = NULL;
	a->allocation = a;

	return a+1;
}

void *malloc(size_t n)
{
	return Allocate(n);
}

void free(void *p)
{
	if(!p)return;

	Allocation *a=(Allocation *)p-1;

	if(a->capacity && a->capacity <= CACHE_MAX && a->capacity % CACHE_QUANTUM == 0 && CacheTryLock())
	{
		unsigned i = a->capacity / CACHE_QUANTUM - 1;

		if(cached_count[i] < CACHE_LIMIT)
		{
			Clear(p,a->capacity);
			a->next = cached[i];
			cached[i] = a;
			cached_count[i]++;
			CacheUnlock();

			return;
		}
		CacheUnlock();
	}
	Release(a);
}

void *calloc(size_t n,size_t size)
{
	if(size && n > SIZE_MAX / size)return NULL;
	/* Exec allocations and reused cache blocks are already cleared. */
	return malloc(n*size);
}

static BrowserReallocStats totals;

BrowserReallocStats BrowserReallocSnapshot(void)
{
	return (BrowserReallocStats){
		__atomic_load_n(&totals.calls,__ATOMIC_RELAXED),
		__atomic_load_n(&totals.moves,__ATOMIC_RELAXED),
		__atomic_load_n(&totals.copied,__ATOMIC_RELAXED)
	};
}

void *realloc(void *p,size_t n)
{
	__atomic_fetch_add(&totals.calls,1,__ATOMIC_RELAXED);
	if(!p)return malloc(n);
	if(!n)
	{
		free(p);
		return NULL;
	}

	Allocation *a = (Allocation *)p-1;

	if(n <= a->capacity)
	{
		a->bytes = n;
		return p;
	}

	/* Amortize incremental growth. Bound spare capacity and retry the
	 * exact request if the larger block cannot be allocated. */

	size_t extra = a->capacity / 2;

	if(extra > 65536) extra = 65536;

	size_t target = a->capacity <= SIZE_MAX - extra ? a->capacity + extra : n;
	void *q = target > n ? Allocate(target) : NULL;

	if(!q) q = Allocate(n);
	if(!q) return NULL;

	((Allocation *)q - 1)->bytes = n;
	memcpy(q,p,a->bytes);
	__atomic_fetch_add(&totals.moves,1,__ATOMIC_RELAXED);
	__atomic_fetch_add(&totals.copied,(unsigned)a->bytes,__ATOMIC_RELAXED);
	free(p);
	return q;
}

#ifndef BROWSER_ALLOCATOR_HOST_TEST
void *bsearch(const void *key,const void *base,size_t n,size_t size,int (*cmp)(const void *,const void *))
{
	const unsigned char *p = base;
	while(n)
	{
		size_t mid = n / 2;
		const void *item = p + mid * size;
		int c = cmp(key,item);

		if(!c)return (void *) item;
		if(c > 0)
		{
			p = (const unsigned char *)item + size;
			n -= mid + 1;
		}
		else 
			n = mid;
	}

	return NULL;
}

void abort(void)
{
	uart_puts("Browser: fatal runtime error\r\n");
	for(;;)__asm__ volatile("wfi");
}

void browser_assert(const char *expr,const char *file,unsigned line)
{
	(void)line;
	uart_puts("Browser assertion: ");
	uart_puts(file);
	uart_puts(": ");
	uart_puts(expr);
	uart_puts("\r\n");
	abort();
}

char *strdup(const char *s)
{
	size_t n = strlen(s) + 1;
	char *p = malloc(n);

	if(p)memcpy(p,s,n);

	return p;
}

int abs(int n){
	return n < 0 ? -n : n;
}

unsigned long strtoul(const char *s,char **end,int base)
{
	while(*s == ' ' || (*s >= 9 && *s <= 13))s++;
	int negative = *s == '-';

	if(*s == '-' || *s == '+')s++;

	const char *start = s;

	if((base == 0 || base == 16) && s[0] == '0' && (s[1] == 'x' || s[1] == 'X'))
	{
		base = 16;
		s += 2;
	}
	if(!base)
		base = *s == '0' ? 8 : 10;

	unsigned long n = 0;
	int any = 0;
	while(*s)
	{
		unsigned c = (unsigned char)*s,d = c>= '0' && c<= '9' ? c - '0' :
			c >= 'a' && c <= 'z' ? c - 'a' + 10 : 
			c >= 'A' && c <= 'Z' ? c- 'A' + 10 : 
			99;

		if(d >= (unsigned)base)
			break;

		any = 1;

		if(n > (~0UL-d) / (unsigned)base)
			n = ~0UL;
		else 
			n = n * (unsigned)base + d;
		s++;
	}
	if(end)
		*end = (char *)(any ? s : start);
	return negative ? 0UL-n : n;
}

long strtol(const char *s,char **end,int base)
{
	return (long)strtoul(s,end,base);
}

extern int lv_vsnprintf(char *,size_t,const char *,va_list);
int snprintf(char *out,size_t cap,const char *format,...)
{
	va_list args;
	va_start(args,format);
	int n = lv_vsnprintf(out,cap,format,args);
	va_end(args);
	return n;
}

long time(long *out)
{
	uint64_t ticks;
	__asm__ volatile("rdtime %0":"=r"(ticks));
	long seconds = (long)(ticks / 10000000);

	if(out)*out = seconds;

	return seconds;
}

#endif
#ifndef BROWSER_ALLOCATOR_HOST_TEST
size_t malloc_usable_size(const void *p)
{
	return p ? ((const Allocation *)p - 1)->capacity : 0;
}
#endif
