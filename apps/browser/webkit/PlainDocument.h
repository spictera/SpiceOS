#pragma once
#include "HTMLInputStream.h"
#include "HTMLTokenizer.h"
#include <wtf/text/StringBuilder.h>

// Plain mode keeps the text and links without constructing the original
// render tree. Use WebCore's tokenizer for raw text and entity handling.
// Re-escape every decoded text run and attribute before parsing again.
static String plainDocument(const String& html)
{
	using namespace WebCore;
	HTMLInputStream input;
	input.appendToEnd(SegmentedString(html));
	input.markEndOfFile();
	HTMLTokenizer tokenizer;
	StringBuilder out;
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
	AtomString hidden;
	while (auto token = tokenizer.nextToken(input.current())) 
	{
		using Type = HTMLToken::Type;
		if (token->type() == Type::Character) 
		{
			if (hidden.isNull())
				escape(token->characters().span());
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
			hidden = tag;
			continue;
		}
		if (tag == "a"_s) 
		{
			if (!start) 
			{
				out.append("</a> "_s);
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
			out.append("<br>"_s);
	}
	return out.toString();
}
