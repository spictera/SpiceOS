#include "config.h"
#include "../apps/browser/webkit/frame.h"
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
    auto* surface = cairo_image_surface_create_for_data(reinterpret_cast<unsigned char*>(pixels),
        CAIRO_FORMAT_ARGB32, width, height, sizeof(pixels[0]));
    {
        GraphicsContextCairo context(surface);
        frame->view()->paint(context, { 0, 0, width, height });
    }
    cairo_surface_flush(surface);
    auto status = cairo_surface_status(surface);
    cairo_surface_destroy(surface);
    if (status != CAIRO_STATUS_SUCCESS || pixels[16][12] != 0xff2468ac || pixels[31][171] != 0xff2468ac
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
extern "C" int NewlibWtfSelfTest(void)
{
    int result = paintPreview();
    WebCore::threadGlobalDataSingleton().destroy();
    return result;
}
