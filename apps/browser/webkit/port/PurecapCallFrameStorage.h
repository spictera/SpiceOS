/* Candidate owned-by-caller frame storage. Not the VM CallFrame ABI. */
#pragma once
#include "PurecapRegister.h"
#include <span>

namespace JSC {
struct alignas(16) PurecapCallFrameHeader {
	PurecapCallFrameHeader* callerFrame {nullptr};
	void (*returnPC)() {nullptr};
	CodeBlock* codeBlock {nullptr};
	Register callee;
	uint32_t argumentCountIncludingThis {0};
	uint32_t callSiteIndex {UINT32_MAX};
};
static_assert(sizeof(PurecapCallFrameHeader)==96&&alignof(PurecapCallFrameHeader)==16);
static_assert(offsetof(PurecapCallFrameHeader,callerFrame)==0);
static_assert(offsetof(PurecapCallFrameHeader,returnPC)==16);
static_assert(offsetof(PurecapCallFrameHeader,codeBlock)==32);
static_assert(offsetof(PurecapCallFrameHeader,callee)==48);
static_assert(offsetof(PurecapCallFrameHeader,argumentCountIncludingThis)==80);
static_assert(offsetof(PurecapCallFrameHeader,callSiteIndex)==84);
static_assert(std::is_trivially_copyable_v<PurecapCallFrameHeader>);

/* The caller owns the header and arrays and must keep them alive and unmoved.
 * Binding does not publish to other threads or register roots with a collector. */
class PurecapCallFrameStorage final {
public:
	static std::optional<PurecapCallFrameStorage> bind(PurecapCallFrameHeader& h,
		std::span<EncodedJSValue> args,std::span<Register> locals)
	{
		if(!h.argumentCountIncludingThis||h.argumentCountIncludingThis>args.size())return std::nullopt;
		return PurecapCallFrameStorage(h,args,locals);
	}
	bool setArgumentCountIncludingThis(uint32_t n)
	{
		if(!n||n>m_arguments.size())return false;
		m_header.argumentCountIncludingThis=n;return true;
	}
	std::optional<JSValue> thisValue() const
	{
		if(!validCount())return std::nullopt;
		return JSValue::decode(m_arguments[0]);
	}
	bool setThisValue(JSValue value)
	{
		if (!validCount())
			return false;
		m_arguments[0] = JSValue::encode(value);
		return true;
	}
	std::optional<JSValue> argument(size_t i) const
	{
		if(!validCount())return std::nullopt;
		if(i>=m_header.argumentCountIncludingThis-1)return jsUndefined();
		return JSValue::decode(m_arguments[i+1]);
	}
	bool setArgument(size_t i,JSValue v)
	{
		if(!validCount()||i>=m_header.argumentCountIncludingThis-1)return false;
		m_arguments[i+1]=JSValue::encode(v);return true;
	}
	std::optional<JSValue> local(size_t i) const
	{if(i>=m_locals.size())return std::nullopt;return m_locals[i].jsValue();}
	bool setLocal(size_t i,JSValue v)
	{if(i>=m_locals.size())return false;m_locals[i]=v;return true;}
private:
	PurecapCallFrameStorage(PurecapCallFrameHeader& h,std::span<EncodedJSValue> args,std::span<Register> locals)
		:m_header(h),m_arguments(args),m_locals(locals){}
	bool validCount() const{return m_header.argumentCountIncludingThis&&m_header.argumentCountIncludingThis<=m_arguments.size();}
	PurecapCallFrameHeader& m_header;
	std::span<EncodedJSValue> m_arguments;
	std::span<Register> m_locals;
};
}
