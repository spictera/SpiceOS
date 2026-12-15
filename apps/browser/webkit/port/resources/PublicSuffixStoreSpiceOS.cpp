#include "config.h"
#include "PublicSuffixStore.h"
#include "SpiceOSSuffix.h"

namespace WebCore {

static std::string_view normalizedHost(const UTF8CString& ascii)
{
	std::string_view host(ascii.legacyCStringPointer(), ascii.length());
	while (host.starts_with('.'))
		host.remove_prefix(1);
	if (host.ends_with('.'))
		host.remove_suffix(1);
	if (host.ends_with('.') || host.find("..") != host.npos)
		return { };
	return host;
}

bool PublicSuffixStore::platformIsPublicSuffix(StringView domain) const
{
	if (domain.isEmpty() || !domain.containsOnlyASCII() || URL::hostIsIPAddress(domain))
		return false;
	auto ascii = domain.convertToASCIILowercase().utf8();
	auto host = normalizedHost(ascii);
	return !host.empty() && !SpiceOSSuffix::suffixStart(host);
}

String PublicSuffixStore::platformTopPrivatelyControlledDomain(StringView domain) const
{
	// PublicSuffixStore already lowercases ASCII and handles IP addresses.
	auto ascii = domain.utf8();
	auto result = SpiceOSSuffix::registrableDomain(normalizedHost(ascii));
	if (result.empty())
		return { };
	return String::fromUTF8(std::span(result.data(), result.size()));
}

} // namespace WebCore
