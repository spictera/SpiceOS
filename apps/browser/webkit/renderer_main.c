#include <spiceos/exec_startup.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include "session.h"

extern int RunWebCoreRenderer(WebCoreSession *);

static WebCoreSession session;
static WebCoreLibrary renderer = {
	.library = { 
		.name    = WEBCORE_SESSION_NAME, 
		.version = WEBCORE_KEYBOARD_VERSION 
	},
	.session = &session
};

static int RendererMain(int argc, char **argv)
{
	(void)argc;
	(void)argv;
	AddLibrary(&renderer.library);
	return RunWebCoreRenderer(&session);
}

int app_main(int argc, char **argv)
{
	return SpiceOSNewlibRunMain(argc, argv, RendererMain);
}
