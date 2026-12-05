#ifndef EXEC_MEMORY_CASES_H
#define EXEC_MEMORY_CASES_H
#include <exec/memory_internal.h>
#include <string.h>
#if defined(__CHERI_PURE_CAPABILITY__)
#include <exec/execbase.h>
#include <proto/exec.h>
extern void uart_puts(const char *);
#define TEST_NOTE(text) uart_puts(text "\r\n")
#else
#include <stdio.h>
#define AllocMem ExecAllocMem
#define FreeMem ExecFreeMem
#define AllocVec ExecAllocVec
#define FreeVec ExecFreeVec
#define AvailMem ExecAvailMem
#define AllocAbs ExecAllocAbs
#define CreateMemList ExecCreateMemList
#define AddMemList ExecAddMemList
#define RemMemList ExecRemMemList
#define TEST_NOTE(text) puts(text)
#endif
#define CHECK(condition) do { if (!(condition)) { TEST_NOTE("memory check failed: " #condition); return 0; } } while (0)

static int MemoryApiCases(void)
{
#if defined(__CHERI_PURE_CAPABILITY__)
    Library_t *library = OpenLibrary("exec.library", EXEC_MEMORY_LIBRARY_VERSION);
    CHECK(library && library->version >= EXEC_MEMORY_LIBRARY_VERSION);
    CloseLibrary(library);
#endif
    size_t initial = AvailMem(MEMF_ANY), total = AvailMem(MEMF_TOTAL);
    CHECK(initial && total == initial);
    CHECK(!AllocMem(0, MEMF_ANY) && !AllocVec(SIZE_MAX, MEMF_CLEAR));
    CHECK(!AllocMem(16, MEMF_CHIP) && !AllocVec(16, MEMF_LARGEST));
    CHECK(!AvailMem(MEMF_CHIP) && !AvailMem(MEMF_TOTAL | MEMF_LARGEST));
    CHECK(FreeVec(NULL) && FreeMem(NULL, 0));
    static const size_t sizes[] = {1,15,16,17,31,32,33,47,48,49,63,64,65,
        80,96,112,127,128,129,160,192,224,256,257,320,384,448,512,
        640,768,896,1024,1280,1536,1792,2048,2049,4095,4096,4097,
        65537,131071,1048577};
    void *blocks[sizeof(sizes) / sizeof(sizes[0])];
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        unsigned char *p = AllocMem(sizes[i], MEMF_FAST | MEMF_CLEAR);
        CHECK(p && MemAddress(p) % 16 == 0);
#if defined(__CHERI_PURE_CAPABILITY__)
        CHECK(__builtin_cheri_tag_get(p));
        CHECK(__builtin_cheri_base_get(p) == MemAddress(p));
        CHECK(__builtin_cheri_length_get(p) == MemRepresentable(sizes[i]));
        CHECK(!(__builtin_cheri_perms_get(p) & (__CHERI_CAP_PERMISSION_PERMIT_EXECUTE__ |
            __CHERI_CAP_PERMISSION_PERMIT_SEAL__ | __CHERI_CAP_PERMISSION_ACCESS_SYSTEM_REGISTERS__)));
#endif
        for (size_t j = 0; j < sizes[i]; j++) CHECK(p[j] == 0);
        for (size_t j = 0; j < sizes[i]; j++) p[j] = (unsigned char)(i + 1);
        blocks[i] = p;
        for (size_t j = 0; j < i; j++) {
            uint64_t a = MemAddress(p), b = MemAddress(blocks[j]);
            CHECK(a >= b + MemRepresentable(sizes[j]) || b >= a + MemRepresentable(sizes[i]));
        }
    }
    CHECK(MemAddress(blocks[1]) == MemAddress(blocks[0]) + 16);
    CHECK(MemAddress(blocks[2]) == MemAddress(blocks[1]) + 16);
    CHECK(AvailMem(MEMF_ANY) < initial && AvailMem(MEMF_TOTAL) == total);
    for (size_t i = 0; i < sizeof(sizes) / sizeof(sizes[0]); i++) {
        unsigned char *p = blocks[i];
        CHECK(p[0] == (unsigned char)(i+1) && p[sizes[i]-1] == (unsigned char)(i+1));
        CHECK(!FreeMem(p, sizes[i]+1));
        CHECK(!FreeVec(p));
        CHECK(FreeMem(p, sizes[i]));
        CHECK(!FreeMem(p, sizes[i]));
    }
    CHECK(AvailMem(MEMF_ANY) == initial);
    void *packed[300];
    for (size_t i = 0; i < 300; i++) { packed[i] = AllocVec(16, MEMF_ANY); CHECK(packed[i]); }
    for (size_t i = 1; i < 256; i++) CHECK(MemAddress(packed[i]) == MemAddress(packed[i-1]) + 16);
    for (size_t i = 0; i < 300; i += 2) CHECK(FreeVec(packed[i]));
    for (size_t i = 1; i < 300; i += 2) CHECK(FreeVec(packed[i]));
    CHECK(AvailMem(MEMF_ANY) == initial);
    unsigned char *p = AllocVec(64, MEMF_PUBLIC);
    CHECK(p && !FreeMem(p, 64) && !FreeVec(p + 16));
#if defined(__CHERI_PURE_CAPABILITY__)
    CHECK(!FreeVec(__builtin_cheri_tag_clear(p)));
    CHECK(!FreeVec(__builtin_cheri_bounds_set_exact(p, 16)));
    CHECK(!FreeVec(__builtin_cheri_perms_and(p, __CHERI_CAP_PERMISSION_PERMIT_LOAD__)));
    CHECK(!FreeVec(__builtin_cheri_address_set(__builtin_cheri_global_data_get(), MemAddress(p))));
    void *sentinel = &ExecMemoryRoot;
    *(void **)p = sentinel;
    CHECK(__builtin_cheri_tag_get(*(void **)p));
#endif
    void *source[3]={p,&ExecMemoryRoot,p}, *copied[3];
    memcpy(copied,source,sizeof(source));
#if defined(__CHERI_PURE_CAPABILITY__)
    for(size_t i=0;i<3;i++) CHECK(__builtin_cheri_tag_get(copied[i]));
#endif
    memmove(copied+1,copied,2*sizeof(void *));
#if defined(__CHERI_PURE_CAPABILITY__)
    CHECK(__builtin_cheri_tag_get(copied[1]) && __builtin_cheri_tag_get(copied[2]));
#endif
    CHECK(copied[1]==p && copied[2]==&ExecMemoryRoot);
    CHECK(FreeVec(p));
    p = AllocVec(64, MEMF_ANY);
    CHECK(p);
    for (size_t i = 0; i < 64; i++) CHECK(p[i] == 0);
#if defined(__CHERI_PURE_CAPABILITY__)
    CHECK(!__builtin_cheri_tag_get(*(void **)p));
#endif
    CHECK(FreeVec(p));
    /* Absolute reservations consume whole pages and cannot alias live slabs. */
    void *location = MemDerive(ExecMemoryRoot, ExecMemoryBase + 64 * EXEC_MEMORY_PAGE_SIZE, 8192);
    CHECK(location);
    p = AllocAbs(5001, location);
    CHECK(p && MemAddress(p) == MemAddress(location));
    CHECK(!AllocAbs(32, location));
    CHECK(!AllocAbs(32, (unsigned char *)location + 1));
    CHECK(!FreeVec(p) && FreeMem(p, 5001));
    CHECK(AvailMem(MEMF_ANY) == initial);

    ExecMemList_t *primary = ExecMemoryPrimaryList();
    void *low_root = MemDerive(ExecMemoryRoot, ExecMemoryBase, 16 * EXEC_MEMORY_PAGE_SIZE);
    void *high_root = MemDerive(ExecMemoryRoot, ExecMemoryBase + 16 * EXEC_MEMORY_PAGE_SIZE, 16 * EXEC_MEMORY_PAGE_SIZE);
    ExecMemList_t *low = CreateMemList(low_root, 16 * EXEC_MEMORY_PAGE_SIZE, MEMF_PUBLIC | MEMF_FAST, -10, "low");
    ExecMemList_t *high = CreateMemList(high_root, 16 * EXEC_MEMORY_PAGE_SIZE, MEMF_PUBLIC | MEMF_FAST, 10, "high");
    CHECK(low && high && !AddMemList(low)); /* Primary still owns these pages. */
#if defined(__CHERI_PURE_CAPABILITY__)
    CHECK(__builtin_cheri_perms_get(low) == __CHERI_CAP_PERMISSION_GLOBAL__);
    CHECK(!CreateMemList(__builtin_cheri_tag_clear(low_root), 4096, MEMF_FAST, 0, NULL));
    CHECK(!CreateMemList(low_root, 65537, MEMF_FAST, 0, NULL));
#endif
    CHECK(RemMemList(primary) && !RemMemList(primary) && !AvailMem(MEMF_ANY));
    ExecMemList_t *tiny = CreateMemList(low_root, EXEC_MEMORY_PAGE_SIZE, MEMF_FAST, 0, "tiny");
    CHECK(tiny && AddMemList(tiny));
    p = AllocVec(1024, MEMF_FAST); /* Preferred 4-page slab cannot fit: use one page. */
    CHECK(p && !AvailMem(MEMF_ANY) && FreeVec(p) && RemMemList(tiny));
    CHECK(AddMemList(low) && AddMemList(high) && !AddMemList(low));
    CHECK(AvailMem(MEMF_TOTAL) == 32 * EXEC_MEMORY_PAGE_SIZE);
    p = AllocVec(16, MEMF_FAST);
    CHECK(p && MemAddress(p) >= MemAddress(high_root)); /* Higher priority wins. */
    CHECK(!RemMemList(high) && FreeVec(p));
    CHECK(RemMemList(high));
    CHECK(AvailMem(MEMF_LARGEST) == 16 * EXEC_MEMORY_PAGE_SIZE);
    p = AllocMem(AvailMem(MEMF_LARGEST), MEMF_ANY);
    CHECK(p && !AllocMem(16, MEMF_ANY) && !AvailMem(MEMF_ANY));
    CHECK(!RemMemList(low));
    CHECK(FreeMem(p, 16 * EXEC_MEMORY_PAGE_SIZE));
    p = AllocAbs(4096, MemDerive(low_root, MemAddress(low_root) + 8 * EXEC_MEMORY_PAGE_SIZE, 4096));
    CHECK(p && AvailMem(MEMF_LARGEST) < AvailMem(MEMF_ANY));
    CHECK(FreeMem(p, 4096));
    CHECK(RemMemList(low) && AddMemList(primary));
    CHECK(AvailMem(MEMF_ANY) == initial && AvailMem(MEMF_TOTAL) == total);
    TEST_NOTE("memory API, size classes, invalid frees, absolute reservations and regions passed");
    return 1;
}
static int MemoryStressCases(uint32_t salt, uint32_t rounds)
{
    for (uint32_t round = 0; round < rounds; round++) {
        void *blocks[12];
        size_t sizes[12];
        for (uint32_t i = 0; i < 12; i++) {
            sizes[i] = 1 + ((round * 31 + i * 83 + salt * 17) % 6000);
            unsigned char *p = AllocVec(sizes[i], MEMF_CLEAR);
            CHECK(p && p[0] == 0 && p[sizes[i]-1] == 0);
            p[0] = (unsigned char)salt;
            p[sizes[i]-1] = (unsigned char)salt;
            blocks[i] = p;
        }
        for (uint32_t i = 0; i < 12; i++) {
            unsigned char *p = blocks[i];
            CHECK(p[0] == (unsigned char)salt && p[sizes[i]-1] == (unsigned char)salt);
#if defined(__CHERI_PURE_CAPABILITY__)
            if (!FreeVec(p)) {
                MemoryPage m=ExecMemoryPages[(MemAddress(p)-ExecMemoryBase)/EXEC_MEMORY_PAGE_SIZE];
                uint64_t values[]={MemAddress(p),__builtin_cheri_base_get(p),__builtin_cheri_length_get(p),
                    __builtin_cheri_perms_get(p),sizes[i],round,i,m.state,m.kind,m.head,m.count,m.requested,m.bounded};
                for(size_t k=0;k<sizeof(values)/sizeof(values[0]);k++) {
                    char hex[20]="0x";
                    for(int digit=0;digit<16;digit++)hex[2+digit]="0123456789abcdef"[(values[k]>>(60-4*digit))&15];
                    hex[18]=' ';hex[19]=0;uart_puts(hex);
                }
                TEST_NOTE("memory stress free diagnostics: address base bounds perms requested round index state kind head count requested bounded");return 0;
            }
#else
            CHECK(FreeVec(p));
#endif
        }
    }
    return 1;
}
#endif
