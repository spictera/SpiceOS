#include "config.h"
#include "AXObjectCache.h"
#include "AccessibilityObject.h"

namespace WebCore {

// Keep WebCore's inclusion rules for the DOM accessibility tree. SpiceOS
// has no native accessibility wrappers or notification service yet.
AccessibilityObjectInclusion AccessibilityObject::accessibilityPlatformIncludesObject() const
{
	return AccessibilityObjectInclusion::DefaultBehavior;
}

bool AccessibilityObject::accessibilityIgnoreAttachment() const
{
	return false;
}

void AccessibilityObject::detachPlatformWrapper(AccessibilityDetachmentType) { }
void AXObjectCache::attachWrapper(AccessibilityObject&) { }
void AXObjectCache::handleScrolledToAnchor(const Node&) { }
void AXObjectCache::postPlatformNotification(AccessibilityObject&, AXNotification) { }
void AXObjectCache::nodeTextChangePlatformNotification(AccessibilityObject*, AXTextChange, unsigned, const String&) { }
void AXObjectCache::platformHandleFocusedUIElementChanged(AccessibilityObject*, AccessibilityObject*) { }
void AXObjectCache::frameLoadingEventPlatformNotification(RenderView*, AXLoadingEvent) { }
void AXObjectCache::platformPerformDeferredCacheUpdate() { }

} // namespace WebCore
