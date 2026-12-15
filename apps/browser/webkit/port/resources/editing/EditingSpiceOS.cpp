#include "config.h"
#include "Editor.h"
#include "Pasteboard.h"
#include "PasteboardCustomData.h"
#include <wtf/MainThread.h>
#include <wtf/NeverDestroyed.h>

namespace WebCore {

// Copy and paste create separate Pasteboard handles. Share one plain-text
// item on the WebCore main thread until Workbench provides a clipboard.
static String& clipboardText()
{
	ASSERT(isMainThread());
	static NeverDestroyed<String> text;
	return text.get();
}

Pasteboard::Pasteboard(std::unique_ptr<PasteboardContext>&& context)
	: m_context(WTF::move(context))
{
}

std::unique_ptr<Pasteboard> Pasteboard::createForCopyAndPaste(std::unique_ptr<PasteboardContext>&& context)
{
	return makeUnique<Pasteboard>(WTF::move(context));
}

bool Pasteboard::hasData()
{
	return !clipboardText().isNull();
}

Vector<String> Pasteboard::typesForLegacyUnsafeBindings()
{
	if (!hasData())
		return { };
	return { "text/plain"_s };
}

Vector<String> Pasteboard::typesSafeForBindings(const String&)
{
	return typesForLegacyUnsafeBindings();
}

String Pasteboard::readString(const String& type)
{
	if (type == "text/plain"_s)
		return clipboardText();
	return { };
}

void Pasteboard::read(PasteboardPlainText& result, PlainTextURLReadingPolicy, std::optional<size_t> index)
{
	result.text = index.value_or(0) ? String() : clipboardText();
}

void Pasteboard::writePlainText(const String& text, SmartReplaceOption)
{
	clipboardText() = text;
}

void Pasteboard::writeString(const String& type, const String& text)
{
	if (type == "text/plain"_s)
		writePlainText(text, CannotSmartReplace);
}

void Pasteboard::writeCustomData(const Vector<PasteboardCustomData>& items, PasteboardWriteType)
{
	clear();
	for (auto& item : items) {
		auto text = item.readString("text/plain"_s);
		if (!text.isNull()) {
			writePlainText(text, CannotSmartReplace);
			return;
		}
	}
}

void Pasteboard::clear()
{
	clipboardText() = String();
}

void Pasteboard::clear(const String& type)
{
	if (type == "text/plain"_s)
		clear();
}

void Pasteboard::write(const PasteboardURL& data)
{
	writePlainText(data.url.string(), CannotSmartReplace);
}

// No origin-private formats, rich content, files or smart spacing.
String Pasteboard::readOrigin() { return { }; }
String Pasteboard::readStringInCustomData(const String&) { return { }; }
bool Pasteboard::canSmartReplace() { return false; }
Pasteboard::FileContentState Pasteboard::fileContentState() { return FileContentState::NoFileOrImageData; }
void Pasteboard::read(PasteboardWebContentReader&, WebContentReadingPolicy, std::optional<size_t>) { }
void Pasteboard::read(PasteboardFileReader&, std::optional<size_t>) { }
void Pasteboard::writeTrustworthyWebURLsPboardType(const PasteboardURL&) { }
void Pasteboard::write(const Color&) { }
void Pasteboard::write(PasteboardImage&&) { }
void Pasteboard::write(const PasteboardBuffer&) { }
void Pasteboard::write(const PasteboardWebContent&) { }
void Pasteboard::writeMarkup(const String&) { }

void Editor::writeSelectionToPasteboard(Pasteboard& pasteboard)
{
	pasteboard.writePlainText(selectedTextForDataTransfer(), Pasteboard::CannotSmartReplace);
}

void Editor::pasteWithPasteboard(Pasteboard* pasteboard, OptionSet<PasteOption> options)
{
	if (pasteboard && options.contains(PasteOption::AllowPlainText) && pasteboard->hasData())
		pasteAsPlainTextWithPasteboard(*pasteboard);
}

void Editor::writeImageToPasteboard(Pasteboard& pasteboard, Element&, const URL& url, const String&)
{
	if (url.protocolIsInHTTPFamily())
		pasteboard.writePlainText(url.string(), Pasteboard::CannotSmartReplace);
}

void Editor::platformCopyFont() { }
void Editor::platformPasteFont() { }

} // namespace WebCore
