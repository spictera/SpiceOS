#include "config.h"
#define SPICEOS_LIVE_BROWSER 1
#include "WebCorePage.h"
#include "CachedFont.h"
#include "CachedResourceLoader.h"
#include "CachedResourceRequest.h"
#include "MemoryCache.h"

// A late font failure invalidates styles across the document. Decline an
// unsupported transport before registering a pending face so WebCore can
// select the next source immediately. Preserve data, local and cache hits.
#define SPICE_FONT_REQUEST "_ZN7WebCore20CachedResourceLoader11requestFontEONS_21CachedResourceRequestEb"
using FontResult = ResourceErrorOr<Ref<CachedFont>>;
FontResult realFontRequest(CachedResourceLoader*, CachedResourceRequest&&, bool) asm("__real_" SPICE_FONT_REQUEST);
FontResult wrapFontRequest(CachedResourceLoader*, CachedResourceRequest&&, bool) asm("__wrap_" SPICE_FONT_REQUEST);
FontResult wrapFontRequest(CachedResourceLoader* loader, CachedResourceRequest&& request, bool svg)
{
	auto* budget = NavigationBudget::active;
	auto& resource = request.resourceRequest();
	bool expired = budget && budget->spent >= NavigationBudget::resourceLimitMs;
	if (budget && (!SpiceOSFetchSupportsRemoteFonts || expired) && resource.url().protocolIsInHTTPFamily()
		&& !loader->cachedResource(MemoryCache::removeFragmentIdentifierIfNeeded(resource.url()))) 
	{
		RefPtr document = loader->document();
		auto session = document ? document->sessionID() : std::nullopt;
		if (session && !MemoryCache::singleton().resourceForRequest(resource, *session)) 
		{
			++budget->declinedFonts;
			if (expired)
				budget->session->limited |= 1;
			return std::unexpected(ResourceError { });
		}
	}
	return realFontRequest(loader, WTF::move(request), svg);
}

// The Workbench renderer owns WebCore on this task for the entire session.
extern "C" int RunWebCoreRenderer(WebCoreSession* session)
{
	RendererProfile profile;
	bool ready = initializeRenderer();
	profile.phase("initialize");
	if (ready)
		serve(*session);
	WebCore::threadGlobalDataSingleton().destroy();
	return ready ? 0 : 1;
}
