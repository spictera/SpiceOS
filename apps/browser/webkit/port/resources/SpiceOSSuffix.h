#pragma once

#include "SpiceOSSuffixRules.h"
#include <string_view>

namespace SpiceOSSuffix {

template<size_t N>
inline bool contains(std::string_view name, const char* rules, const unsigned (&offsets)[N])
{
	size_t first = 0;
	size_t end = N;
	while (first < end) 
	{
		size_t mid = first + (end - first) / 2;
		int order = name.compare(rules + offsets[mid]);
		if (!order)
			return true;
		if (order < 0)
			end = mid;
		else
			first = mid + 1;
	}
	return false;
}

// Input is a canonical, lowercase ASCII host. The longest matching rule
// wins, except that an exception removes its leftmost label.
inline size_t suffixStart(std::string_view host)
{
	size_t start = 0;
	for (;;) 
	{
		auto label = host.substr(start);
		auto dot = host.find('.', start);
		if (dot == host.npos)
			return start; // Implicit "*" rule.
		if (contains(label, exceptionRules, exceptionOffsets))
			return dot + 1;
		if (contains(label, exactRules, exactOffsets)
			|| contains(host.substr(dot + 1), wildcardRules, wildcardOffsets))
			return start;
		start = dot + 1;
	}
}

inline std::string_view registrableDomain(std::string_view host)
{
	auto suffix = suffixStart(host);
	if (!suffix)
		return { };
	auto dot = host.rfind('.', suffix - 2);
	return host.substr(dot == host.npos ? 0 : dot + 1);
}

} // namespace SpiceOSSuffix
