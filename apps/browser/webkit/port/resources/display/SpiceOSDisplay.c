#include "SpiceOSDisplay.h"

#include "libraries/display_library.h"
#include <exec/execbase.h>
#include <proto/exec.h>

int spiceOSReadDisplaySize(uint32_t* width, uint32_t* height)
{
	DisplayLibrary_t* display = (DisplayLibrary_t*)OpenLibrary(DISPLAY_LIBRARY_NAME, DISPLAY_LIBRARY_VERSION);
	if (!display)
		return 0;

	uint32_t displayWidth = 0;
	uint32_t displayHeight = 0;
	int available = display->FrameBuffer(&displayWidth, &displayHeight) && displayWidth && displayHeight;
	CloseLibrary(&display->library);

	if (available) 
	{
		*width = displayWidth;
		*height = displayHeight;
	}
	return available;
}
