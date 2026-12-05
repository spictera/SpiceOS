#pragma once

#include <JavaScriptCore/EncodedValueDescriptor.h>
#include <atomic>

namespace JSC {

// Interpreter-only profiling slot. All access goes through the same lock and
// keeps the encoded payload in aligned capability storage.
class PurecapValueProfileBucket final {
public:
    void operator=(EncodedJSValue value)
    {
        Guard guard(m_lock);
        m_value = value;
    }

    EncodedJSValue load() const
    {
        Guard guard(m_lock);
        return m_value;
    }

    EncodedJSValue take()
    {
        Guard guard(m_lock);
        auto value = m_value;
        m_value = EncodedJSValue::empty();
        return value;
    }

private:
    class Guard {
    public:
        explicit Guard(std::atomic_flag& lock)
            : m_lock(lock)
        {
            while (m_lock.test_and_set(std::memory_order_acquire)) {
                while (m_lock.test(std::memory_order_relaxed)) { }
            }
        }

        ~Guard() { m_lock.clear(std::memory_order_release); }
        Guard(const Guard&) = delete;
        Guard& operator=(const Guard&) = delete;

    private:
        std::atomic_flag& m_lock;
    };

    mutable std::atomic_flag m_lock { };
    EncodedJSValue m_value;
};

}
