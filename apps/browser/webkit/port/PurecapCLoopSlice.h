#pragma once

#include "PurecapBytecodeOperand.h"
#include "PurecapPagePoll.h"
#include "PurecapStackVisitor.h"
#include "ProtoCallFrame.h"
#include <wtf/SpiceOSStackSnapshot.h>
#include <wtf/Vector.h>
#include "Bytecodes.h"
#include <algorithm>
#include <array>
#include <bit>
#include <cmath>
#include <limits>

namespace JSC::LLInt {

static_assert(NUMBER_OF_BYTECODE_IDS <= 256);

enum class PurecapOpcode : uint8_t {
#define SPICEOS_BYTECODE_ID(name, length) name,
	FOR_EACH_BYTECODE_ID(SPICEOS_BYTECODE_ID)
#undef SPICEOS_BYTECODE_ID
};

enum class PurecapExecutionStatus { 
	Returned, 
	FrameUnavailable, 
	Truncated, 
	UnsupportedOpcode, 
	InvalidOperand, 
	UnsupportedValueType, 
	MissingReturn,
	InvalidBranchTarget,
	InstructionLimit,
	Interrupted,
	CallFailed,
	Threw,
	InvalidExceptionHandler,
	ExceptionUnavailable,
	CallDepthLimit
};

struct PurecapExecutionResult {
	PurecapExecutionStatus status;
	size_t offset;
	// Returned values and uncaught thrown values share the payload field.
	std::optional<JSValue> value;
	// The offset belongs to the failing frame, which may be a nested call.
	std::optional<PurecapOpcode> unsupportedOpcode { };
};

struct PurecapOutOfLineJump {
	size_t instructionOffset;
	int32_t displacement;
};

struct PurecapConstantRoots {
	std::span<const Register> values;
	const PurecapConstantRoots* caller { nullptr };
};

// Valid only during the safepoint callback. The view can enumerate roots but
// cannot update them or expose the interpreter's mutable frame slots.
class PurecapExecutionRoots final {
public:
	PurecapExecutionRoots(PurecapFrameStack& stack, const PurecapConstantRoots& constants)
		: m_stack(stack)
		, m_constants(constants)
	{
	}
	PurecapExecutionRoots(const PurecapExecutionRoots&) = delete;
	PurecapExecutionRoots& operator=(const PurecapExecutionRoots&) = delete;

	template<class Visitor> PurecapWalkResult visit(Visitor&& visitor) const
	{
		auto result = StackVisitor::visitValueCells(m_stack, [&](JSCell* cell, const CallFrame&, size_t, StackVisitor::ValueSlot, size_t) 
		{
			return visitor(cell);
		});
		if (result != PurecapWalkResult::Complete)
			return result;
		for (auto* pool = &m_constants; pool; pool = pool->caller) 
		{
			for (const auto& constant : pool->values) 
			{
				if (auto* cell = JSValue::encode(constant.jsValue()).cellForTracing()) 
				{
					if (!visitor(cell))
						return PurecapWalkResult::Stopped;
				}
			}
		}
		return PurecapWalkResult::Complete;
	}

private:
	PurecapFrameStack& m_stack;
	const PurecapConstantRoots& m_constants;
};

struct PurecapSafepoint {
	// Return false to interrupt before executing the instruction at nextOffset.
	bool (*callback)(void* context, size_t nextOffset, const PurecapExecutionRoots&) { nullptr };
	void* context { nullptr };
};

// The embedding probe resolves the callee and may return no value on failure.
// The callee frame is valid only for the duration of the callback.
struct PurecapHostCall {
	std::optional<JSValue> (*callback)(void* context, const CallFrame&) { nullptr };
	void* context { nullptr };
};

struct PurecapExceptionHandler {
	size_t start;
	size_t end;
	size_t target;
};

// Only a linked CodeBlock can supply a lexical scope and identifier table.
struct PurecapPropertyAccess {
	void* context;
	size_t scopeLocal;
	JSCell* scope;
	JSValue (*access)(void*, size_t, PurecapOpcode, JSValue base, JSValue value);
	JSValue (*concatenate)(void*, const CallFrame&, int firstSlot, unsigned count) { nullptr };
	bool (*defineAccessor)(void*, size_t, PurecapOpcode, JSValue base, JSValue key, JSValue getter, JSValue setter) { nullptr };
	bool (*resolveAccessor)(void*, size_t, PurecapOpcode, JSValue base, JSValue* key, JSCell*& target) { nullptr };
	bool (*putByVal)(void*, size_t, PurecapOpcode, JSValue base, JSValue key, JSValue value) { nullptr };
	JSValue (*newArray)(void*, size_t, const CallFrame&, size_t firstLocal, unsigned count) { nullptr };
	JSValue (*newArrayWithSpread)(void*, size_t, const CallFrame&, size_t firstLocal, unsigned count) { nullptr };
	bool (*spreadArguments)(void*, size_t, const CallFrame&, size_t firstLocal, unsigned count, JSValue singleBuffer, Vector<JSValue, 8>&) { nullptr };
	bool (*cellToBoolean)(void*, JSValue) { nullptr };
	bool (*cellIsBigInt)(JSValue) { nullptr };
	std::optional<int32_t> (*switchOffset)(void*, PurecapOpcode, uint32_t tableIndex, JSValue) { nullptr };
};

struct PurecapBytecodeFunction {
	std::span<const uint8_t> code;
	std::span<const Register> constants;
	std::span<const PurecapOutOfLineJump> outOfLineJumps;
	size_t locals { 0 };
	size_t variables { 0 };
	std::span<const PurecapExceptionHandler> handlers { };
	size_t formalParametersIncludingThis { 0 };
	const PurecapPropertyAccess* properties { nullptr };
};

// Own the storage behind the function's spans until the child frame returns.
struct PurecapLinkedCode {
	Vector<Register> constants;
	Vector<PurecapOutOfLineJump> jumps;
	Vector<PurecapExceptionHandler> handlers;
	PurecapPropertyAccess properties { };
	PurecapBytecodeFunction function { };
};

struct PurecapBytecodeCalls {
	// Bodies and constant pools must remain alive for the whole dispatch.
	const PurecapBytecodeFunction* (*resolve)(void* context, JSCell*) { nullptr };
	void* context { nullptr };
	// op_catch needs both the internal exception and its JavaScript payload.
	// A finally handler may have rethrown the internal cell itself.
	JSCell* (*makeException)(void* context, JSValue& thrownValue) { nullptr };
	// A successful native lookup leaves the bytecode target empty.
	bool (*prepare)(void*, JSCell*, PurecapLinkedCode&, const PurecapBytecodeFunction*&) { nullptr };
	// Inspect without clearing. The caller may own the matching catch handler.
	std::optional<JSValue> (*pendingException)(void*) { nullptr };
	JSCell* (*createTDZError)(void*) { nullptr };
	// The linked VM raises TypeError when a call target is not callable.
	bool (*checkCallable)(void*, JSValue) { nullptr };
};

inline bool isPurecapExecutionValue(const std::optional<JSValue>& value)
{
	if (!value)
		return false;
	auto kind = JSValue::encode(*value).kind();
	return kind != EncodedJSValue::Kind::Empty && kind != EncodedJSValue::Kind::Deleted
		&& kind != EncodedJSValue::Kind::StrongFreeListLink
		&& kind != EncodedJSValue::Kind::Scribbled
		&& kind != EncodedJSValue::Kind::NativeCallee;
}

inline constexpr size_t purecapMaximumFrames = 16;

inline PurecapExecutionResult executePurecapFrame(PurecapFrameStack& stack,
	const PurecapBytecodeFunction& function, size_t& instructionBudget,
	PurecapSafepoint safepoint, PurecapHostCall hostCall, PurecapBytecodeCalls bytecodeCalls,
	const PurecapConstantRoots* callerConstants)
{
	auto [code, constants, outOfLineJumps, locals, variables, handlers, formalParametersIncludingThis, properties] = function;
	PageExecution execution(!callerConstants);
	const PurecapConstantRoots roots { constants, callerConstants };
	using Status = PurecapExecutionStatus;
	using Operand = PurecapBytecodeOperand;
	using Width = Operand::Width;
	using Opcode = PurecapOpcode;
	constexpr std::array<unsigned, NUMBER_OF_BYTECODE_IDS> lengths = {
#define SPICEOS_BYTECODE_LENGTH(name, length) length,
		FOR_EACH_BYTECODE_ID(SPICEOS_BYTECODE_LENGTH)
#undef SPICEOS_BYTECODE_LENGTH
	};
	static_assert(lengths[static_cast<unsigned>(Opcode::op_enter)] == 0);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_nop)] == 0);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jmp)] == 1);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jtrue)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jfalse)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_loop_hint)] == 0);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_check_traps)] == 0);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jless)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jbelow)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jbeloweq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_below)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_beloweq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jlesseq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jgreater)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jgreatereq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jnless)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jnlesseq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jngreater)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jngreatereq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_add)] == 5);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_sub)] == 5);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_mul)] == 5);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_div)] == 5);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_mod)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_pow)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_bitand)] == 5);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_bitor)] == 5);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_bitxor)] == 5);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_lshift)] == 4);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_rshift)] == 4);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_urshift)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_bitnot)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_inc)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_dec)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_negate)] == 4);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_to_number)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_to_numeric)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_unsigned)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_argument_count)] == 1);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_get_argument)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_not)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_eq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_neq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jeq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jneq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jstricteq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jnstricteq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_eq_null)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_neq_null)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jeq_null)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jneq_null)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_is_undefined_or_null)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_is_boolean)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_is_number)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_is_empty)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_typeof_is_undefined)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_typeof_is_object)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_typeof_is_function)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_is_object)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_is_callable)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_is_constructor)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jundefined_or_null)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_jnundefined_or_null)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_stricteq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_nstricteq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_less)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_lesseq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_greater)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_greatereq)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_mov)] == 2);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_ret)] == 1);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_throw)] == 1);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_catch)] == 3);
	static_assert(lengths[static_cast<unsigned>(Opcode::op_call)] == 6);

	// Match CodeBlock's instruction-offset keys with a sorted, unique table.
	for (size_t i = 0; i < outOfLineJumps.size(); ++i) {
		size_t offset = outOfLineJumps[i].instructionOffset;
		if (offset >= code.size() || (i && outOfLineJumps[i - 1].instructionOffset >= offset))
			return { Status::InvalidBranchTarget, offset, std::nullopt };
	}

	for (const auto& handler : handlers) {
		if (handler.start >= handler.end || handler.end > code.size() || handler.target >= code.size())
			return { Status::InvalidExceptionHandler, handler.target, std::nullopt };
	}

	if (variables > locals)
		return { Status::FrameUnavailable, 0, std::nullopt };
	auto& frame = *stack.top();
	if (!code.empty() && code.size() - 1 > (UINT32_MAX >> BytecodeIndex::checkpointShift))
		return { Status::FrameUnavailable, 0, std::nullopt };
	auto publishOffset = [&](size_t offset) {
		if (offset < code.size())
			frame.recordBytecodeOffset(offset);
	};
	auto pollSafepoint = [&](size_t nextOffset) {
		publishOffset(nextOffset);
		return !safepoint.callback || safepoint.callback(safepoint.context, nextOffset,
			PurecapExecutionRoots(stack, roots));
	};
	if (!code.empty() && instructionBudget && !pollSafepoint(0))
		return { Status::Interrupted, 0, std::nullopt };

	auto coerce = [&](size_t offset, Opcode operation, JSValue left, JSValue right) {
		PurecapFrameStack::CoercionScope scope(stack, instructionBudget, roots);
		return properties->access(properties->context, offset, operation, left, right);
	};

	auto truthiness = [&](JSValue value) -> std::optional<bool> {
		if (value.isCell()) {
			// Empty strings, zero BigInts and host objects need live VM metadata.
			if (!properties || !properties->cellToBoolean)
				return std::nullopt;
			return properties->cellToBoolean(properties->context, value);
		}
		if (value.isNumber()) {
			double number = value.asNumber();
			return number != 0.0 && !__builtin_isnan(number);
		}
		return value.isTrue();
	};

	auto numberToInt32 = [](double number) -> int32_t {
		uint64_t bits = std::bit_cast<uint64_t>(number);
		constexpr int fractionBits = 52;
		int exponent = static_cast<int>((bits >> fractionBits) & 0x7ff) - 1023;
		// Fractions below one truncate to zero. With at least 32 trailing
		// zero bits, the low word is zero. This also covers NaN and infinity.
		if (exponent < 0 || exponent >= fractionBits + 32)
			return 0;
		constexpr uint64_t implicitBit = uint64_t { 1 } << fractionBits;
		uint64_t significand = (bits & (implicitBit - 1)) | implicitBit;
		uint32_t magnitude = static_cast<uint32_t>(exponent < fractionBits
			? significand >> (fractionBits - exponent) : significand << (exponent - fractionBits));
		return static_cast<int32_t>(bits >> 63 ? 0u - magnitude : magnitude);
	};
	auto primitiveNumber = [](JSValue value) -> std::optional<double> {
		if (value.isNumber())
			return value.asNumber();
		if (value.isBoolean())
			return value.asBoolean() ? 1.0 : 0.0;
		if (value.isNull())
			return 0.0;
		if (value.isUndefined())
			return std::numeric_limits<double>::quiet_NaN();
		return std::nullopt;
	};

	auto equalValues = [&](size_t offset, JSValue left, JSValue right, bool loose) -> std::optional<bool> {
		// Cell comparisons need the VM for string contents, object identity
		// and the conversions performed by abstract equality.
		if (left.isCell() || right.isCell()) {
			if (!properties || !properties->access)
				return std::nullopt;
			auto operation = loose ? Opcode::op_eq : Opcode::op_stricteq;
			auto result = coerce(offset, operation, left, right);
			if (!result.isBoolean())
				return std::nullopt;
			return result.asBoolean();
		}
		if (left.isNumber() && right.isNumber())
			return left.asNumber() == right.asNumber();
		if (loose) {
			if (left.isUndefinedOrNull() && right.isUndefinedOrNull())
				return true;
			if ((left.isNumber() && right.isBoolean()) || (left.isBoolean() && right.isNumber()))
				return *primitiveNumber(left) == *primitiveNumber(right);
		}
		return left == right;
	};

	struct Instruction {
		Opcode opcode;
		Width width;
		size_t payload;
		size_t end;
	};
	auto decodeInstruction = [&](size_t pc, Status& failure) -> std::optional<Instruction> 
	{
		auto opcode = static_cast<Opcode>(code[pc++]);
		Width width = Width::Narrow;
		if (opcode == Opcode::op_wide16 || opcode == Opcode::op_wide32) 
		{
			width = opcode == Opcode::op_wide16 ? Width::Wide16 : Width::Wide32;
			if (pc == code.size()) 
			{
				failure = Status::Truncated;
				return std::nullopt;
			}
			opcode = static_cast<Opcode>(code[pc++]);
		}
		auto id = static_cast<unsigned>(opcode);
		if (id >= lengths.size() || opcode == Opcode::op_wide16 || opcode == Opcode::op_wide32) 
		{
			failure = Status::UnsupportedOpcode;
			return std::nullopt;
		}
		size_t payloadBytes = lengths[id] * static_cast<size_t>(width);
		if (payloadBytes > code.size() - pc) 
		{
			failure = Status::Truncated;
			return std::nullopt;
		}
		return Instruction { opcode, width, pc, pc + payloadBytes };
	};

	size_t pc = 0;
	std::optional<JSValue> pendingException;
	auto routeException = [&](PurecapExecutionResult thrown, size_t offset) -> std::optional<PurecapExecutionResult> {
		for (const auto& handler : handlers) {
			// Pinned CodeBlock tables list inner handlers first and use half-open ranges.
			if (offset < handler.start || offset >= handler.end)
				continue;
			size_t boundary = 0;
			Status failure;
			while (boundary < handler.target) {
				auto decoded = decodeInstruction(boundary, failure);
				if (!decoded)
					return PurecapExecutionResult { Status::InvalidExceptionHandler, handler.target, std::nullopt };
				boundary = decoded->end;
			}
			auto target = decodeInstruction(handler.target, failure);
			if (boundary != handler.target || !target || target->opcode != Opcode::op_catch)
				return PurecapExecutionResult { Status::InvalidExceptionHandler, handler.target, std::nullopt };
			pendingException = thrown.value;
			pc = handler.target;
			return std::nullopt;
		}
		return thrown;
	};

	// Failed callbacks may signal either a catchable JS exception or an
	// interpreter failure. Only the former can resume at a handler.
	auto callbackFailure = [&](size_t offset) -> std::optional<PurecapExecutionResult> {
		if (bytecodeCalls.pendingException) {
			if (auto thrown = bytecodeCalls.pendingException(bytecodeCalls.context))
				return routeException({ Status::Threw, offset, thrown }, offset);
		}
		return PurecapExecutionResult { Status::CallFailed, offset, std::nullopt };
	};

	auto validNumericResult = [&](JSValue result, bool allowBigInt) {
		// Only the linked VM can inspect the heap type of an opaque cell.
		return result.isNumber() || (allowBigInt && result.isCell() && properties
			&& properties->cellIsBigInt && properties->cellIsBigInt(result));
	};

	auto equalityFailure = [&](size_t offset) -> std::optional<PurecapExecutionResult> {
		if (!properties || !properties->access)
			return PurecapExecutionResult { Status::UnsupportedValueType, offset, std::nullopt };
		return callbackFailure(offset);
	};

	while (pc < code.size()) 
	{
		size_t start = pc;
		publishOffset(start);
		if (pagePoll && (!(instructionBudget & 255) || (!start && !callerConstants))
			&& !pagePoll(PagePoll::Check))
			return { Status::Interrupted, start, std::nullopt };
		if (!instructionBudget)
			return { Status::InstructionLimit, start, std::nullopt };
		--instructionBudget;
		Status decodeFailure;
		auto instruction = decodeInstruction(start, decodeFailure);
		if (!instruction)
			return { decodeFailure, start, std::nullopt };
		auto [opcode, width, payload, end] = *instruction;
		size_t operandBytes = static_cast<size_t>(width);
		pc = end;

		if (opcode == Opcode::op_enter) 
		{
			if (start || width != Width::Narrow)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			for (size_t i = 0; i < variables; ++i)
				frame.setLocal(i, jsUndefined());
			if (properties) {
				if (!properties->scope || properties->scopeLocal >= locals)
					return { Status::FrameUnavailable, start, std::nullopt };
				frame.setLocal(properties->scopeLocal, JSValue(properties->scope));
			}
			continue;
		}
		if (opcode == Opcode::op_nop || opcode == Opcode::op_loop_hint)
			continue;

		if (opcode == Opcode::op_check_traps) {
			if (!pollSafepoint(start))
				return { Status::Interrupted, start, std::nullopt };
			continue;
		}

		if (opcode == Opcode::op_check_tdz) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_check_tdz)] == 1);
			auto source = Operand::decode(code.subspan(payload, operandBytes), width);
			auto value = source ? source->read(frame, constants) : std::nullopt;
			if (isPurecapExecutionValue(value))
				continue;
			if (!value || !value->isEmpty())
				return { Status::InvalidOperand, start, std::nullopt };
			auto* error = bytecodeCalls.createTDZError ? bytecodeCalls.createTDZError(bytecodeCalls.context) : nullptr;
			auto encoded = EncodedJSValue::tryCell(error);
			if (!encoded)
				return { Status::ExceptionUnavailable, start, std::nullopt };
			if (auto failure = routeException({ Status::Threw, start, JSValue::decode(*encoded) }, start))
				return *failure;
			continue;
		}

		if (opcode == Opcode::op_catch) {
			if (!pendingException)
				return { Status::InvalidExceptionHandler, start, std::nullopt };
			auto exception = Operand::decode(code.subspan(payload, operandBytes), width);
			auto thrownValue = Operand::decode(code.subspan(payload + operandBytes, operandBytes), width);
			auto exceptionSlot = exception ? exception->frameSlot() : std::nullopt;
			auto thrownValueSlot = thrownValue ? thrownValue->frameSlot() : std::nullopt;
			if (!exceptionSlot || !thrownValueSlot
				|| !frame.canWriteValueRegister(*exceptionSlot) || !frame.canWriteValueRegister(*thrownValueSlot))
				return { Status::InvalidOperand, start, std::nullopt };
			auto* cell = bytecodeCalls.makeException ? bytecodeCalls.makeException(bytecodeCalls.context, *pendingException) : nullptr;
			auto encoded = EncodedJSValue::tryCell(cell);
			if (!encoded || !isPurecapExecutionValue(pendingException))
				return { Status::ExceptionUnavailable, start, std::nullopt };
			if (!frame.writeCatchRegisters(*exceptionSlot, *thrownValueSlot, JSValue::decode(*encoded), *pendingException))
				return { Status::InvalidOperand, start, std::nullopt };
			pendingException.reset();
			continue;
		}

		auto operandAt = [&](size_t index) { return code.subspan(payload + index * operandBytes, operandBytes); };
		auto unsignedOperand = [&](size_t index) {
			uint32_t value = 0;
			for (size_t i = 0; i < operandBytes; ++i)
				value |= static_cast<uint32_t>(operandAt(index)[i]) << (i * 8);
			return value;
		};

		if (opcode == Opcode::op_new_object) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_new_object)] == 3);
			if (!properties || !properties->access)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			auto dst = Operand::decode(operandAt(0), width);
			if (!dst || !dst->canWrite(frame))
				return { Status::InvalidOperand, start, std::nullopt };
			// The linked allocation profile supplies the structure and inline capacity.
			auto object = properties->access(properties->context, start, opcode, jsUndefined(), jsUndefined());
			if (!object.isCell())
				return { Status::CallFailed, start, std::nullopt };
			if (!dst->write(frame, object))
				return { Status::InvalidOperand, start, std::nullopt };
			continue;
		}

		if (opcode == Opcode::op_new_array || opcode == Opcode::op_new_array_with_spread) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_new_array_with_spread)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_new_array)] == 5);
			bool spread = opcode == Opcode::op_new_array_with_spread;
			auto allocate = properties ? (spread ? properties->newArrayWithSpread : properties->newArray) : nullptr;
			if (!allocate)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			auto dst = Operand::decode(operandAt(0), width);
			if (!dst || !dst->canWrite(frame))
				return { Status::InvalidOperand, start, std::nullopt };
			unsigned count = unsignedOperand(2);
			if (spread && !count)
				return { Status::InvalidOperand, start, std::nullopt };
			size_t firstLocal = 0;
			// Empty literals carry a placeholder argv and read no registers.
			if (count) {
				auto src = Operand::decode(operandAt(1), width);
				auto slot = src ? src->frameSlot() : std::nullopt;
				if (!slot || *slot >= 0)
					return { Status::InvalidOperand, start, std::nullopt };
				firstLocal = static_cast<size_t>(-1 - *slot);
				if (firstLocal >= frame.localCount() || count > frame.localCount() - firstLocal)
					return { Status::InvalidOperand, start, std::nullopt };
			}
			auto result = allocate(properties->context, start, frame, firstLocal, count);
			if (!result.isCell())
				return { Status::CallFailed, start, std::nullopt };
			if (!dst->write(frame, result))
				return { Status::InvalidOperand, start, std::nullopt };
			continue;
		}

		if (opcode == Opcode::op_strcat) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_strcat)] == 3);
			if (!properties || !properties->concatenate)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			auto dst = Operand::decode(code.subspan(payload, operandBytes), width);
			auto src = Operand::decode(code.subspan(payload + operandBytes, operandBytes), width);
			auto slot = src ? src->frameSlot() : std::nullopt;
			auto count = Operand::decodeSigned(code.subspan(payload + 2 * operandBytes, operandBytes), width);
			if (!dst || !dst->canWrite(frame) || !slot || *slot >= 0 || !count || *count <= 0)
				return { Status::InvalidOperand, start, std::nullopt };
			auto firstLocal = static_cast<size_t>(-1 - *slot);
			if (firstLocal >= frame.localCount() || static_cast<size_t>(*count) > frame.localCount() - firstLocal)
				return { Status::InvalidOperand, start, std::nullopt };
			JSValue result;
			{
				PurecapFrameStack::CoercionScope scope(stack, instructionBudget, roots);
				result = properties->concatenate(properties->context, frame, *slot, *count);
			}
			if (bytecodeCalls.pendingException) {
				if (auto thrown = bytecodeCalls.pendingException(bytecodeCalls.context)) {
					if (auto failure = routeException({ Status::Threw, start, thrown }, start))
						return *failure;
					continue;
				}
			}
			if (!result.isCell())
				return { Status::CallFailed, start, std::nullopt };
			if (!dst->write(frame, result))
				return { Status::InvalidOperand, start, std::nullopt };
			continue;
		}

		JSCell* accessor = nullptr;
		JSValue accessorBase;
		JSValue setterValue;
		if (opcode == Opcode::op_put_by_val || opcode == Opcode::op_put_by_val_direct) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_by_val_direct)] == 5);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_by_val)] == 5);
			if (!properties || !properties->putByVal)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			auto read = [&](size_t i) {
				auto operand = Operand::decode(code.subspan(payload + i * operandBytes, operandBytes), width);
				return operand ? operand->read(frame, constants) : std::nullopt;
			};
			auto base = read(0);
			auto key = read(1);
			auto value = read(2);
			if (!isPurecapExecutionValue(base) || !isPurecapExecutionValue(key) || !isPurecapExecutionValue(value))
				return { Status::InvalidOperand, start, std::nullopt };
			// A computed setter may convert the key during lookup or during the write.
			PurecapFrameStack::CoercionScope scope(stack, instructionBudget, roots);
			if (opcode == Opcode::op_put_by_val && properties->resolveAccessor
				&& !properties->resolveAccessor(properties->context, start, opcode, *base, &*key, accessor)) {
				if (auto failure = callbackFailure(start))
					return *failure;
				continue;
			}
			if (!accessor) {
				if (!properties->putByVal(properties->context, start, opcode, *base, *key, *value)) {
					if (auto failure = callbackFailure(start))
						return *failure;
				}
				continue;
			}
			accessorBase = *base;
			setterValue = *value;
		}

		if (opcode == Opcode::op_set_function_name) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_set_function_name)] == 2);
			if (!properties || !properties->access)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			auto dst = Operand::decode(operandAt(0), width);
			auto src = Operand::decode(operandAt(1), width);
			auto function = dst ? dst->read(frame, constants) : std::nullopt;
			auto name = src ? src->read(frame, constants) : std::nullopt;
			if (!isPurecapExecutionValue(function) || !function->isCell() || !isPurecapExecutionValue(name))
				return { Status::InvalidOperand, start, std::nullopt };
			if (!isPurecapExecutionValue(properties->access(properties->context, start, opcode, *function, *name)))
				return { Status::CallFailed, start, std::nullopt };
			continue;
		}

		bool computedAccessor = opcode == Opcode::op_put_getter_by_val || opcode == Opcode::op_put_setter_by_val;
		if (computedAccessor || opcode == Opcode::op_put_getter_by_id || opcode == Opcode::op_put_setter_by_id || opcode == Opcode::op_put_getter_setter_by_id) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_getter_by_val)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_setter_by_val)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_getter_by_id)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_setter_by_id)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_getter_setter_by_id)] == 5);
			if (!properties || !properties->defineAccessor)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			auto read = [&](size_t index) {
				auto operand = Operand::decode(operandAt(index), width);
				return operand ? operand->read(frame, constants) : std::nullopt;
			};
			auto base = read(0);
			auto key = computedAccessor ? read(1) : std::optional<JSValue>(jsUndefined());
			if (!isPurecapExecutionValue(key))
				return { Status::InvalidOperand, start, std::nullopt };
			auto first = read(3);
			auto second = opcode == Opcode::op_put_getter_setter_by_id ? read(4) : std::optional<JSValue>(jsUndefined());
			if (!isPurecapExecutionValue(base) || !base->isCell() || !isPurecapExecutionValue(first) || !isPurecapExecutionValue(second))
				return { Status::InvalidOperand, start, std::nullopt };
			if (opcode == Opcode::op_put_setter_by_id || opcode == Opcode::op_put_setter_by_val)
				std::swap(first, second);
			if ((!first->isCell() && !first->isUndefined()) || (!second->isCell() && !second->isUndefined())
				|| (first->isUndefined() && second->isUndefined()))
				return { Status::InvalidOperand, start, std::nullopt };
			if (!properties->defineAccessor(properties->context, start, opcode, *base, *key, *first, *second))
				return { Status::CallFailed, start, std::nullopt };
			continue;
		}

		// Standalone frames can classify primitives without a VM. Linked
		// code uses JSC metadata for callable objects and host objects.
		bool createsFunction = opcode == Opcode::op_new_func || opcode == Opcode::op_new_func_exp;
		bool linkedTypeTest = properties && properties->access && (opcode == Opcode::op_typeof_is_object
			|| opcode == Opcode::op_typeof_is_function || opcode == Opcode::op_typeof_is_undefined
			|| opcode == Opcode::op_is_object || opcode == Opcode::op_is_callable || opcode == Opcode::op_is_constructor);
		if (opcode == Opcode::op_typeof || opcode == Opcode::op_is_cell_with_type || linkedTypeTest
			|| opcode == Opcode::op_resolve_scope || opcode == Opcode::op_get_from_scope
			|| opcode == Opcode::op_instanceof || opcode == Opcode::op_in_by_id || opcode == Opcode::op_in_by_val
			|| opcode == Opcode::op_del_by_id || opcode == Opcode::op_del_by_val
			|| opcode == Opcode::op_get_by_val || opcode == Opcode::op_get_by_id || opcode == Opcode::op_put_by_id
			|| createsFunction || opcode == Opcode::op_to_this
			|| opcode == Opcode::op_put_to_scope || opcode == Opcode::op_to_string
			|| opcode == Opcode::op_to_property_key || opcode == Opcode::op_to_property_key_or_number
			|| opcode == Opcode::op_to_primitive || opcode == Opcode::op_create_lexical_environment
			|| opcode == Opcode::op_new_reg_exp || opcode == Opcode::op_get_parent_scope || opcode == Opcode::op_new_array_buffer || opcode == Opcode::op_spread) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_spread)] == 2);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_new_reg_exp)] == 2);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_new_array_buffer)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_create_lexical_environment)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_get_parent_scope)] == 2);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_typeof)] == 2);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_is_cell_with_type)] == 3);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_to_string)] == 2);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_to_primitive)] == 2);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_to_property_key)] == 2);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_to_property_key_or_number)] == 2);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_to_scope)] == 7);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_new_func)] == 3);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_new_func_exp)] == 3);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_to_this)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_resolve_scope)] == 6);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_get_from_scope)] == 8);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_instanceof)] == 7);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_in_by_id)] == 3);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_in_by_val)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_del_by_id)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_del_by_val)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_get_by_val)] == 5);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_get_by_id)] == 5);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_put_by_id)] == 5);
			if (!properties || !properties->access)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			auto operand = [&](size_t i) {
				return Operand::decode(code.subspan(payload + i * operandBytes, operandBytes), width);
			};
			bool store = opcode == Opcode::op_put_by_id || opcode == Opcode::op_put_to_scope;
			auto first = operand(0);
			auto source = (store || opcode == Opcode::op_to_this) ? first : operand(1);
			auto base = source ? source->read(frame, constants) : std::nullopt;
			if (!isPurecapExecutionValue(base) || (!store && (!first || !first->canWrite(frame))))
				return { Status::InvalidOperand, start, std::nullopt };
			if (createsFunction && !base->isCell())
				return { Status::InvalidOperand, start, std::nullopt };
			if ((opcode == Opcode::op_new_array_buffer || opcode == Opcode::op_new_reg_exp)
				&& (source->frameSlot() || !base->isCell()))
				return { Status::InvalidOperand, start, std::nullopt };
			JSValue value = jsUndefined();
			if (opcode == Opcode::op_instanceof) {
				// JSC reserves a temporary for the hasInstance/prototype checkpoints.
				// The synchronous helper handles both lookups without spilling it.
				auto scratch = operand(3);
				if (!scratch || scratch->frameSlot().value_or(0) >= 0 || !scratch->canWrite(frame))
					return { Status::InvalidOperand, start, std::nullopt };
			}
			if (store || opcode == Opcode::op_instanceof || opcode == Opcode::op_get_by_val || opcode == Opcode::op_in_by_val || opcode == Opcode::op_del_by_val) {
				auto input = operand(2);
				auto data = input ? input->read(frame, constants) : std::nullopt;
				if (!isPurecapExecutionValue(data))
					return { Status::InvalidOperand, start, std::nullopt };
				value = *data;
			}
			// Conversion can call JavaScript before accessor resolution finishes.
			std::optional<PurecapFrameStack::CoercionScope> conversion;
			if (opcode == Opcode::op_instanceof || opcode == Opcode::op_to_string || opcode == Opcode::op_to_primitive
				|| opcode == Opcode::op_to_property_key || opcode == Opcode::op_to_property_key_or_number
				|| opcode == Opcode::op_get_by_val || opcode == Opcode::op_in_by_val || opcode == Opcode::op_del_by_val)
				conversion.emplace(stack, instructionBudget, roots);
			// A JavaScript accessor must share the caller's stack and instruction budget.
			if (properties->resolveAccessor && (opcode == Opcode::op_get_by_id || opcode == Opcode::op_put_by_id || opcode == Opcode::op_get_by_val)
				&& !properties->resolveAccessor(properties->context, start, opcode, *base, opcode == Opcode::op_get_by_val ? &value : nullptr, accessor)) {
				if (auto failure = callbackFailure(start))
					return *failure;
				continue;
			}
			if (!accessor) {
				auto result = properties->access(properties->context, start, opcode, *base, value);
				if (bytecodeCalls.pendingException) {
					if (auto thrown = bytecodeCalls.pendingException(bytecodeCalls.context)) {
						if (auto failure = routeException({ Status::Threw, start, thrown }, start))
							return *failure;
						continue;
					}
				}
				if (!isPurecapExecutionValue(result) || ((createsFunction || opcode == Opcode::op_new_reg_exp) && !result.isCell())
					|| ((linkedTypeTest || opcode == Opcode::op_instanceof) && !result.isBoolean()))
					return { Status::CallFailed, start, std::nullopt };
				if (!store && !first->write(frame, result))
					return { Status::InvalidOperand, start, std::nullopt };
				continue;
			}
			accessorBase = *base;
			setterValue = value;
		}

		bool ignoreResult = opcode == Opcode::op_call_ignore_result;
		if (accessor || ignoreResult || opcode == Opcode::op_call || opcode == Opcode::op_call_varargs || opcode == Opcode::op_call_varargs_with_spread) {
			static_assert(lengths[static_cast<unsigned>(Opcode::op_call_ignore_result)] == 4);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_call_varargs)] == 8);
			static_assert(lengths[static_cast<unsigned>(Opcode::op_call_varargs_with_spread)] == 9);
			if (!hostCall.callback && !bytecodeCalls.resolve && !bytecodeCalls.prepare)
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
			// A call used as a statement omits the destination register.
			unsigned calleeIndex = ignoreResult ? 0 : 1;
			auto destination = ignoreResult ? std::nullopt : Operand::decode(operandAt(0), width);
			auto source = Operand::decode(operandAt(calleeIndex), width);
			auto callee = accessor ? std::optional<JSValue>(JSValue(accessor)) : (source ? source->read(frame, constants) : std::nullopt);
			bool setter = accessor && (opcode == Opcode::op_put_by_id || opcode == Opcode::op_put_by_val);
			if ((!ignoreResult && !setter && (!destination || !destination->canWrite(frame))) || !isPurecapExecutionValue(callee))
				return { Status::InvalidOperand, start, std::nullopt };
			uint32_t argc;
			int64_t thisSlot = 0;
			std::optional<JSValue> receiver;
			Vector<JSValue, 8> arguments;
			if (accessor) {
				receiver = accessorBase;
				argc = setter ? 2 : 1;
			} else if (opcode == Opcode::op_call || ignoreResult) {
				argc = unsignedOperand(calleeIndex + 1);
				thisSlot = CallFrame::thisArgumentOffset() - static_cast<int64_t>(unsignedOperand(calleeIndex + 2));
				if (!argc || thisSlot < INT32_MIN || thisSlot >= 0
					|| thisSlot + argc > 0 || static_cast<uint64_t>(-thisSlot) > frame.localCount())
					return { Status::InvalidOperand, start, std::nullopt };
			} else {
				if (!properties || !properties->spreadArguments)
					return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
				auto thisOperand = Operand::decode(operandAt(2), width);
				receiver = thisOperand ? thisOperand->read(frame, constants) : std::nullopt;
				if (!isPurecapExecutionValue(receiver))
					return { Status::InvalidOperand, start, std::nullopt };
				// firstFree describes the native stack. Managed callees reserve their own storage.
				size_t firstLocal = 0;
				unsigned count = 0;
				JSValue buffer;
				if (opcode == Opcode::op_call_varargs) {
					auto input = Operand::decode(operandAt(3), width);
					auto value = input ? input->read(frame, constants) : std::nullopt;
					if (!isPurecapExecutionValue(value) || !value->isCell() || unsignedOperand(5))
						return { Status::InvalidOperand, start, std::nullopt };
					buffer = *value;
				} else {
					auto input = Operand::decode(operandAt(4), width);
					auto slot = input ? input->frameSlot() : std::nullopt;
					count = unsignedOperand(5);
					if (!slot || *slot >= 0 || !count)
						return { Status::InvalidOperand, start, std::nullopt };
					firstLocal = static_cast<size_t>(-1 - *slot);
					if (firstLocal >= frame.localCount() || count > frame.localCount() - firstLocal)
						return { Status::InvalidOperand, start, std::nullopt };
				}
				if (!properties->spreadArguments(properties->context, start, frame, firstLocal, count, buffer, arguments)
					|| arguments.size() >= UINT32_MAX)
					return { Status::CallFailed, start, std::nullopt };
				argc = static_cast<uint32_t>(arguments.size()) + 1;
			}
			if (bytecodeCalls.checkCallable && !bytecodeCalls.checkCallable(bytecodeCalls.context, *callee)) {
				if (auto failure = callbackFailure(start))
					return *failure;
				continue;
			}
			if (!callee->isCell())
				return { Status::UnsupportedValueType, start, std::nullopt };

			if (stack.size() >= purecapMaximumFrames)
				return { Status::CallDepthLimit, start, std::nullopt };

			auto* target = bytecodeCalls.resolve ? bytecodeCalls.resolve(bytecodeCalls.context, callee->asCell()) : nullptr;
			PurecapLinkedCode linked;
			if (!target && bytecodeCalls.prepare && !bytecodeCalls.prepare(bytecodeCalls.context, callee->asCell(), linked, target)) {
				if (auto failure = callbackFailure(start))
					return *failure;
				continue;
			}
			if (!target && !hostCall.callback)
				return { Status::CallFailed, start, std::nullopt };
			size_t capacity = target ? std::max<size_t>(argc, target->formalParametersIncludingThis) : argc;
			auto* pending = stack.reserveCallee(*callee, capacity, target ? target->locals : 0);
			if (!pending)
				return { Status::FrameUnavailable, start, std::nullopt };
			pending->setArgumentCountIncludingThis(argc);
			for (uint32_t i = 0; i < argc; ++i) {
				auto value = receiver ? (i ? std::optional<JSValue>(setter ? setterValue : arguments[i - 1]) : receiver)
					: frame.readValueRegister(static_cast<int>(thisSlot + i));
				if (!isPurecapExecutionValue(value)) {
					stack.discardCallee();
					return { Status::InvalidOperand, start, std::nullopt };
				}
				if (i)
					pending->setArgument(i - 1, *value);
				else
					pending->setThisValue(*value);
			}
			if (!stack.commitCallee())
				return { Status::FrameUnavailable, start, std::nullopt };
			PurecapExecutionResult result { Status::Interrupted, start, std::nullopt };
			if (target)
				result = executePurecapFrame(stack, *target, instructionBudget, safepoint, hostCall, bytecodeCalls, &roots);
			else if (pollSafepoint(start)) {
				result.value = hostCall.callback(hostCall.context, *pending);
				result.status = Status::Returned;
			}
			stack.pop();
			// Restore the caller before transferring control to its catch block.
			if (!target && result.status == Status::Returned && bytecodeCalls.pendingException) {
				if (auto thrown = bytecodeCalls.pendingException(bytecodeCalls.context))
					result = { Status::Threw, start, thrown };
			}
			if (result.status == Status::Threw) {
				if (auto failure = routeException(result, start))
					return *failure;
				continue;
			}
			if (result.status != Status::Returned)
				return result;
			if (!isPurecapExecutionValue(result.value))
				return { Status::CallFailed, start, std::nullopt };
			if (!ignoreResult && !setter && !destination->write(frame, *result.value))
				return { Status::InvalidOperand, start, std::nullopt };
			continue;
		}

		bool (*compareNumbers)(double, double) = nullptr;
		Opcode relationalOp = Opcode::op_less;
		bool negatedRelational = false;
		bool relationalBranch = true;
		switch (opcode) {
		case Opcode::op_less:
			relationalBranch = false;
			[[fallthrough]];
		case Opcode::op_jless:
			relationalOp = Opcode::op_less;
			compareNumbers = [](double left, double right) { return left < right; };
			break;
		case Opcode::op_lesseq:
			relationalBranch = false;
			[[fallthrough]];
		case Opcode::op_jlesseq:
			relationalOp = Opcode::op_lesseq;
			compareNumbers = [](double left, double right) { return left <= right; };
			break;
		case Opcode::op_greater:
			relationalBranch = false;
			[[fallthrough]];
		case Opcode::op_jgreater:
			relationalOp = Opcode::op_greater;
			compareNumbers = [](double left, double right) { return left > right; };
			break;
		case Opcode::op_greatereq:
			relationalBranch = false;
			[[fallthrough]];
		case Opcode::op_jgreatereq:
			relationalOp = Opcode::op_greatereq;
			compareNumbers = [](double left, double right) { return left >= right; };
			break;
		case Opcode::op_jnless:
			relationalOp = Opcode::op_less;
			negatedRelational = true;
			compareNumbers = [](double left, double right) { return !(left < right); };
			break;
		case Opcode::op_jnlesseq:
			relationalOp = Opcode::op_lesseq;
			negatedRelational = true;
			compareNumbers = [](double left, double right) { return !(left <= right); };
			break;
		case Opcode::op_jngreater:
			relationalOp = Opcode::op_greater;
			negatedRelational = true;
			compareNumbers = [](double left, double right) { return !(left > right); };
			break;
		case Opcode::op_jngreatereq:
			relationalOp = Opcode::op_greatereq;
			negatedRelational = true;
			compareNumbers = [](double left, double right) { return !(left >= right); };
			break;
		default:
			break;
		}
		bool unsignedBranch = opcode == Opcode::op_jbelow || opcode == Opcode::op_jbeloweq;
		bool unsignedComparison = unsignedBranch || opcode == Opcode::op_below || opcode == Opcode::op_beloweq;
		auto compare = [&](size_t offset, JSValue left, JSValue right) -> std::optional<bool> {
			if (unsignedComparison) {
				if (!left.isInt32() || !right.isInt32())
					return std::nullopt;
				auto lhs = static_cast<uint32_t>(left.asInt32());
				auto rhs = static_cast<uint32_t>(right.asInt32());
				bool inclusive = opcode == Opcode::op_beloweq || opcode == Opcode::op_jbeloweq;
				return inclusive ? lhs <= rhs : lhs < rhs;
			}
			// Cell operands need the VM for string ordering, BigInt comparison
			// and left-to-right primitive coercion.
			if (left.isCell() || right.isCell()) {
				if (!properties || !properties->access)
					return std::nullopt;
				auto result = coerce(offset, relationalOp, left, right);
				if (!result.isBoolean())
					return std::nullopt;
				return negatedRelational ? !result.asBoolean() : result.asBoolean();
			}
			auto lhs = primitiveNumber(left);
			auto rhs = primitiveNumber(right);
			if (!lhs || !rhs)
				return std::nullopt;
			return compareNumbers(*lhs, *rhs);
		};
		bool strictEqualityBranch = opcode == Opcode::op_jstricteq || opcode == Opcode::op_jnstricteq;
		bool equalityBranch = strictEqualityBranch || opcode == Opcode::op_jeq || opcode == Opcode::op_jneq;
		bool nullEqualityBranch = opcode == Opcode::op_jeq_null || opcode == Opcode::op_jneq_null;
		bool nullishBranch = opcode == Opcode::op_jundefined_or_null || opcode == Opcode::op_jnundefined_or_null;
		static_assert(lengths[static_cast<unsigned>(Opcode::op_switch_imm)] == 2);
		static_assert(lengths[static_cast<unsigned>(Opcode::op_switch_char)] == 2);
		static_assert(lengths[static_cast<unsigned>(Opcode::op_switch_string)] == 2);
		bool tableBranch = opcode == Opcode::op_switch_imm || opcode == Opcode::op_switch_char || opcode == Opcode::op_switch_string;
		if (tableBranch || (compareNumbers && relationalBranch) || unsignedBranch || equalityBranch || nullEqualityBranch || nullishBranch
			|| opcode == Opcode::op_jmp || opcode == Opcode::op_jtrue || opcode == Opcode::op_jfalse) {
			auto readOperand = [&](size_t offset) {
				auto operand = Operand::decode(code.subspan(offset, operandBytes), width);
				return operand ? operand->read(frame, constants) : std::nullopt;
			};
			size_t labelOffset = payload;
			int64_t displacement = 0;
			if (tableBranch) {
				if (!properties || !properties->switchOffset)
					return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
				auto value = readOperand(payload + operandBytes);
				if (!isPurecapExecutionValue(value))
					return { Status::InvalidOperand, start, std::nullopt };
				auto offset = properties->switchOffset(properties->context, opcode, unsignedOperand(0), *value);
				if (!offset) {
					if (auto failure = callbackFailure(start))
						return *failure;
					continue;
				}
				displacement = *offset;
			} else if (nullishBranch) {
				auto value = readOperand(payload);
				if (!isPurecapExecutionValue(value))
					return { Status::InvalidOperand, start, std::nullopt };
				if (value->isUndefinedOrNull() != (opcode == Opcode::op_jundefined_or_null))
					continue;
				labelOffset += operandBytes;
			} else if (equalityBranch || nullEqualityBranch) {
				auto left = readOperand(payload);
				auto right = nullEqualityBranch ? std::optional<JSValue>(jsNull()) : readOperand(payload + operandBytes);
				if (!isPurecapExecutionValue(left) || !isPurecapExecutionValue(right))
					return { Status::InvalidOperand, start, std::nullopt };
				auto equal = equalValues(start, *left, *right, !strictEqualityBranch);
				if (!equal) {
					if (auto failure = equalityFailure(start))
						return *failure;
					continue;
				}
				bool branchOnEquality = opcode == Opcode::op_jeq || opcode == Opcode::op_jeq_null
					|| opcode == Opcode::op_jstricteq;
				if (*equal != branchOnEquality)
					continue;
				labelOffset += (nullEqualityBranch ? 1 : 2) * operandBytes;
			} else if (compareNumbers || unsignedBranch) {
				auto left = readOperand(payload);
				auto right = readOperand(payload + operandBytes);
				if (!isPurecapExecutionValue(left) || !isPurecapExecutionValue(right))
					return { Status::InvalidOperand, start, std::nullopt };
				auto comparison = compare(start, *left, *right);
				if (!comparison) {
					if (!unsignedBranch && (left->isCell() || right->isCell())) {
						if (auto failure = equalityFailure(start))
							return *failure;
						continue;
					}
					return { Status::UnsupportedValueType, start, std::nullopt };
				}
				if (!*comparison)
					continue;
				labelOffset += 2 * operandBytes;
			} else if (opcode != Opcode::op_jmp) {
				auto condition = readOperand(payload);
				if (!isPurecapExecutionValue(condition))
					return { Status::InvalidOperand, start, std::nullopt };
				auto truthy = truthiness(*condition);
				if (!truthy)
					return { Status::UnsupportedValueType, start, std::nullopt };
				if (*truthy != (opcode == Opcode::op_jtrue))
					continue;
				labelOffset += operandBytes;
			}

			// Switch tables already contain full displacements, including self-loops.
			if (!tableBranch)
				displacement = *Operand::decodeSigned(code.subspan(labelOffset, operandBytes), width);
			if (!tableBranch && !displacement) {
				auto entry = std::lower_bound(outOfLineJumps.begin(), outOfLineJumps.end(), start,
					[](const PurecapOutOfLineJump& jump, size_t offset) { return jump.instructionOffset < offset; });
				if (entry == outOfLineJumps.end() || entry->instructionOffset != start)
					return { Status::InvalidBranchTarget, start, std::nullopt };
				displacement = entry->displacement;
			}
			if ((displacement < 0 && static_cast<uint64_t>(-displacement) > start)
				|| (displacement > 0 && static_cast<uint64_t>(displacement) >= code.size() - start))
				return { Status::InvalidBranchTarget, start, std::nullopt };
			size_t target = displacement < 0 ? start - static_cast<size_t>(-displacement)
				: start + static_cast<size_t>(displacement);

			// Walk complete instructions to reject targets inside operands or wide prefixes.
			size_t boundary = displacement > 0 ? end : displacement < 0 ? 0 : start;
			while (boundary < target) 
			{
				auto skipped = decodeInstruction(boundary, decodeFailure);
				if (!skipped)
					return { Status::InvalidBranchTarget, start, std::nullopt };
				boundary = skipped->end;
			}
			if (boundary != target || static_cast<Opcode>(code[target]) == Opcode::op_enter)
				return { Status::InvalidBranchTarget, start, std::nullopt };
			if (target <= start && instructionBudget && !pollSafepoint(target))
				return { Status::Interrupted, target, std::nullopt };
			pc = target;
			continue;
		}
		switch (opcode) 
		{
			case Opcode::op_mov:
			case Opcode::op_ret:
			case Opcode::op_throw:
			case Opcode::op_add:
			case Opcode::op_sub:
			case Opcode::op_mul:
			case Opcode::op_div:
			case Opcode::op_mod:
			case Opcode::op_pow:
			case Opcode::op_bitand:
			case Opcode::op_bitor:
			case Opcode::op_bitxor:
			case Opcode::op_lshift:
			case Opcode::op_rshift:
			case Opcode::op_urshift:
			case Opcode::op_inc:
			case Opcode::op_dec:
			case Opcode::op_negate:
			case Opcode::op_bitnot:
			case Opcode::op_to_number:
			case Opcode::op_to_numeric:
			case Opcode::op_unsigned:
			case Opcode::op_argument_count:
			case Opcode::op_get_argument:
			case Opcode::op_not:
			case Opcode::op_eq:
			case Opcode::op_neq:
			case Opcode::op_eq_null:
			case Opcode::op_neq_null:
			case Opcode::op_is_undefined_or_null:
			case Opcode::op_is_boolean:
			case Opcode::op_is_number:
			case Opcode::op_is_empty:
			case Opcode::op_typeof_is_undefined:
			case Opcode::op_typeof_is_object:
			case Opcode::op_typeof_is_function:
			case Opcode::op_is_object:
			case Opcode::op_is_callable:
			case Opcode::op_is_constructor:
			case Opcode::op_stricteq:
			case Opcode::op_nstricteq:
			case Opcode::op_less:
			case Opcode::op_below:
			case Opcode::op_beloweq:
			case Opcode::op_lesseq:
			case Opcode::op_greater:
			case Opcode::op_greatereq:
				break;
			default:
				return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
		}

		auto first = Operand::decode(code.subspan(payload, operandBytes), width);
		if (!first)
			return { Status::InvalidOperand, start, std::nullopt };
		if (opcode == Opcode::op_argument_count || opcode == Opcode::op_get_argument) {
			auto value = jsNumber(frame.argumentCount());
			if (opcode == Opcode::op_get_argument) {
				auto index = Operand::decodeSigned(code.subspan(payload + operandBytes, operandBytes), width);
				if (!index || *index < 0)
					return { Status::InvalidOperand, start, std::nullopt };
				value = *index ? frame.getArgumentUnsafe(static_cast<size_t>(*index) - 1)
					: frame.thisValueSlot().value_or(JSValue());
			}
			if (!isPurecapExecutionValue(value) || !first->write(frame, value))
				return { Status::InvalidOperand, start, std::nullopt };
			continue;
		}
		if (opcode == Opcode::op_ret || opcode == Opcode::op_throw)
		{
			auto value = first->read(frame, constants);
			if (!isPurecapExecutionValue(value))
				return { Status::InvalidOperand, start, std::nullopt };
			if (opcode == Opcode::op_ret)
				return { Status::Returned, start, value };
			if (auto failure = routeException({ Status::Threw, start, value }, start))
				return *failure;
			continue;
		}

		bool updatesInPlace = opcode == Opcode::op_inc || opcode == Opcode::op_dec;
		auto source = updatesInPlace ? first : Operand::decode(code.subspan(payload + operandBytes, operandBytes), width);
		auto value = source ? source->read(frame, constants) : std::nullopt;
		// FinallyContext initializes its completion value with moveEmptyValue.
		// Keep this sentinel confined to locals, never arguments or this.
		if (opcode == Opcode::op_mov && value && value->isEmpty() && !source->frameSlot()) {
			if (first->frameSlot().value_or(0) >= 0 || !first->write(frame, *value))
				return { Status::InvalidOperand, start, std::nullopt };
			continue;
		}
		bool testingEmptySlot = opcode == Opcode::op_is_empty && value && value->isEmpty();
		if (!testingEmptySlot && !isPurecapExecutionValue(value))
			return { Status::InvalidOperand, start, std::nullopt };
		switch (opcode)
		{
			case Opcode::op_mov:
				break;
			case Opcode::op_is_undefined_or_null:
				value = jsBoolean(value->isUndefinedOrNull());
				break;
			case Opcode::op_is_boolean:
				value = jsBoolean(value->isBoolean());
				break;
			case Opcode::op_is_number:
				value = jsBoolean(value->isNumber());
				break;
			case Opcode::op_is_empty:
				value = jsBoolean(value->isEmpty());
				break;
			case Opcode::op_typeof_is_undefined:
			case Opcode::op_typeof_is_object:
			case Opcode::op_typeof_is_function:
			case Opcode::op_is_object:
			case Opcode::op_is_callable:
			case Opcode::op_is_constructor:
				// Cell predicates require live JSCell metadata and VM context.
				if (value->isCell())
					return { Status::UnsupportedValueType, start, std::nullopt };
				value = jsBoolean((opcode == Opcode::op_typeof_is_undefined && value->isUndefined())
					|| (opcode == Opcode::op_typeof_is_object && value->isNull()));
				break;
			case Opcode::op_eq_null:
			case Opcode::op_neq_null: {
				auto equal = equalValues(start, *value, jsNull(), true);
				if (!equal) {
					if (auto failure = equalityFailure(start))
						return *failure;
					continue;
				}
				value = jsBoolean(*equal == (opcode == Opcode::op_eq_null));
				break;
			}
			case Opcode::op_not: {
				auto truthy = truthiness(*value);
				if (!truthy)
					return { Status::UnsupportedValueType, start, std::nullopt };
				value = jsBoolean(!*truthy);
				break;
			}
			case Opcode::op_inc:
			case Opcode::op_dec:
			case Opcode::op_negate:
			case Opcode::op_bitnot:
			case Opcode::op_to_number:
			case Opcode::op_unsigned:
			case Opcode::op_to_numeric: {
				if (value->isCell() && properties && properties->access) {
					if (!first->canWrite(frame))
						return { Status::InvalidOperand, start, std::nullopt };
					value = coerce(start, opcode, *value, jsUndefined());
					bool allowBigInt = opcode != Opcode::op_to_number && opcode != Opcode::op_unsigned;
					if (!validNumericResult(*value, allowBigInt)) {
						if (auto failure = callbackFailure(start))
							return *failure;
						continue;
					}
					break;
				}
				auto number = primitiveNumber(*value);
				if (!number)
					return { Status::UnsupportedValueType, start, std::nullopt };
				if (opcode == Opcode::op_negate)
					value = jsNumber(-*number);
				else if (opcode == Opcode::op_bitnot)
					value = JSValue(~numberToInt32(*number));
				else if (opcode == Opcode::op_unsigned)
					value = jsNumber(static_cast<uint32_t>(numberToInt32(*number)));
				else if (updatesInPlace)
					value = jsNumber(*number + (opcode == Opcode::op_inc ? 1.0 : -1.0));
				else if (!value->isNumber())
					value = jsNumber(*number);
				break;
			}
			default: {
				auto rhs = Operand::decode(code.subspan(payload + 2 * operandBytes, operandBytes), width);
				auto right = rhs ? rhs->read(frame, constants) : std::nullopt;
				if (!isPurecapExecutionValue(right))
					return { Status::InvalidOperand, start, std::nullopt };
				bool looseEquality = opcode == Opcode::op_eq || opcode == Opcode::op_neq;
				if (looseEquality || opcode == Opcode::op_stricteq || opcode == Opcode::op_nstricteq) {
					auto equal = equalValues(start, *value, *right, looseEquality);
					if (!equal) {
						if (auto failure = equalityFailure(start))
							return *failure;
						continue;
					}
					value = jsBoolean(*equal == (opcode == Opcode::op_eq || opcode == Opcode::op_stricteq));
					break;
				}
				if (compareNumbers || unsignedComparison) {
					auto comparison = compare(start, *value, *right);
					if (!comparison) {
						if (!unsignedComparison && (value->isCell() || right->isCell())) {
							if (auto failure = equalityFailure(start))
								return *failure;
							continue;
						}
						return { Status::UnsupportedValueType, start, std::nullopt };
					}
					value = jsBoolean(*comparison);
					break;
				}
				// Comparisons were handled above. The remaining binary operations
				// need VM coercion when either operand is a cell.
				if ((value->isCell() || right->isCell()) && properties && properties->access) {
					if (!first->canWrite(frame))
						return { Status::InvalidOperand, start, std::nullopt };
					value = coerce(start, opcode, *value, *right);
					bool valid = opcode == Opcode::op_add ? isPurecapExecutionValue(value)
						: validNumericResult(*value, opcode != Opcode::op_urshift);
					if (!valid) {
						if (auto failure = callbackFailure(start))
							return *failure;
						continue;
					}
					break;
				}
				auto leftNumber = primitiveNumber(*value);
				auto rightNumber = primitiveNumber(*right);
				if (!leftNumber || !rightNumber)
					return { Status::UnsupportedValueType, start, std::nullopt };
				// Arithmetic profile indices and type hints are decoded as part of
				// the instruction length. This path does not update VM profiles.
				switch (opcode) 
				{
					case Opcode::op_add:
						value = jsNumber(*leftNumber + *rightNumber);
						break;
					case Opcode::op_sub:
						value = jsNumber(*leftNumber - *rightNumber);
						break;
					case Opcode::op_mul:
						value = jsNumber(*leftNumber * *rightNumber);
						break;
					case Opcode::op_div:
						value = jsNumber(*leftNumber / *rightNumber);
						break;
					case Opcode::op_mod:
						value = jsNumber(std::fmod(*leftNumber, *rightNumber));
						break;
					case Opcode::op_pow:
						// JavaScript and libm differ for 1 ** NaN and (±1) ** Infinity.
						if (std::isnan(*rightNumber)
							|| (std::abs(*leftNumber) == 1 && std::isinf(*rightNumber)))
							value = jsNumber(std::numeric_limits<double>::quiet_NaN());
						else
							value = jsNumber(std::pow(*leftNumber, *rightNumber));
						break;
					case Opcode::op_bitand:
						value = JSValue(numberToInt32(*leftNumber) & numberToInt32(*rightNumber));
						break;
					case Opcode::op_bitor:
						value = JSValue(numberToInt32(*leftNumber) | numberToInt32(*rightNumber));
						break;
					case Opcode::op_bitxor:
						value = JSValue(numberToInt32(*leftNumber) ^ numberToInt32(*rightNumber));
						break;
					case Opcode::op_lshift:
						value = JSValue(static_cast<int32_t>(static_cast<uint32_t>(numberToInt32(*leftNumber)) << (numberToInt32(*rightNumber) & 31)));
						break;
					case Opcode::op_rshift:
						value = JSValue(numberToInt32(*leftNumber) >> (numberToInt32(*rightNumber) & 31));
						break;
					case Opcode::op_urshift:
						value = jsNumber(static_cast<double>(static_cast<uint32_t>(numberToInt32(*leftNumber)) >> (numberToInt32(*rightNumber) & 31)));
						break;
					default:
						return { Status::UnsupportedOpcode, start, std::nullopt, opcode };
				}
				break;
			}
		}
		if (!first->write(frame, *value))
			return { Status::InvalidOperand, start, std::nullopt };
	}
	return { Status::MissingReturn, pc, std::nullopt };
}

// The prototype's actual arguments are borrowed only while creating the root frame.
inline bool pushPurecapProtoFrame(PurecapFrameStack& stack, const ProtoCallFrame& proto, size_t locals,
	size_t formalParametersIncludingThis = 0)
{
	auto count = proto.argumentCountIncludingThis();
	if (count <= 0 || static_cast<uint32_t>(count) > proto.paddedArgCount)
		return false;

	std::span<const EncodedJSValue> arguments;
	size_t argumentCount = static_cast<size_t>(count - 1);
	if (argumentCount) {
		constexpr size_t permissions = __CHERI_CAP_PERMISSION_PERMIT_LOAD__ | __CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__;
		if (argumentCount > SIZE_MAX / sizeof(EncodedJSValue)
			|| __builtin_cheri_address_get(proto.args) % alignof(EncodedJSValue)
			|| !WTF::spiceosSnapshotCanAccess(proto.args, argumentCount * sizeof(EncodedJSValue), permissions))
			return false;
		arguments = { proto.args, argumentCount };
	}
	size_t capacity = std::max<size_t>(proto.paddedArgCount, formalParametersIncludingThis);
	return stack.pushEntry(proto.calleeValueForEntry(), proto.thisValue(), arguments, capacity, locals, proto.codeBlock());
}

inline PurecapExecutionResult executePurecapProtoCall(const ProtoCallFrame& proto,
	const PurecapBytecodeFunction& function, size_t instructionBudget = 100'000,
	PurecapSafepoint safepoint = {}, PurecapHostCall hostCall = {}, PurecapBytecodeCalls bytecodeCalls = {},
	CallFrame** publishedTop = nullptr)
{
	if (function.variables > function.locals)
		return { PurecapExecutionStatus::FrameUnavailable, 0, std::nullopt };
	if (publishedTop && *publishedTop) {
		auto* scope = PurecapFrameStack::activeCoercion(publishedTop);
		if (!scope)
			return { PurecapExecutionStatus::FrameUnavailable, 0, std::nullopt };
		auto& stack = scope->stack;
		if (stack.size() >= purecapMaximumFrames)
			return { PurecapExecutionStatus::CallDepthLimit, 0, std::nullopt };
		if (!pushPurecapProtoFrame(stack, proto, function.locals, function.formalParametersIncludingThis))
			return { PurecapExecutionStatus::FrameUnavailable, 0, std::nullopt };
		auto result = executePurecapFrame(stack, function, scope->budget, safepoint, hostCall, bytecodeCalls, &scope->roots);
		stack.pop();
		return result;
	}
	PurecapFrameStack stack(publishedTop);
	if (!pushPurecapProtoFrame(stack, proto, function.locals, function.formalParametersIncludingThis))
		return { PurecapExecutionStatus::FrameUnavailable, 0, std::nullopt };
	return executePurecapFrame(stack, function, instructionBudget, safepoint, hostCall, bytecodeCalls, nullptr);
}

inline PurecapExecutionResult executePurecapProtoHostCall(const ProtoCallFrame& proto,
	PurecapHostCall hostCall, CallFrame** publishedTop = nullptr)
{
	if (!hostCall.callback || proto.codeBlock())
		return { PurecapExecutionStatus::CallFailed, 0, std::nullopt };
	if (publishedTop && *publishedTop)
		return { PurecapExecutionStatus::FrameUnavailable, 0, std::nullopt };

	PurecapFrameStack stack(publishedTop);
	if (!pushPurecapProtoFrame(stack, proto, 0))
		return { PurecapExecutionStatus::FrameUnavailable, 0, std::nullopt };
	auto result = hostCall.callback(hostCall.context, *stack.top());
	if (!isPurecapExecutionValue(result))
		return { PurecapExecutionStatus::CallFailed, 0, std::nullopt };
	return { PurecapExecutionStatus::Returned, 0, result };
}

// An isolated entry and dispatch path using pinned JavaScriptCore bytecodes.
inline PurecapExecutionResult executePurecapSlice(std::span<const uint8_t> code,
	std::span<const JSValue> argumentsIncludingThis, size_t locals, std::span<const Register> constants,
	size_t variables = 0, size_t instructionBudget = 100'000,
	std::span<const PurecapOutOfLineJump> outOfLineJumps = {}, PurecapSafepoint safepoint = {},
	PurecapHostCall hostCall = {}, PurecapBytecodeCalls bytecodeCalls = {},
	std::span<const PurecapExceptionHandler> handlers = {})
{
	PurecapFrameStack stack;
	if (variables > locals || !stack.push(jsUndefined(), argumentsIncludingThis, locals))
		return { PurecapExecutionStatus::FrameUnavailable, 0, std::nullopt };
	return executePurecapFrame(stack, { code, constants, outOfLineJumps, locals, variables, handlers },
		instructionBudget, safepoint, hostCall, bytecodeCalls, nullptr);
}

}
