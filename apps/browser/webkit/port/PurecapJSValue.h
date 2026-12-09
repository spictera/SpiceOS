/* Primitive JSValue consumer experiment. Heap/VM operations are not implemented. */
#pragma once
#include "JSExportMacros.h"
#include "PurecapEncodedJSValue.h"
#include <atomic>
#include <cmath>
#include <concepts>
#include <cstdlib>
#include <limits>
#include <type_traits>
#include <wtf/Forward.h>
#include <wtf/ForbidHeapAllocation.h>
#include <wtf/HashTraits.h>
#include <wtf/MathExtras.h>
#include <wtf/Noncopyable.h>
#include <wtf/Nonmovable.h>
#include <wtf/TriState.h>

namespace JSC {
extern JS_EXPORT_PRIVATE std::atomic<unsigned> activeJSGlobalObjectSignpostIntervalCount;

class DeletePropertySlot;
struct DumpContext;
struct ECMAMode;
class Identifier;
class JSBigInt;
class JSGlobalObject;
class JSObject;
class JSString;
class Structure;
struct CallData;
struct ClassInfo;
class PropertyName;
class PropertySlot;
class PutPropertySlot;
struct MethodTable;
enum class Concurrency : uint8_t;
enum PreferredPrimitiveType : uint8_t { NoPreference, PreferNumber, PreferString };

// Matches the sentinel type used by HandleTypes for slots of arbitrary JSValue.
enum class Unknown { };

enum class SourceCodeRepresentation : uint8_t {
    Other,
    Integer,
    Double,
    LinkTimeConstant,
};

inline int64_t tryConvertToInt52(double);

class JSValue final {
public:
    enum JSNullTag { JSNull };
    enum JSUndefinedTag { JSUndefined };
    enum JSTrueTag { JSTrue };
    enum JSFalseTag { JSFalse };
    enum EncodeAsDoubleTag { EncodeAsDouble };
    enum HashTableDeletedValueTag { HashTableDeletedValue };
    JSValue(uintptr_t)=delete;
    JSValue(intptr_t)=delete;
    constexpr JSValue() = default;
    constexpr JSValue(JSNullTag):m_value(EncodedJSValue::null()){}
    constexpr JSValue(JSUndefinedTag):m_value(EncodedJSValue::undefined()){}
    constexpr JSValue(JSTrueTag):m_value(EncodedJSValue::boolean(true)){}
    constexpr JSValue(JSFalseTag):m_value(EncodedJSValue::boolean(false)){}
    constexpr JSValue(HashTableDeletedValueTag):m_value(EncodedJSValue::deleted()){}
    JSValue(JSCell* p)
    {
        if(!p)return; // Upstream null cell construction denotes the Empty sentinel.
        auto v=EncodedJSValue::tryCell(p);
        if(!v)std::abort();
        m_value=*v;
    }
    JSValue(const JSCell* p):JSValue(const_cast<JSCell*>(p)){}
    constexpr JSValue(EncodeAsDoubleTag,double n):m_value(EncodedJSValue::number(n)){}
    explicit JSValue(double n):m_value(EncodedJSValue::number(n))
    {
        // Range-check before conversion; retain negative zero as a double.
        if(n>=INT32_MIN&&n<=INT32_MAX&&!(n==0&&negative(n))){
            auto i=static_cast<int32_t>(n);
            if(static_cast<double>(i)==n)m_value=EncodedJSValue::int32(i);
        }
    }
    template<std::integral I> requires (sizeof(I)<=sizeof(uint64_t))
    explicit JSValue(I n)
    {
        if constexpr(std::is_signed_v<I>){
            if(n>=INT32_MIN&&n<=INT32_MAX){m_value=EncodedJSValue::int32(static_cast<int32_t>(n));return;}
        }else{
            if(n<=static_cast<uint32_t>(INT32_MAX)){m_value=EncodedJSValue::int32(static_cast<int32_t>(n));return;}
        }
        m_value=EncodedJSValue::number(static_cast<double>(n));
    }
    static EncodedJSValue encode(JSValue v){return v.m_value;}
    static JSValue decode(EncodedJSValue v){return JSValue(v);}
    static JSValue encodeStrongFreeListEntry(JSValue* next)
    {
        return decode(EncodedJSValue::strongFreeListLink(next));
    }

    JSValue* decodeStrongFreeListEntry() const
    {
        JSValue* next;
        if (!m_value.tryGetStrongFreeListLink(next))
            std::abort();
        return next;
    }

    static JSValue decodeConcurrent(const EncodedJSValue*)=delete;
    explicit operator bool() const{return !isEmpty();} // Presence, not ToBoolean.
    bool isEmpty() const{return kind()==EncodedJSValue::Kind::Empty;}
    bool isUndefined() const{return kind()==EncodedJSValue::Kind::Undefined;}
    bool isNull() const{return kind()==EncodedJSValue::Kind::Null;}
    bool isUndefinedOrNull() const{return isUndefined()||isNull();}
    bool isBoolean() const{return kind()==EncodedJSValue::Kind::Boolean;}
    bool isInt32() const{return kind()==EncodedJSValue::Kind::Int32;}
    bool isUInt32() const{return isInt32()&&asInt32()>=0;}
    bool isDouble() const{return kind()==EncodedJSValue::Kind::Double;}
    bool isNumber() const{return isInt32()||isDouble();}
    static constexpr unsigned numberOfInt52Bits = 52;
    static constexpr int64_t notInt52 = INT64_C(1) << numberOfInt52Bits;

    bool isAnyInt() const
    {
        return isInt32() || (isDouble() && tryConvertToInt52(asDouble()) != notInt52);
    }

    int64_t asAnyInt() const
    {
        if (isInt32())
            return asInt32();
        auto result = isDouble() ? tryConvertToInt52(asDouble()) : notInt52;
        if (result == notInt52)
            std::abort();
        return result;
    }

    bool isInt32AsAnyInt() const
    {
        if (!isAnyInt())
            return false;
        auto integer = asAnyInt();
        return integer >= INT32_MIN && integer <= INT32_MAX;
    }

    int32_t asInt32AsAnyInt() const
    {
        auto integer = asAnyInt();
        if (integer < INT32_MIN || integer > INT32_MAX)
            std::abort();
        return static_cast<int32_t>(integer);
    }

    bool isUInt32AsAnyInt() const
    {
        if (!isAnyInt())
            return false;
        auto integer = asAnyInt();
        return integer >= 0 && integer <= UINT32_MAX;
    }

    uint32_t asUInt32AsAnyInt() const
    {
        auto integer = asAnyInt();
        if (integer < 0 || integer > UINT32_MAX)
            std::abort();
        return static_cast<uint32_t>(integer);
    }

    // These definitions come from upstream JSCJSValueStructure.h.
    inline bool inherits(const ClassInfo*) const;
    template<typename Target> inline bool inherits() const;
    inline const ClassInfo* classInfoOrNull() const;
    inline Structure* structureOrNull() const;

    // These definitions come from upstream JSCJSValueCell.h.
    inline bool isString() const;
    inline bool isBigInt() const;
    inline bool isHeapBigInt() const;
    bool isHeapBigIntSlow() const;
    bool isGetterSetterSlow() const;
    bool isCustomGetterSetterSlow() const;
    bool isStringSlow() const;
    inline JSBigInt* asHeapBigInt() const;
    inline bool isSymbol() const;
    inline bool isPrimitive() const;
    inline bool isGetterSetter() const;
    inline bool isCustomGetterSetter() const;
    inline bool isObject() const;
    inline bool getString(JSGlobalObject*, String&) const;
    inline String getString(JSGlobalObject*) const;
    inline JSObject* getObject() const;
    inline JSValue toPrimitive(JSGlobalObject*, PreferredPrimitiveType = NoPreference) const;
    inline bool toBoolean(JSGlobalObject*) const;
    inline JSObject* toObject(JSGlobalObject*) const;
    double toNumber(JSGlobalObject* globalObject) const
    {
        if (isNumber())
            return asNumber();
        return toNumberSlowCase(globalObject);
    }
    double toIntegerWithTruncation(JSGlobalObject* globalObject) const
    {
        if (isInt32())
            return asInt32();
        return std::trunc(toNumber(globalObject) + 0.0);
    }
    double toIntegerOrInfinity(JSGlobalObject* globalObject) const
    {
        if (isInt32())
            return asInt32();
        double number = toNumber(globalObject);
        if (std::isnan(number))
            return 0.0;
        // Doubles at this magnitude have no fractional bits. This also
        // keeps infinities out of the integer conversion.
        constexpr double integralThreshold = 0x1p52;
        if (number <= -integralThreshold || number >= integralThreshold)
            return number;
        return static_cast<double>(static_cast<int64_t>(number));
    }
    uint64_t toLength(JSGlobalObject*) const;
    inline int32_t toInt32(JSGlobalObject*) const;
    inline uint32_t toUInt32(JSGlobalObject*) const;
    inline std::optional<uint32_t> tryGetAsUint32Index();
    JSValue toBigInt(JSGlobalObject*) const;
    int64_t toBigInt64(JSGlobalObject*) const;
    uint64_t toBigUInt64(JSGlobalObject*) const;
    inline uint64_t toIndex(JSGlobalObject*, ASCIILiteral errorName) const;
    inline bool requireObjectCoercible(JSGlobalObject*) const;
    inline JSString* toString(JSGlobalObject*) const;
    inline JSString* toStringOrNull(JSGlobalObject*) const;
    inline String toWTFString(JSGlobalObject*) const;
    String toWTFStringForConsole(JSGlobalObject*) const;
    double toIntegerPreserveNaN(JSGlobalObject*) const;
    std::optional<double> toNumberFromPrimitive() const;
    Identifier toPropertyKey(JSGlobalObject*) const;
    JSValue toPropertyKeyValue(JSGlobalObject*) const;
    JSValue toNumeric(JSGlobalObject*) const;
    std::optional<uint32_t> toUInt32AfterToNumeric(JSGlobalObject*) const;
    JSValue toBigIntOrInt32(JSGlobalObject*) const;
    JSValue toThis(JSGlobalObject*, ECMAMode) const;
    inline TriState pureToBoolean() const;
    static inline bool equal(JSGlobalObject*, JSValue, JSValue);
    JS_EXPORT_PRIVATE static bool equalSlowCase(JSGlobalObject*, JSValue, JSValue);
    static inline bool equalSlowCaseInline(JSGlobalObject*, JSValue, JSValue);
    static inline bool strictEqualForCells(JSGlobalObject*, JSCell*, JSCell*);
    static inline bool strictEqual(JSGlobalObject*, JSValue, JSValue);
    static inline TriState pureStrictEqual(JSValue, JSValue);

    void dump(WTF::PrintStream&) const;
    void dumpInContext(WTF::PrintStream&, DumpContext*) const;
    void dumpInContextAssumingStructure(WTF::PrintStream&, DumpContext*, Structure*) const;
    void dumpForBacktrace(WTF::PrintStream&) const;

    inline JSValue get(JSGlobalObject*, PropertyName) const;
    template<bool debugLLIntGetById = false>
    inline JSValue get(JSGlobalObject*, PropertyName, PropertySlot&) const;
    inline JSValue get(JSGlobalObject*, unsigned) const;
    inline JSValue get(JSGlobalObject*, unsigned, PropertySlot&) const;
    inline JSValue get(JSGlobalObject*, uint64_t) const;
    template<typename T, typename PropertyNameType>
    inline T getAs(JSGlobalObject*, PropertyNameType) const;

    template<bool debugLLIntGetById = false>
    inline bool getPropertySlot(JSGlobalObject*, PropertyName, PropertySlot&) const;
    template<typename CallbackWhenNoException>
    inline typename std::invoke_result<CallbackWhenNoException, bool, PropertySlot&>::type
        getPropertySlot(JSGlobalObject*, PropertyName, CallbackWhenNoException) const;
    template<typename CallbackWhenNoException>
    inline typename std::invoke_result<CallbackWhenNoException, bool, PropertySlot&>::type
        getPropertySlot(JSGlobalObject*, PropertyName, PropertySlot&, CallbackWhenNoException) const;
    inline bool getOwnPropertySlot(JSGlobalObject*, PropertyName, PropertySlot&) const;

    inline bool put(JSGlobalObject*, PropertyName, JSValue, PutPropertySlot&);
    inline bool putInline(JSGlobalObject*, PropertyName, JSValue, PutPropertySlot&);
    bool putToPrimitive(JSGlobalObject*, PropertyName, JSValue, PutPropertySlot&);
    bool putToPrimitiveByIndex(JSGlobalObject*, unsigned, JSValue, bool shouldThrow);
    inline bool putByIndex(JSGlobalObject*, unsigned, JSValue, bool shouldThrow);
    inline JSValue getPrototype(JSGlobalObject*) const;
    JSObject* synthesizePrototype(JSGlobalObject*) const;

    inline bool isCallable() const;
    template<Concurrency> inline TriState isCallableWithConcurrency() const;
    inline bool isConstructor() const;
    template<Concurrency> inline TriState isConstructorWithConcurrency() const;

    bool isNativeCallee() const { return kind() == EncodedJSValue::Kind::NativeCallee; }
    NativeCallee* asNativeCallee() const
    {
        auto* callee = m_value.nativeCallee();
        if (!callee)
            std::abort();
        return callee;
    }

    bool isCell() const{return kind()==EncodedJSValue::Kind::Cell;}
    bool isTrue() const{return isBoolean()&&asBoolean();}
    bool isFalse() const{return isBoolean()&&!asBoolean();}
    int32_t asInt32() const{int32_t out;if(!m_value.tryInt32(out))std::abort();return out;}
    uint32_t asUInt32() const{if(!isUInt32())std::abort();return static_cast<uint32_t>(asInt32());}
    bool asBoolean() const{bool out;if(!m_value.tryBoolean(out))std::abort();return out;}
    double asDouble() const{double out;if(!m_value.tryNumber(out))std::abort();return out;}
    double asNumber() const{if(isInt32())return asInt32();return asDouble();}
    JSCell* asCell() const{JSCell* out;if(!m_value.tryGetCell(out))std::abort();return out;}
    int32_t asInt32ForArithmetic() const{return isBoolean()?asBoolean():asInt32();}
    std::optional<int32_t> tryGetAsInt32() const
    {
        if(isInt32())return asInt32();
        if(!isDouble())return std::nullopt;
        double n=asDouble();
        if(!(n>=INT32_MIN&&n<=INT32_MAX))return std::nullopt;
        auto i=static_cast<int32_t>(n);
        return static_cast<double>(i)==n?std::optional<int32_t>(i):std::nullopt;
    }
    bool getUInt32(uint32_t& result) const
    {
        if (isInt32()) {
            auto integer = asInt32();
            result = static_cast<uint32_t>(integer);
            return integer >= 0;
        }
        if (isDouble()) {
            auto number = asDouble();
            result = WTF::truncateDoubleToUint32(number);
            return result == number;
        }
        return false;
    }
    // Storage identity like upstream operator==, not strictEqual (strings/BigInt need the heap).
    bool operator==(const JSValue& other) const
    {
        if(isCell()&&other.isCell())return asCell()==other.asCell();
        return m_value.sameRepresentation(other.m_value);
    }
private:
    JSValue asValue() const { return *this; }
    JSObject* toObjectSlowCase(JSGlobalObject*) const;
    double toNumberSlowCase(JSGlobalObject*) const;
    JSString* toStringSlowCase(JSGlobalObject*, bool returnEmptyStringOnError) const;
    String toWTFStringSlowCase(JSGlobalObject*) const;
    JSValue toThisSloppySlowCase(JSGlobalObject*) const;
    explicit JSValue(EncodedJSValue v):m_value(v){}
    EncodedJSValue::Kind kind() const{return m_value.kind();}
    static bool negative(double n){return std::bit_cast<uint64_t>(n)>>63;}
    EncodedJSValue m_value;
};

ALWAYS_INLINE void ensureStillAliveHere(JSValue value)
{
    // Keep the entire value, including any capability slot, live in memory.
    asm volatile ("" : : "m"(value) : "memory");
}

class EnsureStillAliveScope {
    WTF_FORBID_HEAP_ALLOCATION;
    WTF_MAKE_NONCOPYABLE(EnsureStillAliveScope);
    WTF_MAKE_NONMOVABLE(EnsureStillAliveScope);
public:
    EnsureStillAliveScope(JSValue value) : m_value(value) { }
    ~EnsureStillAliveScope() { ensureStillAliveHere(m_value); }
    JSValue value() const { return m_value; }

private:
    JSValue m_value;
};

inline int64_t tryConvertToInt52(double number)
{
    constexpr auto limit = INT64_C(1) << (JSValue::numberOfInt52Bits - 1);
    // Check range before casting. An exact bit round trip also rejects -0.
    if (!(number >= -limit && number < limit))
        return JSValue::notInt52;
    auto integer = static_cast<int64_t>(number);
    if (std::bit_cast<uint64_t>(static_cast<double>(integer)) != std::bit_cast<uint64_t>(number))
        return JSValue::notInt52;
    return integer;
}

inline bool isInt52(double number)
{
    return tryConvertToInt52(number) != JSValue::notInt52;
}

static_assert(sizeof(JSValue)==sizeof(EncodedJSValue)&&alignof(JSValue)==16);
static_assert(std::is_trivially_copyable_v<JSValue>);
struct JSOrderedHashTableTraits {
    static void set(JSValue* slot, uint32_t value)
    {
        *slot = JSValue(std::bit_cast<int32_t>(value));
    }

    static void increment(JSValue* slot)
    {
        set(slot, static_cast<uint32_t>(slot->asInt32()) + 1);
    }

    static void decrement(JSValue* slot)
    {
        set(slot, static_cast<uint32_t>(slot->asInt32()) - 1);
    }
};

struct EncodedJSValueHash {
    static unsigned hash(const EncodedJSValue& encoded)
    {
        auto value = JSValue::decode(encoded);
        uint64_t payload = 0;
        if (value.isCell())
            payload = __builtin_cheri_address_get(value.asCell());
        else if (value.isInt32())
            payload = static_cast<uint32_t>(value.asInt32());
        else if (value.isDouble())
            payload = std::bit_cast<uint64_t>(value.asDouble());
        else if (value.isBoolean())
            payload = value.asBoolean();
        return WTF::pairIntHash(WTF::intHash(payload), static_cast<unsigned>(encoded.kind()));
    }
};

using EncodedJSValueWithRepresentation = std::pair<EncodedJSValue, SourceCodeRepresentation>;

struct EncodedJSValueWithRepresentationHashTraits : WTF::GenericHashTraits<EncodedJSValueWithRepresentation> {
    static constexpr bool emptyValueIsZero = false;
    static constexpr bool hasIsEmptyValueFunction = true;
    static bool isEmptyValue(const EncodedJSValueWithRepresentation& slot)
    {
        return slot.first.kind() == EncodedJSValue::Kind::Empty && slot.second == SourceCodeRepresentation::Other;
    }
    static EncodedJSValueWithRepresentation emptyValue()
    {
        return { EncodedJSValue::empty(), SourceCodeRepresentation::Other };
    }
    static void constructDeletedValue(EncodedJSValueWithRepresentation& slot)
    {
        slot = { EncodedJSValue::deleted(), SourceCodeRepresentation::Other };
    }
    static bool isDeletedValue(const EncodedJSValueWithRepresentation& slot)
    {
        return slot.first.kind() == EncodedJSValue::Kind::Deleted && slot.second == SourceCodeRepresentation::Other;
    }
};

struct EncodedJSValueWithRepresentationHash {
    static unsigned hash(const EncodedJSValueWithRepresentation& key)
    {
        return WTF::pairIntHash(EncodedJSValueHash::hash(key.first), WTF::IntHash<SourceCodeRepresentation>::hash(key.second));
    }
    static bool equal(const EncodedJSValueWithRepresentation& left, const EncodedJSValueWithRepresentation& right)
    {
        return left.second == right.second && JSValue::decode(left.first) == JSValue::decode(right.first);
    }
    static constexpr bool safeToCompareToEmptyOrDeleted = true;
};

inline JSValue jsNull(){return JSValue(JSValue::JSNull);}
inline JSValue jsUndefined(){return JSValue(JSValue::JSUndefined);}
inline JSValue jsTDZValue() { return {}; }
inline JSValue jsBoolean(bool b){return b?JSValue(JSValue::JSTrue):JSValue(JSValue::JSFalse);}
inline EncodedJSValue encodedJSUndefined()
{
    return JSValue::encode(jsUndefined());
}

inline EncodedJSValue encodedJSValue()
{
    return JSValue::encode(JSValue());
}

inline JSValue jsDoubleNumber(double n){return JSValue(JSValue::EncodeAsDouble,n);}
inline JSValue jsNaN() { return jsDoubleNumber(std::numeric_limits<double>::quiet_NaN()); }

inline JSValue normalizeMapKey(JSValue key)
{
    if (!key.isDouble())
        return key;
    double number = key.asDouble();
    if (std::isnan(number))
        return jsNaN();
    if (auto integer = key.tryGetAsInt32())
        return JSValue(*integer);
    return key;
}

inline JSValue jsNumber(double n){return JSValue(n);}
inline JSValue jsNumber(const MediaTime&);
template<std::integral I> requires (sizeof(I)<=sizeof(uint64_t))
inline JSValue jsNumber(I n){return JSValue(n);}
}
