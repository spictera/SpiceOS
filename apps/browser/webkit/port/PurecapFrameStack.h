/* Owned experimental frames; independent of the native VM/prologue ABI. */
#pragma once
#include "PurecapCallFrameStorage.h"
#include "BytecodeConventions.h"
#include "BytecodeIndex.h"
#include <memory>
#include <new>
#include <wtf/EnumClassOperatorOverloads.h>
#if __has_include(<JavaScriptCore/SourceOrigin.h>)
#include <JavaScriptCore/SourceOrigin.h>
#endif

namespace JSC {
// Logical indices in the pinned bytecode format. Frame metadata and values
// occupy separate allocations and these indices are never byte offsets.
enum class CallFrameSlot {
	codeBlock = 2,
	callee,
	argumentCountIncludingThis,
	thisArgument,
	firstArgument,
};

OVERLOAD_MATH_OPERATORS_FOR_ENUM_CLASS_WITH_INTEGRALS(CallFrameSlot)
OVERLOAD_RELATIONAL_OPERATORS_FOR_ENUM_CLASS_WITH_INTEGRALS(CallFrameSlot)

class CallSiteIndex;
class JSScope;
template<typename> struct BaseInstruction;
struct JSOpcodeTraits;
using JSInstruction = BaseInstruction<JSOpcodeTraits>;
class SourceOrigin;
class PurecapFrameStack;
class VM;

class PurecapArgumentValue {
	JSValue m_value;
	bool m_present { false };
public:
	constexpr PurecapArgumentValue() = default;
	PurecapArgumentValue(std::optional<JSValue> opt)
		: m_value(opt ? *opt : jsUndefined()), m_present(opt.has_value()) {}
	PurecapArgumentValue(JSValue val, bool present = true)
		: m_value(val), m_present(present) {}

	operator JSValue() const { return m_present ? m_value : jsUndefined(); }
	operator std::optional<JSValue>() const { return m_present ? std::optional<JSValue>(m_value) : std::nullopt; }

	const JSValue* operator->() const { return &m_value; }
	const JSValue& operator*() const { return m_value; }

	explicit operator bool() const { return m_present; }
	bool has_value() const { return m_present; }
	JSValue value() const { return m_present ? m_value : jsUndefined(); }
	JSValue value_or(JSValue fallback) const { return m_present ? m_value : fallback; }

	bool isCell() const { return m_value.isCell(); }
	bool isUndefined() const { return m_present ? m_value.isUndefined() : true; }
	bool isNull() const { return m_value.isNull(); }
	bool isUndefinedOrNull() const { return m_present ? m_value.isUndefinedOrNull() : true; }
	bool isBoolean() const { return m_value.isBoolean(); }
	bool isNumber() const { return m_value.isNumber(); }
	bool isInt32() const { return m_value.isInt32(); }
	bool isDouble() const { return m_value.isDouble(); }
	bool isString() const { return m_value.isString(); }
	bool isSymbol() const { return m_value.isSymbol(); }
	bool isObject() const { return m_value.isObject(); }
	bool isCallable() const { return m_value.isCallable(); }
	bool isEmpty() const { return m_value.isEmpty(); }
	JSCell* asCell() const { return m_value.asCell(); }
	int32_t asInt32() const { return m_value.asInt32(); }
	double asDouble() const { return m_value.asDouble(); }
	double asNumber() const { return m_value.asNumber(); }
	bool asBoolean() const { return m_value.asBoolean(); }
	inline bool toBoolean(JSGlobalObject* g) const { return m_value.toBoolean(g); }
	inline double toIntegerOrInfinity(JSGlobalObject* g) const { return m_value.toIntegerOrInfinity(g); }
	inline JSObject* getObject() const;
	JSValue jsValue() const { return m_present ? m_value : jsUndefined(); }
};

class CallFrame final {
	friend class PurecapFrameStack;
	friend class ArgList;
	friend class StackVisitor;
public:
	static constexpr int thisArgumentOffset() { return static_cast<int>(CallFrameSlot::thisArgument); }
	static constexpr int argumentOffset(int argument) { return static_cast<int>(CallFrameSlot::firstArgument) + argument; }

	CallFrame(const CallFrame&)=delete;
	CallFrame& operator=(const CallFrame&)=delete;
	const PurecapCallFrameHeader& header() const{return m_header;}
	size_t localCount() const{return m_localCount;}
	size_t argumentCapacityIncludingThis() const{return m_argumentCapacity;}
	size_t argumentCountIncludingThis() const{return m_header.argumentCountIncludingThis;}
	size_t argumentCount() const { return argumentsForArgList().size(); }
	JSValue callee() const{return m_header.callee.jsValue();}
	CodeBlock* codeBlock() const{return m_header.codeBlock;}
	uint32_t callSiteAsRawBits() const { return m_header.callSiteIndex; }
	BytecodeIndex bytecodeIndex() const { return BytecodeIndex::fromBits(callSiteAsRawBits()); }
	bool recordBytecodeOffset(size_t offset)
	{
		if (offset > (UINT32_MAX >> BytecodeIndex::checkpointShift))
			return false;
		return setCallSiteIndex(BytecodeIndex(static_cast<uint32_t>(offset)).asBits());
	}
	inline const JSInstruction* currentVPC() const;
	inline void setCurrentVPC(const JSInstruction*);
	void clearReturnPC() { if (!*m_walking) m_header.returnPC = nullptr; }
	void* returnPCForInspection() const { return reinterpret_cast<void*>(m_header.returnPC); }
	inline CallSiteIndex callSiteIndex() const;
	inline bool setCallSiteIndex(CallSiteIndex);
#if __has_include(<JavaScriptCore/SourceOrigin.h>)
	SourceOrigin callerSourceOrigin(VM&) const { return SourceOrigin(); }
#else
	SourceOrigin callerSourceOrigin(VM&) const;
#endif
	inline CallFrame* reserveVarargsCallee(size_t argumentCapacityIncludingThis);
	CallFrame* callerFrame() { return m_ownedCaller.get(); }
	const CallFrame* callerFrame() const{return m_ownedCaller.get();}
	static CallFrame* firstNonNativeFrame(CallFrame* frame)
	{
		while (frame && frame->isNativeCalleeFrame())
			frame = frame->callerFrame();
		return frame;
	}
	PurecapArgumentValue thisValue() const{auto v=view();return v?v->thisValue():std::nullopt;}
	PurecapArgumentValue argument(size_t i) const{auto v=view();return v?v->argument(i):std::nullopt;}
	PurecapArgumentValue local(size_t i) const{auto v=view();return v?v->local(i):std::nullopt;}
	JSValue getArgumentUnsafe(size_t index) const
	{
		// DirectArguments also copies slots for missing formal parameters.
		return argument(index).value_or(jsUndefined());
	}
	JSValue uncheckedArgument(size_t index) const
	{
		if (index >= argumentCount())
			std::abort();
		return getArgumentUnsafe(index);
	}
	JSValue newTarget() const
	{
		auto value = thisValue();
		if (!value)
			std::abort();
		return *value;
	}
	bool isNativeCalleeFrame() const { return callee().isNativeCallee(); }
	JSValue guaranteedJSValueCallee() const
	{
		auto result = callee();
		if (result.isNativeCallee())
			std::abort();
		return result;
	}
	inline JSCell* codeOwnerCell() const;
	inline VM& deprecatedVM() const;
	inline JSObject* jsCallee() const;
	CodeBlock* unsafeCodeBlock() const { return codeBlock(); }
	inline bool setScope(int scopeRegisterOffset, JSScope*);
	inline JSScope* scope(int scopeRegisterOffset) const;
	inline JSGlobalObject* lexicalGlobalObject(VM&) const;
	inline bool isZombieFrame() const;

	std::optional<JSValue> readValueRegister(int logicalSlot) const
	{
		if (logicalSlot < 0)
			return local(static_cast<size_t>(-1 - logicalSlot));
		if (logicalSlot == static_cast<int>(CallFrameSlot::callee))
			return isNativeCalleeFrame() ? std::nullopt : std::optional<JSValue>(callee());
		if (logicalSlot == thisArgumentOffset())
			return thisValue();
		if (logicalSlot < thisArgumentOffset() || logicalSlot >= FirstConstantRegisterIndex - 1)
			return std::nullopt;
		return argument(static_cast<size_t>(logicalSlot - static_cast<int>(CallFrameSlot::firstArgument)));
	}

	bool canWriteValueRegister(int logicalSlot) const
	{
		if (*m_walking)
			return false;
		if (logicalSlot < 0)
			return static_cast<size_t>(-1 - logicalSlot) < m_localCount;
		if (logicalSlot == static_cast<int>(CallFrameSlot::callee))
			return true;
		if (logicalSlot < thisArgumentOffset() || logicalSlot >= FirstConstantRegisterIndex - 1)
			return false;
		return view().has_value()
			&& static_cast<size_t>(logicalSlot - thisArgumentOffset()) < argumentCountIncludingThis();
	}

	bool writeValueRegister(int logicalSlot, JSValue value)
	{
		if (logicalSlot < 0)
			return setLocal(static_cast<size_t>(-1 - logicalSlot), value);
		if (logicalSlot == static_cast<int>(CallFrameSlot::callee))
			return setCallee(value);
		if (logicalSlot == thisArgumentOffset())
			return setThisValue(value);
		if (logicalSlot < thisArgumentOffset() || logicalSlot >= FirstConstantRegisterIndex - 1)
			return false;
		return setArgument(static_cast<size_t>(logicalSlot - static_cast<int>(CallFrameSlot::firstArgument)), value);
	}

	bool writeCatchRegisters(int exceptionSlot, int thrownValueSlot, JSValue exception, JSValue thrownValue)
	{
		if (!exception.isCell() || !canWriteValueRegister(exceptionSlot) || !canWriteValueRegister(thrownValueSlot))
			return false;
		writeValueRegister(exceptionSlot, exception);
		writeValueRegister(thrownValueSlot, thrownValue);
		return true;
	}

	// Legacy bulk consumers traverse from the last element with negative
	// indices. Copy only a validated contiguous range of logical locals.
	template<typename Slot>
	bool copyDescendingValues(int firstLogicalSlot, std::span<Slot> output) const
	{
		if (output.empty())
			return true;
		if (firstLogicalSlot >= 0)
			return false;
		auto firstLocal = static_cast<size_t>(-1 - firstLogicalSlot);
		if (firstLocal >= m_localCount || output.size() > m_localCount - firstLocal)
			return false;
		for (size_t i = 0; i < output.size(); ++i)
			output[output.size() - 1 - i] = m_locals[firstLocal + i].jsValue();
		return true;
	}

	bool canReplaceArguments(size_t count) const
	{
		return !*m_walking && view().has_value() && count < m_argumentCapacity;
	}

	bool replaceArguments(std::span<const JSValue> arguments)
	{
		if (!canReplaceArguments(arguments.size()))
			return false;
		for (size_t i = 0; i < arguments.size(); ++i)
			m_arguments[i + 1] = JSValue::encode(arguments[i]);
		commitArgumentReplacement(arguments.size());
		return true;
	}

	bool replaceForwardedArguments(const CallFrame& source)
	{
		if (!source.view())
			return false;
		auto args = source.argumentsForArgList();
		if (!canReplaceArguments(args.size()))
			return false;
		if (&source != this) {
			for (size_t i = 0; i < args.size(); ++i)
				m_arguments[i + 1] = args[i];
		}
		commitArgumentReplacement(args.size());
		return true;
	}

	bool setThisValue(JSValue value)
	{
		if (*m_walking)
			return false;
		auto storage = view();
		return storage && storage->setThisValue(value);
	}
	bool setArgument(size_t i,JSValue v)
	{if(*m_walking)return false;auto f=view();return f&&f->setArgument(i,v);}
	bool setLocal(size_t i,JSValue v)
	{if(*m_walking)return false;auto f=view();return f&&f->setLocal(i,v);}
	bool setArgumentCountIncludingThis(uint32_t n)
	{if(*m_walking)return false;auto f=view();return f&&f->setArgumentCountIncludingThis(n);}
	bool setCallSiteIndex(uint32_t n)
	{if(*m_walking)return false;m_header.callSiteIndex=n;return true;}
	bool setCodeBlock(CodeBlock* codeBlock)
	{
		if (*m_walking)
			return false;
		m_header.codeBlock = codeBlock;
		return true;
	}
	bool setZombieFrame(JSValue zombieCallee, CodeBlock* block)
	{
		if (*m_walking || !zombieCallee.isCell() || !block || !view())
			return false;
		// Keep the structural `this` slot and retire all other value slots.
		for (size_t i = 1; i < m_argumentCapacity; ++i)
			m_arguments[i] = EncodedJSValue::empty();
		m_header.argumentCountIncludingThis = 1;
		m_arguments[0] = EncodedJSValue::undefined();
		for (size_t i = 0; i < m_localCount; ++i)
			m_locals[i] = JSValue();
		m_header.callSiteIndex = UINT32_MAX;
		m_header.codeBlock = block;
		m_header.callee = zombieCallee;
		return true;
	}

	bool setCallee(JSValue value)
	{
		if (*m_walking || value.isNativeCallee())
			return false;
		m_header.callee = value;
		return true;
	}

	void setCallee(NativeCallee* native)
	{
		if (*m_walking)
			std::abort();
		if (!native) {
			m_header.callee = JSValue();
			return;
		}
		auto value = EncodedJSValue::tryNativeCallee(native);
		if (!value)
			std::abort();
		m_header.callee = *value;
	}
private:
	void commitArgumentReplacement(size_t count)
	{
		size_t includingThis = count + 1;
		for (size_t i = includingThis; i < argumentCountIncludingThis(); ++i)
			m_arguments[i] = EncodedJSValue::empty();
		m_header.argumentCountIncludingThis = static_cast<uint32_t>(includingThis);
	}

	// ArgList borrows the live argument prefix, excluding this. A borrow must
	// stay within the frame lifetime and its current argument count.
	std::span<const EncodedJSValue> argumentsForArgList() const
	{
		size_t count = argumentCountIncludingThis();
		if (!count || count > m_argumentCapacity)
			return {};
		return { m_arguments.get() + 1, count - 1 };
	}

	explicit CallFrame(const bool* walking):m_walking(walking){}
	static std::unique_ptr<CallFrame> allocate(const bool* walking, JSValue callee,
		std::span<const JSValue> arguments, size_t argumentCapacity, size_t locals,
		void (*pc)(), CodeBlock* code, uint32_t site)
	{
		if (callee.isNativeCallee() || arguments.empty() || arguments.size() > argumentCapacity
			|| argumentCapacity > UINT32_MAX || argumentCapacity > SIZE_MAX / sizeof(EncodedJSValue)
			|| locals > SIZE_MAX / sizeof(Register))
			return nullptr;

		std::unique_ptr<CallFrame> frame(new (std::nothrow) CallFrame(walking));
		if (!frame)
			return nullptr;
		frame->m_arguments.reset(new (std::nothrow) EncodedJSValue[argumentCapacity]);
		if (!frame->m_arguments)
			return nullptr;
		if (locals) {
			frame->m_locals.reset(new (std::nothrow) Register[locals]);
			if (!frame->m_locals)
				return nullptr;
		}
		frame->m_argumentCapacity = argumentCapacity;
		frame->m_localCount = locals;
		for (size_t i = 0; i < arguments.size(); ++i)
			frame->m_arguments[i] = JSValue::encode(arguments[i]);
		frame->m_header.callee = callee;
		frame->m_header.argumentCountIncludingThis = static_cast<uint32_t>(arguments.size());
		frame->m_header.returnPC = pc;
		frame->m_header.codeBlock = code;
		frame->m_header.callSiteIndex = site;
		return frame;
	}

	std::optional<PurecapCallFrameStorage> view() const
	{
		return PurecapCallFrameStorage::bind(m_header,
			{m_arguments.get(),m_argumentCapacity},{m_locals.get(),m_localCount});
	}
	bool valid() const
	{
		auto expected=m_ownedCaller?&m_ownedCaller->m_header:nullptr;
		return __builtin_cheri_equal_exact(m_header.callerFrame,expected)&&view().has_value();
	}
	// Mutators are checked above; the storage-view API is internally mutable.
	mutable PurecapCallFrameHeader m_header;
	std::unique_ptr<EncodedJSValue[]> m_arguments;
	std::unique_ptr<Register[]> m_locals;
	size_t m_argumentCapacity {0},m_localCount {0};
	const bool* m_walking;
	PurecapFrameStack* m_owner { nullptr };
	bool m_isVarargsReservation { false };
	std::unique_ptr<CallFrame> m_ownedCaller;
};

enum class PurecapWalkResult { Complete, Stopped, InvalidFrame, Reentrant };
class PurecapFrameStack final {
	friend class StackVisitor;
	friend class CallFrame;
public:
	explicit PurecapFrameStack(CallFrame** publishedTop = nullptr)
		: m_publishedTop(publishedTop)
	{
		if (m_publishedTop && *m_publishedTop)
			std::abort();
	}
	PurecapFrameStack(const PurecapFrameStack&)=delete;
	PurecapFrameStack& operator=(const PurecapFrameStack&)=delete;
	PurecapFrameStack(PurecapFrameStack&&)=delete;
	PurecapFrameStack& operator=(PurecapFrameStack&&)=delete;
	~PurecapFrameStack()
	{
		if (m_walking)
			std::abort();
		m_pendingCallee.reset();
		while (pop()) { }
	}
	CallFrame* top(){return m_top.get();}
	const CallFrame* top() const{return m_top.get();}
	size_t size() const{return m_depth;}
	bool push(JSValue callee, std::span<const JSValue> args, size_t locals,
		void (*pc)() = nullptr, CodeBlock* code = nullptr, uint32_t site = UINT32_MAX)
	{
		if (m_walking || m_pendingCallee || m_depth == SIZE_MAX)
			return false;
		auto frame = CallFrame::allocate(&m_walking, callee, args, args.size(), locals, pc, code, site);
		if (!frame)
			return false;
		activate(std::move(frame));
		return true;
	}

	bool pushEntry(JSValue callee, JSValue thisValue, std::span<const EncodedJSValue> arguments,
		size_t argumentCapacityIncludingThis, size_t locals, CodeBlock* code)
	{
		if (m_top || m_pendingCallee || m_walking || arguments.size() >= argumentCapacityIncludingThis)
			return false;
		auto frame = CallFrame::allocate(&m_walking, callee, { &thisValue, 1 },
			argumentCapacityIncludingThis, locals, nullptr, code, UINT32_MAX);
		if (!frame)
			return false;
		for (size_t i = 0; i < arguments.size(); ++i)
			frame->m_arguments[i + 1] = arguments[i];
		frame->commitArgumentReplacement(arguments.size());
		activate(std::move(frame));
		return true;
	}

	// The returned frame is owned by this stack. It becomes active only on
	// commit and its address becomes invalid if the reservation is discarded.
	CallFrame* reserveCallee(JSValue callee, size_t argumentCapacityIncludingThis, size_t locals,
		void (*pc)() = nullptr, CodeBlock* code = nullptr, uint32_t site = UINT32_MAX)
	{
		if (m_walking || !m_top || m_pendingCallee || m_depth == SIZE_MAX)
			return nullptr;
		JSValue thisValue = jsUndefined();
		m_pendingCallee = CallFrame::allocate(&m_walking, callee, { &thisValue, 1 },
			argumentCapacityIncludingThis, locals, pc, code, site);
		return m_pendingCallee.get();
	}

	bool commitCallee()
	{
		if (m_walking || !m_pendingCallee || !m_pendingCallee->valid())
			return false;
		activate(std::move(m_pendingCallee));
		return true;
	}

	bool discardCallee()
	{
		if (m_walking || !m_pendingCallee)
			return false;
		m_pendingCallee.reset();
		return true;
	}

	bool pop()
	{
		if (m_walking || m_pendingCallee || !m_top)
			return false;
		auto retired = std::move(m_top);
		m_top = std::move(retired->m_ownedCaller);
		if (m_publishedTop)
			*m_publishedTop = m_top.get();
		--m_depth;
		return true;
	}

	// A regular walk reports execution frames. Value-root walks additionally
	// visit the pending frame after the live chain, at depth size().
	template<class Visitor> PurecapWalkResult walk(Visitor&& visitor)
	{
		return walkFrames(visitor, false);
	}

private:
	void activate(std::unique_ptr<CallFrame> frame)
	{
		frame->m_owner = this;
		frame->m_header.callerFrame = m_top ? &m_top->m_header : nullptr;
		frame->m_ownedCaller = std::move(m_top);
		m_top = std::move(frame);
		++m_depth;
		if (m_publishedTop)
			*m_publishedTop = m_top.get();
	}

	template<class Visitor> PurecapWalkResult walkFrames(Visitor& visitor, bool includePendingCallee)
	{
		if (m_walking)
			return PurecapWalkResult::Reentrant;
		struct Reset { bool& flag; ~Reset() { flag = false; } } reset { m_walking };
		m_walking = true;
		size_t index = 0;
		for (auto* frame = m_top.get(); frame; frame = frame->m_ownedCaller.get()) {
			if (index >= m_depth || !frame->valid())
				return PurecapWalkResult::InvalidFrame;
			if (!visitor(static_cast<const CallFrame&>(*frame), index++))
				return PurecapWalkResult::Stopped;
		}
		if (index != m_depth)
			return PurecapWalkResult::InvalidFrame;
		if (includePendingCallee && m_pendingCallee) {
			if (!m_pendingCallee->valid())
				return PurecapWalkResult::InvalidFrame;
			if (!visitor(static_cast<const CallFrame&>(*m_pendingCallee), index))
				return PurecapWalkResult::Stopped;
		}
		return PurecapWalkResult::Complete;
	}
	CallFrame** m_publishedTop;
	bool m_walking {false};
	std::unique_ptr<CallFrame> m_top;
	std::unique_ptr<CallFrame> m_pendingCallee;
	size_t m_depth {0};
};

inline CallFrame* CallFrame::reserveVarargsCallee(size_t argumentCapacityIncludingThis)
{
	if (!m_owner || m_owner->top() != this || *m_walking || !argumentCapacityIncludingThis)
		return nullptr;
	if (auto* pending = m_owner->m_pendingCallee.get())
		return pending->m_isVarargsReservation && pending->argumentCapacityIncludingThis() == argumentCapacityIncludingThis ? pending : nullptr;
	auto* pending = m_owner->reserveCallee(jsUndefined(), argumentCapacityIncludingThis, 0);
	if (pending)
		pending->m_isVarargsReservation = true;
	return pending;
}

inline JSObject* PurecapArgumentValue::getObject() const { return m_value.getObject(); }

}
