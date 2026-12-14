#include "config.h"
#include "Element.h"
#include "HTMLDocument.h"
#include "ParserContentPolicy.h"
#include "Settings.h"
#include <JavaScriptCore/InitializeThreading.h>
#include <stdio.h>
#include <wtf/text/AtomString.h>

extern "C" int NewlibWtfSelfTest(void)
{
    JSC::initialize();
    auto settings = WebCore::Settings::create(nullptr);
    auto document = WebCore::HTMLDocument::create(nullptr, settings.get(), WTF::URL { "https://example.test/"_s });
    document->setMarkupUnsafe("<p id='probe'>WebCore &amp; SpiceOS</p>"_s, { });
    auto element = document->getElementById(AtomString { "probe"_s });
    if (!element || element->textContent() != "WebCore & SpiceOS"_s)
        return 0;
    puts("purecap WebCore parsed markup into a DOM document");
    return 1;
}
