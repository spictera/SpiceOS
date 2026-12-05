/* Value-slot subset; machine/header metadata is deliberately separate. */
#pragma once
#include "PurecapJSValue.h"
namespace JSC {
class CallFrame;
class CodeBlock;
class Register final {
public:
    constexpr Register() = default;
    Register(const JSValue& v):m_value(JSValue::encode(v)){}
    JSValue jsValue() const{return JSValue::decode(m_value);}
    EncodedJSValue encodedJSValue() const{return m_value;}
    Register& operator=(const JSValue& v){m_value=JSValue::encode(v);return *this;}
    Register& operator=(EncodedJSValue v){m_value=v;return *this;}
    Register& operator=(JSCell* p){return *this=JSValue(p);}
    int32_t i() const{return jsValue().asInt32();}
    int32_t unboxedInt32() const{return i();}
    uint32_t unboxedUInt32() const{return static_cast<uint32_t>(i());}
    double unboxedDouble() const{return jsValue().asDouble();}
    JSCell* unboxedCell() const{return jsValue().asCell();}
    static Register withInt(int32_t n){return Register(JSValue(n));}
    int32_t lowWord() const=delete;
    int32_t highWord() const=delete;
    int32_t& lowWord()=delete;
    int32_t& highWord()=delete;
    Register& operator=(CallFrame*)=delete;
    Register& operator=(CodeBlock*)=delete;
    void* pointer() const=delete;
    int64_t unboxedInt64() const=delete;
    int64_t unboxedInt52() const=delete;
private:
    EncodedJSValue m_value;
};
static_assert(sizeof(Register)==32&&alignof(Register)==16);
static_assert(std::is_trivially_copyable_v<Register>);
static_assert(std::is_standard_layout_v<Register>);
}
