/* Synchronous SpiceOS HTTP(S) transport for WebCore's native ResourceHandle.
 *
 * It reuses the browser's HTTP engine (SpiceOSHttp.c) and gzip decoder
 * (SpiceOSGzip.c) and drives them through network.library, exactly like the
 * browser's fetch worker, so the trust store and TLS rules match. The result
 * is a plain heap block that the caller frees with spiceOSFetchFree. */
#include "SpiceOSFetch.h"
#include "SpiceOSHttp.h"

#include "libraries/network_library.h"
#include "apps/browser/certs/roots.h"
#include <exec/execbase.h>
#include <proto/exec.h>
#include <stdint.h>
#include <string.h>
#include <strings.h>

typedef struct FetchTransport {
	NetworkLibrary_t* network;
	MessagePort_t* reply;
	uint64_t connection;
	uint32_t deadline;
	int speculative, borrowed, received, fresh;
	char* body;
	char* encoded;
} FetchTransport;

static uint32_t Now(void)
{
	uint64_t ticks;
	__asm__ volatile("rdtime %0" : "=r"(ticks));
	return (uint32_t)(ticks / 10000);
}

static uint32_t Remaining(const FetchTransport* transport)
{
	int32_t left = (int32_t)(transport->deadline - Now());
	return left > 0 ? (uint32_t)left : 0;
}

/* A fetch issues synchronous calls in sequence, including redirects.
 * Each concurrent worker has its own transport and private reply port. */
static int SendRequest(FetchTransport* transport, NetworkingRequest_t* request)
{
	if (transport->reply)
		return transport->network->RequestWithReply(request, transport->reply);
	return transport->network->Request(request);
}

static int Request(FetchTransport* transport, NetworkingRequest_t* request)
{
	uint32_t left = Remaining(transport);
	if (!left)
		return HTTP_ETIMEOUT;
	request->timeout_ms = left < 15000 ? left : 15000;
	int result = SendRequest(transport, request);
	if (result)
		return result == NET_ETIMEOUT ? HTTP_ETIMEOUT : HTTP_EIO;
	return 0;
}

static int Trust(const char** pem, size_t* length, void** allocation)
{
	*allocation = 0;
	*pem = browser_roots;
	*length = sizeof(browser_roots) - 1;
	return 0;
}

/* Each renderer uses a fixed CA bundle and one application identity.
 * Two idle slots leave room for six active HTTP workers in the service.
 * A failed claim skips this slot. Never wait for another owner. */
enum { 
	PoolSlots = 2, 
	IdleMs = 30000 
};
typedef struct {
	unsigned busy;
	uint64_t handle;
	uint32_t since;
	uint16_t port;
	int tls;
	char host[sizeof(((HttpURL*)0)->host)];
} IdleConnection;
static IdleConnection idle[PoolSlots];
static unsigned enabled, hits, retries;

static int Claim(IdleConnection* slot)
{
	unsigned expected = 0;
	return __atomic_compare_exchange_n(&slot->busy, &expected, 1, 0,
		__ATOMIC_ACQUIRE, __ATOMIC_RELAXED);
}

static void Release(IdleConnection* slot)
{
	__atomic_store_n(&slot->busy, 0, __ATOMIC_RELEASE);
}

/* Close requests outlive the worker's stack and its private read/write
 * port. Any producer may collect replies. Only the last owner on shutdown
 * waits for the remaining messages before deleting the shared port. */
enum { CloseSlots = 8 };
static struct {
	NetworkingRequest_t request;
	unsigned used;
} closing[CloseSlots];
static MessagePort_t* closePort;
static unsigned closeOwners;

static void CollectCloses(void)
{
	Message_t* reply;
	while ((reply = GetMsg(closePort))) 
	{
		for (unsigned i = 0; i < CloseSlots; ++i) 
		{
			if (reply == &closing[i].request.message) 
			{
				__atomic_store_n(&closing[i].used, 0, __ATOMIC_RELEASE);
				break;
			}
		}
	}
}

static void ReleaseClosePort(void)
{
	if (__atomic_sub_fetch(&closeOwners, 1, __ATOMIC_ACQ_REL))
		return;
	for (unsigned i = 0; i < CloseSlots; ++i) 
	{
		while (__atomic_load_n(&closing[i].used, __ATOMIC_ACQUIRE)) 
		{
			WaitPort(closePort);
			CollectCloses();
		}
	}
	DeleteMsgPort(closePort);
	closePort = NULL;
}

static int SubmitClose(FetchTransport* t)
{
	if (t->network->library.version < 4)
		return 0;
	unsigned owners = __atomic_load_n(&closeOwners, __ATOMIC_ACQUIRE);
	do 
	{
		if (!owners)
			return 0;
	} while (!__atomic_compare_exchange_n(&closeOwners, &owners, owners + 1, 1,
		__ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE));

	CollectCloses();
	int sent = 0;
	for (unsigned i = 0; i < CloseSlots; ++i) {
		unsigned expected = 0;
		if (!__atomic_compare_exchange_n(&closing[i].used, &expected, 1, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED))
			continue;
		closing[i].request = (NetworkingRequest_t) 
		{
			.operation  = NET_OP_CLOSE,
			.connection = t->connection,
			.timeout_ms = 1000,
		};
		sent = t->network->Submit(&closing[i].request, closePort) == NET_OK;
		if (!sent)
			__atomic_store_n(&closing[i].used, 0, __ATOMIC_RELEASE);
		break;
	}
	ReleaseClosePort();
	return sent;
}

void spiceOSPoolEnable(void)
{
	closePort = CreateMsgPort();
	if (closePort)
		__atomic_store_n(&closeOwners, 1, __ATOMIC_RELEASE);
	__atomic_store_n(&enabled, 1, __ATOMIC_SEQ_CST);
}

void spiceOSPoolStats(unsigned* reused, unsigned* stale)
{
	*reused = __atomic_load_n(&hits, __ATOMIC_RELAXED);
	*stale = __atomic_load_n(&retries, __ATOMIC_RELAXED);
}

static void Close(void*);

void spiceOSPoolSweep(int shutdown)
{
	int owner = shutdown && __atomic_exchange_n(&enabled, 0, __ATOMIC_SEQ_CST);
	if (!shutdown && closePort)
		CollectCloses();
	FetchTransport cleanup = { 0 };
	for (unsigned i = 0; i < PoolSlots; ++i) 
	{
		IdleConnection* slot = &idle[i];
		if (!Claim(slot))
			continue;
		if (slot->handle && (shutdown || Now() - slot->since >= IdleMs)) 
		{
			if (!cleanup.network)
				cleanup.network = (NetworkLibrary_t*)OpenLibrary(NETWORK_LIBRARY_NAME, 2);
			if (cleanup.network) 
			{
				cleanup.connection = slot->handle;
				slot->handle = 0;
			}
		}
		Release(slot);
		Close(&cleanup);
	}
	if (cleanup.network)
		CloseLibrary(&cleanup.network->library);
	if (owner && closePort)
		ReleaseClosePort();
}

static int Borrow(FetchTransport* t, const HttpURL* url)
{
	for (unsigned i = 0; i < PoolSlots; ++i) 
	{
		IdleConnection* slot = &idle[i];
		if (!Claim(slot))
			continue;
		int expired = slot->handle && Now() - slot->since >= IdleMs;
		if (slot->handle && (expired || (slot->tls == url->tls && slot->port == url->port && !strcasecmp(slot->host, url->host)))) 
		{
			t->connection = slot->handle;
			slot->handle = 0;
		}
		Release(slot);
		// A mismatched idle handle may have been skipped during shutdown.
		if (!__atomic_load_n(&enabled, __ATOMIC_SEQ_CST))
			spiceOSPoolSweep(1);
		if (expired)
			Close(t);
		if (t->connection) 
		{
			__atomic_fetch_add(&hits, 1, __ATOMIC_RELAXED);
			return 1;
		}
	}
	return 0;
}

static void Recycle(void* context, const HttpURL* url)
{
	FetchTransport* t = context;
	for (unsigned i = 0; i < PoolSlots; ++i) 
	{
		IdleConnection* slot = &idle[i];
		if (!Claim(slot))
			continue;
		if (!slot->handle && __atomic_load_n(&enabled, __ATOMIC_SEQ_CST)) 
		{
			slot->handle = t->connection;
			slot->port   = url->port;
			slot->tls    = url->tls;
			strcpy(slot->host, url->host);
			slot->since  = Now();
			t->connection = 0;
		}
		Release(slot);
		if (!t->connection)
			break;
	}
	// A shutdown sweep may have skipped a slot owned by this worker.
	if (!__atomic_load_n(&enabled, __ATOMIC_SEQ_CST))
		spiceOSPoolSweep(1);
}

static int RetryStale(void* context)
{
	FetchTransport* t = context;
	if (!t->borrowed || t->received || !Remaining(t))
		return 0;
	t->fresh = 1;
	__atomic_fetch_add(&retries, 1, __ATOMIC_RELAXED);
	return 1;
}

static int Connect(void* context, const HttpURL* url)
{
	FetchTransport* transport = context;
	transport->received = 0;
	transport->borrowed = !transport->fresh && __atomic_load_n(&enabled, __ATOMIC_SEQ_CST) && Borrow(transport, url);
	transport->fresh = 0;
	if (transport->borrowed)
		return 0;
	NetworkingRequest_t request = {
		.operation = NET_OP_CONNECT,
		.port      = url->port
	};

	size_t host_length = strlen(url->host);
	if (host_length > NET_MAX_HOST)
		return HTTP_EURL;
	memcpy(request.hostname, url->host, host_length + 1);
	void* ca = 0;
	if (url->tls)
	{
		const char* pem;
		size_t length;
		int e = Trust(&pem, &length, &ca);
		if (e)
			return e;
		request.flags     = NET_FLAG_TLS;
		request.ca_pem    = pem;
		request.ca_length = length;
	}
	int e = Request(transport, &request);
	if (ca)
		FreeVec(ca);
	if (e)
		return e;
	transport->connection = request.connection;
	return 0;
}

static int Read(void* context, void* data, size_t length)
{
	FetchTransport* transport = context;
	NetworkingRequest_t request = {
		.operation  = NET_OP_READ,
		.connection = transport->connection,
		.buffer     = data,
		.length     = length,
	};
	int e = Request(transport, &request);
	if (!e && request.transferred)
		transport->received = 1;
	return e ? e : (int)request.transferred;
}

static int Write(void* context, const void* data, size_t length)
{
	FetchTransport* transport = context;
	NetworkingRequest_t request = {
		.operation  = NET_OP_WRITE,
		.connection = transport->connection,
		.buffer     = (void*)data,
		.length     = length,
	};
	int e = Request(transport, &request);
	return e ? e : (int)request.transferred;
}

static void Close(void* context)
{
	FetchTransport* transport = context;
	if (!transport->connection || !transport->network)
		return;
	NetworkingRequest_t request = {
		.operation  = NET_OP_CLOSE,
		.connection = transport->connection,
		.timeout_ms = 1000,
	};
	if (!SubmitClose(transport))
		SendRequest(transport, &request);
	transport->connection = 0;
}

/* Grow the body buffer on demand, copying only the valid prefix. Returns 0 on success. */
static int ReserveBufferUsed(void* context, int compressed, char** buffer, size_t* capacity, size_t used, size_t minimum)
{
	FetchTransport* transport = context;
	if (transport->speculative && minimum > 1024 * 1024)
		return HTTP_ELIMIT;
	// Size the first allocation from the HTTP range or gzip size hint.
	// Keep a small floor for fragmented and unknown-length responses.
	size_t next = *capacity ? *capacity : (minimum < 1024 ? 1024 : minimum);
	while (next < minimum)
	{
		if (next > (SIZE_MAX - 1) / 2)
		{
			next = minimum;
			break;
		}
		next *= 2;
	}
	if (next == SIZE_MAX)
		return HTTP_ELIMIT;
	char* copy = AllocVec(next + 1, MEMF_ANY);
	if (!copy)
		return HTTP_ELIMIT;
	if (*capacity)
	{
		size_t to_copy = used < *capacity ? used : *capacity;
		if (to_copy)
			memcpy(copy, *buffer, to_copy);
		FreeVec(*buffer);
	}
	// HttpFetch grows local copies of both pointers. Track the final
	// allocations even on a failed read or decompression.
	if (compressed)
		transport->encoded = copy;
	else
		transport->body = copy;
	*buffer = copy;
	*capacity = next;
	return 0;
}

static int ReserveBuffer(void* context, int compressed, char** buffer, size_t* capacity, size_t minimum)
{
	return ReserveBufferUsed(context, compressed, buffer, capacity, *capacity, minimum);
}

/* Fetch one URL. On success returns 0 and fills *body (AllocVec'd, NUL
 * terminated, caller frees with spiceOSFetchFree), *length, *status and the
 * NUL-terminated content type. Returns an HTTP_E* error on failure. */
int spiceOSFetchURL(const char* url, char** body, HttpResult* result)
{
	return spiceOSFetchWithPrefix(url, body, result, NULL);
}

static int Fetch(const char* url, char** body, HttpResult* result, HttpPrefix prefix, int speculative)
{
	if (!url || !body || !result)
		return HTTP_EURL;
	*body = 0;
	FetchTransport transport = { 0 };
	transport.network = (NetworkLibrary_t*)OpenLibrary(NETWORK_LIBRARY_NAME, 2);
	if (!transport.network)
		return HTTP_EIO;
	if (transport.network->library.version >= 3)
		transport.reply = CreateMsgPort();
	transport.speculative = speculative;
	/* Three simultaneous TLS handshakes can take longer than the HTTP
	 * speculation window on the guest. Allow one full connect timeout
	 * plus time for the response. The renderer still caps total waits. */
	uint32_t timeout = 45000;
	if (speculative)
		timeout = !strncmp(url, "https://", 8) ? 24000 : 6000;
	transport.deadline = Now() + timeout;

	size_t capacity = 0;
	// HttpFetch requires a non-null destination and one overflow byte
	// even at capacity zero. The first reserve replaces this borrowed
	// byte without copying or freeing it. Keep a window for HTML previews.
	char empty = 0;
	int e = prefix ? ReserveBufferUsed(&transport, 0, &transport.body, &capacity, 0, HTTP_BODY_LIMIT) : 0;
	if (!e)
	{
		HttpTransport io = {
			.context          = &transport,
			.subresource      = 1,
			.connect          = Connect,
			.read             = Read,
			.write            = Write,
			.close            = Close,
			.reserve          = ReserveBuffer,
			.reserve_used     = ReserveBufferUsed,
			.prefix           = prefix,
			.no_redirect      = speculative,
			.recycle          = __atomic_load_n(&enabled, __ATOMIC_SEQ_CST) ? Recycle : NULL,
			.retry_stale      = RetryStale,
		};
		e = HttpFetch(&io, url, transport.body ? transport.body : &empty, capacity, result);
		// Empty responses (including 204) still need an owned terminator.
		if (!e && !transport.body)
			e = ReserveBufferUsed(&transport, 0, &transport.body, &capacity, 0, 1);
		if (!e)
			transport.body[result->length] = 0;
	}
	Close(&transport);
	if (transport.reply)
		DeleteMsgPort(transport.reply);
	CloseLibrary(&transport.network->library);
	if (transport.encoded)
		FreeVec(transport.encoded);
	if (e)
	{
		if (transport.body)
			FreeVec(transport.body);
		return e;
	}
	*body = transport.body;
	return 0;
}

int spiceOSFetchWithPrefix(const char* url, char** body, HttpResult* result, HttpPrefix prefix)
{
	return Fetch(url, body, result, prefix, 0);
}

int spiceOSFetchSpeculative(const char* url, char** body, HttpResult* result)
{
	return Fetch(url, body, result, NULL, 1);
}

void spiceOSFetchFree(void* body)
{
	if (body)
		FreeVec(body);
}
