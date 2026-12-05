#pragma once

#include <cstdint>
#include <cstdlib>
#include <mutex>

namespace WTF {

template<typename ControlBlock>
class SpiceOSWeakRefState {
public:
	struct Snapshot {
		ControlBlock* controlBlock;
		uint32_t strongCount;
	};

	struct Release {
		ControlBlock* controlBlock;
		bool destroysObject;
	};

	ControlBlock* ref()
	{
		std::lock_guard locker(m_mutex);
		if (m_controlBlock)
			return m_controlBlock;
		if (m_strongCount == UINT32_MAX)
			std::abort();
		++m_strongCount;
		return nullptr;
	}

	Release deref()
	{
		std::lock_guard locker(m_mutex);
		if (m_controlBlock)
			return { m_controlBlock, false };
		if (m_strongCount > 1) {
			--m_strongCount;
			return { nullptr, false };
		}
		if (m_destructionStarted)
			std::abort();
		// Keep one strong reference while the object's destructor runs.
		m_destructionStarted = true;
		return { nullptr, true };
	}

	Snapshot snapshot() const
	{
		std::lock_guard locker(m_mutex);
		return { m_controlBlock, m_strongCount };
	}

	template<typename Initialize>
	ControlBlock* publish(ControlBlock* candidate, Initialize initialize)
	{
		std::lock_guard locker(m_mutex);
		if (m_controlBlock)
			return m_controlBlock;
		if (m_destructionStarted)
			std::abort();
		initialize(m_strongCount);
		m_controlBlock = candidate;
		return m_controlBlock;
	}

private:
	mutable std::mutex m_mutex;
	ControlBlock* m_controlBlock { nullptr };
	uint32_t m_strongCount { 1 };
	bool m_destructionStarted { false };
};

} // namespace WTF
