#pragma once
#include "HTMLInputStream.h"
#include "HTMLTokenizer.h"
#include <wtf/text/StringBuilder.h>
#include "ArticleScan.h"

// Plain mode keeps the text and links without constructing the original
// render tree. Use WebCore's tokenizer for raw text and entity handling.
// Re-escape every decoded text run and attribute before parsing again.
class PlainDocument {
	WebCore::HTMLInputStream input;
	WebCore::HTMLTokenizer tokenizer;
	AtomString hidden;
	UTF8CString link;
	UTF8CString pending;
	size_t offset = 0;

	bool flushText(WebCoreTextBatch& batch)
	{
		while (offset < pending.length() && batch.count < WEBCORE_TEXT_ROWS) 
		{
			auto& row = batch.rows[batch.count++];
			auto length = std::min<size_t>(pending.length() - offset, sizeof(row.text) - 1);
			while (offset + length < pending.length() && (pending.data()[offset + length] & 0xc0) == 0x80)
				--length;
			memcpy(row.text, pending.data() + offset, length);
			row.text[length] = 0;
			offset += length;
			row.href[0] = 0;
			if (link.length() && link.length() < sizeof(row.href))
				memcpy(row.href, link.data(), link.length() + 1);
		}
		if (offset == pending.length()) 
		{
			pending = UTF8CString();
			offset = 0;
		}
		return batch.count == WEBCORE_TEXT_ROWS;
	}
	bool first = true;
	bool finished = false;
	bool atBreak = true;
public:
	PlainDocument() = default;
	void append(const String& html)
	{
		input.appendToEnd(WebCore::SegmentedString(html));
	}
	explicit PlainDocument(const String& html)
	{
		append(html);
		input.markEndOfFile();
	}

	bool done() const { return finished; }

	// Keep tokenizer state between viewports. Stop only after complete
	// tokens so raw text, quoted attributes and entities stay intact.
	String next(WebCoreTextBatch* native = nullptr, ArticleScan* scan = nullptr, WebCoreSession* target = nullptr)
	{
		using namespace WebCore;
		StringBuilder out;
		if (native) 
		{
			native->count = 0;
			if (flushText(*native))
				return { };
		}
		if (first && !native && !scan)
			out.append("<!doctype html><style>body{margin:12px;background:white;color:#102845;font:16px DejaVu Sans;overflow-wrap:anywhere}a{color:#175ca0}h1,h2,h3{font-size:20px}</style>"_s);
		auto escape = [&](auto characters)
		{
			for (auto ch : characters)
			{
				if (ch == '&')
					out.append("&amp;"_s);
				else if (ch == '<')
					out.append("&lt;"_s);
				else if (ch == '"')
					out.append("&quot;"_s);
				else
					out.append(ch);
			}
		};
		first = false;
		while (auto token = tokenizer.nextToken(input.current()))
		{
			using Type = HTMLToken::Type;
			if (token->type() == Type::Character)
			{
				if (hidden.isNull()) 
				{
					auto text = token->characters().span();
					if (scan) {
						scan->characters(StringView(text));
						if (!native)
							continue;
					}
					bool whitespace = native || atBreak;
					if (whitespace) 
					{
						for (auto ch : text) 
						{
							if (ch > ' ') 
							{
								whitespace = false;
								break;
							}
						}
					}
					if (whitespace)
						continue;
					if (native) 
					{
						pending = StringView(text).utf8();
						if (flushText(*native))
							return { };
					} else
						escape(text);
					atBreak = false;
				}
				continue;
			}
			bool start = token->type() == Type::StartTag;
			if (!start && token->type() != Type::EndTag)
				continue;
			auto tag = AtomString::lookUp(token->name().span());
			if (start)
				tokenizer.updateStateFor(tag);
			if (!hidden.isNull())
			{
				if (!start && tag == hidden)
					hidden = AtomString();
				continue;
			}
			if (start && (tag == "script"_s || tag == "style"_s || tag == "title"_s || tag == "iframe"_s))
			{
				if (scan && tag == "script"_s)
					scan->tag(*target, tag, true, *token);
				hidden = tag;
				continue;
			}
			if (scan) {
				scan->tag(*target, tag, start, *token);
				if (scan->full())
					return { };
				if (!native)
					continue;
			}
			if (native)
			{
				if (tag == "a"_s) 
				{
					link = UTF8CString();
					if (start) 
					{
						for (auto& attr : token->attributes()) 
						{
							if (StringView(attr.name.span()) == "href"_s) 
							{
								link = StringView(attr.value.span()).utf8();
								break;
							}
						}
					}
				}
				continue;
			}
			if (tag == "a"_s)
			{
				if (!start)
				{
					out.append("</a> "_s);
					if (out.length() >= 1200)
						return out.toString();
					continue;
				}
				for (auto& attr : token->attributes())
				{
					if (StringView(attr.name.span()) != "href"_s)
						continue;
					out.append("<a href=\""_s);
					escape(attr.value.span());
					out.append("\">"_s);
					break;
				}
			}
			else if (tag == "p"_s || tag == "h1"_s || tag == "h2"_s || tag == "h3"_s)
			{
				out.append(start ? "<"_s : "</"_s, tag, ">"_s);
			}
			else if ((start && tag == "br"_s) || (!start && (tag == "li"_s || tag == "article"_s || tag == "div"_s)))
			{
				if (!atBreak)
					out.append("<br>"_s);
				atBreak = true;
			}
			if (out.length() >= 1200 && !start)
				return out.toString();
		}
		finished = input.haveSeenEndOfFile();
		return out.toString();
	}
};
