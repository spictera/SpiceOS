#include "config.h"
#include "ResourceHandle.h"

namespace WebCore {

void ResourceHandle::platformSetDefersLoading(bool)
{
	// ResourceHandle::setDefersLoading already pauses scheduled failures.
	// SpiceOS has no in-flight native ResourceHandle transport to suspend.
}

} // namespace WebCore
