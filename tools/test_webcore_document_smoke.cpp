#include "config.h"
#include "../apps/browser/webkit/WebCorePage.h"
#include "Pasteboard.h"
#include "ResourceHandleClient.h"

class PayloadClient final : public ResourceHandleClient {
public:
    void willSendRequestAsync(ResourceHandle*, ResourceRequest&& request, ResourceResponse&&, CompletionHandler<void(ResourceRequest&&)>&& done) final
    {
        done(WTF::move(request));
    }

    void didReceiveResponseAsync(ResourceHandle*, ResourceResponse&& response, CompletionHandler<void()>&& done) final
    {
        valid = valid && !stage && response.httpStatusCode() == 200
            && response.mimeType() == expectedType && response.expectedContentLength() == expectedSize;
        stage = 1;
        // Resume after start() has freed the native network buffer.
        resume = WTF::move(done);
    }

    void didReceiveData(ResourceHandle*, const SharedBuffer& buffer, int) final
    {
        valid = valid && stage == 1 && buffer.size() == expectedSize;
        uint32_t hash = 2166136261u;
        for (auto byte : buffer.span())
            hash = (hash ^ byte) * 16777619u;
        valid = valid && hash == expectedHash;
        stage = 2;
    }

    void didFinishLoading(ResourceHandle*, const NetworkLoadMetrics&) final
    {
        valid = valid && stage == 2;
        stage = 3;
    }

    void didFail(ResourceHandle*, const ResourceError&) final { valid = false; }

    bool check(unsigned port, const char* path, const String& type, unsigned size, unsigned hash)
    {
        expectedType = type;
        expectedSize = size;
        expectedHash = hash;
        char url[128];
        snprintf(url, sizeof(url), "http://10.0.2.2:%u/%s", port, path);
        ResourceRequest request { URL { String::fromUTF8(url) } };
        auto handle = ResourceHandle::create(nullptr, request, this, false, false,
            ContentEncodingSniffingPolicy::Disable, nullptr, false);
        if (resume)
            resume();
        if (!handle || !valid || stage != 3) {
            printf("WebCore HTTP failure for %s at callback stage %u\n", path, stage);
            return false;
        }
        return true;
    }

private:
    CompletionHandler<void()> resume;
    String expectedType;
    unsigned expectedSize { 0 };
    unsigned expectedHash { 0 };
    unsigned stage { 0 };
    bool valid { true };
};

static bool checkNetworkFixture(FILE* file, WebCoreSession& session)
{
    unsigned port, cssSize, cssHash, pngSize, pngHash;
    int fields = fscanf(file, "%u %u %u %u %u", &port, &cssSize, &cssHash, &pngSize, &pngHash);
    fclose(file);
    if (fields != 5 || port < 1024 || port > 65535)
        return false;
    if (!PayloadClient().check(port, "probe/style.css", "text/css"_s, cssSize, cssHash))
        return false;
    puts("WebCore gzip CSS callbacks passed");
    if (!PayloadClient().check(port, "probe/image.png", "image/png"_s, pngSize, pngHash))
        return false;
    puts("WebCore binary PNG callbacks passed");
    snprintf(session.url, sizeof(session.url), "http://10.0.2.2:%u/start", port);
    session.width = WEBCORE_FRAME_WIDTH;
    session.height = WEBCORE_PAGE_HEIGHT;
    auto page = renderPage(session, true);
    if (!page || !strstr(session.url, "/page/index.html"))
        return false;
    puts("WebCore HTTP document loaded");
    printf("WebCore background %08x image %08x\n", session.pixels[160][160], session.pixels[0][0]);
    if (session.pixels[160][160] != 0xff2468ac || session.pixels[0][0] != 0xffda651b)
        return false;
    puts("WebCore external stylesheet and PNG paint passed");
    RefPtr testFrame = page->localMainFrame();
    RefPtr testDocument = testFrame->document();
    if (testDocument->title() != "inline"_s)
        return false;
    puts("WebCore inline JavaScript passed");
    printf("WebCore script pixel %08x\n", session.pixels[40][200]);
    if (session.pixels[40][200] != 0xff17b890)
        return false;
    puts("WebCore external JavaScript passed");
    session.x = 200;
    session.y = 40;
    if (activateAtPoint(*page, session) != WC_PAINTED || session.pixels[40][200] != 0xffef6a35)
        return false;
    puts("WebCore checkbox repaint passed");
    if (activateAtPoint(*page, session) != WC_PAINTED || session.pixels[40][200] != 0xff9256db)
        return false;
    puts("WebCore mutable click closure passed");
    session.x = 220;
    session.y = 100;
    if (activateAtPoint(*page, session) != WC_PAINTED || session.pixels[100][220] != 0xffd04daa)
        return false;
    puts("WebCore text field focus passed");
    session.key = WC_KEY_TEXT;
    strcpy(session.key_text, "a");
    if (sendKeyAtFocus(*page, session) != WC_PAINTED || session.pixels[100][220] != 0xff95cd32)
        return false;
    puts("WebCore text field typing passed");
    session.key = WC_KEY_BACKSPACE;
    if (sendKeyAtFocus(*page, session) != WC_PAINTED || session.pixels[100][220] != 0xffd04daa)
        return false;
    puts("WebCore text field backspace passed");
    return true;
}

static int paintPreview()
{
    if (!initializeRenderer())
        return 0;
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
    if (result && session) {
        if (FILE* fixture = fopen("/WebCoreHTTP.txt", "r"))
            result = checkNetworkFixture(fixture, *session);
        else
            serve(*session);
    }
    WebCore::threadGlobalDataSingleton().destroy();
    return result;
}
