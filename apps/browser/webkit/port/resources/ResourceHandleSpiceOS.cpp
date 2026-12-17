#include "config.h"
#include "ResourceHandle.h"
#include "ResourceHandleInternal.h"
#include "ResourceError.h"
#include "ResourceRequest.h"
#include "ResourceResponse.h"
#include "ResourceHandleClient.h"
#include "NetworkLoadMetrics.h"
#include "SharedBuffer.h"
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

bool ResourceHandle::start()
{
	if (!client())
		return false;
	URL requestURL = firstRequest().url();
	if (requestURL.isEmpty())
		return false;

	char *body = nullptr;
	size_t length = 0;
	unsigned status = 0;
	char content_type[96] = { 0 };
	char url_buffer[128];
	auto utf8URL = requestURL.string().utf8();
	size_t urlLength = utf8URL.length();
	if (urlLength >= sizeof(url_buffer))
		return false;
	memcpy(url_buffer, utf8URL.data(), urlLength);
	url_buffer[urlLength] = 0;

	if (spiceOSFetchURL(url_buffer, &body, &length, &status, content_type, sizeof(content_type))) {
		spiceOSFetchFree(body);
		ResourceError error("SpiceOS"_s, -1, requestURL, "Native subresource loading failed"_s);
		client()->didFail(this, error);
		return true;
	}

	ResourceResponse response;
	response.setURL(WTF::move(requestURL));
	response.setMimeType(String::fromUTF8(content_type));
	response.setHTTPStatusCode(status ? status : 200);
	response.setExpectedContentLength((long long)length);

	RefPtr<SharedBuffer> buffer = SharedBuffer::create(std::span<const uint8_t>(reinterpret_cast<uint8_t*>(body), length));
	client()->didReceiveResponseAsync(this, WTF::move(response), [this, protectedThis = Ref { *this }, buffer = WTF::move(buffer)] {
		if (!client())
			return;
		client()->didReceiveData(this, *buffer, (int)buffer->size());
		client()->didFinishLoading(this, NetworkLoadMetrics::emptyMetrics());
	});
	spiceOSFetchFree(body);
	return true;
}

void ResourceHandle::cancel()
{
}

void ResourceHandle::platformSetDefersLoading(bool)
{
	// ResourceHandle::setDefersLoading already pauses scheduled failures.
}

void ResourceHandle::platformLoadResourceSynchronously(NetworkingContext*, const ResourceRequest& request,
	StoredCredentialsPolicy, SecurityOrigin*, ResourceError& error, ResourceResponse& response, Vector<uint8_t>& data)
{
	response = ResourceResponse();
	data.clear();
	char *body = nullptr;
	size_t length = 0;
	unsigned status = 0;
	char content_type[96] = { 0 };
	char url_buffer[128];
	URL requestURL = request.url();
	auto utf8URL = requestURL.string().utf8();
	size_t urlLength = utf8URL.length();
	if (urlLength < sizeof(url_buffer) && !spiceOSFetchURL(
		(memcpy(url_buffer, utf8URL.data(), urlLength), url_buffer[urlLength] = 0, url_buffer),
		&body, &length, &status, content_type, sizeof(content_type))) {
		response.setURL(WTF::move(requestURL));
		response.setMimeType(String::fromUTF8(content_type));
		response.setHTTPStatusCode(status ? status : 200);
		response.setExpectedContentLength((long long)length);
		data.append(std::span<const uint8_t>(reinterpret_cast<const uint8_t*>(body), length));
		spiceOSFetchFree(body);
	} else {
		spiceOSFetchFree(body);
		error = ResourceError("SpiceOS"_s, -1, request.url(), "Native subresource loading failed"_s);
	}
}

bool ResourceHandle::shouldUseCredentialStorage()
{
	return false;
}

} // namespace WebCore
