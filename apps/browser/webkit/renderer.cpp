#include "config.h"
#define SPICEOS_LIVE_BROWSER 1
#include "WebCorePage.h"
#include "CachedFont.h"
#include "CachedResourceLoader.h"
#include "CachedResourceRequest.h"
#include "MemoryCache.h"

// After the transport budget expires, starting a doomed remote font can
// invalidate every computed style when the synchronous request fails.
// Keep local/data sources and cache hits on the normal WebCore path.
#define SPICE_FONT_REQUEST "_ZN7WebCore20CachedResourceLoader11requestFontEONS_21CachedResourceRequestEb"
using FontResult = ResourceErrorOr<Ref<CachedFont>>;
FontResult realFontRequest(CachedResourceLoader*, CachedResourceRequest&&, bool) asm("__real_" SPICE_FONT_REQUEST);
FontResult wrapFontRequest(CachedResourceLoader*, CachedResourceRequest&&, bool) asm("__wrap_" SPICE_FONT_REQUEST);
FontResult wrapFontRequest(CachedResourceLoader* loader, CachedResourceRequest&& request, bool svg)
{
	auto* budget = NavigationBudget::active;
	auto& resource = request.resourceRequest();
	if (budget && budget->spent >= NavigationBudget::resourceLimitMs && resource.url().protocolIsInHTTPFamily()
		&& !loader->cachedResource(MemoryCache::removeFragmentIdentifierIfNeeded(resource.url()))) 
	{
		RefPtr document = loader->document();
		auto session = document ? document->sessionID() : std::nullopt;
		if (session && !MemoryCache::singleton().resourceForRequest(resource, *session)) 
		{
			++budget->declinedFonts;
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
