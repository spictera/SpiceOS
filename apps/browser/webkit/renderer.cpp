#include "config.h"
#include "WebCorePage.h"

// The Workbench renderer owns WebCore on this task for the entire session.
extern "C" int RunWebCoreRenderer(WebCoreSession* session)
{
	bool ready = initializeRenderer();
	if (ready)
		serve(*session);
	WebCore::threadGlobalDataSingleton().destroy();
	return ready ? 0 : 1;
}
