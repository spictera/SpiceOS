#pragma once

#include "BytecodeConventions.h"
#include "PurecapFrameStack.h"
#include "VirtualRegister.h"
#include <bit>
#include <limits>

namespace JSC {

// Bytecode register numbers are logical indices. They never describe a byte
// offset into the managed frame or a capability-sized register.
class PurecapBytecodeOperand final {
public:
	enum class Width : uint8_t { Narrow = 1, Wide16 = 2, Wide32 = 4 };

	static std::optional<int32_t> decodeSigned(std::span<const uint8_t> bytes, Width width)
	{
		unsigned count = static_cast<unsigned>(width);
		if ((count != 1 && count != 2 && count != 4) || bytes.size() < count)
			return std::nullopt;

		uint32_t raw = 0;
		for (unsigned i = 0; i < count; ++i)
			raw |= static_cast<uint32_t>(bytes[i]) << (8 * i);
		if (count < 4 && (bytes[count - 1] & 0x80))
			raw |= std::numeric_limits<uint32_t>::max() << (8 * count);

		return std::bit_cast<int32_t>(raw);
	}

	static std::optional<PurecapBytecodeOperand> decode(std::span<const uint8_t> bytes, Width width)
	{
		auto decoded = decodeSigned(bytes, width);
		if (!decoded)
			return std::nullopt;
		int32_t index = *decoded;
		if (index < 0)
			return PurecapBytecodeOperand(Kind::Frame, index);

		int32_t firstConstant = width == Width::Narrow ? FirstConstantRegisterIndex8
			: width == Width::Wide16 ? FirstConstantRegisterIndex16 : FirstConstantRegisterIndex32;
		if (index >= firstConstant)
			return PurecapBytecodeOperand(Kind::Constant, index - firstConstant);

		// The upstream 64-bit bytecode convention reserves caller, return PC,
		// code block, callee and argument count before the 'this' operand.
		constexpr int32_t thisOperand = CallFrame::thisArgumentOffset();
		constexpr int32_t invalidOperand = VirtualRegister::invalidVirtualRegister;
		if (index < thisOperand || index == invalidOperand)
			return std::nullopt;
		return PurecapBytecodeOperand(Kind::Frame, index);
	}

	std::optional<JSValue> read(const CallFrame& frame, std::span<const Register> constants) const
	{
		if (m_kind == Kind::Frame)
			return frame.readValueRegister(m_index);
		auto constantIndex = static_cast<size_t>(m_index);
		if (constantIndex < constants.size())
			return constants[constantIndex].jsValue();
		return std::nullopt;
	}

	std::optional<int32_t> frameSlot() const
	{
		if (m_kind == Kind::Frame)
			return m_index;
		return std::nullopt;
	}

	bool canWrite(const CallFrame& frame) const
	{
		return m_kind == Kind::Frame && frame.canWriteValueRegister(m_index);
	}

	bool write(CallFrame& frame, JSValue value) const
	{
		return m_kind == Kind::Frame && frame.writeValueRegister(m_index, value);
	}

private:
	enum class Kind { Frame, Constant };

	PurecapBytecodeOperand(Kind kind, int32_t index)
		: m_kind(kind)
		, m_index(index)
	{
	}

	Kind m_kind;
	int32_t m_index;
};

}
