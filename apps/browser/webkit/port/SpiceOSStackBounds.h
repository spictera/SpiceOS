#pragma once

#include <cstddef>
#include <cstdint>

namespace WTF {

inline bool spiceosCurrentStackBounds(void*& origin, void*& bound)
{
	void* stack;
	__asm__ volatile("cmove %0, csp" : "=C"(stack));
	if (!__builtin_cheri_tag_get(stack) || __builtin_cheri_sealed_get(stack))
		return false;

	size_t base = __builtin_cheri_base_get(stack);
	size_t length = __builtin_cheri_length_get(stack);
	size_t cursor = __builtin_cheri_address_get(stack);
	if (length > SIZE_MAX - base || cursor < base || cursor - base >= length)
		return false;

	bound = __builtin_cheri_address_set(stack, base);
	origin = __builtin_cheri_address_set(stack, base + length);
	return __builtin_cheri_tag_get(bound) && __builtin_cheri_tag_get(origin);
}

}
