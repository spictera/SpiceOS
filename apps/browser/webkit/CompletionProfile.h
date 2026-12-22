#pragma once

// Profile-only linker probes for the pinned WebCore and libc++ ABI.
// The link script reads these symbols for --wrap. Keep the actual C++
// return and argument types so unique_ptr ownership and CHERI tags survive.
#include "StyleUpdate.h"

#define SPICE_STYLE_RESOLVE "_ZN7WebCore5Style12TreeResolver7resolveEv"
#define SPICE_TREE_COMMIT "_ZN7WebCore17RenderTreeUpdater6commitENSt3__110unique_ptrINS_5Style6UpdateENS1_14default_deleteIS4_EEEE"
#define SPICE_FRAME_FINISH "_ZN7WebCore11FrameLoader15finishedParsingEv"
#define SPICE_DOCUMENT_FINISH "_ZN7WebCore8Document15finishedParsingEv"

namespace WebCore {
class RenderTreeUpdater;
class FrameLoader;
namespace Style { class TreeResolver; }
}

namespace CompletionProfile {
struct Sample {
	unsigned long ms = 0;
	unsigned calls = 0;
	unsigned depth = 0;
};

// WebCore document operations stay on the renderer task. Count nested
// entries once per timer. Different timers can overlap.
struct Scope {
	Sample& sample;
	unsigned long start;
	explicit Scope(Sample& s) : sample(s), start(profileMilliseconds()) { ++sample.depth; }
	~Scope()
	{
		if (!--sample.depth) {
			sample.ms += profileMilliseconds() - start;
			++sample.calls;
		}
	}
};

static Sample resolve, commit, frame, document;
using Update = std::unique_ptr<WebCore::Style::Update>;
Update realResolve(WebCore::Style::TreeResolver*) asm("__real_" SPICE_STYLE_RESOLVE);
Update wrapResolve(WebCore::Style::TreeResolver*) asm("__wrap_" SPICE_STYLE_RESOLVE);
Update wrapResolve(WebCore::Style::TreeResolver* self)
{
	Scope timer(resolve);
	return realResolve(self);
}

void realCommit(WebCore::RenderTreeUpdater*, Update) asm("__real_" SPICE_TREE_COMMIT);
void wrapCommit(WebCore::RenderTreeUpdater*, Update) asm("__wrap_" SPICE_TREE_COMMIT);
void wrapCommit(WebCore::RenderTreeUpdater* self, Update update)
{
	Scope timer(commit);
	realCommit(self, WTF::move(update));
}

void realFrame(WebCore::FrameLoader*) asm("__real_" SPICE_FRAME_FINISH);
void wrapFrame(WebCore::FrameLoader*) asm("__wrap_" SPICE_FRAME_FINISH);
void wrapFrame(WebCore::FrameLoader* self)
{
	Scope timer(frame);
	realFrame(self);
}

void realDocument(WebCore::Document*) asm("__real_" SPICE_DOCUMENT_FINISH);
void wrapDocument(WebCore::Document*) asm("__wrap_" SPICE_DOCUMENT_FINISH);
void wrapDocument(WebCore::Document* self)
{
	Scope timer(document);
	realDocument(self);
}

struct Snapshot {
	Sample style = resolve, tree = commit, loader = frame, doc = document;
	void report(const char* phase) const
	{
		if (resolve.calls == style.calls && commit.calls == tree.calls && document.calls == doc.calls && frame.calls == loader.calls)
			return;
		printf("WebCore stages %s document_ms=%lu loader_ms=%lu style_ms=%lu style_calls=%u tree_ms=%lu tree_calls=%u\n",
			phase, document.ms - doc.ms, frame.ms - loader.ms, resolve.ms - style.ms,
			resolve.calls - style.calls, commit.ms - tree.ms, commit.calls - tree.calls);
	}
};
}
