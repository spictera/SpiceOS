/* SPICEOS interpreter value-representation experiment; not a serialized ABI. */
#pragma once
#include <bit>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <type_traits>

namespace JSC {
class JSCell;
class JSValue;
class NativeCallee;

class EncodedJSValue final {
public:
    enum class Kind : uint32_t { Empty, Deleted, Undefined, Null, Boolean, Int32, Double, Cell, StrongFreeListLink, Scribbled, NativeCallee };
    constexpr EncodedJSValue() = default;
    static constexpr EncodedJSValue empty() { return {}; }
    static constexpr EncodedJSValue deleted() { return EncodedJSValue(Kind::Deleted); }
    static constexpr EncodedJSValue scribbled() { return EncodedJSValue(Kind::Scribbled); }
    static constexpr EncodedJSValue undefined() { return EncodedJSValue(Kind::Undefined); }
    static constexpr EncodedJSValue null() { return EncodedJSValue(Kind::Null); }
    static constexpr EncodedJSValue boolean(bool n)
    { EncodedJSValue v(Kind::Boolean);v.m_payload.boolean=n;return v; }
    static constexpr EncodedJSValue int32(int32_t n)
    { EncodedJSValue v(Kind::Int32);v.m_payload.integer=n;return v; }
    static constexpr EncodedJSValue number(double n)
    { EncodedJSValue v(Kind::Double);v.m_payload.number=n;return v; }
    /* Representation validation only: membership in the JS heap is a GC concern. */
    static std::optional<EncodedJSValue> tryCell(JSCell* p)
    {
        if(!p||!__builtin_cheri_tag_get(p)||__builtin_cheri_sealed_get(p)
            ||!(__builtin_cheri_perms_get(p)&__CHERI_CAP_PERMISSION_PERMIT_LOAD__))return std::nullopt;
        EncodedJSValue v(Kind::Cell);v.m_payload.cell=p;return v;
    }
    static std::optional<EncodedJSValue> tryNativeCallee(NativeCallee* callee)
    {
        if (!callee || !__builtin_cheri_tag_get(callee) || __builtin_cheri_sealed_get(callee)
            || !(__builtin_cheri_perms_get(callee) & __CHERI_CAP_PERMISSION_PERMIT_LOAD__))
            return std::nullopt;
        EncodedJSValue value(Kind::NativeCallee);
        value.m_payload.nativeCallee = callee;
        return value;
    }

    NativeCallee* nativeCallee() const
    {
        return m_kind == Kind::NativeCallee ? m_payload.nativeCallee : nullptr;
    }

    static constexpr EncodedJSValue strongFreeListLink(JSValue* next)
    {
        EncodedJSValue value(Kind::StrongFreeListLink);
        value.m_payload.strongFreeListNext = next;
        return value;
    }

    bool tryGetStrongFreeListLink(JSValue*& next) const
    {
        if (m_kind != Kind::StrongFreeListLink)
            return false;
        next = m_payload.strongFreeListNext;
        return true;
    }

    constexpr Kind kind() const { return m_kind; }
    bool tryBoolean(bool& out) const
    { if(m_kind!=Kind::Boolean)return false;out=m_payload.boolean;return true; }
    bool tryInt32(int32_t& out) const
    { if(m_kind!=Kind::Int32)return false;out=m_payload.integer;return true; }
    bool tryNumber(double& out) const
    { if(m_kind!=Kind::Double)return false;out=m_payload.number;return true; }
    bool tryGetCell(JSCell*& out) const
    { if(m_kind!=Kind::Cell)return false;out=m_payload.cell;return true; }
    JSCell* cellForTracing() const { return m_kind==Kind::Cell?m_payload.cell:nullptr; }
    /* Bit/metadata equality for tests and storage, not JavaScript equality. */
    bool sameRepresentation(const EncodedJSValue& other) const
    {
        if(m_kind!=other.m_kind)return false;
        switch(m_kind){
        case Kind::Cell:return __builtin_cheri_equal_exact(m_payload.cell,other.m_payload.cell);
        case Kind::NativeCallee:
            return __builtin_cheri_equal_exact(m_payload.nativeCallee, other.m_payload.nativeCallee);
        case Kind::StrongFreeListLink:
            return __builtin_cheri_equal_exact(m_payload.strongFreeListNext, other.m_payload.strongFreeListNext);
        case Kind::Double:return std::bit_cast<uint64_t>(m_payload.number)==std::bit_cast<uint64_t>(other.m_payload.number);
        case Kind::Int32:return m_payload.integer==other.m_payload.integer;
        case Kind::Boolean:return m_payload.boolean==other.m_payload.boolean;
        default:return true;
        }
    }
private:
    friend struct PurecapInterpreterLayout;

    explicit constexpr EncodedJSValue(Kind kind):m_kind(kind){}
    Kind m_kind {Kind::Empty};
    union Payload {
        constexpr Payload():cell(nullptr){}
        JSCell* cell;
        NativeCallee* nativeCallee;
        JSValue* strongFreeListNext;
        double number;
        int32_t integer;
        bool boolean;
    } m_payload;
};
static_assert(sizeof(EncodedJSValue)==32&&alignof(EncodedJSValue)==16);
static_assert(std::is_trivially_copyable_v<EncodedJSValue>);
static_assert(std::is_standard_layout_v<EncodedJSValue>);
/* There is deliberately no asInt64 alias or conversion to integer encoding. */
using EncodedValueDescriptor=EncodedJSValue;
}
