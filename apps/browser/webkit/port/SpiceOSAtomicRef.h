#pragma once

#include <atomic>
#include <type_traits>

namespace WTF {

// The SPICEOS target compiler supplies native atomics for naturally aligned
// scalar words and capability pointers. Wider non-pointer values need a
// separate representation audit before use here.
template<typename T>
class SpiceOSAtomicRef {
public:
	static constexpr size_t required_alignment = sizeof(T);
	static constexpr bool is_always_lock_free = std::is_pointer_v<T>
		|| __atomic_always_lock_free(sizeof(T), nullptr);
	static_assert(std::is_trivially_copyable_v<T> && is_always_lock_free);

	explicit SpiceOSAtomicRef(T& value) : m_value(&value) { }

	T load(std::memory_order order) const
	{
		T result;
		__atomic_load(m_value, &result, static_cast<int>(order));
		return result;
	}

	void store(T value, std::memory_order order) const
	{
		__atomic_store(m_value, &value, static_cast<int>(order));
	}

	T exchange(T value, std::memory_order order) const
	{
		T result;
		__atomic_exchange(m_value, &value, &result, static_cast<int>(order));
		return result;
	}

	bool compare_exchange_weak(T& expected, T value, std::memory_order order) const
	{
		return compareExchange(expected, value, order, true);
	}

	bool compare_exchange_strong(T& expected, T value, std::memory_order order) const
	{
		return compareExchange(expected, value, order, false);
	}

	T fetch_add(T value, std::memory_order order) const
	{
		return __atomic_fetch_add(m_value, value, static_cast<int>(order));
	}

	T fetch_sub(T value, std::memory_order order) const
	{
		return __atomic_fetch_sub(m_value, value, static_cast<int>(order));
	}

	T fetch_and(T value, std::memory_order order) const
	{
		return __atomic_fetch_and(m_value, value, static_cast<int>(order));
	}

	T fetch_or(T value, std::memory_order order) const
	{
		return __atomic_fetch_or(m_value, value, static_cast<int>(order));
	}

	T fetch_xor(T value, std::memory_order order) const
	{
		return __atomic_fetch_xor(m_value, value, static_cast<int>(order));
	}

private:
	bool compareExchange(T& expected, T value, std::memory_order order, bool weak) const
	{
		if constexpr (std::is_pointer_v<T>) {
			// Clang's pointer CAS compares addresses. atomic_ref compares the
			// stored representation, including the capability tag and bounds.
			// Use a full fence around the capability LR/SC loop for all orders.
			T actual;
			unsigned accepted;
			asm volatile(
				"fence rw, rw\n"
				"1: lr.c.aq %0, (%2)\n"
				"cseqx %1, %0, %3\n"
				"beqz %1, 2f\n"
				"sc.c.rl %1, %4, (%2)\n"
				"bnez %1, 1b\n"
				"li %1, 1\n"
				"2: fence rw, rw\n"
				: "=&C"(actual), "=&r"(accepted)
				: "C"(m_value), "C"(expected), "C"(value)
				: "memory");
			if (!accepted)
				expected = actual;
			return accepted;
		} else {
			auto failure = order;
			if (order == std::memory_order_release)
				failure = std::memory_order_relaxed;
			else if (order == std::memory_order_acq_rel)
				failure = std::memory_order_acquire;
			return __atomic_compare_exchange(m_value, &expected, &value, weak,
				static_cast<int>(order), static_cast<int>(failure));
		}
	}

	T* m_value;
};

} // namespace WTF
