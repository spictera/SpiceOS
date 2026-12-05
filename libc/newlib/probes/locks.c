#include <stdint.h>
#include <stdatomic.h>
_Static_assert(ATOMIC_INT_LOCK_FREE == 2, "runtime needs lock-free integer atomics");
static atomic_uint state;
unsigned spiceos_runtime_atomic_probe(void)
{ return atomic_exchange_explicit(&state, 1, memory_order_acquire); }
