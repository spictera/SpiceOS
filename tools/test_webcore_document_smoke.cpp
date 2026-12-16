#include "config.h"
#include "../apps/browser/webkit/session.h"
#include "Element.h"
#include "ElementInlines.h"
#include "HTMLNames.h"
#include <time.h>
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
#include <fontconfig/fontconfig.h>
#include <pal/SessionID.h>
#include "Pasteboard.h"
#include "Settings.h"
#include "WebCoreMainThread.h"
#include "ThreadGlobalData.h"
#include "TestPlatformStrategies.h"
#include "ProcessWarming.h"
#include <stdio.h>
#include <wtf/text/AtomString.h>
#include <wtf/URL.h>

using namespace WebCore;

static bool paint(LocalFrame& frame, uint32_t* pixels, int height)
{
    auto* surface = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(pixels),
        CAIRO_FORMAT_ARGB32, WEBCORE_FRAME_WIDTH, height, WEBCORE_FRAME_WIDTH * sizeof(uint32_t));
    if (cairo_surface_status(surface) == CAIRO_STATUS_SUCCESS) {
        GraphicsContextCairo context(surface);
        frame.view()->paint(context, { 0, 0, WEBCORE_FRAME_WIDTH, height });
    }
    cairo_surface_flush(surface);
    auto status = cairo_surface_status(surface);
    cairo_surface_destroy(surface);
    return status == CAIRO_STATUS_SUCCESS;
}

static RefPtr<Page> renderPage(WebCoreSession& session)
{
    size_t length = strnlen(session.html, sizeof(session.html));
    if (!length || length == sizeof(session.html))
        return nullptr;
    auto html = String::fromUTF8(std::span(session.html, length));
    if (html.isNull())
        return nullptr;
    Ref page = Page::create(pageConfigurationWithEmptyClients(std::nullopt, PAL::SessionID::defaultSessionID()));
    page->settings().setScriptEnabled(true);
    page->settings().setAcceleratedCompositingEnabled(false);
    RefPtr frame = page->localMainFrame();
    if (!frame)
        return nullptr;
    frame->setView(LocalFrameView::create(*frame, IntSize { WEBCORE_FRAME_WIDTH, WEBCORE_PAGE_HEIGHT }));
    frame->init();
    RefPtr loader = frame->loader().activeDocumentLoader();
    if (!loader)
        return nullptr;
    auto& writer = loader->writer();
    writer.setMIMEType("text/html"_s);
    if (session.url[0]) {
        URL documentURL(String::fromUTF8(session.url));
        if (!documentURL.isValid())
            return nullptr;
        writer.begin(documentURL);
    } else
        writer.begin();
    writer.insertDataSynchronously(html);
    writer.end();
    RefPtr document = frame->document();
    if (!document)
        return nullptr;
    document->updateLayoutIgnorePendingStylesheets();
    if (!paint(*frame, &session.pixels[0][0], WEBCORE_PAGE_HEIGHT))
        return nullptr;
    return page;
}

static bool hitLink(Page& page, WebCoreSession& session)
{
    RefPtr frame = page.localMainFrame();
    RefPtr document = frame ? frame->document() : nullptr;
    if (!document)
        return false;
    auto element = document->elementFromPoint(session.x, session.y);
    for (; element; element = element->parentElement()) {
        if (!element->hasTagName(HTMLNames::aTag))
            continue;
        auto href = element->attributeWithoutSynchronization(HTMLNames::hrefAttr).string().utf8();
        if (!href.length() || href.length() >= sizeof(session.link))
            return false;
        memcpy(session.link, href.data(), href.length());
        session.link[href.length()] = 0;
        return true;
    }
    return false;
}

static void serve(WebCoreSession& session)
{
    RefPtr<Page> page;
    __atomic_store_n(&session.state, WC_IDLE, __ATOMIC_RELEASE);
    puts("WebCore live session ready");
    for (;;) {
        unsigned result;
        switch (__atomic_load_n(&session.state, __ATOMIC_ACQUIRE)) {
        case WC_STOP:
            __atomic_store_n(&session.state, WC_OFFLINE, __ATOMIC_RELEASE);
            return;
        case WC_LOAD:
            if (session.url[0])
                puts("WebCore ordinary HTML route passed");
            if (strstr(session.html, "<link") || strstr(session.html, "<img") || strstr(session.html, "url("))
                puts("WebCore external resource request observed");
            if (auto next = renderPage(session)) {
                page = WTF::move(next);
                result = WC_PAINTED;
            } else
                result = WC_ERROR;
            break;
        case WC_HIT:
            result = page && hitLink(*page, session) ? WC_LINK : WC_MISS;
            break;
        default: {
            struct timespec delay = { 0, 16000000 };
            nanosleep(&delay, nullptr);
            continue;
        }
        }
        __atomic_store_n(&session.state, result, __ATOMIC_RELEASE);
    }
}

static int paintPreview()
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
    // The test disk has no system font configuration. Install a deterministic
    // family before WebCore asks Fontconfig for its first fallback font.
    FcConfig* fonts = FcConfigCreate();
    if (!fonts)
        return 0;
    bool installed = FcConfigAppFontAddFile(fonts, reinterpret_cast<const FcChar8*>("/DejaVuSans.ttf"))
        && FcConfigSetCurrent(fonts);
    FcConfigDestroy(fonts);
    if (!installed)
        return 0;
    puts("WebCore registered DejaVu Sans");
    using namespace WebCore;
    constexpr int width = WEBCORE_FRAME_WIDTH;
    constexpr int height = WEBCORE_FRAME_HEIGHT;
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
        "#box{margin-left:12px;width:50%;height:32px;background:#2468ac;color:white;font:16px/32px DejaVu Sans;text-align:center}"
        "#chart{position:absolute;left:12px;right:12px;top:44px;height:124px;background:#102845}"
        "#chart div{position:absolute;bottom:12px;width:36px;background:#40cdb5}</style>"
        "<div id=box>WebCore</div><div id=chart>"
        "<div style='left:16px;height:28px'></div><div style='left:72px;height:64px'></div>"
        "<div style='left:128px;height:46px'></div><div style='left:184px;height:80px'></div>"
        "<div style='left:240px;height:100px;background:#ffc85c'></div></div><p hidden id=probe>WebCore &amp; SpiceOS</p>"_s);
    htmlWriter.end();
    puts("WebCore finished document write");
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

    static WebCoreFrame pixels;
    if (!paint(*frame, &pixels[0][0], height) || pixels[16][12] != 0xff2468ac || pixels[31][171] != 0xff2468ac
        || pixels[16][11] != 0xffffffff || pixels[32][91] != 0xffffffff || pixels[16][172] != 0xffffffff
        || pixels[60][16] != 0xff102845 || pixels[140][40] != 0xff40cdb5 || pixels[80][260] != 0xffffc85c)
        return 0;
    puts("WebCore Cairo software paint passed");
    FILE* output = fopen(WEBCORE_FRAME_PATH, "wb");
    if (!output)
        return 0;
    auto written = fwrite(pixels, 1, sizeof(pixels), output);
    if (fclose(output) || written != sizeof(pixels))
        return 0;
    puts("WebCore published Cairo frame to SpiceFS");
    return 1;
}


// This short-lived application owns its WebCore thread. Release cached
// fonts after the page dies and before newlib tears down thread storage.
extern "C" int NewlibWebCoreSelfTest(WebCoreSession* session)
{
    int result = paintPreview();
    if (result && session)
        serve(*session);
    WebCore::threadGlobalDataSingleton().destroy();
    return result;
}
