#pragma once

// Renderer-task only. A response may finish the main HTML parser. Hand
// that continuation to the queue before entering document completion.
namespace SpiceOSRenderWork {
enum Stage : unsigned { Completion, Style, Tree, Layout, Deferred, StageCount };
struct Work {
	void* document;
	unsigned long (*now)();
	void (*service)();
	unsigned long last;
	unsigned visits = 0;
	unsigned yields[StageCount] { };
	unsigned long completionMs = 0;
	unsigned long deferredMs = 0, longestDeferred = 0;
	bool delivering = false;
	void* deferredParser = nullptr;
	bool (*runNext)(void*, bool) = nullptr;
	bool runningDeferred = false, moreScripts = false;
	void* parser = nullptr;
	void (*resume)(void*, bool) = nullptr;
};
inline Work* active = nullptr;

inline void checkpoint(Stage stage)
{
	auto* work = active;
	if (!work)
		return;
	// Keep the cursor, parent stacks and WebCore guards on this task's
	// stack. Never deliver a reply or run script from the service hook.
	if (stage != Completion && stage != Deferred && (++work->visits & 7))
		return;
	auto time = work->now();
	if (stage != Completion && time - work->last < 32)
		return;
	++work->yields[stage];
	work->service();
	work->last = work->now();
}

template<typename Cancelled> inline void finishReply(Cancelled cancelled)
{
	auto* work = active;
	if (!work)
		return;
	// Never deliver another response between ready deferred scripts.
	// Each step retains the parser only if another script is ready.
	if (auto run = work->runNext) 
	{
		auto deferred = work->deferredParser;
		work->runNext = nullptr;
		work->deferredParser = nullptr;
		bool again;
		do 
		{
			if (!cancelled())
				checkpoint(Deferred);
			work->runningDeferred = true;
			work->moreScripts = false;
			auto start = work->now();
			again = run(deferred, cancelled());
			auto elapsed = work->now() - start;
			work->runningDeferred = false;
			work->deferredMs += elapsed;
			if (elapsed > work->longestDeferred)
				work->longestDeferred = elapsed;
		} while (again);
	}
	if (!work->resume)
		return;
	auto resume = work->resume;
	auto parser = work->parser;
	work->resume = nullptr;
	work->parser = nullptr;
	auto start = work->now();
	if (!cancelled())
		checkpoint(Completion);
	resume(parser, cancelled());
	work->completionMs += work->now() - start;
}
}
