#pragma once
#include <new>
#include <string.h>
#include <time.h>
#include <stdio.h>
#include <pthread.h>
#include <strings.h>
#include "port/PurecapPagePoll.h"
extern "C" {
	#include "port/resources/SpiceOSFetch.h"
	int __real_spiceOSFetchURL(const char*, char**, HttpResult*);
}

// The renderer executes synchronous navigation on one task. Keep the
// document fetch independent of the cumulative subresource time.
class StreamingPreview;
class NavigationBudget {
public:
	static inline NavigationBudget* active;
	static constexpr unsigned long resourceLimitMs = 45000;
	unsigned declinedFonts = 0;
	WebCoreSession* session;
	StreamingPreview* preview = nullptr;
	HttpPrefix prefix = nullptr;
	unsigned long spent = 0;
	unsigned stage = WC_DOCUMENT;
	unsigned long scriptStart = 0, scriptSpent = 0;
	unsigned scriptDepth = 0;
	bool finalPrefix = false;

	// Reserve two of eight network slots for demand loads and other clients.
	// The renderer publishes the complete list before starting workers.
	// Each URL has one claimant, either a worker or a demand load.
	static inline unsigned running = 0;
	static constexpr unsigned maxFetches = 6, maxTLSFetches = 3, maxQueued = 16;
	enum : unsigned { Queued, Fetching, Ready, Demand };
	struct Fetch {
		unsigned state = Queued;
		bool consumed = false;
		bool script = false;
		char url[HTTP_URL_SIZE] { };
		char* body = nullptr;
		HttpResult response { };
		int status = HTTP_EIO;

		bool claim(unsigned owner)
		{
			unsigned expected = Queued;
			return __atomic_compare_exchange_n(&state, &expected, owner, false,
				__ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE);
		}

		bool valid() const
		{
			if (status || !body || response.status != 200)
				return false;
			auto* type = response.content_type;
			return script ? (!strcasecmp(type, "text/javascript") || !strcasecmp(type, "application/javascript"))
				: !strcasecmp(type, "text/css");
		}
	};
	// Workers never dereference the page or session. Last owner cleans
	// up any unconsumed bodies, even after the renderer has moved on.
	struct Batch {
		Fetch jobs[maxQueued];
		unsigned count = 0, refs = 1, stopped = 0, started = 0;

		// Published once by the renderer. The batch owns one reference
		// so even the last detached worker can safely drain the pool.
		unsigned attached = 0;
		void* demand = nullptr;
		void (*drainDemand)(void*) = nullptr;
		void (*releaseDemand)(void*) = nullptr;

		void release()
		{
			if (__atomic_sub_fetch(&refs, 1, __ATOMIC_ACQ_REL))
				return;
			for (unsigned i = 0; i < count; ++i)
				spiceOSFetchFree(jobs[i].body);
			if (demand)
				releaseDemand(demand);
			delete this;
		}

		static void* run(void* argument)
		{
			auto& batch = *static_cast<Batch*>(argument);
			for (unsigned i = 0; i < batch.count; ++i) 
			{
				if (__atomic_load_n(&batch.stopped, __ATOMIC_ACQUIRE))
					break;
				auto& job = batch.jobs[i];
				if (!job.claim(Fetching))
					continue;
				__atomic_fetch_add(&batch.started, 1, __ATOMIC_RELAXED);
				job.status = spiceOSFetchSpeculative(job.url, &job.body, &job.response);
				__atomic_store_n(&job.state, Ready, __ATOMIC_RELEASE);
			}
			if (__atomic_load_n(&batch.attached, __ATOMIC_ACQUIRE)
				&& !__atomic_load_n(&batch.stopped, __ATOMIC_ACQUIRE))
				batch.drainDemand(batch.demand);
			__atomic_fetch_sub(&running, 1, __ATOMIC_RELEASE);
			batch.release();
			return nullptr;
		}
	};
	Batch* batch = nullptr;
	unsigned queued = 0, started = 0, reused = 0;
	unsigned long waitMs = 0;

	void speculate(const char* page, const char* href, bool script)
	{
		if (queued == maxQueued || !href || !*href || *href == '#'
			|| __atomic_load_n(&session->skip_resources, __ATOMIC_ACQUIRE)
			|| __atomic_load_n(&session->cancel_render, __ATOMIC_ACQUIRE))
			return;
		if (!batch)
			batch = new (std::nothrow) Batch;
		if (!batch || batch->count)
			return;
		auto& candidate = batch->jobs[queued];
		HttpURL origin, target;
		if (HttpParseURL(page, &origin) || HttpResolveURL(page, href, candidate.url)
			|| HttpParseURL(candidate.url, &target) || target.tls != origin.tls
			|| target.port != origin.port || strcasecmp(target.host, origin.host))
			return;
		for (unsigned i = 0; i < queued; ++i) {
			if (!strcmp(batch->jobs[i].url, candidate.url))
				return;
		}
		candidate.script = script;
		++queued;
	}

	void startWorkers()
	{
		if (!queued || batch->count || spent >= resourceLimitMs
			|| __atomic_load_n(&session->skip_resources, __ATOMIC_ACQUIRE)
			|| __atomic_load_n(&session->cancel_render, __ATOMIC_ACQUIRE))
			return;
		// A batch is same-origin. TLS handshakes share one service task,
		// where six simultaneous handshakes can exhaust the connect deadline.
		unsigned limit = !strncasecmp(batch->jobs[0].url, "https://", 8) ? maxTLSFetches : maxFetches;
		batch->count = queued;
		pthread_attr_t attr;
		if (pthread_attr_init(&attr))
			return;
		if (!pthread_attr_setstacksize(&attr, 256 * 1024)
			&& !pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED)) {
			// Only the renderer increments. Older navigations can still
			// have workers draining, so the count spans navigations.
			for (unsigned i = 0; i < limit && i < queued; ++i)
			{
				if (__atomic_load_n(&running, __ATOMIC_ACQUIRE) >= limit)
					break;
				pthread_t worker;
				__atomic_fetch_add(&running, 1, __ATOMIC_RELAXED);
				__atomic_fetch_add(&batch->refs, 1, __ATOMIC_RELAXED);
				if (pthread_create(&worker, &attr, Batch::run, batch)) 
				{
					__atomic_fetch_sub(&running, 1, __ATOMIC_RELEASE);
					batch->release();
					break;
				}
			}
		}
		pthread_attr_destroy(&attr);
	}

	void reportWorkers(bool stop = false)
	{
		if (!batch)
			return;
		if (stop || spent >= resourceLimitMs
			|| __atomic_load_n(&session->skip_resources, __ATOMIC_ACQUIRE)
			|| __atomic_load_n(&session->cancel_render, __ATOMIC_ACQUIRE))
			__atomic_store_n(&batch->stopped, 1, __ATOMIC_RELEASE);
		unsigned count = __atomic_load_n(&batch->started, __ATOMIC_RELAXED);
		if (count != started) {
			__atomic_fetch_add(&session->requests, count - started, __ATOMIC_RELAXED);
			started = count;
		}
	}

	static bool scriptPoll(JSC::LLInt::PagePoll event)
	{
		using JSC::LLInt::PagePoll;
		auto& b = *active;
		if (event == PagePoll::Enter) 
		{
			if (!b.scriptDepth++)
				b.scriptStart = now() - b.spent;
			return true;
		}
		auto elapsed = now() - b.spent - b.scriptStart;
		if (event == PagePoll::Leave) 
		{
			if (!--b.scriptDepth)
				b.scriptSpent += elapsed;
			return true;
		}
		if (elapsed < 1500 && b.scriptSpent + elapsed < 4000 &&
			!__atomic_load_n(&b.session->skip_resources, __ATOMIC_ACQUIRE))
			return true;
		if (!(b.session->limited & 2))
			puts("WebCore JavaScript navigation budget reached");
		b.session->limited |= 2;
		return false;
	}

	explicit NavigationBudget(WebCoreSession* target) : session(target)
	{
		if (session)
			active = this;
	}
	~NavigationBudget()
	{
		if (active == this) 
		{
			JSC::LLInt::pagePoll = nullptr;
			active = nullptr;
		}
		reportWorkers(true);
		if (started) 
		{
			unsigned timedOut = 0, rejected = 0, unused = 0;
			for (unsigned i = 0; i < queued; ++i) 
			{
				auto& job = batch->jobs[i];
				if (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != Ready || (job.consumed && !job.status && !job.body))
					continue;
				if (job.status == HTTP_ETIMEOUT)
					++timedOut;
				else if (!job.valid())
					++rejected;
				else
					++unused;
			}
			printf("WebCore speculative started=%u reused=%u wait_ms=%lu timeout=%u rejected=%u unused=%u\n",
				started, reused, waitMs, timedOut, rejected, unused);
		}
		if (batch)
			batch->release();
	}
	void phase(unsigned value)
	{
		stage = value;
		if (session)
			__atomic_store_n(&session->phase, value, __ATOMIC_RELEASE);
	}
	static unsigned long now()
	{
		timespec t { };
		clock_gettime(CLOCK_MONOTONIC, &t);
		return t.tv_sec * 1000UL + t.tv_nsec / 1000000;
	}
};

static int fetchWithBudget(const char* url, char** body, HttpResult* result)
{
	auto* budget = NavigationBudget::active;
	if (budget && budget->stage == WC_DOCUMENT && budget->prefix)
	{
		auto start = NavigationBudget::now();
		int status = spiceOSFetchWithPrefix(url, body, result, budget->prefix);
		if (!status) 
		{
			budget->finalPrefix = true;
			budget->prefix(*body, result->length);
		}
		if (!status)
			printf("WebCore HTML encoding=%s bytes=%lu fetch_ms=%lu\n",
				result->encoding[0] ? result->encoding : "identity",
				(unsigned long)result->length, NavigationBudget::now() - start);
		return status;
	}
	if (!budget || budget->stage == WC_DOCUMENT)
		return __real_spiceOSFetchURL(url, body, result);
	auto& session = *budget->session;
	auto stopped = [&] {
		return session.plain || __atomic_load_n(&session.cancel_render, __ATOMIC_ACQUIRE)
			|| __atomic_load_n(&session.skip_resources, __ATOMIC_ACQUIRE);
	};
	auto timeout = [&] {
		budget->reportWorkers(true);
		session.limited |= !session.plain;
		*body = nullptr;
		return HTTP_ETIMEOUT;
	};
	if (stopped())
		return timeout();

	// The budget limits network waits. A validated, completed response
	// can still be transferred without starting I/O or changing phase.
	auto stage = budget->stage;
	for (unsigned i = 0; i < budget->queued; ++i) 
	{
		auto& job = budget->batch->jobs[i];
		if (job.consumed || strcmp(url, job.url))
			continue;
		if (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != NavigationBudget::Ready) 
		{
			if (budget->spent >= NavigationBudget::resourceLimitMs)
				return timeout();
			if (job.claim(NavigationBudget::Demand)) 
			{
				job.consumed = true;
				break;
			}
			budget->phase(WC_RESOURCE);
			auto start = NavigationBudget::now();
			while (__atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != NavigationBudget::Ready) 
			{
				if (stopped() || budget->spent + (NavigationBudget::now() - start) >= NavigationBudget::resourceLimitMs)
					break;
				timespec delay { 0, 1000000 };
				nanosleep(&delay, nullptr);
			}
			auto elapsed = NavigationBudget::now() - start;
			budget->waitMs += elapsed;
			budget->spent += elapsed;
			budget->phase(stage);
			if (stopped() || __atomic_load_n(&job.state, __ATOMIC_ACQUIRE) != NavigationBudget::Ready)
				return timeout();
		}
		job.consumed = true;
		budget->reportWorkers();
		if (!job.valid())
			break;
		*result = job.response;
		*body = job.body;
		job.body = nullptr;
		++budget->reused;
		puts(job.script ? "WebCore speculative script reused" : "WebCore speculative stylesheet reused");
		return HTTP_OK;
	}
	if (budget->spent >= NavigationBudget::resourceLimitMs || stopped())
		return timeout();
	budget->phase(WC_RESOURCE);
	auto start = NavigationBudget::now();
	__atomic_fetch_add(&session.requests, 1, __ATOMIC_RELAXED);
	int status = __real_spiceOSFetchURL(url, body, result);
	budget->spent += NavigationBudget::now() - start;
	budget->phase(stage);
	return status;
}

#ifndef SPICEOS_WEBCORE_PROFILE
extern "C" int __wrap_spiceOSFetchURL(const char* url, char** body, HttpResult* result)
{
	return fetchWithBudget(url, body, result);
}
#endif
