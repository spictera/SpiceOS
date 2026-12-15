#include "config.h"
#include "Element.h"
#include "HTMLDocument.h"
#include "ParserContentPolicy.h"
#include "Pasteboard.h"
#include "Settings.h"
#include "WebCoreMainThread.h"
#include "ProcessWarming.h"
#include <stdio.h>
#include <wtf/text/AtomString.h>

extern "C" int NewlibWtfSelfTest(void)
{
    WebCore::initializeMainThreadIfNeeded();
    WebCore::ProcessWarming::initializeNames();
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
    auto settings = WebCore::Settings::create(nullptr);
    auto document = WebCore::HTMLDocument::create(nullptr, settings.get(), WTF::URL { "https://example.test/"_s });
    puts("WebCore created HTML document");
    document->setMarkupUnsafe("<p id='probe'>WebCore &amp; SpiceOS</p>"_s, { });
    auto element = document->getElementById(AtomString { "probe"_s });
    if (!element || element->textContent() != "WebCore & SpiceOS"_s)
        return 0;
    puts("purecap WebCore parsed markup into a DOM document");
    return 1;
}
