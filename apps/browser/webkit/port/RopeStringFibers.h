/*
 *  Copyright (C) 1999-2001 Harri Porten (porten@kde.org)
 *  Copyright (C) 2001 Peter Kelly (pmk@post.com)
 *  Copyright (C) 2003-2023 Apple Inc. All rights reserved.
 *
 *  This library is free software; you can redistribute it and/or
 *  modify it under the terms of the GNU Library General Public
 *  License as published by the Free Software Foundation; either
 *  version 2 of the License, or (at your option) any later version.
 *
 *  This library is distributed in the hope that it will be useful,
 *  but WITHOUT ANY WARRANTY; without even the implied warranty of
 *  MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 *  Library General Public License for more details.
 *
 *  You should have received a copy of the GNU Library General Public License
 *  along with this library; see the file COPYING.LIB.  If not, write to
 *  the Free Software Foundation, Inc., 51 Franklin Street, Fifth Floor,
 *  Boston, MA 02110-1301, USA.
 *
 */

#pragma once

#include <bit>
#include <wtf/StdLibExtras.h>
#if CPU(CHERI_PURECAP)
#include <wtf/SpiceOSAtomicRef.h>
#endif

namespace JSC {

class JSString;
class LLIntOffsetsExtractor;

#if CPU(CHERI_PURECAP)
// Concurrent readers observe a single discriminated capability. String
// ownership stays with the containing cell and its existing GC retention rules.
class RopeStringSnapshot final {
public:
    uintptr_t load() const
    {
        return std::bit_cast<uintptr_t>(WTF::SpiceOSAtomicRef(m_value).load(std::memory_order_acquire));
    }

    void publish(uintptr_t value)
    {
        WTF::SpiceOSAtomicRef(m_value).store(std::bit_cast<void*>(value), std::memory_order_release);
    }

private:
    mutable void* m_value { nullptr };
};
static_assert(sizeof(RopeStringSnapshot) == sizeof(void*) && alignof(RopeStringSnapshot) == alignof(void*));

inline constexpr unsigned ropeFiberFlagMask = 0x7;

inline unsigned ropeFiberFlags(uintptr_t fiber)
{
    return __builtin_cheri_address_get(std::bit_cast<void*>(fiber)) & ropeFiberFlagMask;
}

inline uintptr_t ropeFiberWithFlags(uintptr_t fiber, unsigned flags)
{
    ASSERT(!(flags & ~ropeFiberFlagMask));
    auto* capability = std::bit_cast<void*>(fiber);
    auto address = __builtin_cheri_address_get(capability);
    return std::bit_cast<uintptr_t>(__builtin_cheri_address_set(capability,
        (address & ~static_cast<size_t>(ropeFiberFlagMask)) | flags));
}

inline JSString* ropeFiberWithoutFlags(uintptr_t fiber)
{
    return std::bit_cast<JSString*>(ropeFiberWithFlags(fiber, 0));
}
#endif

class RopeStringFibers {
public:
    JSString* fiber1() const
    {
        return m_fiber1;
    }
    void initializeFiber1(JSString* fiber)
    {
        m_fiber1 = fiber;
    }

    JSString* fiber2() const
    {
        return m_fiber2;
    }
    void initializeFiber2(JSString* fiber)
    {
        m_fiber2 = fiber;
    }

    unsigned length() const { return m_length; }
    void initializeLength(unsigned length)
    {
        m_length = length;
    }

#if CPU(CHERI_PURECAP)
    void initializeSubstringOffset(unsigned offset) { m_substringOffset = offset; }
    unsigned substringOffset() const { return m_substringOffset; }
#endif

    static constexpr ptrdiff_t offsetOfLength() { return OBJECT_OFFSETOF(RopeStringFibers, m_length); }
    static constexpr ptrdiff_t offsetOfFiber1() { return OBJECT_OFFSETOF(RopeStringFibers, m_fiber1); }
    static constexpr ptrdiff_t offsetOfFiber2() { return OBJECT_OFFSETOF(RopeStringFibers, m_fiber2); }

private:
    friend class LLIntOffsetsExtractor;

    uint32_t m_length { 0 };
#if CPU(CHERI_PURECAP)
    uint32_t m_substringOffset { 0 };
#endif
    JSString* m_fiber1 { nullptr };
    JSString* m_fiber2 { nullptr };
};

} // namespace JSC
