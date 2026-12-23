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
}

namespace WebCore {

ResourceHandle::~ResourceHandle() = default;
ResourceHandleInternal::~ResourceHandleInternal() = default;

void ResourceHandle::receivedCredential(const AuthenticationChallenge&, const Credential&) {}
void ResourceHandle::receivedRequestToContinueWithoutCredential(const AuthenticationChallenge&) {}
void ResourceHandle::receivedCancellation(const AuthenticationChallenge&) {}
void ResourceHandle::receivedRequestToPerformDefaultHandling(const AuthenticationChallenge&) {}
void ResourceHandle::receivedChallengeRejection(const AuthenticationChallenge&) {}

static bool fetchResource(const URL& url, ResourceResponse& response, char*& body, size_t& length)
{
	auto utf8 = url.string().utf8();
	char address[HTTP_URL_SIZE];
	if (!utf8.length() || utf8.length() >= sizeof(address))
		return false;
	memcpy(address, utf8.data(), utf8.length());
	address[utf8.length()] = 0;
	HttpResult result;
	if (spiceOSFetchURL(address, &body, &result))
		return false;
	length = result.length;
	response.setURL(URL { String::fromUTF8(result.url) });
	response.setMimeType(String::fromUTF8(result.content_type));
	response.setHTTPStatusCode(result.status);
	response.setExpectedContentLength(length);
	return true;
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
	// Avoid pinning a full initial allocation in cache for tiny resources.
	if (length < HTTP_BODY_LIMIT / 2)
		return SharedBuffer::create(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(body), length));
	sharedResponseBytes += length;
	return SharedBuffer::create(DataSegment::Provider 
	{
		[owner = WTF::move(owner), length] 
		{
			return std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(owner.get()), length);
		}
	});
}

bool ResourceHandle::start()
{
	if (!client())
		return false;
	URL requestURL = firstRequest().url();
	if (requestURL.isEmpty())
		return false;

	char *body = nullptr;
	size_t length = 0;
	ResourceResponse response;
	if (!fetchResource(requestURL, response, body, length)) 
	{
		ResourceError error("SpiceOS"_s, -1, requestURL, "Native subresource loading failed"_s);
		client()->didFail(this, error);
		return true;
	}

	RefPtr<SharedBuffer> buffer = responseBuffer(body, length);
	client()->didReceiveResponseAsync(this, WTF::move(response), [this, protectedThis = Ref { *this }, buffer = WTF::move(buffer)] 
	{
		if (!client())
			return;
		if (buffer->size())
			client()->didReceiveData(this, *buffer, (int)buffer->size());
		if (client())
			client()->didFinishLoading(this, NetworkLoadMetrics::emptyMetrics());
	});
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
