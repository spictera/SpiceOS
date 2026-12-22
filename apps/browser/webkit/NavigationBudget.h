#pragma once
#include <time.h>
#include <stdio.h>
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

	explicit NavigationBudget(WebCoreSession* target) : session(target)
	{
		if (session)
			active = this;
	}
	~NavigationBudget() { active = nullptr; }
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
		session.limited = !session.plain;
		*body = nullptr;
		return HTTP_ETIMEOUT;
	}
	auto stage = budget->stage;
	__atomic_fetch_add(&session.requests, 1, __ATOMIC_RELAXED);
	budget->phase(WC_RESOURCE);
	auto start = NavigationBudget::now();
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
