#pragma once
#include <wtf/URL.h>

// Collect complete headings and paragraphs separately from the first text
// batch. Once a row is published, only Workbench reads it until navigation.
class ArticleScan {
	AtomString block;
	AtomString skipped;
	StringBuilder text;
	unsigned rows = 0;
#if defined(SPICEOS_EXPERIMENTAL_FEED)
	unsigned articleCount = 0;
#endif
	bool article = false;
	bool main = false;
	bool heading = false;
	bool inHead = true;
	bool blocked = false;
	static constexpr unsigned maxCandidates = NavigationBudget::maxQueued;
	String sheets[maxCandidates], scripts[maxCandidates];
	unsigned sheetCount = 0, scriptCount = 0;
	String anchor, blockTarget, baseHref;
	String links[WEBCORE_TEXT_ROWS];
	bool mixed = false;
	bool haveBase = false;
public:
	void speculate(NavigationBudget& budget, const URL& page) const
	{
		if (blocked)
			return;
		auto origin = page.string().utf8();
		auto start = [&](const String& value, bool script) 
		{
			URL resolved { page, value };
			if (!resolved.isValid() || !resolved.protocolIsInHTTPFamily() || resolved.hasCredentials()
				|| resolved.hasFragmentIdentifier())
				return;
			auto address = resolved.string().utf8();
			if (address.length() && address.length() < HTTP_URL_SIZE)
				budget.speculate(reinterpret_cast<const char*>(origin.data()), reinterpret_cast<const char*>(address.data()), script);
		};
		for (unsigned i = 0; i < sheetCount && budget.queued < budget.maxQueued; ++i)
			start(sheets[i], false);
		for (unsigned i = 0; i < scriptCount && budget.queued < budget.maxQueued; ++i)
			start(scripts[i], true);
	}
#if defined(SPICEOS_EXPERIMENTAL_FEED)
	bool isFeed() const 
	{ 
		return articleCount >= 8; 
	}
#endif
	bool full() const { return rows == WEBCORE_TEXT_ROWS; }

	// Keep provisional text separate from destinations. A paragraph
	// containing several different links must not become one big link.
	void publishLinks(WebCoreSession& session, const URL& source) const
	{
		auto page = source.string().utf8();
		if (page.length() >= sizeof(session.article_source))
			return;
		URL base = haveBase ? URL { source, baseHref } : source;
		if (!base.isValid() || !base.protocolIsInHTTPFamily() || base.hasCredentials())
			return;
		memcpy(session.article_source, page.data(), page.length() + 1);
		unsigned count = 0;
		for (unsigned i = 0; i < rows; ++i) 
		{
			auto& out = session.article_links[i];
			out[0] = 0;
			if (links[i].isEmpty())
				continue;
			URL target { base, links[i] };
			if (!target.isValid() || !target.protocolIsInHTTPFamily() || target.hasCredentials()
				|| equalIgnoringFragmentIdentifier(target, source))
				continue;
			auto address = target.string().utf8();
			if (address.length() >= sizeof(out))
				continue;
			memcpy(out, address.data(), address.length() + 1);
			++count;
		}
		if (count)
			__atomic_store_n(&session.article_links_ready, 1, __ATOMIC_RELEASE);
	}

	void characters(StringView value)
	{
		if (block.isNull() || !skipped.isNull())
			return;
		if (!value.trim([](char16_t ch) { return ch <= 32; }).isEmpty()) 
		{
			if (anchor.isEmpty() || (!blockTarget.isEmpty() && blockTarget != anchor))
				mixed = true;
			else
				blockTarget = anchor;
		}
		if (text.length() < 1024)
			text.append(value.left(1024 - text.length()));
	}

	template<typename Token>
	void tag(WebCoreSession& session, const AtomString& name, bool start, Token& token)
	{
		if (!skipped.isNull()) 
		{
			if (!start && name == skipped)
				skipped = AtomString();
			return;
		}
		if (start && (name == "nav"_s || name == "template"_s || name == "noscript"_s)) 
		{
			skipped = name;
			return;
		}
		if (name == "body"_s || (!start && name == "head"_s))
			inHead = false;
		if (name == "a"_s)
			anchor = String();
		if (start && (name == "a"_s || (name == "base"_s && !haveBase))) 
		{
			for (auto& attr : token.attributes()) 
			{
				if (StringView(attr.name.span()) != "href"_s)
					continue;
				StringView value(attr.value.span());
				if (name == "base"_s) 
				{
					blocked = haveBase = true;
					baseHref = value.toString();
				} else if (value.length() < HTTP_URL_SIZE)
					anchor = value.toString();
				break;
			}
		}
		if (start && inHead && name == "meta"_s) 
		{
			for (auto& attr : token.attributes()) 
			{
				if (StringView(attr.name.span()) == "http-equiv"_s)
					blocked |= equalIgnoringASCIICase(StringView(attr.value.span()), "content-security-policy"_s);
			}
		}
		if (start && inHead && name == "link"_s && sheetCount < maxCandidates) 
		{
			bool css = false;
			String href;
			for (auto& attr : token.attributes()) 
			{
				StringView key(attr.name.span());
				StringView value(attr.value.span());
				if (key == "rel"_s)
					css = equalIgnoringASCIICase(value, "stylesheet"_s);
				else if (key == "href"_s && value.length() < HTTP_URL_SIZE)
					href = value.toString();
				else if (key == "media"_s || key == "disabled"_s || key == "crossorigin"_s
					|| key == "integrity"_s || key == "referrerpolicy"_s || key == "title"_s)
					return;
			}
			if (css && !href.isEmpty())
				sheets[sheetCount++] = href;
		}
		if (start && inHead && name == "script"_s && scriptCount < maxCandidates) 
		{
			bool deferred = false;
			String src;
			for (auto& attr : token.attributes()) 
			{
				StringView key(attr.name.span());
				StringView value(attr.value.span());
				if (key == "defer"_s || key == "async"_s)
					deferred = true;
				else if (key == "src"_s && value.length() < HTTP_URL_SIZE)
					src = value.toString();
				else if (key == "type"_s && (value.isEmpty() || equalIgnoringASCIICase(value, "text/javascript"_s)
					|| equalIgnoringASCIICase(value, "application/javascript"_s)))
					continue;
				else if (key != "id"_s && !key.startsWith("data-"_s))
					return;
			}
			if (deferred && !src.isEmpty())
				scripts[scriptCount++] = src;
		}
		if (name == "article"_s) 
		{
#if defined(SPICEOS_EXPERIMENTAL_FEED)
			if (start)
				++articleCount;
#endif
			article = start;
		}
		if (name == "main"_s)
			main = start;
		bool title = name == "h1"_s || name == "h2"_s || name == "h3"_s;
		if (start && (title || (name == "p"_s && (article || main)))) 
		{
			text.clear();
			mixed = false;
			blockTarget = String();
			block = name;
			heading = title;
		}
		if (start || block.isNull() || name != block || full())
			return;
		block = AtomString();
		auto value = text.toString().trim([](char16_t ch) { return ch <= 32; }).utf8();
		if (!value.length())
			return;
		auto& row = session.article.rows[rows];
		size_t length = std::min<size_t>(value.length(), sizeof(row.text) - 1);
		while (length < value.length() && (value.data()[length] & 0xc0) == 0x80)
			--length;
		memcpy(row.text, value.data(), length);
		row.text[length] = 0;
		row.href[0] = 0;
		if (!mixed)
			links[rows] = blockTarget;
		session.article_heading[rows] = heading;
		++rows;
		__atomic_store_n(&session.article_rows, rows, __ATOMIC_RELEASE);
	}
};
