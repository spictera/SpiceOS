#include <wtf/CompactVariant.h>
#include <wtf/MathExtras.h>
#include <wtf/OSAllocator.h>
#include <wtf/PageBlock.h>
#include <wtf/PlatformRegisters.h>
#include <wtf/UnalignedAccess.h>
#include <wtf/UniqueRef.h>
#include <wtf/SpiceOSAtomicRef.h>
#include <wtf/SpiceOSMetaAllocatorCapabilities.h>
#include <wtf/SpiceOSWeakRefState.h>
#include <wtf/SpiceOSStackBounds.h>
#include <wtf/SpiceOSStackSnapshot.h>
#include <wtf/SpiceOSRootCandidates.h>
#include <wtf/SpiceOSHeapBlockLookup.h>
#include <cstdio>
#include <cstdlib>
#include <cstdint>
#include <cstring>
#include <cerrno>
#include <spiceos/exec_entropy.h>
#if !CPU(CHERI_PURECAP) || !CPU(CAPABILITY128) || !CPU(ADDRESS64) || !CPU(REGISTER64)
#error Incorrect purecap CPU classification
#endif
#if !OS(SPICEOS) || OS(UNIX) || USE(PTHREADS) || ENABLE(JIT) || ENABLE(DFG_JIT) || ENABLE(FTL_JIT) || ENABLE(YARR_JIT) || ENABLE(WEBASSEMBLY) || !ENABLE(C_LOOP)
#error Unsafe SPICEOS purecap execution configuration
#endif
static_assert(sizeof(void*)==16&&alignof(void*)==16&&sizeof(size_t)==8);
static_assert(roundDownToMultipleOf(8, size_t { 15 }) == 8);
static_assert(roundDownToMultipleOf(8, size_t { 0 }) == 0);
static_assert(roundDownToMultipleOf<8>(SIZE_MAX) == SIZE_MAX - 7);
#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"newlib check failed: WTF %s\n",#c);return 0;}}while(0)
static void Marker(){}
static bool Same(const void *a,const void *b){return __builtin_cheri_equal_exact(a,b);}

static int TestCompactVariant(void* capability)
{
    using Raw = WTF::CompactVariant<unsigned, void*>;
    auto pointer = [](const Raw& variant) {
        return variant.switchOn([](unsigned) -> void* { return nullptr; }, [](void* value) { return value; });
    };
    Raw original(capability);
    Raw copy(original);
    Raw assigned(0U);
    assigned = copy;
    CHECK(copy == original && Same(pointer(assigned), capability));
    Raw moved(WTF::move(assigned));
    CHECK(assigned.valueless_by_move() && Same(pointer(moved), capability));
    assigned.emplace<0>(42U);
    moved.swap(assigned);
    CHECK(moved.holdsAlternative<0>() && Same(pointer(assigned), capability));

    struct Owned {
        unsigned& destructions;
        ~Owned() { ++destructions; }
    };
    unsigned destructions = 0;
    using Owner = WTF::CompactVariant<unsigned, WTF::UniqueRef<Owned>>;
    auto owner = WTF::makeUniqueRefWithoutFastMallocCheck<Owned>(destructions);
    auto* address = owner.ptr();
    Owner source(WTF::move(owner));
    Owner destination(0U);
    destination = WTF::move(source);
    CHECK(source.valueless_by_move() && destructions == 0);
    CHECK(Same(destination.switchOn([](unsigned) -> Owned* { return nullptr; },
        [](const WTF::UniqueRef<Owned>& value) { return value.ptr(); }), address));
    destination.emplace<unsigned>(1U);
    CHECK(destructions == 1);
    std::puts("newlib WTF CompactVariant preserves capability storage and ownership");
    return 1;
}

static int TestStackSnapshot(void* data, void* readOnly)
{
    using WTF::spiceosCopyStackSnapshot;
    using WTF::spiceosStackSnapshotRange;
    void* local = __builtin_cheri_perms_and(readOnly, ~__CHERI_CAP_PERMISSION_GLOBAL__);
    alignas(16) void* simulatedStack[4] = { nullptr, data, local, reinterpret_cast<void*>(Marker) };
    auto* lower = reinterpret_cast<unsigned char*>(__builtin_cheri_bounds_set_exact(simulatedStack, sizeof(simulatedStack)));
    auto* origin = lower + sizeof(simulatedStack);
    void* begin = nullptr;
    size_t bytes = 0;
    CHECK(spiceosStackSnapshotRange(lower, origin, lower + sizeof(void*) + 3, begin, bytes));
    CHECK(Same(begin, lower + sizeof(void*)) && bytes == 3 * sizeof(void*));
    auto* snapshot = static_cast<void**>(std::malloc(bytes));
    CHECK(snapshot && spiceosCopyStackSnapshot(snapshot, begin, bytes));
    CHECK(Same(snapshot[0], data) && Same(snapshot[1], local) && Same(snapshot[2], reinterpret_cast<void*>(Marker)));
    CHECK(!spiceosCopyStackSnapshot(snapshot, static_cast<unsigned char*>(begin) + 1, bytes));
    CHECK(!spiceosCopyStackSnapshot(snapshot, begin, bytes - 1));
    CHECK(!spiceosCopyStackSnapshot(snapshot, __builtin_cheri_bounds_set_exact(begin, sizeof(void*)), bytes));
    CHECK(!spiceosCopyStackSnapshot(__builtin_cheri_perms_and(snapshot, ~__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__), begin, bytes));
    CHECK(!spiceosStackSnapshotRange(lower, origin, nullptr, begin, bytes));
    CHECK(Same(begin, lower + sizeof(void*)) && bytes == 3 * sizeof(void*));
    CHECK(spiceosStackSnapshotRange(lower, origin, origin, begin, bytes));
    CHECK(Same(begin, origin) && !bytes && spiceosCopyStackSnapshot(nullptr, begin, bytes));
    CHECK(spiceosCopyStackSnapshot(lower, lower + sizeof(void*), 3 * sizeof(void*)));
    CHECK(Same(simulatedStack[0], data) && Same(simulatedStack[1], local));
    std::free(snapshot);
    static_assert(sizeof(PlatformRegisters) == 28 * sizeof(void*));
    static_assert(alignof(PlatformRegisters) == alignof(void*));
    PlatformRegisters registers { lower, { data, local } };
    PlatformRegisters copied { };
    CHECK(spiceosCopyStackSnapshot(&copied, &registers, sizeof(registers)));
    CHECK(Same(copied.stackPointer, lower) && Same(copied.general[0], data) && Same(copied.general[1], local));
    CHECK(!copied.general[26]);
    std::puts("newlib JSC stack snapshot preserves capability slots");
    return 1;
}

static int TestNativeRootCandidates(void* data, void* readOnly)
{
    void* local = __builtin_cheri_perms_and(readOnly, ~__CHERI_CAP_PERMISSION_GLOBAL__);
    void* noLoad = __builtin_cheri_perms_and(data, ~__CHERI_CAP_PERMISSION_PERMIT_LOAD__);
    void* scalar = __builtin_cheri_address_set(static_cast<void*>(nullptr), __builtin_cheri_address_get(data));
    void* slots[] = { scalar, data, nullptr, noLoad, local };
    void* found[5] { };
    size_t count = 0;
    auto visit = [&](void* candidate) { found[count++] = candidate; };
    CHECK(WTF::spiceosVisitRootCandidates(slots, slots + 5, visit));
    CHECK(count == 3 && Same(found[0], data) && Same(found[1], noLoad) && Same(found[2], local));

    auto* narrow = __builtin_cheri_bounds_set_exact(slots, sizeof(void*));
    CHECK(!WTF::spiceosVisitRootCandidates(narrow, slots + 5, visit));
    auto* noLoadCaps = __builtin_cheri_perms_and(slots, ~__CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__);
    CHECK(!WTF::spiceosVisitRootCandidates(noLoadCaps, slots + 5, visit));
    CHECK(!WTF::spiceosVisitRootCandidates(reinterpret_cast<unsigned char*>(slots) + 1, slots + 5, visit));
    CHECK(!WTF::spiceosVisitRootCandidates(slots + 5, slots, visit));
    CHECK(WTF::spiceosVisitRootCandidates(nullptr, nullptr, visit));
    CHECK(count == 3);
    std::puts("newlib JSC native root candidates preserve capability metadata");
    return 1;
}

struct TestHeapBlock {
    static constexpr size_t blockSize = 256;
    unsigned char payload[blockSize];
};

struct TestHeapRegistry {
    TestHeapBlock* blocks[2];

    template<class Key>
    auto find(size_t address) const
    {
        for (auto* it = blocks; it != end(); ++it) {
            size_t registered = __builtin_cheri_address_get(*it);
            if (Key::hash(address) == registered / TestHeapBlock::blockSize && Key::equal(*it, address))
                return it;
        }
        return end();
    }

    TestHeapBlock* const* end() const { return blocks + 2; }
};

static int TestHeapBlockLookup()
{
    alignas(TestHeapBlock::blockSize) TestHeapBlock blocks[3] { };
    auto* registered = __builtin_cheri_bounds_set_exact(&blocks[1], sizeof(TestHeapBlock));
    CHECK(__builtin_cheri_tag_get(registered));
    TestHeapRegistry registry { { &blocks[0], registered } };
    auto* cell = __builtin_cheri_bounds_set_exact(&registered->payload[48], 16);
    auto* restricted = __builtin_cheri_perms_and(cell, ~__CHERI_CAP_PERMISSION_PERMIT_LOAD__);
    size_t address = __builtin_cheri_address_get(restricted);
    auto* block = WTF::spiceosFindHeapBlock<TestHeapBlock>(registry, address);
    CHECK(Same(block, registered));
    auto* resolved = WTF::spiceosAddressInHeapBlock(block, address);
    CHECK(Same(resolved, __builtin_cheri_address_set(registered, address)));
    CHECK(!Same(resolved, restricted));
    CHECK(!WTF::spiceosAddressInHeapBlock(block, __builtin_cheri_address_get(&blocks[2])));
    CHECK(!WTF::spiceosAddressInHeapBlock(reinterpret_cast<TestHeapBlock*>(cell), address));
    CHECK(!WTF::spiceosFindHeapBlock<TestHeapBlock>(registry, __builtin_cheri_address_get(&blocks[2])));
    std::puts("newlib JSC heap lookup preserves registered block authority");
    return 1;
}

static int TestOSAllocator()
{
    using WTF::OSAllocator;
    constexpr auto usage = OSAllocator::UnknownUsage;
    const size_t page = WTF::pageSize();
    const size_t size = 2 * page;
    auto* bytes = static_cast<unsigned char*>(OSAllocator::tryReserveUncommittedAligned(size, 4 * page));
    CHECK(bytes && __builtin_cheri_tag_get(bytes));
    CHECK(__builtin_cheri_address_get(bytes) % (4 * page) == 0);
    CHECK(!OSAllocator::tryReserveUncommittedAligned(page, 3 * page));
    CHECK(!OSAllocator::tryReserveUncommittedAligned(page, page / 2));
    CHECK(!OSAllocator::tryReserveAndCommit(0));
    CHECK(!OSAllocator::tryReserveAndCommit(SIZE_MAX));
    CHECK(!OSAllocator::tryReserveAndCommit(page, usage, bytes));
    CHECK(!OSAllocator::tryReserveAndCommit(page, usage, nullptr, false));
    CHECK(!OSAllocator::tryReserveAndCommit(page, usage, nullptr, true, true));
    CHECK(!OSAllocator::tryReserveAndCommit(page, usage, nullptr, true, false, true));
    CHECK(!OSAllocator::tryReserveAndCommit(page, usage, nullptr, true, false, false, 1));
    CHECK(!OSAllocator::tryProtect(bytes, page, false, false));
    CHECK(OSAllocator::tryProtect(nullptr, 0, false, false));

    OSAllocator::commit(bytes, size, true, false);
    for (size_t i = 0; i < size; ++i)
        CHECK(bytes[i] == 0);
    std::memset(bytes, 0x55, size);
    OSAllocator::decommit(bytes + page, page);
    OSAllocator::commit(bytes + page, page, true, false);
    for (size_t i = 0; i < page; ++i) {
        CHECK(bytes[i] == 0x55);
        CHECK(bytes[page + i] == 0);
    }
    OSAllocator::decommitAndRelease(bytes, size);

    bytes = static_cast<unsigned char*>(OSAllocator::reserveAndCommit(page));
    CHECK(__builtin_cheri_address_get(bytes) % page == 0);
    for (size_t i = 0; i < page; ++i)
        CHECK(bytes[i] == 0);
    OSAllocator::decommitAndRelease(bytes, page);
    std::puts("newlib WTF page reservations and decommit passed");
    return 1;
}

static int CheckStackBounds(size_t expectedSize)
{
    void* origin;
    void* bound;
    CHECK(WTF::spiceosCurrentStackBounds(origin, bound));
    CHECK(__builtin_cheri_length_get(bound) == expectedSize);
    CHECK(__builtin_cheri_address_get(origin) - __builtin_cheri_address_get(bound) == expectedSize);
    CHECK(Same(bound, __builtin_cheri_address_set(origin, __builtin_cheri_address_get(bound))));
    auto local = __builtin_cheri_address_get(&bound);
    CHECK(__builtin_cheri_address_get(bound) < local && local < __builtin_cheri_address_get(origin));
    return 1;
}

static void* CheckWorkerStackBounds(void* argument)
{
    return CheckStackBounds(*static_cast<size_t*>(argument)) ? argument : nullptr;
}

static int TestStackBounds()
{
    CHECK(CheckStackBounds(256 * 1024));
    size_t workerStackSize = 96 * 1024;
    pthread_attr_t attributes;
    CHECK(!pthread_attr_init(&attributes));
    CHECK(!pthread_attr_setstacksize(&attributes, workerStackSize));
    pthread_t worker;
    CHECK(!pthread_create(&worker, &attributes, CheckWorkerStackBounds, &workerStackSize));
    CHECK(!pthread_attr_destroy(&attributes));
    void* result;
    CHECK(!pthread_join(worker, &result));
    CHECK(Same(result, &workerStackSize));
    return 1;
}

static int TestEntropy(void* readOnly)
{
    unsigned char first[256], second[256];
    CHECK(!getentropy(nullptr, 0));
    CHECK(!getentropy(first, sizeof(first)));
    CHECK(!getentropy(second, sizeof(second)));
    CHECK(std::memcmp(first, second, sizeof(first)));
    CHECK(getentropy(first, sizeof(first) + 1) == -1 && errno == EIO);
    auto bounded = __builtin_cheri_bounds_set_exact(first, 16);
    CHECK(getentropy(bounded, 17) == -1 && errno == EFAULT);
    CHECK(getentropy(readOnly, 1) == -1 && errno == EFAULT);
    return 1;
}

static int TestMetaAllocatorCapabilities(unsigned char* allocation, void* narrowed, void* restricted)
{
    auto address = __builtin_cheri_address_get(allocation);
    CHECK(WTF::sameMetaAllocatorAuthority(allocation, allocation + 32));
    CHECK(!WTF::sameMetaAllocatorAuthority(allocation, narrowed));
    CHECK(!WTF::sameMetaAllocatorAuthority(narrowed, restricted));
    CHECK(!WTF::sameMetaAllocatorAuthority(nullptr, narrowed));
    CHECK(Same(WTF::metaAllocatorCapabilityForRange(allocation + 32, address, 64), allocation));
    CHECK(Same(WTF::metaAllocatorCapabilityForRange(allocation, address + 32, 16), allocation + 32));
    CHECK(!WTF::metaAllocatorCapabilityForRange(narrowed, address, 64));
    CHECK(!WTF::metaAllocatorCapabilityForRange(narrowed, address + 32, 17));
    CHECK(Same(WTF::metaAllocatorCapabilityForRange(restricted, address + 32, 16), restricted));
    return 1;
}

static void* AddAtomic(void* argument)
{
    WTF::SpiceOSAtomicRef ref(*static_cast<uint64_t*>(argument));
    for (unsigned i = 0; i < 1000; ++i)
        ref.fetch_add(1, std::memory_order_relaxed);
    return argument;
}

static int TestAtomicReferences(void* bounded, void* restricted)
{
    uint64_t counter = 0;
    pthread_t thread;
    CHECK(!pthread_create(&thread, nullptr, AddAtomic, &counter));
    CHECK(Same(AddAtomic(&counter), &counter));
    CHECK(!pthread_join(thread, nullptr));
    WTF::SpiceOSAtomicRef number(counter);
    CHECK(number.load(std::memory_order_acquire)==2000);
    number.store(7, std::memory_order_release);
    CHECK(number.fetch_and(6, std::memory_order_acq_rel)==7);
    CHECK(number.fetch_or(1, std::memory_order_relaxed)==6);
    CHECK(number.fetch_xor(3, std::memory_order_relaxed)==7);
    CHECK(number.fetch_sub(2, std::memory_order_relaxed)==4);
    uint64_t expected = 2;
    CHECK(number.compare_exchange_strong(expected, 9, std::memory_order_acq_rel));
    CHECK(number.exchange(0, std::memory_order_seq_cst)==9);

    void* slot = nullptr;
    WTF::SpiceOSAtomicRef pointer(slot);
    pointer.store(bounded, std::memory_order_release);
    CHECK(Same(pointer.load(std::memory_order_acquire), bounded));
    void* expectedPointer = restricted;
    CHECK(!pointer.compare_exchange_strong(expectedPointer, nullptr, std::memory_order_acquire));
    CHECK(Same(expectedPointer, bounded));
    CHECK(Same(pointer.load(std::memory_order_relaxed), bounded));
    CHECK(pointer.compare_exchange_strong(expectedPointer, restricted, std::memory_order_acq_rel));
    CHECK(Same(pointer.exchange(nullptr, std::memory_order_seq_cst), restricted));
    CHECK(!pointer.load(std::memory_order_relaxed));
    return 1;
}

struct WeakStateProbe {
    WTF::SpiceOSWeakRefState<uint32_t> state;
    std::atomic<unsigned> ready { 0 };
    std::atomic<bool> publish { false };
};

struct WeakPublishProbe {
    WeakStateProbe* shared;
    uint32_t* candidate;
    uint32_t* published = nullptr;
};

static void* AddAndPublishWeakRef(void* argument)
{
    auto& probe = *static_cast<WeakPublishProbe*>(argument);
    auto& shared = *probe.shared;
    if (shared.state.ref())
        return nullptr;
    shared.ready.fetch_add(1, std::memory_order_release);
    while (!shared.publish.load(std::memory_order_acquire))
        sched_yield();
    probe.published = shared.state.publish(probe.candidate, [&](uint32_t count) {
        *probe.candidate = count;
    });
    return shared.state.deref().controlBlock;
}

static int TestWeakRefState()
{
    WTF::SpiceOSWeakRefState<uint32_t> strongOnly;
    CHECK(!strongOnly.ref() && strongOnly.snapshot().strongCount == 2);
    CHECK(!strongOnly.deref().destroysObject && strongOnly.snapshot().strongCount == 1);
    CHECK(strongOnly.deref().destroysObject);
    CHECK(!strongOnly.ref() && !strongOnly.deref().destroysObject);
    CHECK(strongOnly.snapshot().strongCount == 1);

    WeakStateProbe shared;
    uint32_t values[2] { };
    WeakPublishProbe probes[2] {
        { &shared, static_cast<uint32_t*>(__builtin_cheri_bounds_set_exact(&values[0], sizeof(uint32_t))) },
        { &shared, static_cast<uint32_t*>(__builtin_cheri_bounds_set_exact(&values[1], sizeof(uint32_t))) },
    };
    pthread_t threads[2];
    for (unsigned i = 0; i < 2; ++i)
        CHECK(!pthread_create(&threads[i], nullptr, AddAndPublishWeakRef, &probes[i]));
    while (shared.ready.load(std::memory_order_acquire) != 2)
        sched_yield();
    shared.publish.store(true, std::memory_order_release);
    for (unsigned i = 0; i < 2; ++i) {
        void* result = nullptr;
        CHECK(!pthread_join(threads[i], &result) && Same(result, probes[i].published));
    }
    auto* published = shared.state.snapshot().controlBlock;
    CHECK(published && Same(probes[0].published, published) && Same(probes[1].published, published));
    CHECK(Same(published, probes[0].candidate) || Same(published, probes[1].candidate));
    CHECK(*published == 3 && (values[0] == 0 || values[1] == 0));
    CHECK(Same(shared.state.ref(), published));
    return 1;
}
/* Keep a runtime size so the upstream template dispatch is exercised too. */
__attribute__((noinline)) static void Copy(unsigned char *d,const unsigned char *s,size_t n)
{WTF::copySmallMemory(d,s,n);}
extern "C" int NewlibJscFrameSelfTest();
extern "C" int NewlibJscRegisterSelfTest();
extern "C" int NewlibJscPrimitiveSelfTest();
extern "C" int NewlibJscValueSelfTest();
extern "C" int NewlibWtfSelfTest()
{
    auto raw=static_cast<unsigned char *>(std::malloc(256));CHECK(raw);
    void *bounded=__builtin_cheri_bounds_set_exact(raw+32,16);CHECK(__builtin_cheri_tag_get(bounded));
    struct Payload {void *data;void (*code)();std::uintptr_t integer;std::uint64_t number;};
    static_assert(sizeof(Payload)==64);
    void *readonly=__builtin_cheri_perms_and(bounded,~(__CHERI_CAP_PERMISSION_PERMIT_STORE__|__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__));
    CHECK(TestOSAllocator());
    CHECK(TestStackBounds());
    CHECK(TestStackSnapshot(bounded, readonly));
    CHECK(TestCompactVariant(readonly));
    CHECK(TestNativeRootCandidates(bounded, readonly));
    CHECK(TestHeapBlockLookup());
    CHECK(TestEntropy(readonly));
    CHECK(TestMetaAllocatorCapabilities(raw, bounded, readonly));
    CHECK(TestAtomicReferences(bounded, readonly));
    CHECK(TestWeakRefState());
    Payload a{bounded,Marker,reinterpret_cast<std::uintptr_t>(readonly),0x12345678},b{};
    Copy(reinterpret_cast<unsigned char *>(&b),reinterpret_cast<unsigned char *>(&a),sizeof(a));
    CHECK(Same(b.data,a.data));
    CHECK(Same(reinterpret_cast<void *>(b.code),reinterpret_cast<void *>(a.code)));
    CHECK(Same(reinterpret_cast<void *>(b.integer),reinterpret_cast<void *>(a.integer))&&b.number==a.number);
    alignas(16) void *slots[5]={bounded,raw,raw+16,nullptr,nullptr};
    Copy(reinterpret_cast<unsigned char *>(slots+1),reinterpret_cast<unsigned char *>(slots),3*sizeof(void *));
    CHECK(Same(slots[1],bounded)&&Same(slots[2],raw)&&Same(slots[3],raw+16));
    Copy(reinterpret_cast<unsigned char *>(slots),reinterpret_cast<unsigned char *>(slots+1),3*sizeof(void *));
    CHECK(Same(slots[0],bounded)&&Same(slots[1],raw)&&Same(slots[2],raw+16));
    /* All supported lengths, alignments and overlap directions retain bytes. */
    unsigned char bytes[192],expected[192];
    for(size_t n=2;n<=WTF::maxSmallCopySize;n++)
    for(unsigned offset=0;offset<16;offset++)
    for(unsigned direction=0;direction<3;direction++){
        for(unsigned i=0;i<sizeof(bytes);i++)bytes[i]=expected[i]=static_cast<unsigned char>(i*37+offset);
        size_t src=32+offset,dst=direction==0?src:direction==1?src+3:src-3;
        for(size_t i=0;i<n;i++)expected[dst+i]=static_cast<unsigned char>((src+i)*37+offset);
        Copy(bytes+dst,bytes+src,n);CHECK(!std::memcmp(bytes,expected,sizeof(bytes)));
    }
    CHECK(NewlibJscValueSelfTest());
    CHECK(NewlibJscPrimitiveSelfTest());
    CHECK(NewlibJscRegisterSelfTest());
    CHECK(NewlibJscFrameSelfTest());
    std::free(raw);
    std::puts("newlib WTF purecap classification and capability-preserving small copies passed");
    return 1;
}
