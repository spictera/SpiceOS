#pragma once

// Profile-only linker probes for the pinned WebCore and libc++ ABI.
// The link script reads these symbols for --wrap. Keep the actual C++
// return and argument types so unique_ptr ownership and CHERI tags survive.
#include "StyleUpdate.h"
#include "StyleTreeResolver.h"
#include "StyleDocumentScope.h"

#define SPICE_DEPENDENCIES "_ZN7WebCore5Style13DocumentScope31invalidateForLayoutDependenciesERNS1_29LayoutDependencyUpdateContextE"
#define SPICE_STYLE_RESOLVE "_ZN7WebCore5Style12TreeResolver7resolveEv"
#define SPICE_TREE_COMMIT "_ZN7WebCore17RenderTreeUpdater6commitENSt3__110unique_ptrINS_5Style6UpdateENS1_14default_deleteIS4_EEEE"
#define SPICE_VIEW_LAYOUT "_ZN7WebCore27LocalFrameViewLayoutContext6layoutEb"
#define SPICE_FRAME_FINISH "_ZN7WebCore11FrameLoader15finishedParsingEv"
#define SPICE_DOCUMENT_FINISH "_ZN7WebCore8Document15finishedParsingEv"
#define SPICE_FULL_REBUILD "_ZN7WebCore8Document24scheduleFullStyleRebuildEv"

namespace WebCore {
class RenderTreeUpdater;
class FrameLoader;
class LocalFrameViewLayoutContext;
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

static Sample resolve, commit, frame, document, viewLayout;
void realLayout(WebCore::LocalFrameViewLayoutContext*, bool) asm("__real_" SPICE_VIEW_LAYOUT);
void wrapLayout(WebCore::LocalFrameViewLayoutContext*, bool) asm("__wrap_" SPICE_VIEW_LAYOUT);
void wrapLayout(WebCore::LocalFrameViewLayoutContext* self, bool defer)
{
	Scope timer(viewLayout);
	realLayout(self, defer);
}
using StyleScope = WebCore::Style::DocumentScope;
using Dependencies = StyleScope::LayoutDependencyUpdateContext;
static unsigned invalidations, checks;
bool realDependencies(StyleScope*, Dependencies&) asm("__real_" SPICE_DEPENDENCIES);
bool wrapDependencies(StyleScope*, Dependencies&) asm("__wrap_" SPICE_DEPENDENCIES);
bool wrapDependencies(StyleScope* self, Dependencies& context)
{
	bool changed = realDependencies(self, context);
	++checks;
	if (changed)
		++invalidations;
	return changed;
}

// Buffer the first eight outer passes per phase. Logging inside resolve()
// would perturb the measured time and could flood serial on complex pages.
struct Pass {
	unsigned long ms;
	unsigned updates, roots, invalidations;
	bool resumed, paused;
};
static Pass passes[8];
static unsigned passCount;
using Update = std::unique_ptr<WebCore::Style::Update>;
Update realResolve(WebCore::Style::TreeResolver*) asm("__real_" SPICE_STYLE_RESOLVE);
Update wrapResolve(WebCore::Style::TreeResolver*) asm("__wrap_" SPICE_STYLE_RESOLVE);
Update wrapResolve(WebCore::Style::TreeResolver* self)
{
	Scope timer(resolve);
	bool resumed = self->needsInterleavedLayout();
	auto update = realResolve(self);
	if (resolve.depth == 1 && passCount < 8) {
		passes[passCount++] = { profileMilliseconds() - timer.start,
			update ? update->size() : 0, update ? static_cast<unsigned>(update->roots().size()) : 0,
			invalidations, resumed, self->needsInterleavedLayout() };
	}
	return update;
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

void realFullRebuild(WebCore::Document*) asm("__real_" SPICE_FULL_REBUILD);
void wrapFullRebuild(WebCore::Document*) asm("__wrap_" SPICE_FULL_REBUILD);
void wrapFullRebuild(WebCore::Document* self)
{
	printf("WebCore full-rebuild caller=%p base=%p\n", __builtin_return_address(0), (void*)&wrapFullRebuild);
	realFullRebuild(self);
}

struct Snapshot {
	unsigned previousChanges = invalidations, previousChecks = checks;
	Sample view = viewLayout;
	Sample style = resolve, tree = commit, loader = frame, doc = document;
	void report(const char* phase) const
	{
		for (unsigned i = 0; i < passCount; ++i) {
			auto& pass = passes[i];
			printf("WebCore style-pass %s index=%u ms=%lu updates=%u roots=%u resumed=%u paused=%u prior_invalidations=%u\n",
				phase, i + 1, pass.ms, pass.updates, pass.roots, unsigned(pass.resumed),
				unsigned(pass.paused), pass.invalidations - previousChanges);
		}
		passCount = 0;
		if (viewLayout.calls != view.calls)
			printf("WebCore frame-layout %s calls=%u ms=%lu\n", phase,
				viewLayout.calls - view.calls, viewLayout.ms - view.ms);
		if (checks != previousChecks)
			printf("WebCore dependencies %s checks=%u changed=%u\n", phase, checks - previousChecks, invalidations - previousChanges);
		if (resolve.calls == style.calls && commit.calls == tree.calls && document.calls == doc.calls && frame.calls == loader.calls)
			return;
		printf("WebCore stages %s document_ms=%lu loader_ms=%lu style_ms=%lu style_calls=%u tree_ms=%lu tree_calls=%u\n",
			phase, document.ms - doc.ms, frame.ms - loader.ms, resolve.ms - style.ms,
			resolve.calls - style.calls, commit.ms - tree.ms, commit.calls - tree.calls);
	}
};
}
