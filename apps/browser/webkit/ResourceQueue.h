#pragma once
#include "NavigationBudget.h"
#include "port/resources/display/SpiceOSRenderWork.h"
#include <memory>

// Only the renderer owns WebCore references. Workers see copied URLs and
// native response buffers. A worker can finish after the page is discarded.
class ResourceQueue {
	static constexpr unsigned capacity = 64;
	enum : unsigned { 
		Empty, 
		Pending, 
		PendingImage, 
		Loading, 
		DeferredImage 
	};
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
			while (!__atomic_compare_exchange_n(&replies, &slot.next, index, true, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) { }
		}

		unsigned takeReplies()
		{
			unsigned head = __atomic_exchange_n(&replies, 0, __ATOMIC_ACQUIRE);
			unsigned first = 0;
			while (head) 
			{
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
		// Prefer scripts and stylesheets over queued images. Recheck
		// priority after every fetch, including when a slot is reused.
		Slot* claim()
		{
			for (unsigned kind = Pending; kind <= PendingImage; ++kind) 
			{
				for (auto& slot : slots) 
				{
					if (__atomic_load_n(&slot.state, __ATOMIC_RELAXED) != kind)
						continue;
					unsigned expected = kind;
					if (__atomic_compare_exchange_n(&slot.state, &expected, Loading, false, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
						return &slot;
				}
			}
			return nullptr;
		}
		unsigned inherited = 0;
		static void drain(void* context, bool inheritedWorker)
		{
			auto& pool = *static_cast<Pool*>(context);
			while (!__atomic_load_n(&pool.stopped, __ATOMIC_ACQUIRE)) 
			{
				auto* slot = pool.claim();
				if (!slot || __atomic_load_n(&pool.stopped, __ATOMIC_ACQUIRE))
					break;
				__atomic_fetch_add(&pool.started, 1, __ATOMIC_RELAXED);
				if (inheritedWorker)
					__atomic_fetch_add(&pool.inherited, 1, __ATOMIC_RELAXED);
				slot->status = __real_spiceOSFetchURL(slot->url, &slot->body, &slot->result);
				pool.publish(*slot);
			}
		}
		static void* run(void* context)
		{
			auto& pool = *static_cast<Pool*>(context);
			drain(context, false);
			__atomic_fetch_sub(&NavigationBudget::running, 1, __ATOMIC_RELEASE);
			pool.release();
			return nullptr;
		}
	};
	struct Receiver {
		void* handle = nullptr;
		SpiceFetchComplete finish = nullptr;
		bool image = false;
		unsigned order = 0;
		NavigationBudget::Fetch* prefetch = nullptr;
	};
	Receiver receivers[capacity];
	// Retain only request metadata when a burst fills the response pool.
	// This storage is accessed exclusively by the renderer. A worker can
	// never hold a pointer to a waiting WebCore handle.
	static constexpr unsigned backlogLimit = 128;
	struct Waiting {
		Receiver receiver;
		char url[HTTP_URL_SIZE];
		bool deferred;
	};
	std::unique_ptr<Waiting[]> backlog;
	unsigned waitingCount = 0, queuedTotal = 0, overflow = 0, promoted = 0;

	// Only the renderer touches receivers. NavigationBudget retains the
	// speculative batch until after this queue has released its handles.
	static_assert(capacity <= 64);
	uint64_t awaitingPrefetch = 0;
	unsigned joined = 0;
	Pool* pool = nullptr;
	NavigationBudget& budget;
	unsigned pending = 0, submitted = 0, completed = 0, reported = 0;
	unsigned long waitedTotal = 0;
#ifdef SPICEOS_COMPLETION_PROFILE
	unsigned long deliveryMs = 0, slowestMs = 0;
	unsigned slowestStatus = 0;
	struct Delivery {
		unsigned count = 0;
		size_t bytes = 0;
		unsigned long total = 0, longest = 0;
		unsigned long document = 0, style = 0, tree = 0, layout = 0, script = 0;
	};
	enum Kind { Sheet, Script, Image, Other, Error, KindCount };
	Delivery deliveries[KindCount];

	static Kind responseKind(const Slot& slot)
	{
		if (slot.status || slot.result.status < 200 || slot.result.status >= 300)
			return Error;
		auto* type = slot.result.content_type;
		if (!strcasecmp(type, "text/css")) return Sheet;
		if (!strncasecmp(type, "image/", 6)) return Image;
		if (!strcasecmp(type, "text/javascript") || !strcasecmp(type, "application/javascript")
			|| !strcasecmp(type, "text/ecmascript") || !strcasecmp(type, "application/ecmascript")
			|| !strcasecmp(type, "application/x-javascript"))
			return Script;
		return Other;
	}
#endif
	bool viewportReady = false;
	unsigned pendingImages = 0, deferredImages = 0;
	unsigned images = 0, failed = 0, unsupported = 0, timedOut = 0, imageFailureLogs = 0;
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
		if (__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE) >= limit)
			return true;
		unsigned waiting = 0;
		for (auto& slot : pool->slots) 
		{
			unsigned state = __atomic_load_n(&slot.state, __ATOMIC_ACQUIRE);
			waiting += state == Pending || state == PendingImage;
		}
		if (!waiting)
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

	// Workers never receive a pointer to a WebCore handle. At parser and
	// idle checkpoints, transfer completed speculative bodies into the
	// ordinary reply queue without waiting for any particular worker.
	void collectPrefetches()
	{
		for (auto mask = awaitingPrefetch; mask; mask &= mask - 1) 
		{
			unsigned i = __builtin_ctzll(mask);
			auto& receiver = receivers[i];
			auto& job = *receiver.prefetch;
			unsigned state = __atomic_load_n(&job.state, __ATOMIC_ACQUIRE);
			if (state == NavigationBudget::Fetching)
				continue;
			if (state == NavigationBudget::Queued) 
			{
				// Worker creation can fail, or the batch can stop at the
				// deadline. Claim an orphan before retrying on demand.
				if (__atomic_load_n(&budget.batch->refs, __ATOMIC_ACQUIRE) != 1
					|| !job.claim(NavigationBudget::Demand))
					continue;
			}
			awaitingPrefetch &= ~(UINT64_C(1) << i);
			receiver.prefetch = nullptr;
			auto& slot = pool->slots[i];
			if (state == NavigationBudget::Ready && job.valid()) 
			{
				slot.result = job.response;
				slot.status = HTTP_OK;
				slot.body = job.body;
				job.body = nullptr;
				++budget.reused;
				++joined;
				puts(job.script ? "WebCore speculative script reused" : "WebCore speculative stylesheet reused");
			} 
			else if (!stopped()) 
			{
				// A rejected speculation gets the usual one demand retry.
				__atomic_store_n(&slot.state, receiver.image ? PendingImage : Pending, __ATOMIC_RELEASE);
				continue;
			} 
			else 
			{
				slot.status = HTTP_ETIMEOUT;
				budget.session->limited |= 1;
			}
			pool->publish(slot);
		}
	}

	void activate(unsigned i, const char* url, Receiver receiver, bool defer)
	{
		auto& slot = pool->slots[i];
		strcpy(slot.url, url);
		receivers[i] = receiver;
		if (receiver.prefetch)
			awaitingPrefetch |= UINT64_C(1) << i;
		else 
		{
			unsigned state = defer ? DeferredImage : receiver.image ? PendingImage : Pending;
			__atomic_store_n(&slot.state, state, __ATOMIC_RELEASE);
		}
	}

	// Workers can only prioritize requests already in the response pool.
	// Reclaim an unclaimed image from the end of their scan, keeping its
	// original queue order. A worker that won the claim keeps its transfer.
	bool promote(Waiting& displaced, const char* url, Receiver receiver)
	{
		for (unsigned i = capacity; i--;) 
		{
			auto& slot = pool->slots[i];
			if (__atomic_load_n(&slot.state, __ATOMIC_RELAXED) != PendingImage)
				continue;
			unsigned expected = PendingImage;
			if (!__atomic_compare_exchange_n(&slot.state, &expected, Empty, false,
				__ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
				continue;
			displaced.receiver = receivers[i];
			strcpy(displaced.url, slot.url);
			displaced.deferred = false;
			activate(i, url, receiver, false);
			++promoted;
			return true;
		}
		return false;
	}

	void refill(unsigned i)
	{
		if (!waitingCount || cancelled())
			return;
		// Prefer blocking resources. Keep FIFO order within each priority.
		Waiting* next = nullptr;
		for (unsigned j = 0; j < backlogLimit; ++j) 
		{
			auto& item = backlog[j];
			if (!item.receiver.finish) continue;
			if (!next || (next->receiver.image && !item.receiver.image)
				|| (next->receiver.image == item.receiver.image && item.receiver.order < next->receiver.order))
				next = &item;
		}
		bool runnable = !next->deferred && !next->receiver.prefetch;
		activate(i, next->url, next->receiver, next->deferred);
		next->receiver = { };
		--waitingCount;
		// Workers can exit while the pool is full of completed replies.
		// Start this transfer before the next callback can enter WebCore.
		if (runnable && !stopped())
			schedule();
	}

	bool submit(const char* url, void* handle, SpiceFetchComplete finish, bool image)
	{
		// Expiring the foreground budget must not discard pictures that
		// the parser discovers later. Keep one bounded batch unpublished
		// until the initial viewport has been handed back to Workbench.
		bool defer = budget.spent >= NavigationBudget::resourceLimitMs;
		if (cancelled() || strlen(url) >= HTTP_URL_SIZE
			|| (defer && (!image || !budget.session->progressive || deferredImages >= capacity)))
			return false;
		NavigationBudget::Fetch* prefetch = nullptr;
		for (unsigned i = 0; i < budget.queued; ++i) 
		{
			auto& job = budget.batch->jobs[i];
			if (job.consumed || strcmp(job.url, url))
				continue;
			// A ready hit can be consumed immediately by fetchWithBudget.
			// An unfinished hit must not send the parser into its wait loop.
			if (defer || (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) == NavigationBudget::Ready && job.valid()))
				return false;
			prefetch = &job;
			break;
		}
		if (!pool) {
			pool = new (std::nothrow) Pool;
			auto* batch = budget.batch;
			if (pool && batch && batch->count && !batch->demand) {
				__atomic_fetch_add(&pool->refs, 1, __ATOMIC_RELAXED);
				batch->demand = pool;
				batch->drainDemand = [](void* context) { Pool::drain(context, true); };
				batch->releaseDemand = [](void* context) { static_cast<Pool*>(context)->release(); };
				__atomic_store_n(&batch->attached, 1, __ATOMIC_RELEASE);
			}
		}
		if (!pool)
			return false;
		Receiver receiver { handle, finish, image, submitted, prefetch };
		if (pending >= capacity) 
		{
			if (!backlog)
				backlog.reset(new (std::nothrow) Waiting[backlogLimit]);
			if (!backlog || waitingCount == backlogLimit) 
			{
				++overflow;
				return false;
			}
			unsigned i = 0;
			while (backlog[i].receiver.finish) ++i;
			auto& item = backlog[i];
			if (image || !pendingImages || !promote(item, url, receiver)) 
			{
				item.receiver = receiver;
				strcpy(item.url, url);
				item.deferred = defer;
			} 
			else if (!prefetch)
				schedule();
			++waitingCount;
			++queuedTotal;
		} 
		else 
		{
			unsigned i = 0;
			while (receivers[i].finish) ++i;
			activate(i, url, receiver, defer);
			if (!prefetch && !defer) schedule();
		}
		if (prefetch) prefetch->consumed = true;
		if (defer) ++deferredImages;
		pendingImages += image;
		++pending;
		++submitted;
		return true;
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
		if (waitingCount) 
		{
			for (unsigned i = 0; i < backlogLimit; ++i) 
			{
				auto& receiver = backlog[i].receiver;
				if (receiver.finish)
					receiver.finish(receiver.handle, nullptr, nullptr, abandon);
			}
			backlog.reset();
			waitingCount = 0;
		}
		if (submitted)
			printf("WebCore async submitted=%u completed=%u wait_ms=%lu images=%u failed=%u unsupported=%u timeout=%u discarded=%u deferred_images=%u joined=%u queued=%u overflow=%u\n",
				submitted, completed, waitedTotal, images, failed, unsupported, timedOut, pending, deferredImages, joined, queuedTotal, overflow);
		pending = 0;
		pool->release();
		pool = nullptr;
	}
public:
	// Called with WebCore traversal state live. Only start native work.
	// Deliveries must wait until the entire traversal has unwound.
	static void serviceTransfers()
	{
		if (!active || !active->pool)
			return;
		auto& queue = *active;
		queue.budget.reportWorkers();
		auto started = __atomic_load_n(&queue.pool->started, __ATOMIC_RELAXED);
		__atomic_fetch_add(&queue.budget.session->requests, started - queue.reported, __ATOMIC_RELAXED);
		queue.reported = started;
		if (!queue.stopped())
			queue.schedule();
	}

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

#ifdef SPICEOS_COMPLETION_PROFILE
	void reportDelivery() const
	{
		printf("WebCore parser replies=%u delivery_ms=%lu slowest_ms=%lu slowest_http=%u\n",
			completed, deliveryMs, slowestMs, slowestStatus);
		constexpr const char* names[] = { "css", "script", "image", "other", "error" };
		static_assert(sizeof(names) / sizeof(*names) == KindCount);
		for (unsigned i = 0; i < KindCount; ++i) {
			auto& d = deliveries[i];
			if (!d.count) continue;
			printf("WebCore delivery %s count=%u bytes=%zu total_ms=%lu longest_ms=%lu document_ms=%lu style_ms=%lu tree_ms=%lu layout_ms=%lu script_ms=%lu\n",
				names[i], d.count, d.bytes, d.total, d.longest, d.document, d.style, d.tree, d.layout, d.script);
		}
	}
#endif
	void reportWorkers(const char* phase) const
	{
		if (!pool) return;
		unsigned runnable = 0, deferred = 0, ready = 0;
		for (auto& slot : pool->slots) {
			auto state = __atomic_load_n(&slot.state, __ATOMIC_RELAXED);
			runnable += state == Pending || state == PendingImage;
			deferred += state == DeferredImage;
		}
		// Published links are immutable until this renderer detaches them.
		for (auto i = __atomic_load_n(&pool->replies, __ATOMIC_ACQUIRE); i; i = pool->slots[i - 1].next)
			++ready;
		printf("WebCore workers %s running=%u limit=%u runnable=%u ready=%u deferred=%u backlog=%u prefetch=%u started=%u wait_ms=%lu inherited=%u\n",
			phase, __atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE), limit,
			runnable, ready, deferred, waitingCount, unsigned(__builtin_popcountll(awaitingPrefetch)),
			__atomic_load_n(&pool->started, __ATOMIC_RELAXED), budget.spent, __atomic_load_n(&pool->inherited, __ATOMIC_RELAXED));
	}

	void reportBacklog() const
	{
		printf("WebCore queue pending=%u waiting=%u queued=%u overflow=%u joined=%u images=%u promoted=%u\n",
			pending, waitingCount, queuedTotal, overflow, joined, pendingImages, promoted);
	}
	bool hasPending() const { return pending != 0; }
	bool onlyImages() const
	{
		return budget.session->progressive && pending && pending == pendingImages;
	}
	bool canDefer() const
	{
		return budget.session->progressive && pending && !cancelled()
			&& (viewportReady || pending == pendingImages || stopped());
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
		if (cancelled()) return true;
		collectPrefetches();
		if (deferredImages)
		{
			if (waitingCount)
				for (unsigned i = 0; i < backlogLimit; ++i)
					backlog[i].deferred = false;
			for (auto& slot : pool->slots) 
			{
				if (__atomic_load_n(&slot.state, __ATOMIC_RELAXED) == DeferredImage)
					__atomic_store_n(&slot.state, PendingImage, __ATOMIC_RELEASE);
			}
		}
		// A ready reply can trigger layout and painting. Let eligible
		// transfers overlap that work, including released deferred images.
		bool scheduled = schedule();
		return repliesReady() || (!scheduled && !__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE));
	}
	// Only called after parsing, blocking sheets and layout are complete.
	// Keep the entire batch together for one background layout and paint.
	void viewportLaidOut() { viewportReady = true; }
	unsigned refresh()
	{
		unsigned before = completed;
		if (!cancelled()) pump();
		// Image decoding can take longer than a fetch. Collect replies that
		// arrived during delivery before paying for another layout and paint.
		// One extra detach bounds the batch even if callbacks enqueue work.
		if (!cancelled() && repliesReady()) pump();
		if (cancelled() || (pending && !repliesReady() && !schedule()
			&& !__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE)))
			finish();
		return completed - before;
	}

	void pump()
	{
		if (!pending)
			return;
		if (!cancelled()) collectPrefetches();
		unsigned started = __atomic_load_n(&pool->started, __ATOMIC_RELAXED);
		__atomic_fetch_add(&budget.session->requests, started - reported, __ATOMIC_RELAXED);
		reported = started;
		unsigned head = pool->takeReplies();
		// Speculative workers and older pages share the worker cap. Slots
		// published while it was full can now run alongside delivery.
		if (head && !stopped())
			schedule();
		while (head && !cancelled()) 
		{
			unsigned i = head - 1;
			auto& slot = pool->slots[i];
			head = slot.next;
			// A callback may enqueue more loads. Keep this slot occupied
			// until the callback has consumed the response metadata.
			// Count HTTP responses here. Only WebCore knows whether the
			// client still wants the image and whether decoding succeeds.
			if (slot.status || slot.result.status < 200 || slot.result.status >= 300) 
			{
				++failed;
				unsupported += slot.status == HTTP_ECONTENT;
				timedOut += slot.status == HTTP_ETIMEOUT;
				if (receivers[i].image && imageFailureLogs < 8)
				{
					++imageFailureLogs;
					printf("WebCore image failed err=%d http=%u type=%s url_len=%zu\n",
						slot.status, slot.result.status, slot.result.content_type, strlen(slot.url));
				}
			} 
			else if (!strncasecmp(slot.result.content_type, "image/", 6))
				++images;
			auto* body = slot.body;
			slot.body = nullptr;
#ifdef SPICEOS_COMPLETION_PROFILE
			// Snapshot inclusive WebCore timers outside the callback. A
			// single response can finish parsing and build the render tree.
			auto& delivery = deliveries[responseKind(slot)];
			++delivery.count;
			if (!slot.status) delivery.bytes += slot.result.length;
			CompletionProfile::Snapshot before;
			auto scriptBefore = budget.scriptSpent;
			auto prior = CompletionProfile::scripts;
			auto workersBefore = __atomic_load_n(&NavigationBudget::running, __ATOMIC_RELAXED);
			auto startsBefore = __atomic_load_n(&pool->started, __ATOMIC_RELAXED);
			auto start = NavigationBudget::now();
#endif
			auto* work = SpiceOSRenderWork::active;
			if (work)
				work->delivering = true;
			receivers[i].finish(receivers[i].handle, body, slot.status ? nullptr : &slot.result, false);
			if (work)
				work->delivering = false;
#ifdef SPICEOS_COMPLETION_PROFILE
			auto elapsed = NavigationBudget::now() - start;
			if (elapsed >= 1000) {
				auto& current = CompletionProfile::scripts;
				printf("WebCore slow reply ms=%lu workers_before=%u workers_after=%u new_fetches=%u kind=%u bytes=%zu order=%u\n",
					elapsed, workersBefore, __atomic_load_n(&NavigationBudget::running, __ATOMIC_RELAXED),
					__atomic_load_n(&pool->started, __ATOMIC_RELAXED) - startsBefore,
					unsigned(responseKind(slot)), slot.status ? size_t(0) : slot.result.length, receivers[i].order);
				printf("WebCore reply stages order=%u blocking_ms=%lu deferred_ms=%lu pending_ms=%lu evaluate_ms=%lu globals_ms=%lu bytecode_ms=%lu execution_ms=%lu programs=%u chars=%zu\n",
					receivers[i].order, current.blocking.ms - prior.blocking.ms,
					current.deferred.ms - prior.deferred.ms, current.pending.ms - prior.pending.ms,
					current.evaluate.ms - prior.evaluate.ms, current.globals.ms - prior.globals.ms,
					current.bytecode.ms - prior.bytecode.ms, budget.scriptSpent - scriptBefore,
					current.programs - prior.programs, current.characters - prior.characters);
			}
			delivery.total += elapsed;
			if (elapsed > delivery.longest) delivery.longest = elapsed;
			delivery.document += CompletionProfile::document.ms - before.doc.ms;
			delivery.style += CompletionProfile::resolve.ms - before.style.ms;
			delivery.tree += CompletionProfile::commit.ms - before.tree.ms;
			delivery.layout += CompletionProfile::viewLayout.ms - before.view.ms;
			delivery.script += budget.scriptSpent - scriptBefore;
			deliveryMs += elapsed;
			if (elapsed > slowestMs) {
				slowestMs = elapsed;
				slowestStatus = slot.status ? 0 : slot.result.status;
			}
#endif
			pendingImages -= receivers[i].image;
			receivers[i] = { };
			__atomic_store_n(&slot.state, Empty, __ATOMIC_RELEASE);
			--pending;
			++completed;
			refill(i);
			// The response is no longer pinned. Finish the main parser
			// before allowing the next reply to affect the document.
			if (work && (work->resume || work->runNext))
				SpiceOSRenderWork::finishReply([this] {
					return __atomic_load_n(&budget.session->cancel_render, __ATOMIC_ACQUIRE);
				});
		}
		if (pending && !stopped() && !schedule() && !__atomic_load_n(&NavigationBudget::running, __ATOMIC_ACQUIRE))
			budget.spent = NavigationBudget::resourceLimitMs;
	}

	// Inspect the document only after callbacks return. The predicate may
	// run unblocked scripts and enqueue more work on this renderer.
	template<typename Ready> unsigned long waitUntil(Ready ready)
	{
		auto stage = budget.stage;
		unsigned long waited = 0;
		while (pending && !stopped()) 
		{
			unsigned before = completed;
			pump();
			if (completed != before && ready()) 
			{
				waitedTotal += waited;
				return waited;
			}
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

	unsigned long wait() { return waitUntil([] { return false; }); }

	// Wait for pending work within the budget without closing the queue.
	// Callbacks may enqueue more loads (for example fonts requested by a
	// style resolve) that later phases must still be able to submit.
	unsigned settle()
	{
		if (viewportReady && canDefer()) return 0;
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

	// Wait for the queue past the resource budget, capped by its own deadline.
	// A parser delayed on a pending stylesheet cannot finish until the sheet
	// arrives: without this the document is styled by a layout rebuild.
	template<typename Ready> unsigned settleForced(unsigned long limitMs, Ready ready)
	{
		unsigned before = completed;
		auto stage = budget.stage;
		auto start = NavigationBudget::now();
		while (pending && !onlyImages() && !cancelled())
		{
			unsigned previous = completed;
			pump();
			if (previous != completed && ready()) return completed - before;
			if (!pending || onlyImages() || cancelled() || NavigationBudget::now() - start >= limitMs)
				break;
			budget.phase(WC_RESOURCE);
			auto tick = NavigationBudget::now();
			timespec delay { 0, 1000000 };
			nanosleep(&delay, nullptr);
			waitedTotal += NavigationBudget::now() - tick;
			budget.phase(stage);
		}
		if (pending)
			pump();
		return completed - before;
	}

	unsigned settleForced(unsigned long limitMs)
	{
		return settleForced(limitMs, [] { return false; });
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
