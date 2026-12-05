#pragma once

#include <cstddef>
#include <cstdint>
#include <cstring>

namespace WTF {

inline bool spiceosSnapshotCanAccess(const void* pointer, size_t bytes, size_t permissions)
{
    if (!__builtin_cheri_tag_get(pointer) || __builtin_cheri_sealed_get(pointer)
        || (__builtin_cheri_perms_get(pointer) & permissions) != permissions)
        return false;

    size_t address = __builtin_cheri_address_get(pointer);
    size_t base = __builtin_cheri_base_get(pointer);
    size_t length = __builtin_cheri_length_get(pointer);
    return address >= base && address - base <= length && bytes <= length - (address - base);
}

inline bool spiceosStackSnapshotRange(const void* lower, const void* origin, const void* stackPointer, void*& begin, size_t& bytes)
{
    constexpr size_t slotSize = sizeof(void*);
    constexpr size_t readCaps = __CHERI_CAP_PERMISSION_PERMIT_LOAD__ | __CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__;
    size_t bottom = __builtin_cheri_address_get(lower);
    size_t top = __builtin_cheri_address_get(origin);
    size_t cursor = __builtin_cheri_address_get(stackPointer);
    if ((bottom | top) % slotSize || top < bottom || cursor < bottom || cursor > top
        || !spiceosSnapshotCanAccess(lower, top - bottom, readCaps)
        || !spiceosSnapshotCanAccess(origin, 0, readCaps)
        || !spiceosSnapshotCanAccess(stackPointer, 0, readCaps))
        return false;

    size_t first = cursor & ~(slotSize - 1);
    // Include the slot containing the stack pointer and derive the read
    // capability from the registered stack bounds.
    begin = __builtin_cheri_address_set(const_cast<void*>(lower), first);
    bytes = top - first;
    return true;
}

inline bool spiceosCopyStackSnapshot(void* destination, const void* source, size_t bytes)
{
    if (!bytes)
        return true;

    constexpr size_t slotSize = sizeof(void*);
    constexpr size_t readCaps = __CHERI_CAP_PERMISSION_PERMIT_LOAD__ | __CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__;
    constexpr size_t writeCaps = __CHERI_CAP_PERMISSION_PERMIT_STORE__ | __CHERI_CAP_PERMISSION_PERMIT_STORE_CAPABILITY__
        | __CHERI_CAP_PERMISSION_PERMIT_STORE_LOCAL__;
    size_t alignment = bytes | __builtin_cheri_address_get(destination) | __builtin_cheri_address_get(source);
    if (alignment % slotSize || !spiceosSnapshotCanAccess(destination, bytes, writeCaps)
        || !spiceosSnapshotCanAccess(source, bytes, readCaps))
        return false;

    // SPICEOS newlib's memmove copies complete aligned capability slots.
    std::memmove(destination, source, bytes);
    return true;
}

}
