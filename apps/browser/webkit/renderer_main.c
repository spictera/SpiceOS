#include <spiceos/exec_startup.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include "session.h"
#include "RendererCache.h"

extern int RunWebCoreRenderer(WebCoreSession *);

static WebCoreSession session;
static WebCoreLibrary renderer = {
	.library = { 
		.name    = WEBCORE_SESSION_NAME, 
		.version = WEBCORE_SNAPSHOT_VERSION
	},
	.session = &session
};

static int RendererMain(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	AddLibrary(&renderer.library);
	int result = RunWebCoreRenderer(&session);
	TrimRendererCache();
	return result;
}

int app_main(int argc, char **argv)
{
	return SpiceOSNewlibRunMain(argc, argv, RendererMain);
}
