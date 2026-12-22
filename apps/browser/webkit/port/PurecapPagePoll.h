#pragma once

// Installed only during a live navigation. Nested bytecode calls share
// their outer call's clock, including calls made through coercion.
namespace JSC::LLInt {
enum class PagePoll { Enter, Check, Leave };
inline bool (*pagePoll)(PagePoll) = nullptr;

struct PageExecution {
	bool outer;
	explicit PageExecution(bool top) : outer(top && pagePoll)
	{
		if (outer)
			pagePoll(PagePoll::Enter);
	}
	~PageExecution()
	{
		if (outer)
			pagePoll(PagePoll::Leave);
	}
};
}
