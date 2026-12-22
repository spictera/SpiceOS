#pragma once

// Keep the writer synchronous until the port can service WebKit's resume
// timer. Adapt the next cancellation checkpoint to measured writer latency.
// A single token, script or resource load can exceed the target.
class ParserSlices {
	static constexpr unsigned minimum = 512;
	static constexpr unsigned maximum = 16384;
	static constexpr unsigned targetMs = 100;
	unsigned next = 1024;
public:
	unsigned calls = 0;
	unsigned overTarget = 0;
	unsigned slowestOffset = 0;
	unsigned long slowest = 0;
	unsigned long waits = 0;
	unsigned long first = 0;

	template<typename Text>
	unsigned length(const Text& html, unsigned pos) const
	{
		unsigned remaining = html.length() - pos;
		if (remaining <= next)
			return remaining;
		return next - ((html[pos + next - 1] & 0xfc00) == 0xd800);
	}

	void record(unsigned pos, unsigned long elapsed, unsigned long waiting)
	{
		// Nested fetch timers can round differently from the outer clock.
		auto work = elapsed > waiting ? elapsed - waiting : 0;
		waits += waiting;
		if (!calls++)
			first = work;
		if (work > slowest) 
		{
			slowest = work;
			slowestOffset = pos;
		}
		if (work > targetMs) 
		{
			++overTarget;
			if (next > minimum)
				next /= 2;
		} 
		else if (work < targetMs / 2 && next < maximum)
			next *= 2;
	}
};
