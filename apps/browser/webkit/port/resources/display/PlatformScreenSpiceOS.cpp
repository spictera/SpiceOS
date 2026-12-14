#include "config.h"
#include "PlatformScreen.h"

#include "ColorSpace.h"
#include "FloatRect.h"
#include "SpiceOSDisplay.h"

namespace WebCore {

int screenDepth(Widget*)
{
	// SpiceOS uses XRGB8888, with 24 bits of color and eight padding bits.
	return 24;
}

int screenDepthPerComponent(Widget*)
{
	return 8;
}

bool screenIsMonochrome(Widget*)
{
	return false;
}

bool screenHasInvertedColors()
{
	return false;
}

FloatRect screenRect(Widget*)
{
	uint32_t width;
	uint32_t height;
	if (!spiceOSReadDisplaySize(&width, &height))
		return { };
	return { 0, 0, static_cast<float>(width), static_cast<float>(height) };
}

FloatRect screenAvailableRect(Widget* widget)
{
	// The display service reports scanout dimensions. It has no desktop work-area query.
	return screenRect(widget);
}

bool screenSupportsExtendedColor(Widget*)
{
	return false;
}

ColorSpace screenColorSpace(Widget*)
{
	return ColorSpace::SRGB();
}

} // namespace WebCore
