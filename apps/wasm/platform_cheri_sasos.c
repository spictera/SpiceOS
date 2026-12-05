#include "bh_platform.h"
#include "mem_alloc.h"
#include <cheriintrin.h>
#include <exec/execbase.h>
#include <proto/exec.h>

extern void uart_puts(const char *);
extern void *lv_malloc(size_t);
extern void *lv_realloc(void *,size_t);
extern void lv_free(void *);
extern int lv_vsnprintf(char *,size_t,const char *,va_list);

int bh_platform_init(void) { return 0; }
void bh_platform_destroy(void) {}

int __fpclassifyd(double value)
{
	return __builtin_fpclassify(FP_NAN,FP_INFINITE,FP_NORMAL,FP_SUBNORMAL,FP_ZERO,value);
}

enum { RUNTIME_HEAP_LIMIT = 12 * 1024 * 1024 };
typedef struct { _Alignas(16) size_t size; } Allocation;
static size_t runtime_bytes;

void *os_malloc(unsigned size)
{
	if (size > RUNTIME_HEAP_LIMIT - runtime_bytes) return NULL;
	Allocation *block = lv_malloc(sizeof(*block) + size);
	if (!block) return NULL;
	block->size = size;
	runtime_bytes += size;
	return block + 1;
}

void *os_realloc(void *ptr, unsigned size)
{
	if (!ptr) return os_malloc(size);
	Allocation *block = (Allocation *)ptr - 1;
	size_t old = block->size;
	if (size > RUNTIME_HEAP_LIMIT - runtime_bytes + old) return NULL;
	block = lv_realloc(block,sizeof(*block) + size);
	if (!block) return NULL;
	block->size = size;
	runtime_bytes = runtime_bytes - old + size;
	return block + 1;
}

void os_free(void *ptr)
{
	if (!ptr) return;
	Allocation *block = (Allocation *)ptr - 1;
	runtime_bytes -= block->size;
	lv_free(block);
}

/* WASI modules manage malloc inside their own linear memory. This port uses
 * the platform allocator for WAMR itself, with no EMS pool or app heap. */
mem_allocator_t mem_allocator_create(void *mem, uint32_t size)
{ (void)mem; (void)size; return NULL; }
mem_allocator_t mem_allocator_create_with_struct_and_pool(void *heap, uint32_t heap_size,
														 void *pool, uint32_t pool_size)
{ (void)heap; (void)heap_size; (void)pool; (void)pool_size; return NULL; }
uint32_t mem_allocator_get_heap_struct_size(void) { return 0; }
int mem_allocator_destroy(mem_allocator_t pool)
{ (void)pool; return -1; }
void *mem_allocator_malloc(mem_allocator_t pool, uint32_t size)
{ (void)pool; (void)size; return NULL; }
void *mem_allocator_realloc(mem_allocator_t pool, void *ptr, uint32_t size)
{ (void)pool; (void)ptr; (void)size; return NULL; }
void mem_allocator_free(mem_allocator_t pool, void *ptr)
{ (void)pool; (void)ptr; }
int mem_allocator_migrate(mem_allocator_t pool, char *memory, uint32_t size)
{ (void)pool; (void)memory; (void)size; return -1; }
bool mem_allocator_is_heap_corrupted(mem_allocator_t pool)
{ (void)pool; return true; }

int os_vprintf(const char *format, va_list args)
{
	char message[256];
	int n = lv_vsnprintf(message, sizeof(message), format, args);
	uart_puts(message);
	return n;
}

int os_printf(const char *format, ...)
{
	va_list args;
	va_start(args, format);
	int n = os_vprintf(format, args);
	va_end(args);
	return n;
}

uint64_t os_time_get_boot_us(void)
{
	uint64_t ticks;
	__asm__ volatile("rdtime %0" : "=r"(ticks));
	return ticks / 10;
}

uint64_t os_time_thread_cputime_us(void) { return os_time_get_boot_us(); }
korp_tid os_self_thread(void) { return (uintptr_t)GetCurrentTask(); }
uint8_t *os_thread_get_stack_boundary(void)
{
	void *stack;
	__asm__ volatile("cmove %0, csp" : "=C"(stack));
	return (uint8_t *)cheri_address_set(stack, cheri_base_get(stack)) + 4096;
}

/* All interpreter entry points run on Workbench's single LVGL task. */
int os_mutex_init(korp_mutex *mutex) { *mutex = 0; return 0; }
int os_mutex_destroy(korp_mutex *mutex) { (void)mutex; return 0; }
int os_mutex_lock(korp_mutex *mutex) { (void)mutex; return 0; }
int os_mutex_unlock(korp_mutex *mutex) { (void)mutex; return 0; }

/* Retain the owning allocation separately from the bounded guest capability. */
static struct {
	void *owner;
	void *memory;
} maps[16];

void *os_mmap(void *hint, size_t size, int prot, int flags, os_file_handle file)
{
	if (hint || flags || file != -1 || (prot & MMAP_PROT_EXEC) ||
		!size || size > 16 * 1024 * 1024) return NULL;
	size_t alignment = 1 + ~cheri_representable_alignment_mask(size);
	for (unsigned i = 0; i < sizeof(maps)/sizeof(maps[0]); ++i)
	{
		if (maps[i].owner) continue;
		void *owner = AllocVec(size + alignment - 1, MEMF_CLEAR);
		if (!owner) return NULL;
		size_t padding = -cheri_address_get(owner) & (alignment - 1);
		void *memory = cheri_bounds_set_exact((char *)owner + padding, size);
		if (!cheri_tag_get(memory))
		{
			FreeVec(owner);
			return NULL;
		}
		maps[i].owner = owner;
		maps[i].memory = memory;
		return memory;
	}
	return NULL;
}

void os_munmap(void *memory, size_t size)
{
	(void)size;
	for (unsigned i = 0; i < sizeof(maps)/sizeof(maps[0]); ++i)
	{
		if (!maps[i].owner || maps[i].memory != memory) continue;
		FreeVec(maps[i].owner);
		maps[i].owner = maps[i].memory = NULL;
		return;
	}
}

void *os_mremap(void *memory, size_t old_size, size_t new_size)
{
	return os_mremap_slow(memory, old_size, new_size);
}

int os_mprotect(void *memory, size_t size, int prot)
{
	size_t offset = cheri_offset_get(memory), length = cheri_length_get(memory);
	return !cheri_tag_get(memory) || (prot & MMAP_PROT_EXEC) || offset > length ||
		   size > length - offset ? -1 : 0;
}
