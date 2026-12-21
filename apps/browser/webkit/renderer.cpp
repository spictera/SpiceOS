#include "config.h"
#define SPICEOS_LIVE_BROWSER 1
#include "WebCorePage.h"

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
