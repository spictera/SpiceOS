#include <initializer_list>
#include <atomic>
#include <cassert>
#include <cstdlib>
#include <unistd.h>
#include "../apps/browser/webkit/session.h"
#include "../apps/browser/webkit/ResourceQueue.h"

static WebCoreSession session;
static std::atomic<unsigned> entered, freed;
static std::atomic<bool> unblock, fourth, releaseTLS;

extern "C" int spiceOSFetchSpeculative(const char* url, char** body, HttpResult* result)
{
	++entered;
	while (!releaseTLS || (strstr(url, "slow") && !unblock))
		usleep(1000);
	if (strstr(url, "fourth"))
		fourth = true;
	*body = strdup(url);
	result->status = 200;
	strcpy(result->content_type, "text/css");
	return HTTP_OK;
}

extern "C" void spiceOSFetchFree(void* body)
{
	if (body) {
		free(body);
		++freed;
	}
}

SpiceFetchEnqueue spiceOSFetchEnqueue;
static std::atomic<bool> slowStarted, releaseSlow;
static std::atomic<unsigned> priorityOrder;
static std::atomic<unsigned> displacedFetches;
static pthread_t renderer;
static unsigned demand, callbacks, discarded;
static unsigned prefetched;
static void receivePrefetch(void* handle, char* body, const HttpResult* result, int abandon)
{
	assert(pthread_equal(renderer, pthread_self()) && handle == &session);
	assert(!abandon && result && !strcmp(body, "http://example.test/slow.css"));
	++prefetched;
	spiceOSFetchFree(body);
}
static void received(void* handle, char* body, const HttpResult* result, int abandon)
{
	assert(pthread_equal(renderer, pthread_self()));
	assert(handle == &session);
	if (abandon) {
		assert(!body && !result);
		++discarded;
		return;
	}
	assert(body && result && !strcmp(body, "fast"));
	spiceOSFetchFree(body);
	if (!callbacks++)
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
}

// A slow renderer callback must not hold up an eligible transfer.
static void expectConcurrentFetch(void* handle, char* body, const HttpResult* result, int abandon)
{
	received(handle, body, result, abandon);
	for (int i = 0; i < 500 && !slowStarted; ++i)
		usleep(1000);
	assert(slowStarted);
	releaseSlow = true;
}

// Publish the second reply while the first callback still owns its slot.
static void releaseDuringCallback(void* handle, char* body, const HttpResult* result, int abandon)
{
	received(handle, body, result, abandon);
	releaseSlow = true;
	while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE))
		usleep(1000);
}

extern "C" int __real_spiceOSFetchURL(const char* url, char** body, HttpResult* result)
{
	if (strstr(url, "/async-slow") || strstr(url, "/fast")) {
		assert(!pthread_equal(renderer, pthread_self()));
		if (strstr(url, "/async-slow")) {
			slowStarted = true;
			while (!releaseSlow)
				usleep(1000);
		}
		if (strstr(url, "fast-sheet"))
			assert(priorityOrder.fetch_add(1) == 0);
		if (strstr(url, "fast-image"))
			assert(priorityOrder.fetch_add(1) == 1);
		if (strstr(url, "fast-displaced"))
			++displacedFetches;
		result->status = 200;
		*body = strdup("fast");
		return HTTP_OK;
	}
	assert(!strcmp(url, "http://example.test/demand"));
	++demand;
	*body = nullptr;
	return HTTP_EIO;
}
extern "C" int spiceOSFetchWithPrefix(const char*, char**, HttpResult*, HttpPrefix) { abort(); }

static void* cancel(void*)
{
	while (!fourth)
		usleep(1000);
	__atomic_store_n(&session.cancel_render, 1, __ATOMIC_RELEASE);
	return nullptr;
}

int main()
{
	alarm(10);
	{
		NavigationBudget budget(&session);
		budget.phase(WC_RESOURCE);
		for (auto url : { "/slow", "/two", "/three", "/fourth", "/two", "https://other.test/" })
			budget.speculate("https://example.test/", url, false);
		assert(budget.queued == 4);
		budget.startWorkers();
		while (entered < 3)
			usleep(1000);
		assert(__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE) == 3);
		releaseTLS = true;
		pthread_t thread;
		assert(!pthread_create(&thread, nullptr, cancel, nullptr));
		HttpResult result {};
		char* body = nullptr;
		assert(fetchWithBudget("https://example.test/slow", &body, &result) == HTTP_ETIMEOUT);
		assert(!pthread_join(thread, nullptr));
		assert(!body && entered == 4);
		__atomic_store_n(&session.cancel_render, 0, __ATOMIC_RELEASE);
		assert(fetchWithBudget("https://example.test/fourth", &body, &result) == HTTP_OK);
		assert(!strcmp(body, "https://example.test/fourth"));
		spiceOSFetchFree(body);
	}
	// The renderer must be able to leave scope while the first fetch is stalled.
	unblock = true;
	while (freed != 4)
		usleep(1000);
	assert(!__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE));

	// A demand load may overtake the backlog. Even a failed demand
	// must prevent workers fetching that same candidate a second time.
	unblock = false;
	{
		NavigationBudget budget(&session);
		budget.phase(WC_RESOURCE);
		for (auto url : { "/slow1", "/slow2", "/slow3", "/slow4", "/slow5", "/slow6", "/demand", "/last" })
			budget.speculate("http://example.test/", url, false);
		budget.startWorkers();
		while (entered < 10)
			usleep(1000);
		assert(entered == 10);
		HttpResult result {};
		char* body = nullptr;
		for (unsigned i = 0; i < 2; ++i)
			assert(fetchWithBudget("http://example.test/demand", &body, &result) == HTTP_EIO);
		assert(demand == 2);
		unblock = true;
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE))
			usleep(1000);
		assert(entered == 11);
		budget.spent = NavigationBudget::resourceLimitMs;
		budget.reportWorkers();
		unsigned requests = session.requests;
		assert(fetchWithBudget("http://example.test/unavailable", &body, &result) == HTTP_ETIMEOUT);
		assert(!body && session.requests == requests);
		session.skip_resources = 1;
		assert(fetchWithBudget("http://example.test/last", &body, &result) == HTTP_ETIMEOUT);
		assert(!body);
		session.skip_resources = 0;
		assert(fetchWithBudget("http://example.test/last", &body, &result) == HTTP_OK);
		assert(!strcmp(body, "http://example.test/last"));
		spiceOSFetchFree(body);
		assert(fetchWithBudget("http://example.test/last", &body, &result) == HTTP_ETIMEOUT);
		assert(!body && budget.spent == NavigationBudget::resourceLimitMs && session.requests == requests);
	}
	while (freed != 11)
		usleep(1000);

	renderer = pthread_self();
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		assert(spiceOSFetchEnqueue("http://example.test/async-slow", &session, received, 0));
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		while (!slowStarted || callbacks < 2) {
			queue.pump();
			usleep(1000);
		}
		assert(!budget.spent);
		budget.spent = NavigationBudget::resourceLimitMs;
		assert(queue.hasPending() && !queue.settle());
		session.cancel_render = 1;
		queue.drain();
		assert(discarded == 1 && !spiceOSFetchEnqueue);
	}
	releaseSlow = true;
	while (freed != 14)
		usleep(1000);
	// Leave an entire batch published but undelivered. Cancellation
	// discards it without running any callbacks on the next navigation.
	session.cancel_render = 0;
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		for (unsigned i = 0; i < 192; ++i)
			assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		assert(!spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE))
			usleep(1000);
		session.cancel_render = 1;
		queue.drain();
		assert(discarded == 193);
	}
	assert(callbacks == 2);
	session.cancel_render = 0;
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		for (unsigned i = 0; i < 64; ++i)
			assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE))
			usleep(1000);
		budget.spent = NavigationBudget::resourceLimitMs;
		assert(queue.settle() == 64 && !queue.settle());
		queue.drain();
		assert(callbacks == 66 && discarded == 193);
	}
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		slowStarted = releaseSlow = false;
		assert(spiceOSFetchEnqueue("http://example.test/async-slow", &session, received, 0));
		while (!slowStarted)
			usleep(1000);
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, releaseDuringCallback, 0));
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE) != 1)
			usleep(1000);
		budget.spent = NavigationBudget::resourceLimitMs;
		assert(queue.settle() == 2 && !queue.hasPending());
		assert(callbacks == 68 && budget.spent == NavigationBudget::resourceLimitMs);
	}
	// A blocked image must not hold up the first paint. A late reply
	// can still be delivered once, even after the wait budget expires.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		session.progressive = 1;
		slowStarted = releaseSlow = false;
		assert(spiceOSFetchEnqueue("http://example.test/async-slow", &session, received, 1));
		while (!slowStarted) usleep(1000);
		assert(queue.canDefer() && !queue.settle() && !budget.spent && !queue.needsRefresh());
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		assert(!queue.canDefer());
		assert(queue.settle() == 1 && queue.canDefer());
		// A forced stylesheet wait must also stop at the image boundary.
		assert(queue.onlyImages() && !queue.settleForced(20000));
		budget.spent = NavigationBudget::resourceLimitMs;
		releaseSlow = true;
		while (!queue.needsRefresh()) usleep(1000);
		assert(queue.refresh() == 1 && !queue.needsRefresh() && !queue.hasPending());
		assert(callbacks == 70);
	}
	// Navigation away must release retained handles without dispatching
	// an already published response to a replacement document.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 1));
		while (!queue.needsRefresh()) usleep(1000);
		assert(queue.canDefer());
	}
	assert(discarded == 194 && callbacks == 70 && !spiceOSFetchEnqueue);
	// Leave just one worker slot and hold it while both jobs queue.
	// The stylesheet must overtake the earlier image when it is released.
	while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		constexpr unsigned reserved = NavigationBudget::maxFetches - 1;
		__atomic_store_n(&NavigationBudget::running, reserved, __ATOMIC_RELEASE);
		slowStarted = releaseSlow = false;
		assert(spiceOSFetchEnqueue("http://example.test/async-slow", &session, received, 1));
		while (!slowStarted) usleep(1000);
		assert(spiceOSFetchEnqueue("http://example.test/fast-image", &session, received, 1));
		assert(spiceOSFetchEnqueue("http://example.test/fast-sheet", &session, received, 0));
		releaseSlow = true;
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE) != reserved) usleep(1000);
		__atomic_store_n(&NavigationBudget::running, 0, __ATOMIC_RELEASE);
		assert(priorityOrder == 2 && !queue.canDefer());
		queue.viewportLaidOut();
		assert(queue.canDefer());
		session.progressive = 0;
		assert(!queue.canDefer());
		session.progressive = 1;
		assert(!queue.settle() && queue.needsRefresh());
		assert(queue.refresh() == 3 && !queue.hasPending() && !queue.needsRefresh());
	}
	// A second reply arriving inside a background callback should join
	// the same repaint without waiting for another refresh command.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		slowStarted = releaseSlow = false;
		assert(spiceOSFetchEnqueue("http://example.test/async-slow", &session, received, 1));
		while (!slowStarted) usleep(1000);
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, releaseDuringCallback, 1));
		while (!queue.repliesReady()) usleep(1000);
		queue.viewportLaidOut();
		assert(queue.refresh() == 2 && !queue.hasPending());
		assert(!queue.needsRefresh() && !budget.spent);
	}
	// A stalled speculative request cannot block delivery of another
	// response. Once ready, its body is transferred exactly once.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		auto initial = entered.load();
		unblock = false;
		budget.speculate("http://example.test/", "/slow.css", false);
		budget.startWorkers();
		while (entered == initial) usleep(1000);
		assert(spiceOSFetchEnqueue("http://example.test/slow.css", &session, receivePrefetch, 0));
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		while (!queue.repliesReady()) usleep(1000);
		assert(queue.refresh() == 1 && !prefetched && queue.hasPending());
		unblock = true;
		while (!queue.needsRefresh()) usleep(1000);
		assert(queue.refresh() == 1 && prefetched == 1 && !queue.hasPending());
		assert(budget.reused == 1 && !budget.waitMs && !budget.spent);
	}
	// An unstarted batch has no worker left to publish the URL.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		budget.speculate("http://example.test/", "/fast", false);
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		assert(queue.settle() == 1 && !queue.hasPending());
		assert(budget.batch->jobs[0].state == NavigationBudget::Demand);
	}
	// Wrong MIME on an in-flight script triggers one normal demand load.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		auto initial = entered.load();
		unblock = false;
		budget.speculate("http://example.test/", "/fast-slow", true);
		budget.startWorkers();
		while (entered == initial) usleep(1000);
		assert(spiceOSFetchEnqueue("http://example.test/fast-slow", &session, received, 0));
		unblock = true;
		assert(queue.settle() == 1 && !budget.reused && !queue.hasPending());
	}
	// The renderer can drop the handle while the worker still owns the job.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		auto initial = entered.load();
		unblock = false;
		budget.speculate("http://example.test/", "/slow.css", false);
		budget.startWorkers();
		while (entered == initial) usleep(1000);
		assert(spiceOSFetchEnqueue("http://example.test/slow.css", &session, received, 0));
	}
	assert(discarded == 195);
	unblock = true;
	while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
	// One callback unblocks parsing while an unrelated non-image load
	// is still running. Neither normal nor forced waits should drain it.
	for (bool forced : {false, true}) {
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		slowStarted = releaseSlow = false;
		assert(spiceOSFetchEnqueue("http://example.test/async-slow", &session, received, 0));
		while (!slowStarted) usleep(1000);
		unsigned before = callbacks;
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		auto ready = [&] { return callbacks == before + 1; };
		if (forced) {
			budget.spent = NavigationBudget::resourceLimitMs;
			assert(queue.settleForced(1000, ready) == 1);
		} else
			queue.waitUntil(ready);
		assert(ready() && queue.hasPending() && !queue.onlyImages());
		queue.viewportLaidOut();
		releaseSlow = true;
		while (!queue.needsRefresh()) usleep(1000);
		assert(queue.refresh() == 1 && callbacks == before + 2 && !queue.hasPending());
	}
	// Only the first 64 replies can own response buffers. Two rounds
	// of refill must complete the remaining handles without a sync fetch.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		unsigned before = callbacks;
		for (unsigned i = 0; i < 192; ++i)
			assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		assert(callbacks == before);
		assert(queue.settle() == 192 && !queue.hasPending());
		assert(callbacks == before + 192);
	}
	// Accepted deferred images waiting behind a full pool must survive
	// the budget boundary, without starting until the idle poll.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		for (unsigned i = 0; i < 64; ++i)
			assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		budget.spent = NavigationBudget::resourceLimitMs;
		assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 1));
		assert(queue.settle() == 64 && queue.onlyImages() && !queue.repliesReady());
		while (!queue.needsRefresh()) usleep(1000);
		assert(queue.refresh() == 1 && !queue.hasPending());
	}
	// Earlier workers publish before decrementing the global worker count.
	while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
	// Expired budgets admit a bounded image batch only on a progressive
	// page. No worker may see it before the first idle poll.
	{
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		budget.spent = NavigationBudget::resourceLimitMs;
		session.progressive = 0;
		assert(!spiceOSFetchEnqueue("http://example.test/fast", &session, received, 1));
		session.progressive = 1;
		assert(!spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
		session.skip_resources = 1;
		assert(!spiceOSFetchEnqueue("http://example.test/fast", &session, received, 1));
		session.skip_resources = 0;
		for (unsigned i = 0; i < 64; ++i)
			assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 1));
		assert(!queue.settle() && !queue.settleForced(20000) && queue.onlyImages());
		assert(!__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE));
		while (!queue.needsRefresh()) usleep(1000);
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		assert(queue.refresh() == 64 && !queue.hasPending());
		assert(!spiceOSFetchEnqueue("http://example.test/fast", &session, received, 1));
		assert(budget.spent == NavigationBudget::resourceLimitMs);
	}

	// Even when every slot is an image, the next worker must see a
	// blocking sheet before starting another image. Keep the first
	// transfer in flight and verify that the displaced image survives.
	for (bool progressive : {false, true}) {
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		session.progressive = progressive;
		displacedFetches = 0;
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		constexpr unsigned reserved = NavigationBudget::maxFetches - 1;
		unsigned before = callbacks;
		priorityOrder = 0;
		slowStarted = releaseSlow = false;
		__atomic_store_n(&NavigationBudget::running, reserved, __ATOMIC_RELEASE);
		assert(spiceOSFetchEnqueue("http://example.test/async-slow", &session, received, 1));
		while (!slowStarted) usleep(1000);
		assert(spiceOSFetchEnqueue("http://example.test/fast-image", &session, received, 1));
		for (unsigned i = 2; i < 63; ++i)
			assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 1));
		assert(spiceOSFetchEnqueue("http://example.test/fast-displaced", &session, received, 1));
		assert(spiceOSFetchEnqueue("http://example.test/fast-sheet", &session, received, 0));
		releaseSlow = true;
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE) != reserved) usleep(1000);
		__atomic_store_n(&NavigationBudget::running, 0, __ATOMIC_RELEASE);
		assert(priorityOrder == 2);
		if (progressive) {
			// The promoted stylesheet and 63 original images have replied.
			// The displaced image takes the first newly available slot.
			queue.pump();
			assert(callbacks == before + 64 && queue.onlyImages());
			while (queue.hasPending()) {
				while (!queue.needsRefresh()) usleep(1000);
				queue.refresh();
			}
		} else
			assert(queue.settle() == 65);
		assert(callbacks == before + 65 && !queue.hasPending());
		assert(displacedFetches == 1);
	}
	// Force one ready response and another request blocked by the shared
	// cap. Release capacity before delivery, without another submission.
	for (bool fullPool : {false, true}) {
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		session.progressive = 0;
		slowStarted = releaseSlow = false;
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		unsigned before = callbacks;
		if (fullPool) {
			// Complete one slot first. Its refill must start the backlogged
			// request before any of the other 63 callbacks run.
			assert(spiceOSFetchEnqueue("http://example.test/fast", &session, received, 0));
			while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		}
		unsigned count = fullPool ? 63 : 1;
		for (unsigned i = 0; i < count; ++i)
			assert(spiceOSFetchEnqueue("http://example.test/fast", &session, expectConcurrentFetch, 0));
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		__atomic_store_n(&NavigationBudget::running, NavigationBudget::maxFetches, __ATOMIC_RELEASE);
		assert(spiceOSFetchEnqueue("http://example.test/async-slow", &session, received, 0));
		assert(!slowStarted && queue.repliesReady());
		__atomic_store_n(&NavigationBudget::running, 0, __ATOMIC_RELEASE);
		queue.pump();
		assert(slowStarted && releaseSlow);
		assert(queue.settle() == 1 && callbacks == before + (fullPool ? 65 : 2));
	}

	// Saturate TLS with prefetches, then stop servicing the renderer.
	// A finishing prefetch worker must pick up ordinary demand itself.
	for (bool abandon : { false, true }) {
		while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, true);
		releaseTLS = slowStarted = releaseSlow = false;
		auto initial = entered.load();
		for (auto path : { "/a.css", "/b.css", "/c.css" })
			budget.speculate("https://example.test/", path, false);
		budget.startWorkers();
		for (int i = 0; i < 1000 && entered < initial + 3; ++i) usleep(1000);
		assert(entered == initial + 3);
		assert(spiceOSFetchEnqueue("https://example.test/async-slow", &session, received, 0));
		assert(!slowStarted);
		// In the second run discard the queue and budget before the
		// speculative workers return. No demand transfer may start.
		if (abandon) break;
		releaseTLS = true;
		for (int i = 0; i < 500 && !slowStarted; ++i) usleep(1000);
		assert(slowStarted);
		releaseSlow = true;
		assert(queue.settle() == 1 && !queue.hasPending());
	}
	releaseSlow = true; // A late start should fail the assertion without hanging.
	releaseTLS = true;
	while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
	assert(!slowStarted);
	// A second ready script gets a fresh cancellation check before it runs.
	for (bool cancel : { false, true }) {
		using namespace SpiceOSRenderWork;
		static unsigned long now;
		now = 0;
		unsigned calls = 0;
		Work work { nullptr, [] { return now; }, [] { }, 0 };
		active = &work;
		work.deferredParser = &calls;
		work.runNext = [](void* context, bool cancelled) {
			assert(active->runningDeferred && !active->runNext && !active->deferredParser);
			auto& count = *static_cast<unsigned*>(context);
			++count;
			if (cancelled) return false;
			now += 40;
			return count == 1;
		};
		finishReply([&] { return cancel && calls == 1; });
		assert(calls == 2 && !work.runningDeferred);
		assert(work.deferredMs == (cancel ? 40 : 80) && work.longestDeferred == 40);
		assert(work.yields[Deferred] == (cancel ? 0u : 1u));
		active = nullptr;
	}
	// A continuation runs between replies, after the response slot is
	// released. Cancellation during a yield must be observed on resume.
	for (bool cancel : { false, true }) {
		using namespace SpiceOSRenderWork;
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		static unsigned long clockMs;
		static unsigned resumed;
		static bool cancelOnYield;
		cancelOnYield = cancel;
		resumed = 0;
		clockMs = 0;
		Work work { &session, [] { return clockMs; }, [] {
			assert(!active->delivering && !active->resume);
			if (cancelOnYield) session.cancel_render = 1;
		}, 0 };
		active = &work;
		auto finish = [](void* handle, char* body, const HttpResult* result, int abandon) {
			assert(!abandon && result && active->delivering && !active->resume);
			spiceOSFetchFree(body);
			active->parser = handle;
			active->resume = [](void* parser, bool cancelled) {
				assert(!active->delivering && !active->parser && !active->resume);
				assert(!static_cast<ResourceQueue*>(parser)->hasPending());
				assert(cancelled == cancelOnYield);
				++resumed;
			};
		};
		assert(spiceOSFetchEnqueue("http://example.test/fast", &queue, finish, 0));
		while (!queue.repliesReady()) usleep(1000);
		queue.pump();
		assert(resumed == 1 && work.yields[Completion] == 1);
		session.cancel_render = 0;
		cancelOnYield = false;
		clockMs = 31;
		for (int i = 0; i < 8; ++i) checkpoint(Style);
		assert(!work.yields[Style]);
		for (auto stage : { Style, Tree, Layout }) {
			clockMs += 32;
			for (int i = 0; i < 8; ++i) checkpoint(stage);
			assert(work.yields[stage] == 1);
		}
		active = nullptr;
	}
	// Both replies are ready before the pump starts. Neither another
	// delivery nor a worker may run the continuation out of order.
	{
		using namespace SpiceOSRenderWork;
		NavigationBudget budget(&session);
		ResourceQueue queue(budget, false);
		static unsigned step;
		Work work { &session, [] { return 0UL; }, [] {
			assert(step == 1 && !active->delivering);
			++step;
			ResourceQueue::serviceTransfers();
		}, 0 };
		active = &work;
		auto deliver = [](void* handle, char* body, const HttpResult* result, int abandon) {
			assert(!abandon && result && active->delivering);
			spiceOSFetchFree(body);
			if (handle == &session) {
				assert(step == 0);
				++step;
				active->parser = handle;
				active->resume = [](void* parser, bool cancelled) {
					assert(parser == &session && !cancelled && step == 2);
					assert(pthread_equal(renderer, pthread_self()));
					++step;
				};
			} else {
				assert(step == 3);
				++step;
			}
		};
		for (void* handle : { static_cast<void*>(&session), static_cast<void*>(&queue) }) {
			assert(spiceOSFetchEnqueue("http://example.test/fast", handle, deliver, 0));
			while (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)) usleep(1000);
		}
		queue.pump();
		assert(step == 4 && !queue.hasPending());
		active = nullptr;
	}
}
