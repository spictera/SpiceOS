#pragma once
#include "NavigationBudget.h"

// Only the renderer owns WebCore references. Workers see copied URLs and
// native response buffers. A worker can finish after the page is discarded.
class ResourceQueue {
	static constexpr unsigned capacity = 64;
	enum : unsigned { Empty, Pending, Loading };
	struct Slot {
		unsigned state = Empty, next = 0;
		char url[HTTP_URL_SIZE];
		HttpResult result;
		char* body = nullptr;
		int status;
	};
	struct Pool {
		Slot slots[capacity];
		// Workers push one-based indices. Only the renderer detaches lists
		// and recycles slots, so a late reply cannot reach another page.
		unsigned replies = 0;
		void publish(Slot& slot)
		{
			unsigned index = static_cast<unsigned>(&slot - slots) + 1;
			slot.next = __atomic_load_n(&replies, __ATOMIC_RELAXED);
			while (!__atomic_compare_exchange_n(&replies, &slot.next, index, true,
				__ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) { }
		}

		unsigned takeReplies()
		{
			unsigned head = __atomic_exchange_n(&replies, 0, __ATOMIC_ACQUIRE);
			unsigned first = 0;
			while (head) {
				auto& slot = slots[head - 1];
				unsigned next = slot.next;
				slot.next = first;
				first = head;
				head = next;
			}
			return first;
		}
		unsigned refs = 1, stopped = 0, started = 0;
		void release()
		{
			if (__atomic_sub_fetch(&refs, 1, __ATOMIC_ACQ_REL))
				return;
			for (auto& slot : slots)
				spiceOSFetchFree(slot.body);
			delete this;
		}
		static void* run(void* context)
		{
			auto& pool = *static_cast<Pool*>(context);
			for (;;) 
			{
				bool claimed = false;
				for (auto& slot : pool.slots) 

				{
					if (__atomic_load_n(&pool.stopped, __ATOMIC_ACQUIRE))
						break;
					unsigned expected = Pending;
					if (!__atomic_compare_exchange_n(&slot.state, &expected, Loading, false, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
						continue;
					claimed = true;
					__atomic_fetch_add(&pool.started, 1, __ATOMIC_RELAXED);
					slot.status = __real_spiceOSFetchURL(slot.url, &slot.body, &slot.result);
					pool.publish(slot);
				}
				if (!claimed)
					break;
			}
			__atomic_fetch_sub(&NavigationBudget::running, 1, __ATOMIC_RELEASE);
			pool.release();
			return nullptr;
		}
	};
	struct Receiver {
		void* handle = nullptr;
		SpiceFetchComplete finish = nullptr;
		bool image = false;
	};
	Receiver receivers[capacity];
	Pool* pool = nullptr;
	NavigationBudget& budget;
	unsigned pending = 0, submitted = 0, completed = 0, reported = 0;
	unsigned long waitedTotal = 0;
	unsigned pendingImages = 0;
	unsigned images = 0, failed = 0, unsupported = 0, timedOut = 0;
	unsigned limit;
	static inline ResourceQueue* active = nullptr;

	bool stopped() const
	{
		auto& session = *budget.session;
		return budget.spent >= NavigationBudget::resourceLimitMs
			|| __atomic_load_n(&session.cancel_render, __ATOMIC_ACQUIRE)
			|| __atomic_load_n(&session.skip_resources, __ATOMIC_ACQUIRE);
	}

	// A completed response already holds its bytes. Only cancellation
	// discards those; exhausting the wait budget stops new work and waiting
	// but must not throw away responses that are ready to deliver.
	bool cancelled() const
	{
		auto& session = *budget.session;
		return __atomic_load_n(&session.cancel_render, __ATOMIC_ACQUIRE)
			|| __atomic_load_n(&session.skip_resources, __ATOMIC_ACQUIRE);
	}

	// The renderer is the only producer and the only task starting workers.
	// An exiting worker may miss a publication. Each checkpoint retries it.
	bool schedule()
	{
		unsigned waiting = 0;
		for (auto& slot : pool->slots)
			waiting += __atomic_load_n(&slot.state, __ATOMIC_ACQUIRE) == Pending;
		if (!waiting || __atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE) >= limit)
			return true;
		pthread_attr_t attr;
		if (pthread_attr_init(&attr))
			return false;
		bool ok = !pthread_attr_setstacksize(&attr, 256 * 1024)
			&& !pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
		while (ok && waiting-- && __atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE) < limit) 
		{
			pthread_t thread;
			__atomic_fetch_add(&NavigationBudget::running, 1, __ATOMIC_RELAXED);
			__atomic_fetch_add(&pool->refs, 1, __ATOMIC_RELAXED);
			if (pthread_create(&thread, &attr, Pool::run, pool)) 
			{
				__atomic_fetch_sub(&NavigationBudget::running, 1, __ATOMIC_RELEASE);
				pool->release();
				ok = false;
			}
		}
		pthread_attr_destroy(&attr);
		return ok;
	}

	bool submit(const char* url, void* handle, SpiceFetchComplete finish, bool image)
	{
		if (stopped() || pending == capacity || strlen(url) >= HTTP_URL_SIZE)
			return false;
		// Preserve the prefetch claim, validation and single-use rules.
		for (unsigned i = 0; i < budget.queued; ++i) {
			auto& job = budget.batch->jobs[i];
			if (!job.consumed && !strcmp(job.url, url))
				return false;
		}
		if (!pool)
			pool = new (std::nothrow) Pool;
		if (!pool)
			return false;
		for (unsigned i = 0; i < capacity; ++i) 
		{
			if (receivers[i].finish)
				continue;
			auto& slot = pool->slots[i];
			strcpy(slot.url, url);
			receivers[i] = { handle, finish, image };
			pendingImages += image;
			++pending;
			++submitted;
			__atomic_store_n(&slot.state, Pending, __ATOMIC_RELEASE);
			schedule();
			return true;
		}
		return false;
	}

	void close(bool abandon)
	{
		spiceOSFetchEnqueue = nullptr;
		active = nullptr;
		if (!pool)
			return;
		__atomic_store_n(&pool->stopped, 1, __ATOMIC_RELEASE);
		for (auto& receiver : receivers) 
		{
			if (receiver.finish)
				receiver.finish(receiver.handle, nullptr, nullptr, abandon);
			receiver = { };
		}
		if (submitted)
			printf("WebCore async submitted=%u completed=%u wait_ms=%lu images=%u failed=%u unsupported=%u timeout=%u discarded=%u\n",
				submitted, completed, waitedTotal, images, failed, unsupported, timedOut, pending);
		pending = 0;
		pool->release();
		pool = nullptr;
	}
public:
	ResourceQueue(NavigationBudget& navigation, bool tls)
		: budget(navigation)
		, limit(tls ? NavigationBudget::maxTLSFetches : NavigationBudget::maxFetches)
	{
		active = this;
		spiceOSFetchEnqueue = [](const char* url, void* handle, SpiceFetchComplete finish, int image) -> int
		{
			return active->submit(url, handle, finish, image);
		};
	}
	~ResourceQueue() { close(true); }
	ResourceQueue(const ResourceQueue&) = delete;
	ResourceQueue& operator=(const ResourceQueue&) = delete;

	bool hasPending() const { return pending != 0; }
	bool canDefer() const
	{
		return budget.session->progressive && pending && !cancelled()
			&& (pending == pendingImages || stopped());
	}
	bool repliesReady() const
	{
		return pending && __atomic_load_n(&pool->replies, __ATOMIC_ACQUIRE);
	}
	// Accepted jobs can outlive the foreground wait budget. A worker
	// may exit just as a new slot is published, so retry from idle.
	bool needsRefresh()
	{
		if (!pending) return false;
		if (cancelled() || repliesReady()) return true;
		return !schedule() && !__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE);
	}
	unsigned refresh()
	{
		unsigned before = completed;
		if (!cancelled()) pump();
		if (cancelled() || (pending && !repliesReady() && !schedule()
			&& !__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)))
			finish();
		return completed - before;
	}

	void pump()
	{
		if (!pending)
			return;
		unsigned started = __atomic_load_n(&pool->started, __ATOMIC_RELAXED);
		__atomic_fetch_add(&budget.session->requests, started - reported, __ATOMIC_RELAXED);
		reported = started;
		unsigned head = pool->takeReplies();
		while (head && !cancelled()) 
		{
			unsigned i = head - 1;
			auto& slot = pool->slots[i];
			head = slot.next;
			// A callback may enqueue more loads. Keep this slot occupied
			// until the callback has consumed the response metadata.
			// Count HTTP responses here. Only WebCore knows whether the
			// client still wants the image and whether decoding succeeds.
			if (slot.status || slot.result.status < 200 || slot.result.status >= 300) {
				++failed;
				unsupported += slot.status == HTTP_ECONTENT;
				timedOut += slot.status == HTTP_ETIMEOUT;
			} else if (!strncasecmp(slot.result.content_type, "image/", 6))
				++images;
			auto* body = slot.body;
			slot.body = nullptr;
			receivers[i].finish(receivers[i].handle, body, slot.status ? nullptr : &slot.result, false);
			pendingImages -= receivers[i].image;
			receivers[i] = { };
			__atomic_store_n(&slot.state, Empty, __ATOMIC_RELEASE);
			--pending;
			++completed;
		}
		if (pending && !stopped() && !schedule() && !__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE))
			budget.spent = NavigationBudget::resourceLimitMs;
	}

	unsigned long wait()
	{
		auto stage = budget.stage;
		unsigned long waited = 0;
		while (pending && !stopped()) 
		{
			pump();
			if (!pending || stopped() || canDefer())
				break;
			budget.phase(WC_RESOURCE);
			auto start = NavigationBudget::now();
			timespec delay { 0, 1000000 };
			nanosleep(&delay, nullptr);
			auto elapsed = NavigationBudget::now() - start;
			budget.spent += elapsed;
			waited += elapsed;
			budget.phase(stage);
		}
		// Deliver anything that finished while the budget ran out.
		if (pending)
			pump();
		waitedTotal += waited;
		return waited;
	}

	// Wait for pending work within the budget without closing the queue.
	// Callbacks may enqueue more loads (for example fonts requested by a
	// style resolve) that later phases must still be able to submit.
	unsigned settle()
	{
		unsigned before = completed;
		wait();
		// At the deadline, callbacks can run long enough for more replies
		// to arrive. Deliver those together before the next layout. The
		// closed budget prevents new submissions, bounding this drain.
		while (pending && !cancelled() && stopped()
			&& __atomic_load_n(&pool->replies, __ATOMIC_ACQUIRE))
			pump();
		return completed - before;
	}

	void drain()
	{
		wait();
		if (pending)
			budget.session->limited |= 1;
		close(__atomic_load_n(&budget.session->cancel_render, __ATOMIC_ACQUIRE));
	}

	void finish()
	{
		if (pending)
			budget.session->limited |= 1;
		close(__atomic_load_n(&budget.session->cancel_render, __ATOMIC_ACQUIRE));
	}
};
