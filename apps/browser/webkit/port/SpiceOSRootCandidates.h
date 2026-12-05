#pragma once

#include <wtf/SpiceOSStackSnapshot.h>

namespace WTF {

template<class Visitor>
inline bool spiceosVisitRootCandidates(const void* begin, const void* end, Visitor&& visit)
{
	constexpr size_t slotSize = sizeof(void*);
	constexpr size_t readCaps = __CHERI_CAP_PERMISSION_PERMIT_LOAD__ | __CHERI_CAP_PERMISSION_PERMIT_LOAD_CAPABILITY__;
	size_t start = __builtin_cheri_address_get(begin);
	size_t limit = __builtin_cheri_address_get(end);
	if (start == limit)
		return true;
	if (limit < start || (start | limit) % slotSize
		|| !spiceosSnapshotCanAccess(begin, limit - start, readCaps)
		|| !spiceosSnapshotCanAccess(end, 0, readCaps))
		return false;

	// Read complete slots, including scalar object representations.
	using Slot = void* __attribute__((may_alias));
	auto* slots = static_cast<const Slot*>(begin);
	for (size_t i = 0; i < (limit - start) / slotSize; ++i) 
	{
		void* candidate = slots[i];
		if (__builtin_cheri_tag_get(candidate))
			visit(candidate);
	}
	return true;
}

}
