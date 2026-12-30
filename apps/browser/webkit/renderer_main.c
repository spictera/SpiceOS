#include <spiceos/exec_startup.h>
#include <exec/execbase.h>
#include <proto/exec.h>
#include "session.h"
#include "RendererCache.h"
#include "RendererFill.h"
#include "RendererCopy.h"

void *memcpy(void *destination, const void *source, size_t count)
{
	return RendererCopy(destination, source, count);
}

// Supply the renderer's libc symbol before the static newlib archive.
// Keep the original capability, including its bounds, as the return value.
void *memset(void *destination, int value, size_t count)
{
	return RendererFill(destination, value, count);
}

extern int RunWebCoreRenderer(WebCoreSession *);

static WebCoreSession session;
static WebCoreLibrary renderer = {
	.library = { 
		.name    = WEBCORE_SESSION_NAME, 
		.version = WEBCORE_OVERSCAN_VERSION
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
