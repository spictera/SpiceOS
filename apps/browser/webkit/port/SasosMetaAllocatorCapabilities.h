#pragma once

#include <cstddef>

namespace WTF {

inline bool sameMetaAllocatorAuthority(const void* first, const void* second)
{
	if (!__builtin_cheri_tag_get(first) || !__builtin_cheri_tag_get(second))
		return false;
	auto rebased = __builtin_cheri_address_set(first, __builtin_cheri_address_get(second));
	return __builtin_cheri_equal_exact(rebased, second);
}

inline void* metaAllocatorCapabilityForRange(void* allocation, size_t start, size_t length)
{
	auto base = __builtin_cheri_base_get(allocation);
	auto available = __builtin_cheri_length_get(allocation);
	if (!__builtin_cheri_tag_get(allocation) || start < base || start - base > available ||
		length > available - (start - base))
		return nullptr;
	auto result = __builtin_cheri_address_set(allocation, start);
	return __builtin_cheri_tag_get(result) ? result : nullptr;
}

} // namespace WTF
