#include "config.h"
#include "ResourceHandle.h"
#include "ResourceHandleInternal.h"
#include "ResourceError.h"
#include "ResourceRequest.h"
#include "ResourceResponse.h"
#include "ResourceHandleClient.h"
#include "NetworkLoadMetrics.h"
#include "SharedBuffer.h"
#include <memory>
#include <wtf/text/WTFString.h>

extern "C" {
#include "SpiceOSFetch.h"
SpiceFetchEnqueue spiceOSFetchEnqueue = nullptr;
}

namespace WebCore {

ResourceHandle::~ResourceHandle() = default;
ResourceHandleInternal::~ResourceHandleInternal() = default;

void ResourceHandle::receivedCredential(const AuthenticationChallenge&, const Credential&) {}
void ResourceHandle::receivedRequestToContinueWithoutCredential(const AuthenticationChallenge&) {}
void ResourceHandle::receivedCancellation(const AuthenticationChallenge&) {}
void ResourceHandle::receivedRequestToPerformDefaultHandling(const AuthenticationChallenge&) {}
void ResourceHandle::receivedChallengeRejection(const AuthenticationChallenge&) {}

static void setResponse(ResourceResponse& response, const HttpResult& result)
{
	response.setURL(URL { String::fromUTF8(result.url) });
	response.setMimeType(String::fromUTF8(result.content_type));
	response.setHTTPStatusCode(result.status);
	response.setExpectedContentLength(result.length);
}

static bool fetchResource(const URL& url, ResourceResponse& response, char*& body, size_t& length)
{
	auto utf8 = url.string().utf8();
	if (!utf8.length() || utf8.length() >= HTTP_URL_SIZE)
		return false;
	HttpResult result;
	if (spiceOSFetchURL(reinterpret_cast<const char*>(utf8.data()), &body, &result))
		return false;
	length = result.length;
	setResponse(response, result);
	return true;
}

// The main document needs a decoded String, never an intermediate
// Vector<uint8_t>. Keep the fetch allocation alive through UTF-8 decoding.
String spiceOSFetchHTML(URL& url)
{
	if (!url.protocolIsInHTTPFamily())
		return { };
	ResourceResponse response;
	char* body = nullptr;
	size_t length = 0;
	if (!fetchResource(url, response, body, length))
		return { };
	std::unique_ptr<char, decltype(&spiceOSFetchFree)> owner(body, spiceOSFetchFree);
	if (response.httpStatusCode() != 200 || !length
		|| !equalIgnoringASCIICase(response.mimeType(), "text/html"_s))
		return { };
	url = response.url();
	return String::fromUTF8(std::span(body, length));
}

// ResourceHandle runs on the renderer task. The segment may outlive
// didFinishLoading, and its final reference owns the original Exec vector.
static size_t sharedResponseBytes;
extern "C" size_t spiceOSSharedResponseBytes()
{
	return sharedResponseBytes;
}

static Ref<SharedBuffer> responseBuffer(char* body, size_t length)
{
	std::unique_ptr<char, decltype(&spiceOSFetchFree)> owner(body, spiceOSFetchFree);
	if (!length)
		return SharedBuffer::create();
	sharedResponseBytes += length;
	return SharedBuffer::create(DataSegment::Provider 
	{
		[owner = WTF::move(owner), length] 
		{
			return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(owner.get()), length);
		}
	});
}

static void deliver(ResourceHandle& handle, ResourceResponse&& response, Ref<SharedBuffer>&& buffer)
{
	handle.client()->didReceiveResponseAsync(&handle, WTF::move(response), [&handle, protectedThis = Ref { handle }, buffer = WTF::move(buffer)]
	{
		if (!handle.client())
			return;
		if (buffer->size())
			handle.client()->didReceiveData(&handle, buffer.get(), (int)buffer->size());
		if (handle.client())
			handle.client()->didFinishLoading(&handle, NetworkLoadMetrics::emptyMetrics());
	});
}

bool ResourceHandle::start()
{
	if (!client())
		return false;
	URL requestURL = firstRequest().url();
	if (requestURL.isEmpty())
		return false;

	auto address = requestURL.string().utf8();
	if (spiceOSFetchEnqueue && requestURL.protocolIsInHTTPFamily() && address.length() && address.length() < HTTP_URL_SIZE) 
	{
		auto complete = [](void* context, char* bytes, const HttpResult* result, int abandon) 
		{
			auto& handle = *static_cast<ResourceHandle*>(context);
			// Balance the reference retained by start(), even on cancellation.
			auto owner = adoptRef(handle);
			if (abandon || !handle.client()) 
			{
				spiceOSFetchFree(bytes);
				return;
			}
			if (!result) 
			{
				ResourceError error("SpiceOS"_s, -1, handle.firstRequest().url(), "Native subresource loading failed"_s);
				handle.client()->didFail(&handle, error);
				return;
			}
			ResourceResponse response;
			setResponse(response, *result);
			deliver(handle, WTF::move(response), responseBuffer(bytes, result->length));
		};
		if (spiceOSFetchEnqueue(reinterpret_cast<const char*>(address.data()), this, complete,
			firstRequest().httpHeaderField(HTTPHeaderName::Accept).startsWith("image/"_s)))
		{
			ref();
			return true;
		}
	}

	char *body = nullptr;
	size_t length = 0;
	ResourceResponse response;
	if (!fetchResource(requestURL, response, body, length)) 
	{
		ResourceError error("SpiceOS"_s, -1, requestURL, "Native subresource loading failed"_s);
		client()->didFail(this, error);
		return true;
	}

	deliver(*this, WTF::move(response), responseBuffer(body, length));
	return true;
}

void ResourceHandle::cancel()
{
	clearClient();
}

void ResourceHandle::platformSetDefersLoading(bool)
{
	// ResourceHandle::setDefersLoading already pauses scheduled failures.
}

void ResourceHandle::platformLoadResourceSynchronously(NetworkingContext*, const ResourceRequest& request,
	StoredCredentialsPolicy, SecurityOrigin*, ResourceError& error, ResourceResponse& response, Vector<uint8_t>& data)
{
	error = ResourceError();
	response = ResourceResponse();
	data.clear();
	char *body = nullptr;
	size_t length = 0;
	if (fetchResource(request.url(), response, body, length)) 
	{
		data.append(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(body), length));
		spiceOSFetchFree(body);
	} 
	else 
	{
		error = ResourceError("SpiceOS"_s, -1, request.url(), "Native subresource loading failed"_s);
	}
}

bool ResourceHandle::shouldUseCredentialStorage()
{
	return false;
}

} // namespace WebCore
