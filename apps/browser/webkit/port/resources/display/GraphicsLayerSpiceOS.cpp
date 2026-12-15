#include "config.h"
#include "GraphicsLayer.h"
#include "GraphicsLayerFactory.h"

namespace WebCore {

// Software painting stays with the frame view. Forward invalidations to
// the layer client without allocating a GPU backing store.
class GraphicsLayerSpiceOS final : public GraphicsLayer {
public:
	GraphicsLayerSpiceOS(Type type, GraphicsLayerClient& client)
		: GraphicsLayer(type, client)
	{
	}

	~GraphicsLayerSpiceOS() override { willBeDestroyed(); }

	void setNeedsDisplay() override
	{
		setNeedsDisplayInRect({ { }, size() }, ShouldClipToLayer::Clip);
	}

	void setNeedsDisplayInRect(const FloatRect& rect, ShouldClipToLayer clip) override
	{
		auto dirty = rect;
		if (clip == ShouldClipToLayer::Clip)
			dirty.intersect({ { }, size() });
		if (dirty.isEmpty())
			return;
		addRepaintRect(dirty);
		client().notifyFlushRequired(this);
	}
};

Ref<GraphicsLayer> GraphicsLayer::create(GraphicsLayerFactory* factory, GraphicsLayerClient& client, Type type)
{
	if (factory)
		return factory->createGraphicsLayer(type, client);
	return adoptRef(*new GraphicsLayerSpiceOS(type, client));
}

} // namespace WebCore
