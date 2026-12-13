#include "config.h"
#include "SharedMemory.h"

#include <wtf/FastMalloc.h>
#include <wtf/StdLibExtras.h>

namespace WebCore {

RefPtr<SharedMemory> SharedMemory::allocate(size_t size)
{
    if (!size)
        return nullptr;

    void* data = nullptr;
    if (!tryFastZeroedMalloc(size).getValue(data))
        return nullptr;

    auto memory = adoptRef(*new SharedMemory);
    memory->m_size = size;
    memory->m_data = data;
    return memory;
}

SharedMemory::~SharedMemory()
{
    if (!m_backingMemory)
        fastFree(m_data);
}

RefPtr<SharedMemory> SharedMemory::createView(Ref<SharedMemory>&& memory, Protection protection)
{
    if (memory->m_spiceOSProtection == protection)
        return WTF::move(memory);
    if (protection == Protection::ReadWrite)
        return nullptr;

    auto view = adoptRef(*new SharedMemory);
    view->m_size = memory->m_size;
    constexpr auto writePermissions = __CHERI_CAP_PERMISSION_PERMIT_STORE__
        | __CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__
        | __CHERI_CAP_PERMISSION_PERMIT_STORE_LOCAL__;
    view->m_data = __builtin_cheri_perms_and(memory->m_data, ~writePermissions);
    view->m_spiceOSProtection = Protection::ReadOnly;
    view->m_backingMemory = WTF::move(memory);
    return view;
}

std::optional<SharedMemory::Handle> SharedMemory::createHandle(Protection protection)
{
    auto view = createView(Ref { *this }, protection);
    if (!view)
        return std::nullopt;
    return Handle { WTF::move(view), m_size };
}

RefPtr<SharedMemory> SharedMemory::map(Handle&& handle, Protection protection, CopyOnWrite copyOnWrite)
{
    auto memory = WTF::move(handle.m_handle);
    if (!memory || handle.size() != memory->size())
        return nullptr;

    if (copyOnWrite == CopyOnWrite::No)
        return createView(memory.releaseNonNull(), protection);
    if (protection == Protection::ReadWrite && memory->m_spiceOSProtection == Protection::ReadOnly)
        return nullptr;

    auto copy = allocate(memory->size());
    if (!copy)
        return nullptr;
    memcpySpan(copy->mutableSpan(), memory->span());
    return createView(copy.releaseNonNull(), protection);
}

}
