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
	WebCoreSession* session;
	StreamingPreview* preview = nullptr;
	HttpPrefix prefix = nullptr;
	unsigned long spent = 0;
	unsigned stage = WC_DOCUMENT;
	unsigned long scriptStart = 0, scriptSpent = 0;
	unsigned scriptDepth = 0;
	pthread_t worker { };
	bool pending = false, finalPrefix = false;
	char stylesheet[HTTP_URL_SIZE] { };
	char* css = nullptr;
	HttpResult response { };
	int fetchStatus = HTTP_EIO;

	// Only the C transport runs on this worker. WebCore, JavaScriptCore
	// and session ownership stay on the renderer task.
	void speculate(const char* page, const char* href)
	{
		HttpURL origin, target;
		if (!href || !*href || *href == '#' || HttpParseURL(page, &origin)
			|| HttpResolveURL(page, href, stylesheet) || HttpParseURL(stylesheet, &target)
			|| target.tls != origin.tls || target.port != origin.port || strcasecmp(target.host, origin.host)
			|| __atomic_load_n(&session->skip_resources, __ATOMIC_ACQUIRE))
			return;
		pthread_attr_t attr;
		if (pthread_attr_init(&attr))
			return;
		if (!pthread_attr_setstacksize(&attr, 256 * 1024))
			pending = !pthread_create(&worker, &attr, [](void* arg) -> void* {
				auto& b = *static_cast<NavigationBudget*>(arg);
				b.fetchStatus = spiceOSFetchStylesheet(b.stylesheet, &b.css, &b.response);
				return nullptr;
			}, this);
		pthread_attr_destroy(&attr);
		if (pending) {
			__atomic_fetch_add(&session->requests, 1, __ATOMIC_RELAXED);
			puts("WebCore speculative stylesheet started");
		}
	}
	void join()
	{
		if (pending) {
			pthread_join(worker, nullptr);
			pending = false;
		}
	}
	static bool scriptPoll(JSC::LLInt::PagePoll event)
	{
		using JSC::LLInt::PagePoll;
		auto& b = *active;
		if (event == PagePoll::Enter) {
			if (!b.scriptDepth++)
				b.scriptStart = now() - b.spent;
			return true;
		}
		auto elapsed = now() - b.spent - b.scriptStart;
		if (event == PagePoll::Leave) {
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
		if (active == this) {
			JSC::LLInt::pagePoll = nullptr;
			active = nullptr;
		}
		join();
		spiceOSFetchFree(css);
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
		if (!status) {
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
	if (session.plain || __atomic_load_n(&session.skip_resources, __ATOMIC_ACQUIRE) || budget->spent >= 45000) 
	{
		session.limited |= !session.plain;
		*body = nullptr;
		return HTTP_ETIMEOUT;
	}
	auto stage = budget->stage;

	budget->phase(WC_RESOURCE);
	auto start = NavigationBudget::now();
	if (budget->pending && !strcmp(url, budget->stylesheet)) {
		budget->join();
		if (!budget->fetchStatus && budget->response.status == 200
			&& !strcasecmp(budget->response.content_type, "text/css")) {
			*result = budget->response;
			*body = budget->css;
			budget->css = nullptr;
			budget->spent += NavigationBudget::now() - start;
			budget->phase(stage);
			puts("WebCore speculative stylesheet reused");
			return HTTP_OK;
		}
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
