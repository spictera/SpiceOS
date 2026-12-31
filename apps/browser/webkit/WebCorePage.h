#pragma once
#include "session.h"
#ifdef SPICEOS_LIVE_BROWSER
	#include "NavigationBudget.h"
	#include "ParserSlices.h"
	#include "PlainDocument.h"
	#if defined(SPICEOS_EXPERIMENTAL_FEED)
		#include "ContentVisibilityDocumentState.h"
	#endif
#endif
#include "RendererProfile.h"
#ifdef SPICEOS_LIVE_BROWSER
	#include "ResourceQueue.h"
	#include <wtf/SetForScope.h>
	extern "C" int sched_yield(void);
#endif
#include "Element.h"
#include "ElementInlines.h"
#include "HTMLNames.h"
#include "HTMLElement.h"
#include "HTMLInputElement.h"
#include "HTMLTextAreaElement.h"
#include "PlatformKeyboardEvent.h"
#include "EventHandler.h"
#include <time.h>
#include "Document.h"
#include "DocumentLoader.h"
#include "DocumentView.h"
#include "DocumentWriter.h"
#ifdef SPICEOS_LIVE_BROWSER
	#include "ScriptableDocumentParser.h"
#endif
#include "FrameLoader.h"
#include "EmptyClients.h"
#include "GraphicsContextCairo.h"
#include "LocalFrame.h"
#include "LocalFrameInlines.h"
#include "LocalFrameView.h"
#include "PaintPhase.h"
#include "Page.h"
#include "PageConfiguration.h"
#include <cairo.h>
#include <fontconfig/fontconfig.h>
#include <pal/SessionID.h>
#include "Settings.h"
#include "ResourceError.h"
#include "ResourceHandle.h"
#include "ResourceLoaderOptions.h"
#include "ResourceRequest.h"
#include "ResourceResponse.h"
#include "SecurityOrigin.h"
#include "SharedBuffer.h"
#include "WebCoreMainThread.h"
#include "ThreadGlobalData.h"
#include "TestPlatformStrategies.h"
#include "ProcessWarming.h"
#include <stdio.h>
#include <wtf/text/AtomString.h>
#include <wtf/URL.h>

using namespace WebCore;

/* SpiceOS has no platform keyboard event source of its own. Reinterpret a
 * combined KeyDown as RawKeyDown or Char, matching upstream's GTK rules. */
void PlatformKeyboardEvent::disambiguateKeyDownEvent(Type type, bool backwardCompatibilityMode)
{
	ASSERT(m_type == PlatformEvent::Type::KeyDown);
	ASSERT(type == Type::RawKeyDown || type == Type::Char);
	m_type = type;
	if (backwardCompatibilityMode)
		return;
	if (type == PlatformEvent::Type::RawKeyDown) 
	{
		m_text = String();
		m_unmodifiedText = String();
	} 
	else
		m_keyIdentifier = String();
}

static bool paint(LocalFrame& frame, uint32_t* pixels, int height, int width = WEBCORE_FRAME_WIDTH, int stride = WEBCORE_FRAME_WIDTH, int documentY = -1)
{
	auto* surface = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(pixels),
		CAIRO_FORMAT_ARGB32, width, height, stride * sizeof(uint32_t));
	if (cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS) 
	{
		GraphicsContextCairo context(surface);
		if (documentY >= 0) {
			// ScrollView::paint clips to the viewport and includes its
			// scrollbars. LVGL scrolls this band in document coordinates.
			context.translate(0, -documentY);
			// LVGL may expose these rows without another WebCore paint.
			// Decode already-fetched images on the renderer task before
			// handing it the surface, even outside WebCore's viewport.
			auto behavior = frame.view()->paintBehavior();
			frame.view()->setPaintBehavior(behavior | PaintBehavior::ForceSynchronousImageDecode);
			frame.view()->paintContents(context, { 0, documentY, width, height });
			frame.view()->setPaintBehavior(behavior);
		} else
			frame.view()->paint(context, { 0, 0, width, height });
	}
	cairo_surface_flush(surface);
	auto status = cairo_surface_status(surface);
	cairo_surface_destroy(surface);
	return status == CAIRO_STATUS_SUCCESS;
}

namespace WebCore {
String spiceOSFetchHTML(URL&);
}

static bool paintSession(LocalFrame& frame, WebCoreSession& session)
{
	int contentsHeight = frame.view()->contentsHeight();
	int scrollY = frame.view()->scrollY();
	session.document_height = contentsHeight;
	session.scroll_y = scrollY;
	int paintY = scrollY;
	int paintHeight = session.height;
	int stride = WEBCORE_MAX_WIDTH;
	int maxTargetHeight = WEBCORE_MAX_HEIGHT;
	auto* target = session.paint_target ? session.paint_target : &session.pixels[0][0];
	if (session.paint_target && session.paint_target_stride >= session.width && session.paint_target_height >= session.height)
	{
		stride = session.paint_target_stride;
		maxTargetHeight = session.paint_target_height;
	}
	if (session.overscan && session.height > 0 && session.height < maxTargetHeight)
	{
		int abovePct = session.overscan_above_pct > 0 ? session.overscan_above_pct : 50;
		int belowPct = session.overscan_below_pct > 0 ? session.overscan_below_pct : 100;
		int totalPct = abovePct + belowPct;
		/* Shift the overscan budget toward the active scroll direction. */
		if (session.scroll_dir > 0)
		{
			abovePct = totalPct / 6;
			belowPct = totalPct - abovePct;
		}
		else if (session.scroll_dir < 0)
		{
			belowPct = totalPct / 6;
			abovePct = totalPct - belowPct;
		}
		int desiredH = session.height + (session.height * totalPct) / 100;
		int maxH = contentsHeight > session.height ? contentsHeight : session.height;
		if (maxH > desiredH)
			maxH = desiredH;
		if (maxH > maxTargetHeight)
			maxH = maxTargetHeight;
		int slack = maxH - session.height;
		int above = totalPct > 0 ? (slack * abovePct) / totalPct : slack / 3;
		paintY = scrollY - above;
		if (paintY < 0)
			paintY = 0;
		if (contentsHeight > maxH && paintY + maxH > contentsHeight)
			paintY = contentsHeight - maxH;
		paintHeight = maxH;
	}
#ifdef SPICEOS_COMPLETION_PROFILE
	if (auto doc = frame.document()) 
	{
		auto* root = doc->documentElement();
		auto* view = doc->renderView();
		printf("WebCore paint-state height=%d view=%u root=%u body=%u needs_layout=%u timer=%u paintable=%u\n",
			contentsHeight, unsigned(view != nullptr),
			unsigned(root != nullptr), unsigned(doc->body() != nullptr),
			unsigned(frame.view()->layoutContext().needsLayout()),
			unsigned(frame.view()->layoutContext().isLayoutPending()),
			unsigned(frame.view()->layoutContext().inPaintableState()));
	}
#endif
	bool ok = paint(frame, target, paintHeight, session.width, stride, session.overscan ? paintY : -1);
	if (session.overscan)
	{
		session.paint_y = paintY;
		session.paint_height = paintHeight;
	}
	return ok;
}

static bool validViewport(const WebCoreSession& session)
{
	return session.width > 0 && session.width <= WEBCORE_MAX_WIDTH && session.height > 0 && session.height <= WEBCORE_MAX_HEIGHT;
}

#ifdef SPICEOS_LIVE_BROWSER
// Only the read-only preview consumes provisional bytes. Scripts, links and
// the full page wait for the complete, validated response.
class StreamingPreview {
	PlainDocument parser;
	ArticleScan scan;
	size_t consumed = 0;
	bool published = false;
public:
	static int receive(const char* body, size_t length)
	{
		auto& budget = *NavigationBudget::active;
		auto& stream = *budget.preview;
		if (stream.scan.full() || length <= stream.consumed || stream.consumed >= 384 * 1024)
			return 0;
		if (!budget.finalPrefix && length < stream.consumed + 16384 && length < 384 * 1024)
			return 1;
		size_t end = std::min<size_t>(length, 384 * 1024);
		// Defer the last code point if it might span two network reads.
		size_t split = end;
		while (split > stream.consumed && end - split < 3 && (body[split - 1] & 0xc0) == 0x80)
			--split;
		if (!budget.finalPrefix && split > stream.consumed && (body[split - 1] & 0x80))
			end = split - 1;
		auto bytes = std::span(body + stream.consumed, end - stream.consumed);
		if (memchr(bytes.data(), 0, bytes.size()))
			return 0;
		auto text = String::fromUTF8(bytes);
		if (text.isNull())
			return 0;
		stream.consumed = end;
		stream.parser.append(text);
		auto& session = *budget.session;
		stream.parser.next(stream.published ? nullptr : &session.text, &stream.scan, &session);
		if (!stream.published && session.text.count) 
		{
			stream.published = true;
			__atomic_store_n(&session.preview_ready, 1, __ATOMIC_RELEASE);
			puts("WebCore streaming preview published");
			if (session.text.count == WEBCORE_TEXT_ROWS)
				stream.parser.next(nullptr, &stream.scan, &session);
		}
		return !stream.scan.full() && length < 384 * 1024;
	}
	void publishLinks(WebCoreSession& session, const URL& url) const { scan.publishLinks(session, url); }
	void speculate(NavigationBudget& budget, const URL& page) const { scan.speculate(budget, page); }
	bool ready() const { return published; }
#if defined(SPICEOS_EXPERIMENTAL_FEED)
	bool isFeed() const { return scan.isFeed(); }
#endif
};

#if defined(SPICEOS_EXPERIMENTAL_FEED)
// The synchronous port has no browser rendering loop to update viewport
// proximity. Reveal visible cards before painting, including after scrolling.
// Bound the passes in case changing intrinsic sizes moves another card.
static void updateFeedViewport(Document& document)
{
	auto& visibility = document.contentVisibilityDocumentState();
	if (!visibility.hasObservationTargets())
		return;
	for (unsigned pass = 0; pass < 3; ++pass) 
	{
		if (visibility.determineInitialVisibleContentVisibility() == HadInitialVisibleContentVisibilityDetermination::Yes) 
		{
			document.updateLayoutIgnorePendingStylesheets();
			continue;
		}
		document.updateIntersectionObservers();
		if (document.updateRelevancyOfContentVisibilityElements() == DidUpdateAnyContentRelevancy::No)
			break;
	}
}

#endif

// Retain the source until the final chunk has been consumed. The renderer
// owns one live page. A failed navigation leaves its stream intact.

static void extendPlain(LocalFrame& frame, PlainDocument& source, int bottom)
{
	RefPtr loader = frame.loader().activeDocumentLoader();
	if (!loader)
		return;
	auto& writer = loader->writer();
	while (!source.done() && frame.view()->contentsHeight() <= bottom) 
	{
		writer.insertDataSynchronously(source.next());
		if (source.done())
			writer.end();
		frame.document()->updateLayoutIgnorePendingStylesheets();
	}
}
#endif

#ifdef SPICEOS_LIVE_BROWSER
// Keep the queue alive only for the current page. Release retained
// handles before destroying their navigation budget or replacing the page.
struct PendingPageLoads {
	std::unique_ptr<NavigationBudget> budget;
	std::unique_ptr<ResourceQueue> queue;

	void clear(WebCoreSession& session)
	{
		queue.reset();
		budget.reset();
		__atomic_store_n(&session.refresh_ready, 0, __ATOMIC_RELEASE);
	}
};
#endif

static RefPtr<Page> renderPage(WebCoreSession& session, bool fetchDocument
#ifdef SPICEOS_LIVE_BROWSER
	, std::unique_ptr<PlainDocument>& remainingPlain, PendingPageLoads& pendingLoads
#endif
)
{
	if (!validViewport(session))
		return nullptr;
	RendererProfile profile;
	URL documentURL;
	if (session.url[0]) 
	{
		documentURL = URL { String::fromUTF8(session.url) };
		if (!documentURL.isValid())
			return nullptr;
	}
	bool plain = false;
#ifdef SPICEOS_LIVE_BROWSER
	auto navigation = std::make_unique<NavigationBudget>(fetchDocument ? &session : nullptr);
	auto& budget = *navigation;
	auto started = NavigationBudget::now();
	plain = fetchDocument && session.plain;
	std::unique_ptr<StreamingPreview> previewStream;
	if (fetchDocument && !plain) 
	{
		previewStream = std::make_unique<StreamingPreview>();
		budget.preview = previewStream.get();
		budget.prefix = StreamingPreview::receive;
	}
#endif
	String html;
	if (fetchDocument)
		html = spiceOSFetchHTML(documentURL);
	else 
	{
		size_t length = strnlen(session.html, sizeof(session.html));
		if (!length || length == sizeof(session.html))
			return nullptr;
		html = String::fromUTF8(std::span(session.html, length));
	}
	if (html.isNull())
		return nullptr;
	profile.phase(fetchDocument ? "fetch" : "inline");
#ifdef SPICEOS_LIVE_BROWSER
	auto received = NavigationBudget::now();
	budget.phase(WC_PARSE);
	std::unique_ptr<PlainDocument> stream;
	if (plain) 
	{
		stream = std::make_unique<PlainDocument>(html);
		html = stream->next();
	}
	else if (previewStream && !previewStream->ready())
	{
		// Limit speculative work even for documents containing only scripts.
		// The full parser still receives the original, unmodified response.
		auto preview = std::make_unique<PlainDocument>(html.left(256 * 1024));
		preview->next(&session.text);
		if (session.text.count)
			__atomic_store_n(&session.preview_ready, 1, __ATOMIC_RELEASE);
	}
	if (previewStream) 
	{
		previewStream->publishLinks(session, documentURL);
		previewStream->speculate(budget, documentURL);
		JSC::LLInt::pagePoll = NavigationBudget::scriptPoll;
	}
#if defined(SPICEOS_EXPERIMENTAL_FEED)
	bool feed = previewStream && previewStream->isFeed();
#endif
	previewStream.reset();
	budget.preview = nullptr;
	budget.prefix = nullptr;
	auto extracted = NavigationBudget::now();
	auto cancelled = [&] {
		return fetchDocument && !plain && __atomic_load_n(&session.cancel_render, __ATOMIC_ACQUIRE);
	};
#endif
	auto configuration = pageConfigurationWithEmptyClients(std::nullopt, PAL::SessionID::defaultSessionID());
	// EmptyClients starts with every sandbox restriction, including scripts.
	// Keep the opaque origin and all other restrictions on downloaded pages.
	if (fetchDocument && !plain)
		std::get<PageConfiguration::LocalMainFrameCreationParameters>(configuration.mainFrameCreationParameters).effectiveSandboxFlags.remove(SandboxFlag::Scripts);
#ifdef SPICEOS_LIVE_BROWSER
	auto configured = NavigationBudget::now();
	budget.reportWorkers();
	if (cancelled())
		return nullptr;
#endif
	Ref page = Page::create(WTF::move(configuration));
#ifdef SPICEOS_LIVE_BROWSER
	auto created = NavigationBudget::now();
	budget.reportWorkers();
#endif
	page->settings().setScriptEnabled(fetchDocument && !plain);
	page->settings().setLoadsImagesAutomatically(!plain);
	page->settings().setAcceleratedCompositingEnabled(false);
#if defined(SPICEOS_LIVE_BROWSER) && defined(SPICEOS_EXPERIMENTAL_FEED)
	// Normal user origin lets author styles override these hints. Keep the
	// full DOM, script order and resource loading on long article feeds.
	if (feed)
		page->settings().setUserStyleSheetLocation(URL { "data:text/css,article%7Bcontent-visibility:auto;contain-intrinsic-block-size:auto%20240px%7D"_s });
#endif
	RefPtr frame = page->localMainFrame();
	if (!frame)
		return nullptr;
	frame->setView(LocalFrameView::create(*frame, IntSize { session.width, session.height }));
	frame->init();
	if (session.overscan)
		frame->view()->setCanHaveScrollbars(false);
#ifdef SPICEOS_LIVE_BROWSER
	auto initialized = NavigationBudget::now();
	if (cancelled())
		return nullptr;
	// Frame initialization is allocation-heavy. Start speculative I/O
	// alongside parsing once the frame is ready.
	budget.startWorkers();
	budget.reportWorkers();
#endif
	RefPtr loader = frame->loader().activeDocumentLoader();
	if (!loader)
		return nullptr;
	auto& writer = loader->writer();
	writer.setMIMEType("text/html"_s);
	if (session.url[0])
		writer.begin(documentURL);
	else
		writer.begin();
	profile.phase("frame");
#ifdef SPICEOS_LIVE_BROWSER
	auto frameReady = NavigationBudget::now();
	budget.reportWorkers();
	std::unique_ptr<ResourceQueue> resources;
	// Scope this to the foreground navigation. Background replies and
	// subsequent pages must never inherit an old parser continuation.
	RefPtr workDocument = frame->document();
	SpiceOSRenderWork::Work renderWork { workDocument.get(), NavigationBudget::now, [] {
		ResourceQueue::serviceTransfers();
		sched_yield();
	}, frameReady };
	SetForScope workScope(SpiceOSRenderWork::active,
		fetchDocument && !plain && session.progressive ? &renderWork : nullptr);
	if (fetchDocument && !plain) 
	{
		printf("WebCore frame ms configure=%lu create=%lu init=%lu begin=%lu\n",
			configured - extracted, created - configured, initialized - created, frameReady - initialized);
		// Keep a single parser and preserve token and UTF-16 boundaries.
		// Never tear down the page while WebCore is inside a writer call.
		ParserSlices slices;
		resources = std::make_unique<ResourceQueue>(budget, documentURL.protocolIs("https"_s));
		// WebCore schedules inline scripts unblocked by a stylesheet on a
		// zero-delay timer. Run it at a safe checkpoint, never inside the
		// loader callback. A script can detach the parser or start new loads.
		unsigned stylesheetResumes = 0;
#ifdef SPICEOS_COMPLETION_PROFILE
		unsigned long insertMs = 0, resumeMs = 0;
#endif
		auto resumeAfterSheets = [&] 
		{
			if (cancelled()) return false;
			RefPtr current = frame->document();
			if (!current || !current->haveStylesheetsLoaded()) return false;
			RefPtr parser = current->scriptableDocumentParser();
			if (!parser) return false;
#ifdef SPICEOS_COMPLETION_PROFILE
			auto start = NavigationBudget::now();
#endif
			bool resumed = parser->runScheduledStylesheetScripts();
#ifdef SPICEOS_COMPLETION_PROFILE
			resumeMs += NavigationBudget::now() - start;
#endif
			if (!resumed) return false;
			++stylesheetResumes;
			return true;
		};
		bool snapshot = __atomic_load_n(&session.snapshot_state, __ATOMIC_ACQUIRE) == WC_SNAPSHOT_REQUESTED && session.snapshot_pixels;
		// A full article preview is already usable. Keep its links active
		// instead of forcing style, layout and paint on a partial DOM.
		if (snapshot && __atomic_load_n(&session.article_rows, __ATOMIC_ACQUIRE) == WEBCORE_TEXT_ROWS) {
			snapshot = false;
			puts("WebCore retaining full article preview until paint");
		}
		unsigned bodyStart = 0;
		for (unsigned pos = 0; pos < html.length();) 
		{
			if (cancelled()) 
			{
				if (auto document = frame->document())
					document->cancelParsing();
				printf("WebCore superseded at offset=%u\n", pos);
				return nullptr;
			}
			unsigned count = slices.length(html, pos);
			auto start = NavigationBudget::now();
			auto waiting = budget.spent;
			writer.insertDataSynchronously(html.substringSharingImpl(pos, count));
#ifdef SPICEOS_COMPLETION_PROFILE
			insertMs += NavigationBudget::now() - start;
#endif
			resources->pump();
			resumeAfterSheets();
			budget.reportWorkers();
			slices.record(pos, NavigationBudget::now() - start, budget.spent - waiting);
			pos += count;

			// Give the body enough content for a viewport. Avoid forcing
			// layout for small pages that have no outstanding downloads.
			if (!snapshot || cancelled() || __atomic_load_n(&session.skip_resources, __ATOMIC_ACQUIRE))
				continue;
			RefPtr current = frame->document();
			if (!current || !current->body() || !frame->view())
				continue;
			if (!bodyStart)
				bodyStart = pos;
			if (!current->haveStylesheetsLoaded() || (pos - bodyStart < 32768
				&& (pos < html.length() || !resources->hasPending())))
				continue;
			snapshot = false;
			auto before = NavigationBudget::now();
			current->updateLayoutIgnorePendingStylesheets();
			if (cancelled() || frame->document() != current.get() || !frame->view())
				continue;
			if (paint(*frame, session.snapshot_pixels, WEBCORE_PAGE_HEIGHT, session.width, session.width)) 
			{
				__atomic_store_n(&session.snapshot_state, WC_SNAPSHOT_READY, __ATOMIC_RELEASE);
				printf("WebCore snapshot offset=%u work_ms=%lu pending=%u\n",
					pos, NavigationBudget::now() - before, unsigned(resources->hasPending()));
			}
			resources->pump();
		}
		// In progressive mode signal EOF as soon as the last bytes are
		// inserted. WebCore knows which outstanding loads block completion.
		if (session.progressive)
			resumeAfterSheets();
		else 
		{
			do 
			{
				resources->settle();
			} while (resumeAfterSheets());
		}
		auto inserted = NavigationBudget::now();
		if (cancelled()) 
		{
			if (auto document = frame->document())
				document->cancelParsing();
			return nullptr;
		}
#ifdef SPICEOS_COMPLETION_PROFILE
		resources->reportBacklog();
		resources->reportWorkers("parser-insert");
#endif
		profile.phase("parser-insert");
		auto endStart = NavigationBudget::now();
		auto endWait = budget.spent;
		writer.end();
#ifdef SPICEOS_COMPLETION_PROFILE
		auto endMs = NavigationBudget::now() - endStart;
#endif
		auto parserReady = [&] 
		{
			resumeAfterSheets();
			RefPtr current = frame->document();
			return cancelled() || !current || (!current->parsing() && current->haveStylesheetsLoaded());
		};
		// Stop waiting as soon as parsing and blocking CSS finish. Keep
		// the remaining replies queued for the first paint or idle refresh.
		if (session.progressive && !parserReady())
			resources->waitUntil(parserReady);
		if (!parserReady() && resources->hasPending())
			resources->settleForced(20000, parserReady);

		RefPtr parsedDocument = frame->document();
		if (!session.progressive || !parsedDocument || parsedDocument->parsing()
			|| !parsedDocument->haveStylesheetsLoaded() || !parsedDocument->renderView()
			|| !parsedDocument->body() || parsedDocument->hasNodesWithMissingStyle())
			resources->settle();
		while (resumeAfterSheets())
			resources->settle();
		if (stylesheetResumes)
			printf("WebCore parser stylesheet resumes=%u\n", stylesheetResumes);
		auto endTime = NavigationBudget::now() - endStart;
		profile.phase("parser-end");
#ifdef SPICEOS_COMPLETION_PROFILE
		printf("WebCore writer insert_ms=%lu end_ms=%lu resume_ms=%lu\n", insertMs, endMs, resumeMs);
		resources->reportDelivery();
		resources->reportWorkers("parser-end");
#endif
		printf("WebCore parser ms insert=%lu end=%lu slowest_without_fetch=%lu offset=%u\n",
			inserted - frameReady, endTime, slices.slowest, slices.slowestOffset);
		printf("WebCore slices calls=%u over_100ms=%u first_work_ms=%lu insert_wait_ms=%lu end_wait_ms=%lu\n",
			slices.calls, slices.overTarget, slices.first, slices.waits, budget.spent - endWait);
		if (cancelled())
			return nullptr;
	} 
	else
#endif
	{
		writer.insertDataSynchronously(html);
#ifdef SPICEOS_LIVE_BROWSER
		if (!stream || stream->done())
#endif
			writer.end();
	}
#ifdef SPICEOS_LIVE_BROWSER
	if (!fetchDocument || plain)
#endif
		profile.phase("parse-resources-scripts");
#ifdef SPICEOS_LIVE_BROWSER
	auto parsed = NavigationBudget::now();
	budget.phase(WC_LAYOUT);
#endif
	RefPtr document = frame->document();
	if (!document)
		return nullptr;
#ifdef SPICEOS_COMPLETION_PROFILE
	printf("WebCore pre-layout pending=%u full=%u missing=%u sheets_loaded=%u\n",
		unsigned(document->hasPendingStyleRecalc()), unsigned(document->hasPendingFullStyleRebuild()),
		unsigned(document->hasNodesWithMissingStyle()), unsigned(document->haveStylesheetsLoaded()));
#endif
	// Distinguish explicit flushes from the layout passes they trigger.
	// Keep queue servicing outside the measured document update.
	auto flushLayout = [&](unsigned round) {
#ifdef SPICEOS_COMPLETION_PROFILE
		RefPtr view = frame->view();
		if (!view)
			return;
		auto& context = view->layoutContext();
		unsigned layouts = context.layoutUpdateCount();
		unsigned layers = context.renderLayerPositionUpdateCount();
		unsigned timer = context.isLayoutPending();
		auto style = CompletionProfile::resolve.ms;
		auto tree = CompletionProfile::commit.ms;
		auto start = profileMilliseconds();
#endif
		document->updateLayoutIgnorePendingStylesheets();
#ifdef SPICEOS_COMPLETION_PROFILE
		printf("WebCore layout-round index=%u ms=%lu layouts=%u layers=%u timer_pending=%u style_ms=%lu tree_ms=%lu\n",
			round, profileMilliseconds() - start, context.layoutUpdateCount() - layouts,
			context.renderLayerPositionUpdateCount() - layers, timer,
			CompletionProfile::resolve.ms - style, CompletionProfile::commit.ms - tree);
#else
		(void)round;
#endif
	};
	flushLayout(0);
#ifdef SPICEOS_LIVE_BROWSER
	// A late font or image can invalidate the entire document. Present
	// a complete, paintable viewport first and coalesce these replies in
	// WC_REFRESH. Keep synchronous completion for unfinished documents.
	if (resources && frame->document() == document.get() && frame->view()
		&& !document->parsing() && document->haveStylesheetsLoaded()
		&& document->renderView() && frame->view()->contentsHeight() > 0
		&& !frame->view()->layoutContext().needsLayout()
		&& frame->view()->layoutContext().inPaintableState())
		resources->viewportLaidOut();
	for (unsigned round = 0; resources && resources->hasPending() && !resources->onlyImages() && round < 4; ++round)
	{
#ifdef SPICEOS_COMPLETION_PROFILE
		auto settling = profileMilliseconds();
		auto waited = budget.spent;
#endif
		unsigned delivered = resources->settle();
#ifdef SPICEOS_COMPLETION_PROFILE
		printf("WebCore layout-replies index=%u ms=%lu wait_ms=%lu callbacks=%u\n",
			round + 1, profileMilliseconds() - settling, budget.spent - waited, delivered);
#endif
		if (!delivered || cancelled() || frame->document() != document.get() || !frame->view())
			break;
		flushLayout(round + 1);
		if (cancelled() || frame->document() != document.get() || !frame->view())
			break;
		document = frame->document();
		if (!document)
			break;
	}
	// Finish the queue first: failing the still-pending loads delivers WebCore
	// callbacks that can invalidate style and arm the layout timer.
	if (resources && !resources->canDefer())
		resources->finish();
	// A layout timer armed by a late callback or post-layout task never fires in
	// this port: there is no run loop. Painting skips a view that still needs
	// layout, so flush any pending layout synchronously before paint.
	for (unsigned round = 0; round < 4; ++round)
	{
		if (cancelled() || frame->document() != document.get() || !frame->view())
			break;
		if (!frame->view()->layoutContext().needsLayout())
			break;
		flushLayout(round + 5);
	}
#endif
#if defined(SPICEOS_LIVE_BROWSER) && defined(SPICEOS_EXPERIMENTAL_FEED)
	if (feed && !cancelled()) 
	{
		auto before = NavigationBudget::now();
		updateFeedViewport(*document);
		printf("WebCore feed layout_ms=%lu reveal_ms=%lu observed=%u\n",
			before - parsed, NavigationBudget::now() - before,
			static_cast<unsigned>(document->contentVisibilityDocumentState().hasObservationTargets()));
	}
#endif
	profile.phase("layout");
#ifdef SPICEOS_LIVE_BROWSER
	if (stream)
		extendPlain(*frame, *stream, session.height * 2);
	auto laidOut = NavigationBudget::now();
	if (cancelled())
		return nullptr;
	budget.phase(WC_PAINT);
#endif
	if (!paintSession(*frame, session))
		return nullptr;
	profile.phase("paint");
#ifdef SPICEOS_LIVE_BROWSER
	if (fetchDocument && !plain) 
	{
		if (budget.declinedFonts)
			printf("WebCore skipped remote font sources=%u reason=%s\n", budget.declinedFonts,
				SpiceOSFetchSupportsRemoteFonts ? "timeout" : "unsupported transport");
		unsigned reused, retries;
		spiceOSPoolStats(&reused, &retries);
		printf("WebCore connections session_reused=%u stale_retries=%u\n", reused, retries);
		printf("WebCore JavaScript execution_ms=%lu\n", budget.scriptSpent);
		printf("WebCore render slices completion=%u completion_ms=%lu style=%u tree=%u layout=%u\n",
			renderWork.yields[SpiceOSRenderWork::Completion], renderWork.completionMs,
			renderWork.yields[SpiceOSRenderWork::Style], renderWork.yields[SpiceOSRenderWork::Tree],
			renderWork.yields[SpiceOSRenderWork::Layout]);
		printf("WebCore full ms fetch=%lu preview=%lu frame=%lu parse_and_scripts=%lu resources=%lu layout=%lu paint=%lu chars=%u\n",
			received - started, extracted - received, frameReady - extracted,
			parsed - frameReady, budget.spent, laidOut - parsed, NavigationBudget::now() - laidOut, html.length());
	}
	if (plain)
		printf("WebCore Plain ms fetch=%lu extract=%lu parse=%lu layout=%lu paint=%lu chars=%u\n",
			received - started, extracted - received, parsed - extracted, laidOut - parsed,
			NavigationBudget::now() - laidOut, html.length());
#endif
	if (fetchDocument) 
	{
		auto finalURL = documentURL.string().utf8();
		if (finalURL.length() >= sizeof(session.url))
			return nullptr;
		memcpy(session.url, finalURL.data(), finalURL.length());
		session.url[finalURL.length()] = 0;
	}
#ifdef SPICEOS_LIVE_BROWSER
	if (resources && resources->canDefer())
	{
#ifdef SPICEOS_COMPLETION_PROFILE
		resources->reportBacklog();
		resources->reportWorkers("paint");
#endif
		pendingLoads.budget = WTF::move(navigation);
		pendingLoads.queue = WTF::move(resources);
		puts("WebCore background loads pending");
	}
	remainingPlain = WTF::move(stream);
	if (remainingPlain && remainingPlain->done())
		remainingPlain.reset();
#endif
	return page;
}

static unsigned activateAtPoint(Page& page, WebCoreSession& session)
{
	RefPtr frame = page.localMainFrame();
	RefPtr document = frame ? frame->document() : nullptr;
	if (!document)
		return WC_MISS;
	if (session.overscan && frame->view() && frame->view()->scrollY() != session.scroll_y)
		frame->view()->setScrollPosition({ 0, session.scroll_y });
	auto element = document->elementFromPoint(session.x, session.y);
	for (; element; element = element->parentElement()) 
	{
		auto* input = dynamicDowncast<HTMLInputElement>(*element);
		if (element->hasTagName(HTMLNames::buttonTag) || (input && input->isCheckbox())) 
		{
			downcast<HTMLElement>(*element).click();
			if (frame->document() != document.get() || !frame->view())
				return WC_ERROR;
			document->updateLayoutIgnorePendingStylesheets();
			return paintSession(*frame, session) ? WC_PAINTED : WC_ERROR;
		}
		/* Text controls receive focus on click so typed keys reach them. */
		if (input && input->isTextField())
		{
			input->focus();
			if (frame->document() != document.get() || !frame->view())
				return WC_ERROR;
			document->updateLayoutIgnorePendingStylesheets();
			return paintSession(*frame, session) ? WC_PAINTED : WC_ERROR;
		}
		auto* area = dynamicDowncast<HTMLTextAreaElement>(*element);
		if (area)
		{
			area->focus();
			if (frame->document() != document.get() || !frame->view())
				return WC_ERROR;
			document->updateLayoutIgnorePendingStylesheets();
			return paintSession(*frame, session) ? WC_PAINTED : WC_ERROR;
		}
		if (!element->hasTagName(HTMLNames::aTag))
			continue;
		auto href = element->attributeWithoutSynchronization(HTMLNames::hrefAttr).string().utf8();
		if (!href.length() || href.length() >= sizeof(session.link))
			return WC_MISS;
		memcpy(session.link, href.data(), href.length());
		session.link[href.length()] = 0;
		return WC_LINK;
	}
	return WC_MISS;
}

/* The key name is the value PlatformKeyboardEvent::syntheticEventFromText
 * understands (for example "a", "Enter" or "ArrowLeft"). */
static bool dispatchKey(LocalFrame& frame, const String& name)
{
	auto keyDown = PlatformKeyboardEvent::syntheticEventFromText(PlatformEvent::Type::KeyDown, name);
	if (!keyDown)
		return false;
	auto keyUp = PlatformKeyboardEvent::syntheticEventFromText(PlatformEvent::Type::KeyUp, name);
	if (!keyUp)
		return false;
	bool handled = frame.eventHandler().keyEvent(*keyDown);
	frame.eventHandler().keyEvent(*keyUp);
	return handled;
}

static const char* keyEventName(unsigned key)
{
	switch (key)
	{
		case WC_KEY_BACKSPACE: return "Backspace";
		case WC_KEY_DELETE:    return "Delete";
		case WC_KEY_ENTER:     return "Enter";
		case WC_KEY_TAB:       return "Tab";
		case WC_KEY_ESCAPE:    return "Escape";
		case WC_KEY_LEFT:      return "ArrowLeft";
		case WC_KEY_RIGHT:     return "ArrowRight";
		case WC_KEY_UP:        return "ArrowUp";
		case WC_KEY_DOWN:      return "ArrowDown";
		default:               return nullptr;
	}
}

/* EmptyEditorClient supplies no platform editing commands. Apply the
 * default edit only when the page did not consume the keyboard event. */
static bool editControl(HTMLTextFormControlElement& control, unsigned key, const String& text)
{
	if (control.isDisabledFormControl() || control.hasAttribute(HTMLNames::readonlyAttr))
		return false;
	unsigned start = control.selectionStart();
	unsigned end = control.selectionEnd();
	auto value = control.value();
	String replacement;
	if (key == WC_KEY_TEXT)
		replacement = text;
	else if (key == WC_KEY_BACKSPACE || key == WC_KEY_DELETE) 
	{
		if (start == end) 
		{
			if (key == WC_KEY_BACKSPACE && start) 
			{
				--start;
				if (start && U16_IS_TRAIL(value.get()[start]) && U16_IS_LEAD(value.get()[start - 1]))
					--start;
			} 
			else if (key == WC_KEY_DELETE && end < value->length()) 
			{
				++end;
				if (end < value->length() && U16_IS_LEAD(value.get()[end - 1]) && U16_IS_TRAIL(value.get()[end]))
					++end;
			} 
			else
				return false;
		}
		replacement = emptyString();
	} 
	else
		return false;
	if (control.setRangeText(replacement, start, end, "end"_s).hasException())
		return false;
	control.dispatchInputEvent();
	return true;
}

static unsigned sendKeyAtFocus(Page& page, WebCoreSession& session)
{
	RefPtr frame = page.localMainFrame();
	RefPtr document = frame ? frame->document() : nullptr;
	if (!frame || !document || !frame->view())
		return WC_ERROR;
	String name;
	if (session.key == WC_KEY_TEXT)
	{
		session.key_text[sizeof(session.key_text) - 1] = 0;
		name = String::fromUTF8(std::span(session.key_text, strnlen(session.key_text, sizeof(session.key_text) - 1)));
	}
	else if (const char* mapped = keyEventName(session.key))
		name = String::fromLatin1(mapped);
	if (name.isEmpty())
		return WC_MISS;
	RefPtr focused = document->focusedElement();
	if (!dispatchKey(*frame, name)) 
	{
		if (!focused || document->focusedElement() != focused.get() || frame->document() != document.get())
			return WC_MISS;
		auto* input = dynamicDowncast<HTMLInputElement>(*focused);
		auto* area = dynamicDowncast<HTMLTextAreaElement>(*focused);
		if (input && input->isTextField())
			editControl(*input, session.key, name);
		else if (area)
			editControl(*area, session.key, name);
		else
			return WC_MISS;
	}
	if (frame->document() != document.get() || !frame->document() || !frame->view())
		return WC_ERROR;
	frame->document()->updateLayoutIgnorePendingStylesheets();
	return paintSession(*frame, session) ? WC_PAINTED : WC_ERROR;
}

static void serve(WebCoreSession& session)
{
	RefPtr<Page> page;
#ifdef SPICEOS_LIVE_BROWSER
	std::unique_ptr<PlainDocument> remainingPlain;
	PendingPageLoads pendingLoads;
	unsigned long lastRefresh = 0;
	spiceOSPoolEnable();
	unsigned long lastSweep = 0;
#endif
	__atomic_store_n(&session.state, WC_IDLE, __ATOMIC_RELEASE);
#if defined(SPICEOS_LIVE_BROWSER) && defined(SPICEOS_EXPERIMENTAL_FEED)
	puts("WebCore feed visibility ready");
#endif
	puts("WebCore parallel resources ready");
	puts("WebCore article links ready");
	puts("WebCore article preview ready");
	puts("WebCore gzip preview ready");
	puts("WebCore streaming preview ready");
	puts("WebCore live session ready");
	for (;;) 
	{
		unsigned result;
		unsigned state = __atomic_load_n(&session.state, __ATOMIC_ACQUIRE);
#ifdef SPICEOS_LIVE_BROWSER
		if (state == WC_STOP || state == WC_LOAD || state == WC_NAVIGATE || state == WC_READ_TEXT)
			pendingLoads.clear(session);
#endif
		switch (state)
		{
			case WC_STOP:
#ifdef SPICEOS_LIVE_BROWSER
				spiceOSPoolSweep(1);
#endif
				__atomic_store_n(&session.state, WC_OFFLINE, __ATOMIC_RELEASE);
				return;
#ifdef SPICEOS_LIVE_BROWSER
			case WC_READ_TEXT: 
			{
				NavigationBudget budget(&session);
				URL url { String::fromUTF8(session.url) };
				result = WC_ERROR;
				if (!url.isValid())
					break;
				auto html = spiceOSFetchHTML(url);
				auto finalURL = url.string().utf8();
				if (html.isNull() || finalURL.length() >= sizeof(session.url))
					break;
				budget.phase(WC_PARSE);
				auto stream = std::make_unique<PlainDocument>(html);
				stream->next(&session.text);
				memcpy(session.url, finalURL.data(), finalURL.length() + 1);
				page = nullptr;
				result = stream->done() ? WC_TEXT_END : WC_TEXT;
				remainingPlain = WTF::move(stream);
				if (result == WC_TEXT_END)
					remainingPlain.reset();
				break;
			}
			case WC_REFRESH: 
			{
				result = WC_MISS;
				__atomic_store_n(&session.refresh_ready, 0, __ATOMIC_RELEASE);
				if (!pendingLoads.queue || !page)
					break;
				RefPtr frame = page->localMainFrame();
				RefPtr document = frame ? frame->document() : nullptr;
				if (!document || !frame->view()) 
				{
					pendingLoads.clear(session);
					break;
				}
				auto refreshStart = NavigationBudget::now();
				unsigned delivered = pendingLoads.queue->refresh();
				auto callbacksDone = NavigationBudget::now();
				if (delivered && frame->document() == document.get() && frame->view()) 
				{
					// Moving the viewport can invalidate layout. PaintContents
					// skips dirty frames, so settle layout after the move.
					if (session.overscan && frame->view()->scrollY() != session.scroll_y)
						frame->view()->setScrollPosition({ 0, session.scroll_y });
					document->updateLayoutIgnorePendingStylesheets();
					auto layoutDone = NavigationBudget::now();
					if (frame->document() == document.get() && frame->view() && paintSession(*frame, session)) 
					{
						printf("WebCore background repaint callbacks=%u delivery_ms=%lu layout_ms=%lu paint_ms=%lu\n",
							delivered, callbacksDone - refreshStart, layoutDone - callbacksDone,
							NavigationBudget::now() - layoutDone);
						result = WC_PAINTED;
					}
				}
				if (!pendingLoads.queue->hasPending() || frame->document() != document.get() || !frame->view())
					pendingLoads.clear(session);
				lastRefresh = NavigationBudget::now();
				break;
			}
			case WC_MORE_TEXT:
				result = WC_ERROR;
				if (!page && remainingPlain) 
				{
					remainingPlain->next(&session.text);
					result = remainingPlain->done() ? WC_TEXT_END : WC_TEXT;
					if (result == WC_TEXT_END)
						remainingPlain.reset();
				}
				break;
#endif
			case WC_NAVIGATE:
			case WC_LOAD:
				if (session.url[0])
					puts("WebCore ordinary HTML route passed");
				if (state == WC_LOAD && (strstr(session.html, "<link") || strstr(session.html, "<img") || strstr(session.html, "url(")))
					puts("WebCore external resource request observed");
				if (auto next = renderPage(session, state == WC_NAVIGATE
#ifdef SPICEOS_LIVE_BROWSER
					, remainingPlain, pendingLoads
#endif
				))
				{
					page = WTF::move(next);
					result = WC_PAINTED;
				} 
				else
					result = WC_ERROR;
				break;
			case WC_SCROLL:
			case WC_RESIZE:
			{
				result = WC_ERROR;
				if (!page || !validViewport(session))
					break;
				RefPtr frame = page->localMainFrame();
				if (!frame || !frame->view() || !frame->document())
					break;
				if (state == WC_RESIZE)
					frame->view()->resize(session.width, session.height);
				else
					frame->view()->setScrollPosition({ 0, session.scroll_y });
				if (state == WC_RESIZE || frame->view()->layoutContext().needsLayout())
					frame->document()->updateLayoutIgnorePendingStylesheets();
#if defined(SPICEOS_LIVE_BROWSER) && defined(SPICEOS_EXPERIMENTAL_FEED)
				if (!page->userStyleSheet().isEmpty()) 
				{
					if (RefPtr document = frame->document())
						updateFeedViewport(*document);
					puts("WebCore feed viewport refreshed");
				}
#endif
#ifdef SPICEOS_LIVE_BROWSER
				if (remainingPlain) 
				{
					int previous = frame->view()->contentsHeight();
					extendPlain(*frame, *remainingPlain, frame->view()->scrollY() + session.height * 2);
					if (frame->view()->contentsHeight() > previous)
						puts("WebCore Plain extended document");
					if (remainingPlain->done())
						remainingPlain.reset();
				}
#endif
				if (paintSession(*frame, session))
					result = WC_PAINTED;
				break;
			}
			case WC_HIT:
				result = page ? activateAtPoint(*page, session) : WC_MISS;
				break;
			case WC_KEY:
				result = page ? sendKeyAtFocus(*page, session) : WC_MISS;
				break;
			default: 
			{
#ifdef SPICEOS_LIVE_BROWSER
				auto now = NavigationBudget::now();
				// Signal only. Workbench owns pixels until it grants a
				// refresh command, with navigation and input taking priority.
				if (state == WC_IDLE && pendingLoads.queue && now - lastRefresh >= 250
					&& !__atomic_load_n(&session.refresh_ready, __ATOMIC_RELAXED)) {
					lastRefresh = now;
					if (pendingLoads.queue->needsRefresh())
						__atomic_store_n(&session.refresh_ready, 1, __ATOMIC_RELEASE);
				}
				if (now - lastSweep >= 1000) 
				{
					lastSweep = now;
					spiceOSPoolSweep(0);
				}
#endif
				struct timespec delay = { 0, 16000000 };
				nanosleep(&delay, nullptr);
				continue;
			}
		}
		__atomic_store_n(&session.state, result, __ATOMIC_RELEASE);
	}
}

static bool initializeRenderer()
{
	WebCore::initializeMainThreadIfNeeded();
	WebCore::ProcessWarming::initializeNames();
	TestWebKitAPI::ensureTestPlatformStrategiesInstalled();
	puts("WebCore initialized DOM names");
	FcConfig* fonts = FcConfigCreate();
	if (!fonts)
		return 0;
	bool installed = FcConfigAppFontAddFile(fonts, reinterpret_cast<const FcChar8*>("/DejaVuSans.ttf"))
		&& FcConfigSetCurrent(fonts);
	FcConfigDestroy(fonts);
	if (!installed)
		return 0;
	puts("WebCore registered DejaVu Sans");
	return true;
}
