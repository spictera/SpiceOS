#include "config.h"
#include "Element.h"
#include "Document.h"
#include "DocumentLoader.h"
#include "DocumentView.h"
#include "DocumentWriter.h"
#include "FrameLoader.h"
#include "EmptyClients.h"
#include "GraphicsContextCairo.h"
#include "LocalFrame.h"
#include "LocalFrameInlines.h"
#include "LocalFrameView.h"
#include "Page.h"
#include "PageConfiguration.h"
#include <cairo.h>
#include <pal/SessionID.h>
#include "Pasteboard.h"
#include "Settings.h"
#include "WebCoreMainThread.h"
#include "TestPlatformStrategies.h"
#include "ProcessWarming.h"
#include <stdio.h>
#include <wtf/text/AtomString.h>

extern "C" int NewlibWtfSelfTest(void)
{
    WebCore::initializeMainThreadIfNeeded();
    WebCore::ProcessWarming::initializeNames();
    TestWebKitAPI::ensureTestPlatformStrategiesInstalled();
    puts("WebCore initialized DOM names");
    auto writer = WebCore::Pasteboard::createForCopyAndPaste(nullptr);
    writer->writePlainText("SpiceOS text"_s, WebCore::Pasteboard::CannotSmartReplace);
    auto reader = WebCore::Pasteboard::createForCopyAndPaste(nullptr);
    WebCore::PasteboardPlainText text;
    reader->read(text);
    if (!reader->hasData() || text.text != "SpiceOS text"_s || !reader->readString("text/html"_s).isNull())
        return 0;
    writer->clear("text/plain"_s);
    if (reader->hasData())
        return 0;

    puts("WebCore clipboard round trip passed");
    using namespace WebCore;
    constexpr int width = 160;
    constexpr int height = 100;
    Ref page = Page::create(pageConfigurationWithEmptyClients(std::nullopt, PAL::SessionID::defaultSessionID()));
    page->settings().setScriptEnabled(false);
    page->settings().setAcceleratedCompositingEnabled(false);
    RefPtr frame = page->localMainFrame();
    if (!frame)
        return 0;
    frame->setView(LocalFrameView::create(*frame, IntSize { width, height }));
    frame->init();
    puts("WebCore initialized local frame");
    RefPtr loader = frame->loader().activeDocumentLoader();
    if (!loader)
        return 0;
    auto& htmlWriter = loader->writer();
    htmlWriter.setMIMEType("text/html"_s);
    htmlWriter.begin();
    htmlWriter.insertDataSynchronously("<!doctype html><style>body{margin:0;background:#ffffff}"
        "#box{margin-left:12px;width:50%;height:32px;background:#2468ac}</style>"
        "<div id=box></div><p hidden id=probe>WebCore &amp; SpiceOS</p>"_s);
    htmlWriter.end();
    RefPtr document = frame->document();
    if (!document)
        return 0;
    auto element = document->getElementById(AtomString { "probe"_s });
    if (!element || element->textContent() != "WebCore & SpiceOS"_s)
        return 0;
    puts("purecap WebCore parsed markup into a DOM document");
    document->updateLayoutIgnorePendingStylesheets();
    auto box = document->getElementById(AtomString { "box"_s });
    if (!box || box->offsetLeft() != 12 || box->offsetWidth() != width / 2 || box->offsetHeight() != 32)
        return 0;
    puts("WebCore CSS layout passed");

    static uint32_t pixels[height][width];
    auto* surface = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(pixels),
        CAIRO_FORMAT_ARGB32, width, height, sizeof(pixels[0]));
    {
        GraphicsContextCairo context(surface);
        frame->view()->paint(context, { 0, 0, width, height });
    }
    cairo_surface_flush(surface);
    auto status = cairo_surface_status(surface);
    cairo_surface_destroy(surface);
    if (status != CAIRO_STATUS_SUCCESS || pixels[16][12] != 0xff2468ac || pixels[31][91] != 0xff2468ac
        || pixels[16][11] != 0xffffffff || pixels[32][91] != 0xffffffff || pixels[16][92] != 0xffffffff)
        return 0;
    puts("WebCore Cairo software paint passed");
    return 1;
}
