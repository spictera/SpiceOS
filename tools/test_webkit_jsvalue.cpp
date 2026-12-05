#include <JavaScriptCore/StrongBlock.h>
#include <JavaScriptCore/CodeOrigin.h>
#include <PurecapValueProfileBucket.h>
#include <RopeStringFibers.h>
#include <pthread.h>
#include <wtf/CompactPointerTuple.h>
#include <array>
#include <vector>
#include <cstdio>
#include <cstdlib>
#include <limits>
using JSC::JSValue;
using JSC::EncodedJSValue;
// The primitive probe has no VM. Reaching heap coercion is a test failure.
double JSC::JSValue::toNumberSlowCase(JSGlobalObject*) const
{
    std::abort();
}

#define CHECK(c) do{if(!(c)){std::fprintf(stderr,"newlib check failed: JSValue %s\n",#c);return 0;}}while(0)
__attribute__((noinline)) static EncodedJSValue RoundTrip(EncodedJSValue v)
{asm volatile("":::"memory");return JSValue::encode(JSValue::decode(v));}
static int TestConstantKeys(JSC::JSCell* writable, JSC::JSCell* readonly)
{
    using Key = JSC::EncodedJSValueWithRepresentation;
    using Traits = JSC::EncodedJSValueWithRepresentationHashTraits;
    using Hash = JSC::EncodedJSValueWithRepresentationHash;
    using Representation = JSC::SourceCodeRepresentation;
    Key left { JSValue::encode(JSValue(writable)), Representation::Other };
    Key right { JSValue::encode(JSValue(readonly)), Representation::Other };
    CHECK(Hash::equal(left, right) && Hash::hash(left) == Hash::hash(right));
    CHECK(__builtin_cheri_equal_exact(right.first.cellForTracing(), readonly));
    Key integer { EncodedJSValue::int32(7), Representation::Integer };
    Key doubleSource { integer.first, Representation::Double };
    CHECK(!Hash::equal(integer, doubleSource));
    Key positiveZero { EncodedJSValue::number(0.0), Representation::Double };
    Key negativeZero { EncodedJSValue::number(-0.0), Representation::Double };
    CHECK(!Hash::equal(positiveZero, negativeZero));
    auto sentinel = Traits::emptyValue();
    CHECK(WTF::isHashTraitsEmptyValue<Traits>(sentinel) && !Traits::isDeletedValue(sentinel));
    Traits::constructDeletedValue(sentinel);
    CHECK(Traits::isDeletedValue(sentinel) && !WTF::isHashTraitsEmptyValue<Traits>(sentinel));
    CHECK(__builtin_isnan(JSC::jsNaN().asDouble()));
    auto normalizedZero = JSC::normalizeMapKey(JSValue::decode(negativeZero.first));
    CHECK(normalizedZero.isInt32() && normalizedZero.asInt32() == 0);
    auto normalizedNaN = JSC::normalizeMapKey(JSC::jsDoubleNumber(std::bit_cast<double>(UINT64_C(0xfff8000000000001))));
    CHECK(JSValue::encode(normalizedNaN).sameRepresentation(JSValue::encode(JSC::jsNaN())));
    CHECK(JSC::normalizeMapKey(JSC::jsDoubleNumber(7.0)).asInt32() == 7);
    CHECK(JSC::normalizeMapKey(JSC::jsDoubleNumber(4294967296.0)).isDouble());
    CHECK(__builtin_cheri_equal_exact(JSC::normalizeMapKey(JSValue(readonly)).asCell(), readonly));

    JSValue slots[] { JSValue(readonly), JSValue(), JSValue(writable) };
    JSC::JSOrderedHashTableTraits::set(&slots[1], UINT32_MAX);
    CHECK(slots[1].isInt32() && static_cast<uint32_t>(slots[1].asInt32()) == UINT32_MAX);
    JSC::JSOrderedHashTableTraits::increment(&slots[1]);
    CHECK(slots[1].asInt32() == 0);
    JSC::JSOrderedHashTableTraits::decrement(&slots[1]);
    CHECK(static_cast<uint32_t>(slots[1].asInt32()) == UINT32_MAX);
    CHECK(__builtin_cheri_equal_exact(slots[0].asCell(), readonly));
    CHECK(__builtin_cheri_equal_exact(slots[2].asCell(), writable));
    return 1;
}

static int TestHandleSlots(JSC::JSCell* writable, JSC::JSCell* readonly)
{
    using TypedHandle = JSC::HandleTypes<JSC::JSCell>;
    using ValueHandle = JSC::HandleTypes<JSC::Unknown>;
    CHECK(!TypedHandle::getFromSlot(nullptr));
    CHECK(ValueHandle::getFromSlot(nullptr).isEmpty());

    JSValue value = TypedHandle::toJSValue(nullptr);
    JSC::HandleSlot slot = &value;
    CHECK(!TypedHandle::getFromSlot(slot));
    CHECK(ValueHandle::getFromSlot(slot).isEmpty());

    value = TypedHandle::toJSValue(writable);
    CHECK(__builtin_cheri_equal_exact(TypedHandle::getFromSlot(slot), writable));
    value = TypedHandle::toJSValue(readonly);
    CHECK(__builtin_cheri_equal_exact(TypedHandle::getFromSlot(slot), readonly));
    CHECK(__builtin_cheri_equal_exact(ValueHandle::getFromSlot(slot).asCell(), readonly));

    for (auto primitive : { JSC::jsUndefined(), JSC::jsNull(), JSC::jsBoolean(false), JSValue(-0.0) }) {
        value = ValueHandle::toJSValue(primitive);
        CHECK(JSValue::encode(ValueHandle::getFromSlot(slot)).sameRepresentation(JSValue::encode(primitive)));
    }
    std::puts("newlib JSC typed and value handle slots preserve capability and primitive representations");
    return 1;
}

struct CompactTupleTarget {
    WTF_ALLOW_COMPACT_POINTERS;
    int value { 0 };
};

static int TestCompactPointerTuple()
{
    using Tuple = CompactPointerTuple<CompactTupleTarget*, uint16_t>;
    static_assert(alignof(Tuple) >= alignof(CompactTupleTarget*));
    static_assert(sizeof(Tuple) >= sizeof(CompactTupleTarget*) + sizeof(uint16_t));
    constexpr Tuple empty(nullptr, 7);
    static_assert(!empty.pointer() && empty.type() == 7);

    alignas(16) CompactTupleTarget target;
    auto* original = __builtin_cheri_bounds_set_exact(&target, sizeof(target));
    auto* restricted = __builtin_cheri_perms_and(original, ~__CHERI_CAP_PERMISSION_PERMIT_STORE__);
    CHECK(__builtin_cheri_tag_get(restricted));
    Tuple tuple(original, UINT16_MAX);
    tuple.setPointer(restricted);
    CHECK(tuple.type() == UINT16_MAX);
    tuple.setType(5);
    CHECK(__builtin_cheri_equal_exact(tuple.pointer(), restricted));
    Tuple other(nullptr, 9);
    other.swap(tuple);
    CHECK(!tuple.pointer() && tuple.type() == 9 && other.type() == 5);
    CHECK(__builtin_cheri_equal_exact(other.pointer(), restricted));

    CompactPointerTuple<const CompactTupleTarget*, uint16_t> converted(std::move(other));
    CHECK(!other.pointer() && other.type() == 0 && converted.type() == 5);
    CHECK(__builtin_cheri_equal_exact(converted.pointer(), restricted));
    std::puts("newlib WTF compact pointer tuples preserve capabilities without packing");
    return 1;
}

static int TestValueProfileBucket(JSC::JSCell* writable, JSC::JSCell* readonly)
{
    struct Shared {
        JSC::PurecapValueProfileBucket bucket;
        std::array<EncodedJSValue, 2> samples;
        std::atomic<bool> start { false };
    };
    Shared shared { {}, { JSValue::encode(JSValue(writable)), JSValue::encode(JSValue(readonly)) } };
    CHECK(shared.bucket.load().kind() == EncodedJSValue::Kind::Empty);
    shared.bucket = shared.samples[0];
    CHECK(shared.bucket.take().sameRepresentation(shared.samples[0]));
    CHECK(shared.bucket.load().kind() == EncodedJSValue::Kind::Empty);
    shared.bucket = shared.samples[1];

    constexpr unsigned iterations = 20000;
    auto writer = [](void* opaque) -> void* {
        auto& state = *static_cast<Shared*>(opaque);
        while (!state.start.load(std::memory_order_acquire)) { }
        for (unsigned i = 0; i < iterations; ++i)
            state.bucket = state.samples[i % 2];
        return nullptr;
    };
    pthread_t thread;
    CHECK(!pthread_create(&thread, nullptr, writer, &shared));
    shared.start.store(true, std::memory_order_release);
    bool intact = true;
    for (unsigned i = 0; i < iterations; ++i) {
        auto sample = i % 2 ? shared.bucket.take() : shared.bucket.load();
        intact &= sample.kind() == EncodedJSValue::Kind::Empty
            || sample.sameRepresentation(shared.samples[0]) || sample.sameRepresentation(shared.samples[1]);
    }
    CHECK(!pthread_join(thread, nullptr));
    CHECK(intact);
    std::puts("newlib JSC value profile buckets publish complete capability records");
    return 1;
}

__attribute__((noinline)) static void FillRopeFibers(
    JSC::RopeStringFibers& fibers, JSC::JSString* first, JSC::JSString* second)
{
    fibers.initializeFiber1(first);
    fibers.initializeFiber2(second);
    fibers.initializeLength(65537);
    fibers.initializeSubstringOffset(0xfedcba98);
}

static int TestRopeFibers()
{
    using Fibers = JSC::RopeStringFibers;
    static_assert(Fibers::offsetOfFiber1() % alignof(void*) == 0);
    static_assert(Fibers::offsetOfFiber2() % alignof(void*) == 0);
    static_assert(Fibers::offsetOfFiber2() - Fibers::offsetOfFiber1() == sizeof(void*));

    alignas(16) unsigned char bytes[64] {};
    auto* first = reinterpret_cast<JSC::JSString*>(__builtin_cheri_bounds_set_exact(bytes, 16));
    auto* second = reinterpret_cast<JSC::JSString*>(__builtin_cheri_perms_and(
        __builtin_cheri_bounds_set_exact(bytes + 32, 32), ~__CHERI_CAP_PERMISSION_PERMIT_STORE__));
    CHECK(__builtin_cheri_tag_get(first) && __builtin_cheri_tag_get(second));

    Fibers fibers;
    CHECK(!fibers.fiber1() && !fibers.fiber2() && !fibers.length() && !fibers.substringOffset());
    FillRopeFibers(fibers, first, second);
    auto packed = JSC::ropeFiberWithFlags(std::bit_cast<uintptr_t>(second), 5);
    CHECK(JSC::ropeFiberFlags(packed) == 5);
    CHECK(__builtin_cheri_equal_exact(JSC::ropeFiberWithoutFlags(packed), second));
    packed = JSC::ropeFiberWithFlags(packed, 3);
    CHECK(JSC::ropeFiberFlags(packed) == 3);
    CHECK(__builtin_cheri_equal_exact(JSC::ropeFiberWithoutFlags(packed), second));
    CHECK(!JSC::ropeFiberWithoutFlags(JSC::ropeFiberWithFlags(0, 3)));
    CHECK(fibers.length() == 65537 && fibers.substringOffset() == 0xfedcba98);
    CHECK(__builtin_cheri_equal_exact(fibers.fiber1(), first));
    CHECK(__builtin_cheri_equal_exact(fibers.fiber2(), second));
    std::puts("newlib JSC rope string secondary fibers preserve capabilities");
    return 1;
}

static int TestRopeSnapshotPublication()
{
    struct Shared {
        JSC::RopeStringSnapshot snapshot;
        std::atomic<bool> sawRope { false };
        uintptr_t flat { 0 };
        unsigned flatLength { 0 };
    };
    alignas(16) unsigned char bytes[64] {};
    auto* ropeFiber = reinterpret_cast<JSC::JSString*>(__builtin_cheri_bounds_set_exact(bytes, 16));
    auto* flatImpl = __builtin_cheri_perms_and(__builtin_cheri_bounds_set_exact(bytes + 32, 32),
        ~__CHERI_CAP_PERMISSION_PERMIT_STORE__);
    CHECK(__builtin_cheri_tag_get(ropeFiber) && __builtin_cheri_tag_get(flatImpl));

    Shared shared;
    shared.flat = std::bit_cast<uintptr_t>(flatImpl);
    shared.snapshot.publish(JSC::ropeFiberWithFlags(std::bit_cast<uintptr_t>(ropeFiber), 5));
    auto writer = [](void* opaque) -> void* {
        auto& state = *static_cast<Shared*>(opaque);
        while (!state.sawRope.load(std::memory_order_acquire)) { }
        state.flatLength = 65537;
        state.snapshot.publish(state.flat);
        return nullptr;
    };

    pthread_t thread;
    CHECK(!pthread_create(&thread, nullptr, writer, &shared));
    auto before = shared.snapshot.load();
    shared.sawRope.store(true, std::memory_order_release);
    uintptr_t after;
    do {
        after = shared.snapshot.load();
    } while (JSC::ropeFiberFlags(after) & 1);
    bool flatLengthPublished = shared.flatLength == 65537;

    CHECK(!pthread_join(thread, nullptr));
    CHECK(JSC::ropeFiberFlags(before) == 5);
    CHECK(__builtin_cheri_equal_exact(JSC::ropeFiberWithoutFlags(before), ropeFiber));
    CHECK(__builtin_cheri_equal_exact(std::bit_cast<void*>(after), flatImpl));
    CHECK(flatLengthPublished);
    std::puts("newlib JSC rope snapshots publish flat string capabilities");
    return 1;
}

static int TestCodeOrigin()
{
    alignas(16) unsigned char bytes[32] {};
    auto* frame = reinterpret_cast<JSC::InlineCallFrame*>(__builtin_cheri_perms_and(
        __builtin_cheri_bounds_set_exact(bytes, sizeof(bytes)), ~__CHERI_CAP_PERMISSION_PERMIT_STORE__));
    CHECK(__builtin_cheri_tag_get(frame));
    JSC::CodeOrigin empty;
    CHECK(!empty && !empty.inlineCallFrame() && !empty.isHashTableDeletedValue());
    JSC::CodeOrigin deleted(WTF::HashTableDeletedValue);
    CHECK(!deleted && deleted.isHashTableDeletedValue());

    const JSC::BytecodeIndex index(131072, 3);
    const JSC::CodeOrigin origin(index, frame);
    auto copy = origin;
    CHECK(copy.isSet() && copy.bytecodeIndex() == index && copy == origin);
    CHECK(!copy.isHashTableDeletedValue());
    CHECK(__builtin_cheri_equal_exact(copy.inlineCallFrame(), frame));
    std::puts("newlib JSC code origins preserve inline frame capabilities");
    return 1;
}

static int TestStrongBlockLinks()
{
    using JSC::StrongBlock;
    alignas(16) std::array<JSValue, 3> slots;
    auto* restricted = __builtin_cheri_perms_and(
        __builtin_cheri_bounds_set_exact(&slots[2], sizeof(JSValue)),
        ~(__CHERI_CAP_PERMISSION_PERMIT_STORE__ | __CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__));
    CHECK(__builtin_cheri_tag_get(restricted));
    slots[0] = StrongBlock::encodeFreeListEntry(restricted);
    slots[1] = StrongBlock::encodeFreeListEntry(nullptr);
    auto encoded = RoundTrip(JSValue::encode(slots[0]));
    CHECK(!encoded.cellForTracing() && !slots[0].isCell() && !slots[0].isNumber());
    CHECK(__builtin_cheri_equal_exact(StrongBlock::decodeFreeListEntry(JSValue::decode(encoded)), restricted));
    CHECK(!StrongBlock::decodeFreeListEntry(slots[1]));
    JSC::HandleSlot unused = nullptr;
    CHECK(!JSValue::encode(JSValue(0)).tryGetStrongFreeListLink(unused));

    auto* memory = static_cast<unsigned char*>(std::aligned_alloc(StrongBlock::blockSize, StrongBlock::blockSize));
    CHECK(memory);
    auto* slot = reinterpret_cast<JSC::HandleSlot>(memory + StrongBlock::headerSize);
    CHECK(__builtin_cheri_equal_exact(StrongBlock::blockFor(slot), reinterpret_cast<StrongBlock*>(memory)));
    std::free(memory);

    std::puts("newlib JSC StrongBlock free-list links preserve capabilities");
    return 1;
}

extern "C" int NewlibJscPrimitiveSelfTest()
{
    static_assert(!std::is_constructible_v<JSValue,uintptr_t>);
    CHECK(JSValue(static_cast<JSC::JSCell*>(nullptr)).isEmpty());
    CHECK(JSValue().isEmpty()&&!static_cast<bool>(JSValue()));
    CHECK(JSC::jsTDZValue().isEmpty() && JSC::jsTDZValue() != JSC::jsUndefined());
    CHECK(JSC::jsNull().isNull()&&JSC::jsUndefined().isUndefined());
    CHECK(JSValue::decode(RoundTrip(JSC::encodedJSUndefined())).isUndefined());
    CHECK(JSValue::decode(RoundTrip(JSC::encodedJSValue())).isEmpty());
    auto scribbled = RoundTrip(EncodedJSValue::scribbled());
    CHECK(scribbled.kind() == EncodedJSValue::Kind::Scribbled);
    CHECK(!scribbled.cellForTracing() && !JSValue::decode(scribbled).isCell());
    CHECK(!scribbled.sameRepresentation(EncodedJSValue::empty()));
    CHECK(JSC::jsNull().isUndefinedOrNull()&&!JSValue(0).isUndefinedOrNull());
    CHECK(JSC::jsBoolean(true).isTrue()&&JSC::jsBoolean(false).isFalse());
    CHECK(static_cast<bool>(JSC::jsBoolean(false))); // Presence is not JS truthiness.
    CHECK(JSC::jsBoolean(true).asInt32ForArithmetic()==1);
    CHECK(JSValue(-17).asInt32ForArithmetic()==-17);
    CHECK(JSValue(0u).isUInt32()&&!JSValue(-1).isUInt32());
    CHECK(JSValue(INT32_MIN).asInt32()==INT32_MIN&&JSValue(INT32_MAX).asInt32()==INT32_MAX);
    CHECK(JSValue(UINT32_MAX).isDouble()&&JSValue(UINT32_MAX).asNumber()==4294967295.0);
    CHECK(JSValue(INT64_MIN).isDouble()&&JSValue(INT64_MAX).isDouble());
    CHECK(JSValue(UINT64_MAX).isDouble());
    CHECK(JSValue(0.0).isInt32()&&JSValue(-0.0).isDouble());
    CHECK(std::bit_cast<uint64_t>(JSValue(-0.0).asDouble())==UINT64_C(0x8000000000000000));
    CHECK(JSValue(1.0).isInt32()&&JSValue(1.5).isDouble());
    CHECK(JSValue(17).toNumber(nullptr) == 17.0);
    CHECK(JSValue(-1.5).toNumber(nullptr) == -1.5);
    CHECK(JSValue(-1.5).toIntegerOrInfinity(nullptr) == -1.0);
    CHECK(JSValue(1.5).toIntegerOrInfinity(nullptr) == 1.0);
    CHECK(!std::signbit(JSValue(-0.5).toIntegerOrInfinity(nullptr)));
    CHECK(JSValue(__builtin_nan("")).toIntegerOrInfinity(nullptr) == 0.0);
    CHECK(JSValue(__builtin_inf()).toIntegerOrInfinity(nullptr) == __builtin_inf());
    CHECK(JSValue(-__builtin_inf()).toIntegerOrInfinity(nullptr) == -__builtin_inf());
    CHECK(JSValue(0x1p52 - 0.5).toIntegerOrInfinity(nullptr) == 0x1p52 - 1.0);
    CHECK(JSValue(0x1p63).toIntegerOrInfinity(nullptr) == 0x1p63);
    CHECK(JSC::jsDoubleNumber(1.0).isDouble()&&JSC::jsDoubleNumber(1.0).tryGetAsInt32()==1);
    CHECK(!JSValue(1.5).tryGetAsInt32()&&!JSC::jsNull().tryGetAsInt32());
    const uint64_t doubles[]={UINT64_C(0x7ff0000000000000),UINT64_C(0xfff0000000000000),
        UINT64_C(0x7ff8000000000042),UINT64_C(0xfffe000000000001),UINT64_C(0x41e0000000000000)};
    for(auto bits:doubles){JSValue v(std::bit_cast<double>(bits));CHECK(v.isDouble());
        CHECK(std::bit_cast<uint64_t>(v.asDouble())==bits&&!v.tryGetAsInt32());}
    constexpr int64_t int52Limit = INT64_C(1) << 51;
    CHECK(JSC::tryConvertToInt52(-int52Limit) == -int52Limit);
    CHECK(JSC::tryConvertToInt52(int52Limit - 1) == int52Limit - 1);
    CHECK(!JSC::isInt52(-int52Limit - 1) && !JSC::isInt52(int52Limit));
    CHECK(!JSC::isInt52(-0.0) && JSC::isInt52(0.0) && !JSC::isInt52(1.5));
    CHECK(!JSC::isInt52(__builtin_nan("")) && !JSC::isInt52(__builtin_inf()));
    CHECK(JSValue(7).isAnyInt() && JSValue(7).asAnyInt() == 7);
    CHECK(JSValue(int52Limit - 1).isAnyInt() && JSValue(int52Limit - 1).asAnyInt() == int52Limit - 1);
    CHECK(!JSValue(-0.0).isAnyInt() && !JSC::jsBoolean(true).isAnyInt());
    CHECK(JSC::jsDoubleNumber(INT32_MIN).isInt32AsAnyInt());
    CHECK(JSC::jsDoubleNumber(INT32_MIN).asInt32AsAnyInt() == INT32_MIN);
    CHECK(!JSValue(INT64_C(2147483648)).isInt32AsAnyInt());
    CHECK(JSValue(UINT32_MAX).isUInt32AsAnyInt() && JSValue(UINT32_MAX).asUInt32AsAnyInt() == UINT32_MAX);
    CHECK(!JSValue(UINT64_C(4294967296)).isUInt32AsAnyInt());
    CHECK(!JSC::jsDoubleNumber(-0.0).isUInt32AsAnyInt() && !JSValue(-1).isUInt32AsAnyInt());
    uint32_t index = 42;
    CHECK(JSC::jsDoubleNumber(-0.0).getUInt32(index) && index == 0);
    CHECK(JSValue(UINT32_MAX).getUInt32(index) && index == UINT32_MAX);
    CHECK(!JSValue(UINT64_C(4294967296)).getUInt32(index));
    CHECK(!JSValue(-1).getUInt32(index) && index == UINT32_MAX);
    CHECK(!JSValue(1.5).getUInt32(index) && index == 1);
    CHECK(!JSValue(__builtin_nan("")).getUInt32(index));
    CHECK(!JSValue(__builtin_inf()).getUInt32(index));
    index = 42;
    CHECK(!JSC::jsBoolean(true).getUInt32(index) && index == 42);

    std::array<JSValue,8> values={JSValue(),JSC::jsNull(),JSC::jsUndefined(),JSC::jsBoolean(false),
        JSValue(INT32_MIN),JSValue(INT32_MAX),JSValue(1.5),JSValue(-0.0)};
    for(auto v:values){auto encoded=JSValue::encode(v);CHECK(RoundTrip(encoded).sameRepresentation(encoded));}
    auto raw=static_cast<unsigned char*>(std::malloc(128));CHECK(raw);
    auto p=reinterpret_cast<JSC::JSCell*>(__builtin_cheri_bounds_set_exact(raw+32,16));
    auto readonly=__builtin_cheri_perms_and(p,~(__CHERI_CAP_PERMISSION_PERMIT_STORE__|__CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__));
    JSValue a(p),b(readonly);CHECK(a.isCell()&&b.isCell()&&a==b);
    CHECK(!JSValue::encode(a).sameRepresentation(JSValue::encode(b)));
    auto encoded=RoundTrip(JSValue::encode(b));
    CHECK(__builtin_cheri_equal_exact(JSValue::decode(encoded).asCell(),readonly));
    std::vector<JSValue> slots;
    for(unsigned i=0;i<128;i++)slots.push_back(i%2?a:b);
    slots.reserve(1024);
    for(unsigned i=0;i<128;i++)CHECK(__builtin_cheri_equal_exact(slots[i].asCell(),i%2?p:readonly));
    CHECK(TestConstantKeys(p,readonly));
    CHECK(TestHandleSlots(p, readonly));
    CHECK(TestStrongBlockLinks());
    CHECK(TestCodeOrigin());
    CHECK(TestRopeFibers());
    CHECK(TestRopeSnapshotPublication());
    CHECK(TestValueProfileBucket(p, readonly));
    CHECK(TestCompactPointerTuple());
    std::free(raw);
    std::puts("newlib JSValue primitive consumers, numeric boundaries and capability ABI passed");
    return 1;
}
