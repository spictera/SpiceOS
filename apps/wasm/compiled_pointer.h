#ifndef WASM_COMPILED_POINTER_H
#define WASM_COMPILED_POINTER_H
#include <stddef.h>

/* Fast-interpreter branch slots follow halfword operands. Reserve enough
 * space to keep each embedded capability naturally aligned. */
#define CAP_SLOT_BYTES (2 * sizeof(void *))

static inline void **CompiledPointerSlot(void *slot)
{
	size_t mask = _Alignof(void *) - 1;
	return (void **)((char *)slot + (-__builtin_cheri_address_get(slot) & mask));
}

#endif
