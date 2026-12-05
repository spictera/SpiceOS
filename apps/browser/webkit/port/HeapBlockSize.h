#pragma once

#include <algorithm>
#include <wtf/PageBlock.h>

namespace JSC {

// Marked blocks and strong-handle blocks share one allocation granularity.
inline constexpr size_t heapBlockSize = std::max(16 * KB, CeilingOnPageSize);
static_assert(hasOneBitSet(heapBlockSize));

}
