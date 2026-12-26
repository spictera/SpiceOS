#pragma once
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

	// Leave one of the network service's four connections for demand loads.
	// Slots never move. Each worker owns only its slot until pthread_join.
	struct Fetch {
		pthread_t worker { };
		bool pending = false;
		bool script = false;
		char url[HTTP_URL_SIZE] { };
		char* body = nullptr;
		HttpResult response { };
		int status = HTTP_EIO;

		void join()
		{
			if (pending) {
				pthread_join(worker, nullptr);
				pending = false;
			}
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
	static constexpr unsigned maxFetches = 3;
	Fetch jobs[maxFetches];
	// Keep only URLs in the backlog. A response slot is recycled only
	// after the renderer has joined its worker and taken its body.
	struct Candidate {
		char url[HTTP_URL_SIZE] { };
		bool script = false;
	};
	static constexpr unsigned maxQueued = 8;
	Candidate queue[maxQueued];
	unsigned queued = 0, next = 0;
	unsigned started = 0, reused = 0;
	unsigned long joinMs = 0;

	void speculate(const char* page, const char* href, bool script)
	{
		if (queued == maxQueued || !href || !*href || *href == '#'
			|| __atomic_load_n(&session->skip_resources, __ATOMIC_ACQUIRE)
			|| __atomic_load_n(&session->cancel_render, __ATOMIC_ACQUIRE))
			return;
		auto& candidate = queue[queued];
		HttpURL origin, target;
		if (HttpParseURL(page, &origin) || HttpResolveURL(page, href, candidate.url)
			|| HttpParseURL(candidate.url, &target) || target.tls != origin.tls
			|| target.port != origin.port || strcasecmp(target.host, origin.host))
			return;
		for (unsigned i = 0; i < queued; ++i) {
			if (!strcmp(queue[i].url, candidate.url))
				return;
		}
		candidate.script = script;
		++queued;
		if (started < maxFetches)
			refill(jobs[started]);
	}

	void refill(Fetch& job)
	{
		while (next < queued && spent < resourceLimitMs
			&& !__atomic_load_n(&session->skip_resources, __ATOMIC_ACQUIRE)
			&& !__atomic_load_n(&session->cancel_render, __ATOMIC_ACQUIRE)) {
			auto& candidate = queue[next++];
			// A demand load may have overtaken this queued request.
			if (!candidate.url[0])
				continue;
			strcpy(job.url, candidate.url);
			job.script = candidate.script;
			launch(job);
			return;
		}
	}

	void launch(Fetch& job)
	{
		pthread_attr_t attr;
		if (pthread_attr_init(&attr))
			return;
		if (!pthread_attr_setstacksize(&attr, 256 * 1024))
			job.pending = !pthread_create(&job.worker, &attr, [](void* arg) -> void* 
			{
				auto& fetch = *static_cast<Fetch*>(arg);
				fetch.status = spiceOSFetchSpeculative(fetch.url, &fetch.body, &fetch.response);
				return nullptr;
			}, &job);
		pthread_attr_destroy(&attr);
		if (job.pending) 
		{
			++started;
			__atomic_fetch_add(&session->requests, 1, __ATOMIC_RELAXED);
			puts(job.script ? "WebCore speculative script started" : "WebCore speculative stylesheet started");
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
		for (unsigned i = 0; i < maxFetches; ++i)
		{
			jobs[i].join();
			spiceOSFetchFree(jobs[i].body);
		}
		if (started)
			printf("WebCore speculative started=%u reused=%u wait_ms=%lu\n", started, reused, joinMs);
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
	// Never abort a network library call in flight. Stop issuing new
	// requests once the page has spent 45 seconds fetching dependencies.
	if (session.plain || __atomic_load_n(&session.skip_resources, __ATOMIC_ACQUIRE) || budget->spent >= NavigationBudget::resourceLimitMs)
	{
		session.limited |= !session.plain;
		*body = nullptr;
		return HTTP_ETIMEOUT;
	}
	auto stage = budget->stage;

	budget->phase(WC_RESOURCE);
	auto start = NavigationBudget::now();
	for (unsigned i = 0; i < budget->maxFetches; ++i)
	{
		auto& job = budget->jobs[i];
		if (!job.pending || strcmp(url, job.url))
			continue;
		job.join();
		budget->joinMs += NavigationBudget::now() - start;
		if (__atomic_load_n(&session.skip_resources, __ATOMIC_ACQUIRE)
			|| __atomic_load_n(&session.cancel_render, __ATOMIC_ACQUIRE)
			|| budget->spent + NavigationBudget::now() - start >= NavigationBudget::resourceLimitMs) 
		{
			session.limited |= 1;
			*body = nullptr;
			budget->spent += NavigationBudget::now() - start;
			budget->phase(stage);
			return HTTP_ETIMEOUT;
		}
		if (job.valid()) 
		{
			*result = job.response;
			*body = job.body;
			job.body = nullptr;
			++budget->reused;
			budget->spent += NavigationBudget::now() - start;
			budget->phase(stage);
			puts(job.script ? "WebCore speculative script reused" : "WebCore speculative stylesheet reused");
			budget->refill(job);
			return HTTP_OK;
		}
		break;
	}
	for (unsigned i = budget->next; i < budget->queued; ++i) {
		if (!strcmp(url, budget->queue[i].url))
			budget->queue[i].url[0] = 0;
	}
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
