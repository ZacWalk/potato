// document.cpp - HTML entity table, the parser with implicit tag closing,
// document rendering, font caching through webvis::host, stylesheet
// application, and the headless layout harness plus its tests.

#include "pch.h"
#include "document.h"

namespace webvis
{

	html_entities g_html_entities[] = {
		{"&quot;", 0x0022},
		{"&amp;", 0x0026},
		{"&lt;", 0x003C},
		{"&gt;", 0x003E},
		{"&nbsp;", 0x00A0},
		{"&iexcl;", 0x00A1},
		{"&cent;", 0x00A2},
		{"&pound;", 0x00A3},
		{"&curren;", 0x00A4},
		{"&yen;", 0x00A5},
		{"&brvbar;", 0x00A6},
		{"&sect;", 0x00A7},
		{"&uml;", 0x00A8},
		{"&copy;", 0x00A9},
		{"&ordf;", 0x00AA},
		{"&laquo;", 0x00AB},
		{"&lsaquo;", 0x00AB},
		{"&not;", 0x00AC},
		{"&shy;", 0x00AD},
		{"&reg;", 0x00AE},
		{"&macr;", 0x00AF},
		{"&deg;", 0x00B0},
		{"&plusmn;", 0x00B1},
		{"&sup2;", 0x00B2},
		{"&sup3;", 0x00B3},
		{"&acute;", 0x00B4},
		{"&micro;", 0x00B5},
		{"&para;", 0x00B6},
		{"&middot;", 0x00B7},
		{"&cedil;", 0x00B8},
		{"&sup1;", 0x00B9},
		{"&ordm;", 0x00BA},
		{"&raquo;", 0x00BB},
		{"&rsaquo;", 0x00BB},
		{"&frac14;", 0x00BC},
		{"&frac12;", 0x00BD},
		{"&frac34;", 0x00BE},
		{"&iquest;", 0x00BF},
		{"&Agrave;", 0x00C0},
		{"&Aacute;", 0x00C1},
		{"&Acirc;", 0x00C2},
		{"&Atilde;", 0x00C3},
		{"&Auml;", 0x00C4},
		{"&Aring;", 0x00C5},
		{"&AElig;", 0x00C6},
		{"&Ccedil;", 0x00C7},
		{"&Egrave;", 0x00C8},
		{"&Eacute;", 0x00C9},
		{"&Ecirc;", 0x00CA},
		{"&Euml;", 0x00CB},
		{"&Igrave;", 0x00CC},
		{"&Iacute;", 0x00CD},
		{"&Icirc;", 0x00CE},
		{"&Iuml;", 0x00CF},
		{"&ETH;", 0x00D0},
		{"&Ntilde;", 0x00D1},
		{"&Ograve;", 0x00D2},
		{"&Oacute;", 0x00D3},
		{"&Ocirc;", 0x00D4},
		{"&Otilde;", 0x00D5},
		{"&Ouml;", 0x00D6},
		{"&times;", 0x00D7},
		{"&Oslash;", 0x00D8},
		{"&Ugrave;", 0x00D9},
		{"&Uacute;", 0x00DA},
		{"&Ucirc;", 0x00DB},
		{"&Uuml;", 0x00DC},
		{"&Yacute;", 0x00DD},
		{"&THORN;", 0x00DE},
		{"&szlig;", 0x00DF},
		{"&agrave;", 0x00E0},
		{"&aacute;", 0x00E1},
		{"&acirc;", 0x00E2},
		{"&atilde;", 0x00E3},
		{"&auml;", 0x00E4},
		{"&aring;", 0x00E5},
		{"&aelig;", 0x00E6},
		{"&ccedil;", 0x00E7},
		{"&egrave;", 0x00E8},
		{"&eacute;", 0x00E9},
		{"&ecirc;", 0x00EA},
		{"&euml;", 0x00EB},
		{"&igrave;", 0x00EC},
		{"&iacute;", 0x00ED},
		{"&icirc;", 0x00EE},
		{"&iuml;", 0x00EF},
		{"&eth;", 0x00F0},
		{"&ntilde;", 0x00F1},
		{"&ograve;", 0x00F2},
		{"&oacute;", 0x00F3},
		{"&ocirc;", 0x00F4},
		{"&otilde;", 0x00F5},
		{"&ouml;", 0x00F6},
		{"&divide;", 0x00F7},
		{"&oslash;", 0x00F8},
		{"&ugrave;", 0x00F9},
		{"&uacute;", 0x00FA},
		{"&ucirc;", 0x00FB},
		{"&uuml;", 0x00FC},
		{"&yacute;", 0x00FD},
		{"&thorn;", 0x00FE},
		{"&yuml;", 0x00FF},
		{"&OElig;", 0x0152},
		{"&oelig;", 0x0153},
		{"&Scaron;", 0x0160},
		{"&scaron;", 0x0161},
		{"&Yuml;", 0x0178},
		{"&fnof;", 0x0192},
		{"&circ;", 0x02C6},
		{"&tilde;", 0x02DC},
		{"&Alpha;", 0x0391},
		{"&Beta;", 0x0392},
		{"&Gamma;", 0x0393},
		{"&Delta;", 0x0394},
		{"&Epsilon;", 0x0395},
		{"&Zeta;", 0x0396},
		{"&Eta;", 0x0397},
		{"&Theta;", 0x0398},
		{"&Iota;", 0x0399},
		{"&Kappa;", 0x039A},
		{"&Lambda;", 0x039B},
		{"&Mu;", 0x039C},
		{"&Nu;", 0x039D},
		{"&Xi;", 0x039E},
		{"&Omicron;", 0x039F},
		{"&Pi;", 0x03A0},
		{"&Rho;", 0x03A1},
		{"&Sigma;", 0x03A3},
		{"&Tau;", 0x03A4},
		{"&Upsilon;", 0x03A5},
		{"&Phi;", 0x03A6},
		{"&Chi;", 0x03A7},
		{"&Psi;", 0x03A8},
		{"&Omega;", 0x03A9},
		{"&alpha;", 0x03B1},
		{"&beta;", 0x03B2},
		{"&gamma;", 0x03B3},
		{"&delta;", 0x03B4},
		{"&epsilon;", 0x03B5},
		{"&zeta;", 0x03B6},
		{"&eta;", 0x03B7},
		{"&theta;", 0x03B8},
		{"&iota;", 0x03B9},
		{"&kappa;", 0x03BA},
		{"&lambda;", 0x03BB},
		{"&mu;", 0x03BC},
		{"&nu;", 0x03BD},
		{"&xi;", 0x03BE},
		{"&omicron;", 0x03BF},
		{"&pi;", 0x03C0},
		{"&rho;", 0x03C1},
		{"&sigmaf;", 0x03C2},
		{"&sigma;", 0x03C3},
		{"&tau;", 0x03C4},
		{"&upsilon;", 0x03C5},
		{"&phi;", 0x03C6},
		{"&chi;", 0x03C7},
		{"&psi;", 0x03C8},
		{"&omega;", 0x03C9},
		{"&thetasym;", 0x03D1},
		{"&upsih;", 0x03D2},
		{"&piv;", 0x03D6},
		{"&ensp;", 0x2002},
		{"&emsp;", 0x2003},
		{"&thinsp;", 0x2009},
		{"&zwnj;", 0x200C},
		{"&zwj;", 0x200D},
		{"&lrm;", 0x200E},
		{"&rlm;", 0x200F},
		{"&ndash;", 0x2013},
		{"&mdash;", 0x2014},
		{"&lsquo;", 0x2018},
		{"&rsquo;", 0x2019},
		{"&sbquo;", 0x201A},
		{"&ldquo;", 0x201C},
		{"&rdquo;", 0x201D},
		{"&bdquo;", 0x201E},
		{"&dagger;", 0x2020},
		{"&Dagger;", 0x2021},
		{"&bull;", 0x2022},
		{"&hellip;", 0x2026},
		{"&permil;", 0x2030},
		{"&prime;", 0x2032},
		{"&Prime;", 0x2033},
		{"&lsaquo;", 0x2039},
		{"&rsaquo;", 0x203A},
		{"&oline;", 0x203E},
		{"&frasl;", 0x2044},
		{"&euro;", 0x20AC},
		{"&image;", 0x2111},
		{"&weierp;", 0x2118},
		{"&real;", 0x211C},
		{"&trade;", 0x2122},
		{"&alefsym;", 0x2135},
		{"&larr;", 0x2190},
		{"&uarr;", 0x2191},
		{"&rarr;", 0x2192},
		{"&darr;", 0x2193},
		{"&harr;", 0x2194},
		{"&crarr;", 0x21B5},
		{"&lArr;", 0x21D0},
		{"&uArr;", 0x21D1},
		{"&rArr;", 0x21D2},
		{"&dArr;", 0x21D3},
		{"&hArr;", 0x21D4},
		{"&forall;", 0x2200},
		{"&part;", 0x2202},
		{"&exist;", 0x2203},
		{"&empty;", 0x2205},
		{"&nabla;", 0x2207},
		{"&isin;", 0x2208},
		{"&notin;", 0x2209},
		{"&ni;", 0x220B},
		{"&prod;", 0x220F},
		{"&sum;", 0x2211},
		{"&minus;", 0x2212},
		{"&lowast;", 0x2217},
		{"&radic;", 0x221A},
		{"&prop;", 0x221D},
		{"&infin;", 0x221E},
		{"&ang;", 0x2220},
		{"&and;", 0x2227},
		{"&or;", 0x2228},
		{"&cap;", 0x2229},
		{"&cup;", 0x222A},
		{"&int;", 0x222B},
		{"&there4;", 0x2234},
		{"&sim;", 0x223C},
		{"&cong;", 0x2245},
		{"&asymp;", 0x2248},
		{"&ne;", 0x2260},
		{"&equiv;", 0x2261},
		{"&le;", 0x2264},
		{"&ge;", 0x2265},
		{"&sub;", 0x2282},
		{"&sup;", 0x2283},
		{"&nsub;", 0x2284},
		{"&sube;", 0x2286},
		{"&supe;", 0x2287},
		{"&oplus;", 0x2295},
		{"&otimes;", 0x2297},
		{"&perp;", 0x22A5},
		{"&sdot;", 0x22C5},
		{"&lceil;", 0x2308},
		{"&rceil;", 0x2309},
		{"&lfloor;", 0x230A},
		{"&rfloor;", 0x230B},
		{"&lang;", 0x2329},
		{"&rang;", 0x232A},
		{"&loz;", 0x25CA},
		{"&spades;", 0x2660},
		{"&clubs;", 0x2663},
		{"&hearts;", 0x2665},
		{"&diams;", 0x2666},

		{"", 0},
	};

	stop_tags_t parser::m_stop_tags[] = {
		{"body;head", "html"},
		{"td;th;tr;tbody;thead;tfoot", "table"},
		{nullptr, nullptr},
	};

	omitted_end_tags_t parser::m_omitted_end_tags[] = {
		{"li", "li"},
		{"dt", "dt;dd"},
		{"dd", "dt;dd"},
		{"p", "address;article;aside;blockquote;div;dl;fieldset;footer;form;h1;h2;h3;h4;h5;h6;"
	          "header;hgroup;hr;main;nav;ol;p;pre;section;table;ul"},
		{"rb", "rb;rt;rtc;rp"},
		{"rt", "rb;rt;rtc;rp"},
		{"rtc", "rb;rt;rtc;rp"},
		{"rp", "rb;rt;rtc;rp"},
		{"optgroup", "optgroup"},
		{"option", "optgroup;option"},
		{"thead", "tbody;tfoot"},
		{"tbody", "tbody;tfoot"},
		{"tfoot", "tbody;tfoot"},
		{"tr", "tr"},
		{"td", "td;th"},
		{"th", "td;th"},
		{nullptr, nullptr},
	};

	// ── html_scanner ────────────────────────────────────────────────────────────

	namespace
	{
		uint32_t lookup_entity(const std::string_view name)
		{
			uint32_t fallback = 0;

			for (int i = 0; g_html_entities[i].szCode[0]; i++)
			{
				// Table entries are stored as "&name;".
				const char* code = g_html_entities[i].szCode + 1;
				const size_t n = strlen(code);
				if (n != name.size() + 1 || code[name.size()] != ';') continue;

				if (memcmp(code, name.data(), name.size()) == 0)
				{
					return g_html_entities[i].Code;
				}
				if (!fallback && nicmp(code, name.data(), name.size()) == 0)
				{
					fallback = g_html_entities[i].Code;
				}
			}

			return fallback;
		}

		int hex_digit(const char c)
		{
			if (c >= '0' && c <= '9') return c - '0';
			if (c >= 'a' && c <= 'f') return c - 'a' + 10;
			if (c >= 'A' && c <= 'F') return c - 'A' + 10;
			return -1;
		}
	}

	bool html_scanner::starts_ci(const size_t at, const std::string_view with) const
	{
		if (at + with.size() > m_src.size()) return false;
		for (size_t i = 0; i < with.size(); ++i)
			if (lower(m_src[at + i]) != lower(with[i])) return false;
		return true;
	}

	size_t html_scanner::find_ci(const std::string_view needle, const size_t from) const
	{
		if (needle.empty() || needle.size() > m_src.size()) return std::string_view::npos;

		const char lo = lower(needle[0]);
		const char up = lo >= 'a' && lo <= 'z' ? static_cast<char>(lo - 'a' + 'A') : lo;

		for (size_t i = from; i + needle.size() <= m_src.size(); ++i)
		{
			const char c = m_src[i];
			if (c != lo && c != up) continue;
			if (starts_ci(i, needle)) return i;
		}

		return std::string_view::npos;
	}

	bool html_scanner::decode_entity(std::string& out)
	{
		const size_t start = m_pos; // just past '&'

		if (peek() == '#')
		{
			size_t p = m_pos + 1;
			uint32_t cp = 0;
			bool any = false;

			if (p < m_src.size() && (m_src[p] == 'x' || m_src[p] == 'X'))
			{
				++p;
				for (int d; p < m_src.size() && (d = hex_digit(m_src[p])) >= 0; ++p)
				{
					cp = cp * 16 + d;
					any = true;
					if (cp > 0x10FFFF) break;
				}
			}
			else
			{
				for (; p < m_src.size() && m_src[p] >= '0' && m_src[p] <= '9'; ++p)
				{
					cp = cp * 10 + (m_src[p] - '0');
					any = true;
					if (cp > 0x10FFFF) break;
				}
			}

			if (any && cp && cp <= 0x10FFFF)
			{
				if (p < m_src.size() && m_src[p] == ';') ++p;
				m_pos = p;
				char32_to_utf8(std::back_inserter(out), cp);
				return true;
			}
		}
		else
		{
			size_t p = m_pos;
			while (p < m_src.size() && isalnum(static_cast<unsigned char>(m_src[p]))) ++p;

			if (p > m_pos)
			{
				if (const uint32_t cp = lookup_entity(m_src.substr(m_pos, p - m_pos)))
				{
					if (p < m_src.size() && m_src[p] == ';') ++p;
					m_pos = p;
					char32_to_utf8(std::back_inserter(out), cp);
					return true;
				}
			}
		}

		// Not a recognised reference — emit the ampersand literally.
		out += '&';
		m_pos = start;
		return false;
	}

	token_type html_scanner::scan_text()
	{
		if (at_end()) return TT_EOF;

		const char c0 = m_src[m_pos];

		if (c0 == '<')
		{
			++m_pos;
			return scan_tag();
		}

		if (c0 != '&' && is_ws(c0))
		{
			const size_t ws_start = m_pos;
			skip_ws();
			m_value = m_src.substr(ws_start, m_pos - ws_start);
			return TT_SPACE;
		}

		// A run of non-space text. Only the first character may be an entity —
		// the run always terminates at the next '&' — so the decode buffer is
		// needed at most once per token.
		bool decoded = false;

		if (c0 == '&')
		{
			m_decoded.clear();
			++m_pos;
			decode_entity(m_decoded);
			decoded = true;
		}

		const size_t start = m_pos;

		while (m_pos < m_src.size())
		{
			const char c = m_src[m_pos];
			if (c == '<' || c == '&' || is_ws(c)) break;

			const size_t n = seq_len(m_pos);
			const uint32_t cp = n > 1 ? codepoint_at(m_pos) : static_cast<uint8_t>(c);
			m_pos += n;

			// One token per CJK codepoint so lines can break between them.
			if (cp >= 0x4E00 && cp <= 0x9FCC) break;
		}

		if (decoded)
		{
			m_decoded.append(m_src.substr(start, m_pos - start));
			m_value = m_decoded;
		}
		else
		{
			m_value = m_src.substr(start, m_pos - start);
		}

		return TT_WORD;
	}

	// '<' has already been consumed.
	token_type html_scanner::scan_tag()
	{
		const bool is_tail = peek() == '/';
		if (is_tail) ++m_pos;

		if (!is_tail)
		{
			if (starts_ci(m_pos, "!--"))
			{
				m_pos += 3;
				m_close = "-->";
				m_end_token = TT_COMMENT_END;
				m_scan = &html_scanner::scan_delimited;
				return TT_COMMENT_START;
			}
			if (starts_ci(m_pos, "![CDATA["))
			{
				m_pos += 8;
				m_close = "]]>";
				m_end_token = TT_CDATA_END;
				m_scan = &html_scanner::scan_delimited;
				return TT_CDATA_START;
			}
			if (starts_ci(m_pos, "!DOCTYPE"))
			{
				m_pos += 8;
				m_end_token = TT_DOCTYPE_END;
				m_scan = &html_scanner::scan_markup_decl;
				return TT_DOCTYPE_START;
			}
			if (starts_ci(m_pos, "!ENTITY"))
			{
				m_pos += 7;
				m_end_token = TT_ENTITY_END;
				m_scan = &html_scanner::scan_markup_decl;
				return TT_ENTITY_START;
			}
			if (peek() == '?')
			{
				++m_pos;
				m_close = "?>";
				m_end_token = TT_PI_END;
				m_scan = &html_scanner::scan_delimited;
				return TT_PI_START;
			}
		}

		m_tag_store.clear();

		while (!at_end())
		{
			const char c = m_src[m_pos];
			if (is_ws(c) || c == '/' || c == '>') break;
			m_tag_store += lower(c);
			++m_pos;
		}

		m_tag_name = m_tag_store;

		if (is_tail)
		{
			while (!at_end() && m_src[m_pos] != '>') ++m_pos;
			if (!at_end()) ++m_pos;
			m_scan = &html_scanner::scan_text;
			return TT_TAG_END;
		}

		m_scan = &html_scanner::scan_attributes;
		return TT_TAG_START;
	}

	token_type html_scanner::enter_content()
	{
		// Raw text elements: everything up to the matching close tag is data.
		if (m_tag_store == "script" || m_tag_store == "style")
		{
			m_scan = &html_scanner::scan_raw_text;
			return scan_raw_text();
		}

		m_scan = &html_scanner::scan_text;
		return scan_text();
	}

	void html_scanner::scan_attr_value()
	{
		const char q = peek();
		const bool quoted = q == '"' || q == '\'';
		if (quoted) ++m_pos;

		const size_t start = m_pos;
		size_t copied = start;
		bool decoded = false;

		while (!at_end())
		{
			const char c = m_src[m_pos];
			if (quoted ? c == q : is_ws(c) || c == '>') break;

			if (c == '&')
			{
				if (!decoded)
				{
					m_decoded.clear();
					decoded = true;
				}
				m_decoded.append(m_src.substr(copied, m_pos - copied));
				++m_pos;
				decode_entity(m_decoded);
				copied = m_pos;
				continue;
			}

			++m_pos;
		}

		if (decoded)
		{
			m_decoded.append(m_src.substr(copied, m_pos - copied));
			m_value = m_decoded;
		}
		else
		{
			m_value = m_src.substr(start, m_pos - start);
		}

		if (quoted && peek() == q) ++m_pos;
	}

	token_type html_scanner::scan_attributes()
	{
		for (;;)
		{
			skip_ws();
			if (at_end()) return TT_EOF;

			const char c = m_src[m_pos];

			if (c == '>')
			{
				++m_pos;
				return enter_content();
			}

			if (c == '/')
			{
				++m_pos;
				skip_ws();
				if (peek() == '>')
				{
					++m_pos;
					m_scan = &html_scanner::scan_text;
					return TT_TAG_END_EMPTY;
				}
				continue;
			}

			if (c == '=' || c == '<')
			{
				++m_pos; // stray delimiter — resync
				continue;
			}

			m_attr_store.clear();
			while (!at_end())
			{
				const char n = m_src[m_pos];
				if (is_ws(n) || n == '=' || n == '>' || n == '/') break;
				m_attr_store += lower(n);
				++m_pos;
			}
			m_attr_name = m_attr_store;
			m_value = {};

			const size_t after_name = m_pos;
			skip_ws();

			if (peek() != '=')
			{
				m_pos = after_name; // valueless attribute
				return TT_ATTR;
			}

			++m_pos;
			skip_ws();
			scan_attr_value();
			return TT_ATTR;
		}
	}

	token_type html_scanner::scan_raw_text()
	{
		if (m_got_tail)
		{
			m_got_tail = false;
			m_scan = &html_scanner::scan_text;
			return TT_TAG_END;
		}

		const std::string close = "</" + m_tag_store;
		const size_t at = find_ci(close, m_pos);

		m_value = m_src.substr(m_pos, (at == std::string_view::npos ? m_src.size() : at) - m_pos);

		if (at == std::string_view::npos)
		{
			m_pos = m_src.size();
		}
		else
		{
			m_pos = at + close.size();
			while (!at_end() && m_src[m_pos] != '>') ++m_pos;
			if (!at_end()) ++m_pos;
		}

		m_got_tail = true;
		return TT_DATA;
	}

	token_type html_scanner::scan_delimited()
	{
		if (m_got_tail)
		{
			m_got_tail = false;
			m_scan = &html_scanner::scan_text;
			return m_end_token;
		}

		const size_t at = m_src.find(m_close, m_pos);

		m_value = m_src.substr(m_pos, (at == std::string_view::npos ? m_src.size() : at) - m_pos);
		m_pos = at == std::string_view::npos ? m_src.size() : at + m_close.size();
		m_got_tail = true;
		return TT_DATA;
	}

	token_type html_scanner::scan_markup_decl()
	{
		if (m_got_tail)
		{
			m_got_tail = false;
			m_scan = &html_scanner::scan_text;
			return m_end_token;
		}

		const size_t start = m_pos;
		bool in_quote = false;

		while (!at_end())
		{
			const char c = m_src[m_pos];
			if (c == '"') in_quote = !in_quote;
			else if (c == '>' && !in_quote) break;
			++m_pos;
		}

		m_value = m_src.substr(start, m_pos - start);
		if (!at_end()) ++m_pos;
		m_got_tail = true;
		return TT_DATA;
	}

	// Render a token stream as a compact string so expectations stay readable.
	static std::string dump_tokens(const std::string_view html)
	{
		html_scanner sc(html);
		std::string out;

		for (;;)
		{
			const token_type t = sc.get_token();
			if (t == TT_EOF) break;

			if (!out.empty()) out += ' ';

			switch (t)
			{
			case TT_TAG_START: out += "<" + std::string(sc.get_tag_name()); break;
			case TT_TAG_END: out += "</" + std::string(sc.get_tag_name()); break;
			case TT_TAG_END_EMPTY: out += "/>"; break;
			case TT_ATTR: out += std::string(sc.get_attr_name()) + "=" + std::string(sc.get_value()); break;
			case TT_WORD: out += "w:" + std::string(sc.get_value()); break;
			case TT_SPACE: out += "_"; break;
			case TT_DATA: out += "d:" + std::string(sc.get_value()); break;
			case TT_COMMENT_START: out += "<!--"; break;
			case TT_COMMENT_END: out += "-->"; break;
			case TT_CDATA_START: out += "<!["; break;
			case TT_CDATA_END: out += "]]"; break;
			case TT_DOCTYPE_START: out += "<!doctype"; break;
			case TT_DOCTYPE_END: out += "doctype>"; break;
			case TT_PI_START: out += "<?"; break;
			case TT_PI_END: out += "?>"; break;
			default: out += "?"; break;
			}
		}

		return out;
	}

	static void should_scan_tags_and_attributes()
	{
		should::equal("<a href=/x?a=1&b=2 disabled= w:hi </a",
		              dump_tokens(R"(<A HREF="/x?a=1&amp;b=2" DISABLED>hi</A>)").c_str());
	}

	static void should_scan_unquoted_and_empty_attributes()
	{
		should::equal("<img src=a.png alt= /> w:t", dump_tokens("<img src=a.png alt=\"\" />t").c_str());
	}

	static void should_decode_entities()
	{
		// Named, decimal, hex (astral plane) and an unterminated reference. A word
		// run always ends at '&', so each reference starts a fresh token.
		should::equal("w:& w:< w:> _ w:A _ w:\xF0\x9F\x98\x80 _ w:&notanentity",
		              dump_tokens("&amp;&lt;&gt; &#65; &#x1F600; &notanentity").c_str());
	}

	static void should_scan_raw_text_elements()
	{
		// The content of <style> must survive verbatim, including '<' and entities.
		should::equal("<style d:a{content:\"<b>&amp;\"} </style _ <p w:x </p",
		              dump_tokens("<style>a{content:\"<b>&amp;\"}</style> <p>x</p>").c_str());
	}

	static void should_scan_comments_and_doctype()
	{
		should::equal("<!doctype d: html doctype> _ <!-- d: c  --> _ w:x",
		              dump_tokens("<!DOCTYPE html> <!-- c --> x").c_str());
	}

	static void should_split_cjk_words()
	{
		// One token per ideograph so lines may break between them.
		// clang-format off
		should::equal("w:\xE6\x97\xA5 w:\xE6\x9C\xAC w:ab", dump_tokens("\xE6\x97\xA5\xE6\x9C\xAC" "ab").c_str());
		// clang-format on
	}

	static void should_terminate_on_malformed_markup()
	{
		// Unclosed tag, unterminated comment and unterminated raw text must all
		// reach EOF with their regions implicitly closed.
		should::equal("<div class=x", dump_tokens("<div class=x").c_str());
		should::equal("<!-- d: never closed -->", dump_tokens("<!-- never closed").c_str());
		should::equal("<style d:oops </style", dump_tokens("<style>oops").c_str());
	}

	static void should_detect_charset()
	{
		// Declared windows-1252 in a meta tag: 0x93/0x94 are curly quotes.
		const std::string src = "<meta charset=\"windows-1252\"><p>\x93hi\x94";
		should::equal("<meta charset=windows-1252 <p w:\xE2\x80\x9Chi\xE2\x80\x9D",
		              dump_tokens(decode_to_utf8(src, "")).c_str());

		// A UTF-8 BOM is stripped, and a header charset wins over sniffing.
		// clang-format off
		should::equal("a", decode_to_utf8("\xEF\xBB\xBF" "a", "").c_str());
		// clang-format on
		should::equal("\xC2\xA9", decode_to_utf8("\xA9", "text/html; charset=iso-8859-1").c_str());
	}

	void register_scanner_tests(tests& t)
	{
		t.register_test("Scanner: tags and attributes", should_scan_tags_and_attributes);
		t.register_test("Scanner: unquoted and empty attributes", should_scan_unquoted_and_empty_attributes);
		t.register_test("Scanner: entity decoding", should_decode_entities);
		t.register_test("Scanner: raw text elements", should_scan_raw_text_elements);
		t.register_test("Scanner: comments and doctype", should_scan_comments_and_doctype);
		t.register_test("Scanner: CJK word splitting", should_split_cjk_words);
		t.register_test("Scanner: malformed markup terminates", should_terminate_on_malformed_markup);
		t.register_test("Charset detection", should_detect_charset);
	}

	// A view that accepts everything and shows nothing, so a document can be laid
	// out with no window behind it.
	namespace
	{
		struct silent_view final : view_host
		{
			bool verbose = false;

			void layout() override {}

			void invalidate() override {}

			void open(const std::string&) override {}

			void diagnostic(const std::string& message) override
			{
				if (verbose) std::cout << "  " << message << "\n";
			}

			void resource_started(const std::string& type, const std::string& url) override
			{
				if (verbose) std::cout << std::format("  {} requested: {}\n", type, url);
			}

			void resource_finished(const std::string& type, const std::string& url, const bool ok) override
			{
				if (verbose) std::cout << std::format("  {} {}: {}\n", type, ok ? "loaded" : "failed", url);
			}
		};

		// A device that keeps what paint asked of it, for the tests to read.
		struct recording_device final : device_context
		{
			std::vector<position> discs;
			std::vector<std::string> texts;
			// Where each text was drawn, by its text.
			std::map<std::string, position, std::less<>> text_at;
			std::vector<position> images;

			void fill_rect(const position&, const web_color&) override {}

			void draw_text(const int x, const int y, const std::string_view text, font_handle,
			               const web_color&) override
			{
				texts.emplace_back(text);
				text_at[std::string(text)] = position(x, y, 0, 0);
			}

			void draw_image(const image_ptr&, const position& pos) override { images.push_back(pos); }

			void draw_ellipse(const position&, const web_color&, int) override {}

			void fill_ellipse(const position& pos, const web_color&) override { discs.push_back(pos); }

			void push_clip(const position&) override {}

			void pop_clip() override {}
		};

		// Lays out a snippet 400 pixels wide and paints it into a recording device.
		recording_device should_paint(const std::string& html)
		{
			silent_view view;
			const auto doc = document::create_from_bytes(view, "https://example.invalid/", html, "text/html");
			const position client(0, 0, 400, 300);
			doc->client_pos(client);
			doc->render(400);

			recording_device device;
			renderer r(device, client);
			doc->draw(r, 0, 0, &client);
			return device;
		}
	}

	// Runs parse -> cascade -> layout with no window and no message loop, so no
	// async stylesheet or image ever lands. Same input therefore gives same output.
	layout_result layout_html_headless(const std::string& html, const int width, const int height, const bool verbose,
	                                   const int dump_depth, const bool dump_json)
	{
		layout_result result;
		silent_view view;
		view.verbose = verbose;

		const auto t0 = std::chrono::steady_clock::now();
		const auto doc = document::create_from_bytes(view, "https://example.invalid/", html, "text/html");
		if (!doc) return result;

		const position client_pos(0, 0, width, height);
		doc->client_pos(client_pos);
		doc->update_styles_if_needed();
		const auto t1 = std::chrono::steady_clock::now();

		doc->render(width);
		const auto t2 = std::chrono::steady_clock::now();

		result.width = doc->width();
		result.height = doc->height();
		result.parse_style_us = std::chrono::duration_cast<std::chrono::microseconds>(t1 - t0).count();
		result.layout_us = std::chrono::duration_cast<std::chrono::microseconds>(t2 - t1).count();
		result.stats = doc->analyse_layout(&result.anomalies);
		if (dump_depth > 0) result.box_dump = doc->dump_boxes(dump_depth);
		if (dump_json) result.layout_json = doc->dump_layout_json();
		return result;
	}

	// Lays out a snippet and returns the box of the element with the given id, in
	// document coordinates. An empty box means the id was not found.
	position layout_html_headless_probe(const std::string& html, const int width, const std::string& id)
	{
		silent_view view;
		const auto doc = document::create_from_bytes(view, "https://example.invalid/", html, "text/html");
		if (!doc) return {};

		doc->client_pos(position(0, 0, width, 896));
		doc->render(width);

		position found;
		std::function<bool(const layout_box*, int, int)> visit =
			[&](const layout_box* el, const int parent_x, const int parent_y)
		{
			const int x = parent_x + el->left();
			const int y = parent_y + el->top();

			if (el->attr("id") == id)
			{
				found = position(x, y, el->width(), el->height());
				return true;
			}

			// A child's box is relative to its parent's content box.
			const int content_x = x + el->content_margins_left();
			const int content_y = y + el->content_margins_top();
			for (size_t i = 0; i < el->get_children_count(); ++i)
				if (visit(el->get_child(static_cast<int>(i)), content_x, content_y)) return true;

			return false;
		};

		visit(doc->layout_root(), 0, 0);
		return found;
	}

	// Layout regressions on real pages. The fixtures are large and live outside the
	// source tree, so a machine without them runs the rest of the suite instead.
	// These sizes are a change detector, not a statement that the page is correct.
	// They hold where text measures as it did when they were recorded, in Windows'
	// fonts, which a line in each family the pages fall back on tells apart.
	static bool measures_as_recorded()
	{
		static const bool same = []
		{
			const std::string html =
				"<html><body>"
				"<span id=serif style='display:inline-block'>Hamburgefonstiv 0123456789</span>"
				"<span id=sans style='display:inline-block;font-family:sans-serif'>Hamburgefonstiv 0123456789</span>"
				"<span id=mono style='display:inline-block;font-family:monospace'>Hamburgefonstiv 0123456789</span>"
				"<span id=bold style='display:inline-block;font-family:sans-serif;font-weight:bold'>"
				"Hamburgefonstiv 0123456789</span>"
				"<span id=other style='display:inline-block;font-family:no-such-family'>Hamburgefonstiv 0123456789</span>"
				"</body></html>";

			struct recorded_box
			{
				const char* id;
				int width;
				int height;
			};
			constexpr recorded_box recorded[] = {{"serif", 196, 18},
			                                     {"sans", 215, 18},
			                                     {"mono", 229, 19},
			                                     {"bold", 226, 18},
			                                     {"other", 196, 18}};

			return std::ranges::all_of(recorded, [&](const recorded_box& r)
			{
				const auto box = layout_html_headless_probe(html, 1902, r.id);
				return box.width == r.width && box.height == r.height;
			});
		}();
		return same;
	}

	static void should_lay_out_fixture(const char* name, const int expect_w, const int expect_h)
	{
		const auto html = get_file_contents(std::string("test-files/") + name);
		if (html.empty()) return;
		if (!measures_as_recorded())
			throw test_skipped{"this host's fonts measure otherwise than those it was recorded in"};

		const auto r = layout_html_headless(html, 1902, 896);
		should::equal(expect_w, r.width, (std::string(name) + " width").c_str());
		should::equal(expect_h, r.height, (std::string(name) + " height").c_str());
	}

	// Lays out a self-contained snippet at a fixed width and returns the box of the
	// first element carrying the given id.
	static position should_box_of(const std::string& html, const char* id, const int width = 1000)
	{
		return layout_html_headless_probe(html, width, id);
	}

	// The first element in the tree carrying the given id.
	static element* element_with_id(element* root, const std::string_view id)
	{
		if (!root || root->is_text_node()) return nullptr;
		if (root->get_attr("id") == id) return root;
		for (size_t i = 0; i < root->get_children_count(); ++i)
			if (auto* found = element_with_id(root->get_child(static_cast<int>(i)), id)) return found;
		return nullptr;
	}

	// The width of the box an element generated: none when it generated none.
	static int box_width(const element* el)
	{
		return el && el->box() ? el->box()->width() : 0;
	}

	// Lays out a snippet and hands the element carrying the given id to `check`,
	// for the computed values a box cannot show.
	static void should_check_element(const std::string& html, const char* id,
	                                 const std::function<void(element&)>& check)
	{
		silent_view view;
		const auto doc = document::create_from_bytes(view, "https://example.invalid/", html, "text/html");
		should::EqualTrue(doc != nullptr, "document");
		doc->client_pos(position(0, 0, 1000, 896));
		doc->render(1000);

		element* found = nullptr;
		std::function<void(element*)> visit = [&](element* el)
		{
			if (found) return;
			if (el->get_attr("id") == id)
			{
				found = el;
				return;
			}
			for (size_t i = 0; i < el->get_children_count(); ++i) visit(el->get_child(static_cast<int>(i)));
		};
		visit(doc->root());

		should::EqualTrue(found != nullptr, id);
		check(*found);
	}

	void register_layout_tests(tests& t)
	{
		t.register_test("Layout: repeated render is stable", []
		{
			const auto html = get_file_contents("test-files/site-elements.html");
			if (html.empty()) return;

			silent_view view;
			const auto doc = document::create_from_bytes(view, "https://example.invalid/", html, "text/html");
			should::EqualTrue(doc != nullptr, "fixture document");
			doc->client_pos(position(0, 0, 1888, 871));
			doc->render(1902);
			doc->render(1888);
			const int first_height = doc->height();
			const auto probe_box = [&](const std::string_view key)
			{
				position result;
				bool found = false;
				std::function<void(const layout_box*, int, int)> visit =
					[&](const layout_box* el, const int parent_x, const int parent_y)
				{
					if (found) return;
					const int x = parent_x + el->left();
					const int y = parent_y + el->top();
					if (el->attr("data-probe") == key)
					{
						result = position(x, y, el->width(), el->height());
						found = true;
						return;
					}
					for (size_t index = 0; index < el->get_children_count(); ++index)
						visit(el->get_child(static_cast<int>(index)), x, y);
				};
				visit(doc->layout_root(), 0, 0);
				return result;
			};
			const std::vector<position> first_sections = {probe_box("page"),
			                                              probe_box("search-section"),
			                                              probe_box("news-section"),
			                                              probe_box("gallery-section"),
			                                              probe_box("article-section"),
			                                              probe_box("footer")};
			doc->render(1902);
			doc->render(1888);
			const std::vector<position> second_sections = {probe_box("page"),
			                                               probe_box("search-section"),
			                                               probe_box("news-section"),
			                                               probe_box("gallery-section"),
			                                               probe_box("article-section"),
			                                               probe_box("footer")};
			should::equal(first_sections[0].height, second_sections[0].height, "repeated page height");
			should::equal(first_sections[1].y, second_sections[1].y, "repeated search y");
			should::equal(first_sections[2].y, second_sections[2].y, "repeated news y");
			should::equal(first_sections[3].y, second_sections[3].y, "repeated gallery y");
			should::equal(first_sections[4].y, second_sections[4].y, "repeated article y");
			should::equal(first_sections[5].y, second_sections[5].y, "repeated footer y");
			should::equal(first_height, doc->height(), "repeated document height");
		});

		// Recorded sizes: a change detector. Re-record one deliberately, saying why it moved.
		t.register_test("Layout: wikipedia main page",
		                [] { should_lay_out_fixture("wikipedia-main-page.html", 1902, 13936); });
		t.register_test("Layout: wikipedia web browser",
		                [] { should_lay_out_fixture("wikipedia-web-browser.html", 1902, 14360); });
		t.register_test("Layout: wikipedia comparison table",
		                [] { should_lay_out_fixture("wikipedia-comparison-of-web-browsers.html", 1902, 33133); });
		t.register_test("Layout: bbc news", [] { should_lay_out_fixture("bbc-news.html", 1902, 4655); });
		// Saved with tools/save_page.py, Vector 2022's stylesheets inlined: the article as a reader sees it.
		t.register_test("Layout: wikipedia potato, styled",
		                [] { should_lay_out_fixture("wikipedia-potato.html", 1902, 21297); });
		t.register_test("Layout: wikipedia alan turing, styled",
		                [] { should_lay_out_fixture("wikipedia-alan-turing.html", 1902, 34949); });

		// Selector bucketing reads id/class before parse_styles runs, so these
		// rules were silently dropped on the first cascade.
		t.register_test("Style: class selector applies to first layout", []
		{
			const auto box = should_box_of("<html><head><style>.w{width:300px;height:40px}</style></head>"
			                               "<body><div id='t' class='w'>x</div></body></html>",
			                               "t");
			should::equal(300, box.width, "class selector width");
			should::equal(40, box.height, "class selector height");
		});
		t.register_test("Style: id selector applies to first layout", []
		{
			const auto box = should_box_of("<html><head><style>#t{width:250px;height:40px}</style></head>"
			                               "<body><div id='t'>x</div></body></html>",
			                               "t");
			should::equal(250, box.width, "id selector width");
			should::equal(40, box.height, "id selector height");
		});

		// calc() carries its own parts and never sets units, so cvt_units used to
		// read an unset value and collapse the box to nothing.
		t.register_test("Style: calc max-width constrains rather than collapses", []
		{
			const auto box = should_box_of(
				"<html><head><style>#h{width:1000px}#t{width:100%;max-width:calc(100% - 32px)}</style></head>"
				"<body><div id='h'><div id='t'>x</div></div></body></html>",
				"t");
			should::equal(968, box.width, "calc max-width");
		});
		t.register_test("Style: calc max-width above available width does not bind", []
		{
			const auto box = should_box_of(
				"<html><head><style>#h{width:1000px}#t{width:100%;max-width:calc(1280px - 32px)}</style></head>"
				"<body><div id='h'><div id='t'>x</div></div></body></html>",
				"t");
			should::equal(1000, box.width, "calc max-width slack");
		});

		// Grid and flex items are blockified, so an inline value on a child must not
		// shrink it to nothing.
		t.register_test("Style: grid items are blockified", []
		{
			const auto box =
				should_box_of("<html><head><style>#h{width:600px;display:grid}#t{display:initial}</style></head>"
			                  "<body><div id='h'><div id='t'>x</div></div></body></html>",
			                  "t");
			should::equal(600, box.width, "grid item width");
		});

		// Vector 2022 lays Wikipedia out with grid areas: the contents beside the article, the footer under both.
		// Grid used to lay out as a block, stacking the contents above the article.
		t.register_test("Layout: grid places items in named areas", []
		{
			const std::string html =
				"<html><body style='margin:0'><div style='display:grid;width:1000px;column-gap:20px;"
				"grid-template:min-content 1fr min-content / 200px minmax(0,1fr);"
				"grid-template-areas:\"notice notice\" \"start content\" \"footer footer\"'>"
				"<div id='n' style='grid-area:notice;height:10px'></div>"
				"<div id='c' style='grid-area:content;height:50px'></div>"
				"<div id='s' style='grid-area:start'><div style='height:30px'></div></div>"
				"<div id='f' style='grid-area:footer;height:20px'></div></div></body></html>";
			const auto notice = should_box_of(html, "n");
			const auto start = should_box_of(html, "s");
			const auto content = should_box_of(html, "c");
			const auto footer = should_box_of(html, "f");
			should::equal(1000, notice.width, "a two-column area");
			should::equal(200, start.width, "fixed column");
			should::equal(10, start.y, "second row");
			should::equal(50, start.height, "stretched to its row");
			should::equal(220, content.x, "after the gap");
			should::equal(780, content.width, "the fr column takes the rest");
			should::equal(60, footer.y, "below the tallest of the row");
			should::equal(1000, footer.width, "the footer spans both columns");
		});

		t.register_test("Layout: grid auto-places, shares fr and sizes min-content tracks", []
		{
			const std::string html =
				"<html><body style='margin:0;font-family:monospace'><div style='display:grid;width:600px;"
				"grid-template-columns:1fr 2fr'><div id='a'>a</div><div id='b'>b</div><div id='c'>c</div></div>"
				"<div style='display:grid;width:600px;grid-template-columns:minmax(0,1fr) min-content'>"
				"<div id='d'>d</div><div id='e'>wide words</div></div></body></html>";
			const auto a = should_box_of(html, "a");
			const auto b = should_box_of(html, "b");
			const auto c = should_box_of(html, "c");
			should::equal(200, a.width, "one fr of three");
			should::equal(400, b.width, "two fr of three");
			should::EqualTrue(c.x == 0 && c.y > a.y, "the third wraps to a new row");
			const auto e = should_box_of(html, "e");
			const auto word = should_box_of("<html><body style='margin:0;font-family:monospace'>"
			                                "<span id='w' style='display:inline-block'>words</span></body></html>",
			                                "w");
			should::equal(word.width, e.width, "a min-content column is its longest word");
			should::equal(600 - word.width, should_box_of(html, "d").width, "the fr column takes the rest");
		});

		t.register_test("Layout: flex auto basis uses intrinsic width", []
		{
			const auto box = should_box_of(
				"<html><head><style>#h{display:flex;width:600px}#t{font-size:20px;line-height:30px}</style></head>"
				"<body><div id='h'><div id='t'>brand words</div></div></body></html>",
				"t");
			should::EqualTrue(box.width > 0, "auto flex item width");
			should::equal(30, box.height, "auto flex item stays on one line");
		});
		t.register_test("Layout: nested flex reports intrinsic width", []
		{
			const auto box = should_box_of(
				"<html><head><style>#h,#t{display:flex}#h{width:600px}</style></head>"
				"<body><div id='h'><div id='t'><span>one</span><span>two</span></div></div></body></html>",
				"t");
			should::EqualTrue(box.width > 0, "nested flex item width");
		});
		t.register_test("Layout: flex ignores formatting whitespace", []
		{
			const auto compact =
				should_box_of("<html><head><style>#h{display:flex;gap:16px;width:600px}</style></head>"
			                  "<body><div id='h'><div>one</div><div id='t'>two</div></div></body></html>",
			                  "t");
			const auto formatted =
				should_box_of("<html><head><style>#h{display:flex;gap:16px;width:600px}</style></head>"
			                  "<body><div id='h'>\n  <div>one</div>\n  <div id='t'>two</div>\n</div></body></html>",
			                  "t");
			should::equal(compact.x, formatted.x, "formatted flex item x");
		});
		// Table parts outside a table get the boxes they lack (CSS 2.1 17.2.1): Wikipedia's portal boxes are rows of
		// cells in a list, which were stacked as blocks.
		t.register_test("Layout: table cells outside a table get a row and a table", []
		{
			const std::string html =
				"<html><body><div style='width:600px'><div id='a' style='display:table-cell;width:100px;height:10px'>"
				"</div>\n<div id='b' style='display:table-cell;width:50px;height:10px'></div></div></body></html>";
			const auto a = should_box_of(html, "a");
			const auto b = should_box_of(html, "b");
			should::equal(100, a.width, "the first cell");
			should::equal(a.y, b.y, "one row");
			should::equal(a.x + 100, b.x, "the second cell beside the first");
		});

		// A table's caption was never laid out: Wikipedia's infobox and data table titles were missing. It goes in
		// a wrapper box with the table, outside the table's border and as wide as it, above or below as
		// caption-side says.
		t.register_test("Layout: a caption sits outside its table, as wide as it", []
		{
			const auto html = [](const char* side)
			{
				return std::string("<html><body><table id='t' style='border:5px solid;border-spacing:0;margin-left:"
				                   "30px'><caption id='c' style='caption-side:") +
				       side +
				       "'>Title</caption><tr><td id='d' style='width:200px;padding:0'>x</td></tr></table>"
				       "</body></html>";
			};
			const auto table = should_box_of(html("top"), "t");
			const auto caption = should_box_of(html("top"), "c");
			const auto cell = should_box_of(html("top"), "d");
			should::equal(210, caption.width, "as wide as the table's border box");
			should::equal(table.x + 30, caption.x, "inside the table's margin");
			should::equal(caption.y + caption.height + 5, cell.y, "above the table's border");
			const auto below = should_box_of(html("bottom"), "c");
			should::equal(should_box_of(html("bottom"), "d").y + 5 + should_box_of(html("bottom"), "d").height, below.y,
			              "below it, with caption-side: bottom");
		});

		// A restyle relays out only what it changed: the restyled box and those around it. The formatting
		// contexts beside it are put back as their last layout left them, and a change only paint sees lays
		// nothing out at all.
		t.register_test("Layout: a restyle lays out only the boxes it changed", []
		{
			const auto hover = [](const char* change)
			{
				std::string cards;
				for (int i = 0; i < 30; ++i) cards += "<div class='card'>Some words in a card that wrap</div>";
				silent_view view;
				const auto doc = document::create_from_bytes(
					view, "https://example.invalid/",
					std::string("<html><head><style>.card{display:inline-block;width:120px}#t:hover{") + change +
						"}</style></head><body><div id='t'>Hover here</div>" + cards + "</body></html>",
					"text/html");
				doc->client_pos(position(0, 0, 800, 600));
				doc->render(800);
				const auto at = element_with_id(doc->root(), "t")->box()->get_placement();
				position::vector redraw;
				should::EqualTrue(doc->on_mouse_over(at.x + 2, at.y + 2, at.x + 2, at.y + 2, redraw), "restyled");
				doc->render(800);
				return std::make_pair(doc->m_layout_counts, element_with_id(doc->root(), "t")->box()->padding_left());
			};
			const auto [counts, padding] = hover("padding-left:30px");
			should::equal(30, padding, "the new padding laid out");
			should::EqualTrue(counts.laid_out <= 3, "the target, the body and the root");
			should::equal(30, counts.reused, "every card put back");
			should::equal(0, hover("color:#f00").first.laid_out, "a colour lays nothing out");
		});

		// A heading's top margin collapses through the section it starts, and then with the paragraph's above. The
		// section's margin, which only its layout finds, was read before it was laid out: the first layout left a
		// gap of both margins, and the next one, reading what the first had left, another.
		t.register_test("Layout: a margin collapsed through a box collapses with the one above, every time", []
		{
			silent_view view;
			const auto doc = document::create_from_bytes(
				view, "https://example.invalid/",
				"<html><body><div style='width:400px'><p id='a' style='margin:0 0 20px;height:10px'></p><section>"
				"<h2 id='h' style='margin:12px 0 0;height:10px'></h2></section></div></body></html>",
				"text/html");
			const auto top_of = [&](const char* id)
			{
				const auto* box = element_with_id(doc->root(), id)->box();
				return box->get_placement().y;
			};
			doc->client_pos(position(0, 0, 400, 300));
			doc->render(400);
			should::equal(top_of("a") + 10 + 20, top_of("h"), "the larger margin between them");
			doc->client_pos(position(0, 0, 500, 300));
			doc->render(500);
			doc->client_pos(position(0, 0, 400, 300));
			doc->render(400);
			should::equal(top_of("a") + 10 + 20, top_of("h"), "and the same when laid out again");
		});

		// A caption establishes a block formatting context (CSS 2.1 9.4.1). Its floats escaped into the table's
		// wrapper, from the layout that measured it as well as the one that placed it, and pushed its first line a
		// line down: Wikipedia's thumbnail captions, whose magnifier icon floats.
		t.register_test("Layout: a caption keeps its floats to itself", []
		{
			const std::string html =
				"<html><body><div style='width:600px'><table style='float:right;border-spacing:0'><caption id='c' "
				"style='caption-side:bottom;padding:0'><span id='f' style='float:right;width:15px;height:11px'>"
				"</span><span id='w' style='display:inline-block;width:40px;height:10px'></span></caption><tr><td "
				"style='width:150px;height:100px;padding:0'>x</td></tr></table></div></body></html>";
			const auto caption = should_box_of(html, "c");
			should::equal(caption.y, should_box_of(html, "f").y, "the float at the caption's top");
			should::EqualTrue(should_box_of(html, "w").y < caption.y + 11, "its first line beside the float");
		});

		// An element styled display: contents generates no box: its children's take its place, so they are the
		// flex container's items. It was laid out as a block, one item holding both.
		t.register_test("Layout: display: contents puts its children in its place", []
		{
			const std::string html =
				"<html><body><div style='display:flex'><div id='c' style='display:contents;width:500px'>"
				"<span id='a' style='width:50px;height:10px'></span><span id='b' style='width:30px;height:10px'>"
				"</span></div></div></body></html>";
			const auto a = should_box_of(html, "a");
			const auto b = should_box_of(html, "b");
			should::equal(50, a.width, "a flex item, so blockified");
			should::equal(a.y, b.y, "beside the other");
			should::equal(a.x + 50, b.x, "next in the row");
			should::equal(0, should_box_of(html, "c").width, "no box of its own");
		});
		t.register_test("Layout: flex shrink preserves automatic content minimum", []
		{
			const auto box = should_box_of(
				"<html><head><style>#h{display:flex;width:200px}#a{width:100%;min-width:0}"
				"#t{padding:0 20px}</style></head>"
				"<body><div id='h'><div id='a'>input</div><button id='t'>Search</button></div></body></html>",
				"t");
			should::EqualTrue(box.width > 40, "flex item automatic minimum");
		});
		t.register_test("Layout: flex cross size counts padding once", []
		{
			const auto box = should_box_of("<html><head><style>#h{display:flex}"
			                               "#t{line-height:18px;padding:8px 18px;border:1px solid}</style></head>"
			                               "<body><div id='h'><button id='t'>Search</button></div></body></html>",
			                               "t");
			should::equal(36, box.height, "padded flex item height");
		});
		t.register_test("Style: font inherit shorthand includes line height", []
		{
			const auto box =
				should_box_of("<html><head><style>#h{font-size:16px;line-height:24px}"
			                  "#t{display:inline-block;font:inherit;padding:8px;border:1px solid}</style></head>"
			                  "<body><div id='h'><button id='t'>Search</button></div></body></html>",
			                  "t");
			should::equal(42, box.height, "inherited font line height");
		});
		t.register_test("Layout: padded input sets flex line height", []
		{
			const auto box = should_box_of(
				"<html><head><style>#h{display:flex;font-size:16px;line-height:24px}#h>*{font:inherit;border:1px solid}"
				"#i{padding:10px 16px}#b{padding:8px 18px}</style></head>"
				"<body><div id='h'><input id='i'><button id='b'>Search</button></div></body></html>",
				"i");
			should::equal(46, box.height, "padded input flex height");
		});
		t.register_test("Layout: flex item content width excludes edges once", []
		{
			const auto box =
				should_box_of("<html><head><style>#h{display:flex}"
			                  "#b{font-size:16px;line-height:24px;padding:8px 13px;border:1px solid}</style></head>"
			                  "<body><div id='h'><button id='b'>Potato Search</button></div></body></html>",
			                  "b");
			should::equal(42, box.height, "single-line padded flex item");
		});
		t.register_test("Layout: percentage flex basis controls wrapping", []
		{
			const std::string html = "<html><head><style>#h{display:flex;flex-wrap:wrap;width:300px;gap:18px}"
									 "#a{flex:1 1 58%}#b{flex:1 1 42%}</style></head>"
									 "<body><div id='h'><div id='a'>A</div><div id='b'>B</div></div></body></html>";
			const auto first = should_box_of(html, "a");
			const auto second = should_box_of(html, "b");
			should::EqualTrue(second.y > first.y, "percentage bases wrap with gap");
		});
		t.register_test("Layout: flex item contains child margins", []
		{
			const auto box =
				should_box_of("<html><head><style>#h{display:flex}#c{height:20px;margin:0 0 18px}</style></head>"
			                  "<body><div id='h'><div id='i'><div id='c'></div></div></div></body></html>",
			                  "i");
			should::equal(38, box.height, "flex item child bottom margin");
		});
		t.register_test("Layout: bordered sibling margins collapse", []
		{
			const std::string html = "<html><head><style>#a{height:20px;border-bottom:1px solid;margin-bottom:10px}"
									 "#b{height:20px;margin-top:16px}</style></head>"
									 "<body><div id='a'>A</div><div id='b'>B</div></body></html>";
			const auto first = should_box_of(html, "a");
			const auto second = should_box_of(html, "b");
			should::equal(37, second.y + 16 - first.y, "bordered sibling margin gap");
		});

		// An <img> is sized from CSS even before any bitmap arrives.
		t.register_test("Layout: image honours css size without a bitmap", []
		{
			const auto box = should_box_of("<html><head><style>#h{width:800px}#t{width:50%;height:60px}</style></head>"
			                               "<body><div id='h'><img id='t' src='never.png'></div></body></html>",
			                               "t");
			should::equal(400, box.width, "image width");
			should::equal(60, box.height, "image height");
		});

		// Wikipedia's thumbnails: a figure floated right as a table, its picture sized by attributes and styled
		// height: auto, its caption below. The single-quoted attribute selector matched nothing, the picture
		// collapsed to no height without its bitmap, and the caption's longest line set the figure's width.
		t.register_test("Layout: a floated thumbnail is as wide as its picture", []
		{
			const std::string html =
				"<html><head><style>figure{margin:0}"
				"figure[typeof~='mw:File/Thumb']{display:table;line-height:0;margin:0 0 0 20px;float:right}"
				"figure[typeof~='mw:File/Thumb'] > figcaption{display:table-caption;line-height:1.4em}"
				"img{height:auto;max-width:100%}</style></head><body><div style='width:800px'>"
				"<figure id='f' typeof='mw:File/Thumb'><a href='x'><img id='i' src='never.jpg' width='250' "
				"height='368'></a><figcaption>A caption long enough to be wider than its picture if it were laid "
				"out on one line</figcaption></figure><p id='p'>Text beside the thumbnail.</p></div></body></html>";
			const auto figure = should_box_of(html, "f");
			const auto picture = should_box_of(html, "i");
			should::equal(250, picture.width, "picture width");
			should::equal(368, picture.height, "picture height from its attributes");
			should::equal(270, figure.width, "figure as wide as the picture and its margin");
			should::equal(800 + 8 - 270, figure.x, "floated right");
			should::EqualTrue(should_box_of(html, "p").y < picture.y + picture.height, "text flows beside it");
		});

		// Wikipedia's video thumbnails held nothing: a <video> is not played, but it shows its poster.
		t.register_test("Layout: a video is the size of its poster frame", []
		{
			const auto box = should_box_of("<html><body><video id='v' poster='never.jpg' width='250' height='159'>"
			                               "<source src='never.webm' type='video/webm'></video></body></html>",
			                               "v");
			should::equal(250, box.width, "poster width");
			should::equal(159, box.height, "poster height");
		});

		// `border: none` on a rule kept the user agent's one-pixel widths for its box: the BBC's footer rule stood
		// two pixels wider than the page.
		t.register_test("Layout: a border styled none has no width", []
		{
			const std::string html =
				"<html><body><div style='width:300px'><hr id='h' style='border:none'>"
				"<div id='d' style='border-width:5px;border-style:hidden'></div></div></body></html>";
			should::equal(300, should_box_of(html, "h").width, "rule as wide as its container");
			should::equal(300, should_box_of(html, "d").width, "hidden is no wider");
		});

		// display: flow-root was unknown, so it fell back to inline: Wikipedia's section headings lost their
		// full-width rule and ran into the text after them.
		t.register_test("Layout: flow-root is a block that keeps clear of floats", []
		{
			const std::string html = "<html><body><div style='width:600px'>"
									 "<div style='float:right;width:200px;height:100px'></div>"
									 "<div id='h' style='display:flow-root;border-bottom:1px solid'>Heading</div>"
									 "<p id='p' style='margin:0'>After</p></div></body></html>";
			const auto heading = should_box_of(html, "h");
			should::equal(400, heading.width, "as wide as the room beside the float");
			should::EqualTrue(should_box_of(html, "p").y >= heading.y + heading.height, "the next block below it");
		});

		// A navbox row: a 1% label and a 100% list. The label keeps its minimum and the list takes the rest; the
		// table used to grow past its container by the label's width, and every navbox past the page's edge.
		t.register_test("Layout: over-wide percentage columns fit their table", []
		{
			std::string items;
			for (int i = 0; i < 40; ++i) items += "<li>Browser" + std::to_string(i) + "</li>";
			const auto html = "<html><body><div style='width:1000px'><table id='t' style='border-spacing:0'><tr>"
			                  "<th id='g' style='width:1%'>Web browsers</th><td id='l' style='width:100%;padding:0'>"
			                  "<ul>" +
			                  items + "</ul></td></tr></table></div></body></html>";
			const auto table = should_box_of(html, "t");
			should::EqualTrue(table.width <= 1000, "the table fits its container");
			should::EqualTrue(should_box_of(html, "g").width > 10, "the label keeps its minimum");
		});

		t.register_test("Style: attribute selectors", []
		{
			const std::string html = "<html><head><style>div{width:10px;height:10px}"
									 "[data-a='x y']{width:20px}[data-b~=two]{width:30px}[lang|=en]{width:40px}"
									 "[data-c=\"q\" i]{width:50px}</style></head><body>"
									 "<div id='a' data-a='x y'></div><div id='b' data-b='one two three'></div>"
									 "<div id='c' lang='en-GB'></div><div id='d' data-c='Q'></div>"
									 "<div id='e' data-b='twofold'></div></body></html>";
			should::equal(20, should_box_of(html, "a").width, "single-quoted value");
			should::equal(30, should_box_of(html, "b").width, "a word of the value");
			should::equal(40, should_box_of(html, "c").width, "a dash-separated prefix");
			should::equal(50, should_box_of(html, "d").width, "case-insensitive flag");
			should::equal(10, should_box_of(html, "e").width, "a word is not a substring");
		});

		// A shorthand value splits on top-level separators only. Splitting inside
		// the parentheses turned "calc(20px + 10px) 0" into four bogus values, one
		// of which parsed as an auto margin.
		t.register_test("Style: shorthand keeps calc() intact", []
		{
			const auto box = should_box_of(
				"<html><head><style>#t{width:100px;height:20px;padding:calc(20px + 10px) 0}</style></head>"
				"<body><div id='t'></div></body></html>",
				"t");
			should::equal(100, box.width, "padded width");
			should::equal(80, box.height, "padded height");

			const auto margined =
				should_box_of("<html><head><style>#t{width:100px;height:20px;margin:calc(5px + 5px) 0}</style></head>"
			                  "<body><div id='t'></div></body></html>",
			                  "t");
			should::equal(100, margined.width, "margined width");
			should::equal(40, margined.height, "margined height");
		});

		// A declaration separator inside url() is part of the value, not the end
		// of the declaration.
		t.register_test("Style: data url keeps the declaration intact", []
		{
			const auto box = should_box_of("<html><head><style>#t{background:url(data:image/gif;base64,AA==) no-repeat;"
			                               "width:100px;height:20px}</style></head>"
			                               "<body><div id='t'></div></body></html>",
			                               "t");
			should::equal(100, box.width, "width survives the data url");
			should::equal(20, box.height, "height survives the data url");
		});

		// :nth-child(An+B), including a negative step, used to assert and return
		// nonsense rather than select anything.
		t.register_test("Style: nth-child selects An+B", []
		{
			const std::string html = "<html><head><style>li{height:10px}li:nth-child(2n+1){height:40px}</style></head>"
									 "<body><ul><li id='a'></li><li id='b'></li><li id='c'></li></ul></body></html>";
			should::equal(40, should_box_of(html, "a").height, "first matches 2n+1");
			should::equal(10, should_box_of(html, "b").height, "second does not");
			should::equal(40, should_box_of(html, "c").height, "third matches 2n+1");

			const std::string negative =
				"<html><head><style>li{height:10px}li:nth-child(-n+2){height:40px}</style></head>"
				"<body><ul><li id='a'></li><li id='b'></li><li id='c'></li></ul></body></html>";
			should::equal(40, should_box_of(negative, "a").height, "first matches -n+2");
			should::equal(40, should_box_of(negative, "b").height, "second matches -n+2");
			should::equal(10, should_box_of(negative, "c").height, "third does not");
		});

		// A compound media query has to evaluate every expression, not just the
		// first one it can parse.
		t.register_test("Style: compound media query evaluates both terms", []
		{
			const std::string html = "<html><head><style>#t{width:100px;height:20px}"
									 "@media screen and (min-width:5000px){#t{height:400px}}</style></head>"
									 "<body><div id='t'></div></body></html>";
			should::equal(20, should_box_of(html, "t", 1000).height, "unmatched min-width suppresses the rule");
		});

		// Media queries were evaluated before the viewport was known, at width zero, so every min-width rule was
		// dropped and every max-width rule applied: Wikipedia laid out as its phone layout on a desktop.
		t.register_test("Style: media queries evaluate against the layout viewport", []
		{
			const std::string html = "<html><head><style>div{width:10px;height:10px}"
									 "@media screen and (min-width:640px){#wide{width:50px}}"
									 "@media screen and (max-width:calc(1120px - 1px)){#narrow{width:50px}}"
									 "</style></head><body><div id='wide'></div><div id='narrow'></div></body></html>";
			should::equal(50, should_box_of(html, "wide", 1280).width, "min-width matches a wide viewport");
			should::equal(10, should_box_of(html, "narrow", 1280).width, "calc() max-width does not");
			should::equal(10, should_box_of(html, "wide", 600).width, "min-width fails a narrow viewport");
			should::equal(50, should_box_of(html, "narrow", 600).width, "calc() max-width matches it");
		});

		t.register_test("Style: media query syntax", []
		{
			const auto matches = [](const char* query, const int width)
			{
				const auto html = std::string("<html><head><style>#t{width:10px;height:10px}@media ") + query +
				                  "{#t{width:50px}}</style></head><body><div id='t'></div></body></html>";
				return should_box_of(html, "t", width).width == 50;
			};
			should::EqualTrue(matches("(width >= 640px)", 800), "range");
			should::EqualTrue(!matches("(width < 640px)", 800), "range that fails");
			should::EqualTrue(matches("(400px <= width <= 900px)", 800), "double range");
			should::EqualTrue(matches("(min-width:640px)and (hover:hover)and (pointer:fine)", 800), "glued and");
			should::EqualTrue(matches("not all and (min-width: 2000px)", 800), "negated query");
			should::EqualTrue(matches("(min-width: 2000px), (max-width: 900px)", 800), "either of a list");
			should::EqualTrue(matches("((min-width: 2000px) or (orientation: portrait))", 800), "or");
			should::EqualTrue(!matches("(prefers-color-scheme: dark)", 800), "a light page");
			should::EqualTrue(!matches("print", 800), "print");
			should::EqualTrue(!matches("screen and (no-such-feature: 1)", 800), "an unknown feature");
			should::EqualTrue(!matches("(min-width: 40em)", 600), "em is 16px");
			should::EqualTrue(matches("(min-width: 30em)", 600), "em is 16px, matching");
		});

		// A rule inside @media inside @media applies only where both match.
		t.register_test("Style: nested media rules need both conditions", []
		{
			const std::string html = "<html><head><style>#t{width:10px;height:10px}"
									 "@media (min-width:500px){@media (max-width:700px){#t{width:50px}}}"
									 "</style></head><body><div id='t'></div></body></html>";
			should::equal(50, should_box_of(html, "t", 600).width, "inside both");
			should::equal(10, should_box_of(html, "t", 800).width, "outside the inner");
			should::equal(10, should_box_of(html, "t", 400).width, "outside the outer");
		});

		// @supports used to apply unconditionally, so Wikipedia's icons were drawn as masks the engine cannot draw:
		// solid squares of their background colour.
		t.register_test("Style: @supports applies what the engine reads", []
		{
			const std::string html =
				"<html><head><style>div{width:10px;height:10px}"
				"@supports (mask-image:none){#mask{width:50px}}"
				"@supports not ((-webkit-mask-image:none) or (mask-image:none)){#fallback{width:50px}}"
				"@supports (display:flex) and (float:left){#known{width:50px}}"
				"@supports not selector(:focus-visible){#selector{width:50px}}"
				"</style></head><body><div id='mask'></div><div id='fallback'></div>"
				"<div id='known'></div><div id='selector'></div></body></html>";
			should::equal(10, should_box_of(html, "mask").width, "masks are not drawn");
			should::equal(50, should_box_of(html, "fallback").width, "their fallback applies");
			should::equal(50, should_box_of(html, "known").width, "known declarations");
			should::equal(50, should_box_of(html, "selector").width, "an untested selector is unsupported");
		});

		// Points and inches followed the screen's density rather than CSS's 96 to the inch, and viewport units the
		// screen rather than the viewport.
		t.register_test("Style: absolute and viewport units", []
		{
			const std::string html = "<html><body><div id='pt' style='width:12pt;height:1in'></div>"
									 "<div id='vw' style='width:10vw;height:10vh'></div></body></html>";
			const auto pt = should_box_of(html, "pt", 1000);
			should::equal(16, pt.width, "12pt");
			should::equal(96, pt.height, "1in");
			const auto vw = should_box_of(html, "vw", 1000);
			should::equal(100, vw.width, "10vw of a 1000px viewport");
			should::equal(90, vw.height, "10vh of an 896px viewport");
		});

		// calc() dropped a parenthesised sub-expression and resolved em at 16px whatever the font.
		t.register_test("Style: calc() nests and resolves em against the element's font", []
		{
			const std::string html =
				"<html><body><div style='width:1000px'><div id='half' style='width:calc((100% - 20px) / 2)'></div>"
				"<div id='em' style='font-size:20px;width:calc(2em + 10px)'></div>"
				"<div id='size' style='font-size:calc(0.5em + 4px)'><span id='text' style='display:inline-block'>"
				"MMMM</span></div></div></body></html>";
			should::equal(490, should_box_of(html, "half").width, "parentheses");
			should::equal(50, should_box_of(html, "em").width, "em of a 20px font");
			const auto small = should_box_of(html, "text");
			const auto reference = should_box_of("<html><body><div style='font-size:12px'><span id='text' "
			                                     "style='display:inline-block'>MMMM</span></div></body></html>",
			                                     "text");
			should::equal(reference.width, small.width, "font-size calc() of the parent's 16px");
		});

		// A stylesheet that arrives late cascades in the place its <link> has in the document, not in the order
		// the network happened to deliver it.
		t.register_test("Style: stylesheets cascade in document order", []
		{
			silent_view view;
			const auto doc = document::create_from_bytes(view, "https://example.invalid/",
			                                             "<html><body><div id='t' class='a'></div></body></html>",
			                                             "text/html");
			doc->add_stylesheet(".a{width:20px;height:5px}", "", "", 3);
			doc->add_stylesheet(".a{width:10px;height:5px}", "", "", 2);
			doc->client_pos(position(0, 0, 1000, 896));
			doc->render(1000);
			should::equal(20, box_width(element_with_id(doc->root(), "t")), "the later sheet wins");
		});

		// A heading laid out as a block, then made inline by a stylesheet that arrived later, kept its block's box:
		// Wikipedia's headings stretched every live page past the window by the width of the first layout.
		t.register_test("Layout: an element restyled inline keeps no box from before", []
		{
			silent_view view;
			const auto doc = document::create_from_bytes(
				view, "https://example.invalid/",
				"<html><head><style>@media (min-width:900px){h2{display:inline}}</style></head><body>"
				"<div id='d'><h2 id='h'>Heading</h2></div></body></html>",
				"text/html");
			doc->client_pos(position(0, 0, 800, 896));
			doc->render(800);
			should::EqualTrue(box_width(element_with_id(doc->root(), "h")) > 500, "a block first");
			doc->client_pos(position(0, 0, 950, 896));
			doc->render(950);
			should::equal(0, box_width(element_with_id(doc->root(), "h")), "no box of its own when inline");
			should::equal(950, doc->width(), "the page no wider than its viewport");
		});

		// A selector with a pseudo-class that named ::before styled the element itself, so every navbox cell floated
		// out of its table: MediaWiki floats `.mw-collapsible:not(.mw-made-collapsible) th:before` right.
		t.register_test("Style: a selector naming ::before styles that box, not its element", []
		{
			const std::string html =
				"<html><head><style>.c:not(.made) th:before{float:right}</style></head><body>"
				"<table class='c' style='width:300px'><tr><th id='t'>Group</th><td id='u'>List</td></tr></table>"
				"</body></html>";
			should::EqualTrue(should_box_of(html, "t").width > 0, "the cell keeps its column");
			should::EqualTrue(should_box_of(html, "u").x > should_box_of(html, "t").x, "the next cell beside it");
		});

		// A double-quoted string lost its quotes and so its text, an escape became one byte, and a ::before with no
		// content was still generated, as a box no browser draws.
		t.register_test("Style: generated content", []
		{
			const std::string html = "<html><head><style>#a::before{content:\"[\\201C\" attr(title) '\\a0'}"
									 "#b::before{float:left;width:10px;height:10px}</style></head>"
									 "<body><p id='a' title='x'>y</p><p id='b'>z</p></body></html>";
			should_check_element(html, "a", [](element& el)
			{
				should::equal(std::string("::before"), el.get_child(0)->get_tag_name(), "generated");
				should::equal(std::string("[\xE2\x80\x9C"
				                          "x\xC2\xA0"),
				              el.get_child(0)->get_text(), "its text");
			});
			should_check_element(html, "b", [](element& el)
			{ should::EqualTrue(el.get_child(0)->get_tag_name() != "::before", "nothing without content"); });
		});

		// Wikipedia's external links pad their right for an icon; every word of `<a><i>a title</i></a>` was given
		// that padding, spreading the citations' titles across the line.
		t.register_test("Layout: an inline box's padding follows its last word only", []
		{
			const std::string html =
				"<html><body><p><a href='#' style='padding-right:40px'><i>"
				"<span id='a' style='display:inline-block'>one</span> <span id='b' style='display:inline-block'>two</span>"
				"</i></a></p></body></html>";
			const auto a = should_box_of(html, "a");
			should::EqualTrue(should_box_of(html, "b").x - a.right() < 20, "one space between the words");
		});

		// A line broke between any two words, so `<a>tubers</a>.` could leave its full stop, and `[3]` its closing
		// bracket, alone at the start of the next line; a nowrap span broke at its spaces too. A table as narrow
		// as it can be shows each cell's narrowest width: its longest run that no break may split.
		t.register_test("Layout: a line breaks only where a space or an ideograph allows", []
		{
			const auto narrowest = [](const std::string& cell)
			{
				return should_box_of("<html><body><table style='width:1px'><tr><td id='c'>" + cell +
				                         "</td></tr></table></body></html>",
				                     "c")
				    .width;
			};
			should::EqualTrue(narrowest("<span>bbbb</span>.") > narrowest("<span>bbbb</span> ."),
			                  "the stop keeps its word");
			should::EqualTrue(narrowest("<span style='white-space:nowrap'>4 June</span>") > narrowest("4 June"),
			                  "a nowrap span is one run");
			should::equal(narrowest("\xE6\x97\xA5"), narrowest("\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5"),
			              "ideographs still break");
		});

		// Each element's computed style is resolved once, from the declarations that won; a sibling styled by the
		// same ones under the same parent shares it rather than resolving every property again.
		t.register_test("Style: siblings styled alike share a computed style", []
		{
			silent_view view;
			const auto doc = document::create_from_bytes(
				view, "https://example.invalid/",
				"<html><head><style>li{color:#f00;margin:2px}.x{color:#00f}</style></head><body><ul>"
				"<li id='a'>1</li><li id='b'>2</li><li id='c' class='x'>3</li><li id='d' style='margin:1px'>4</li>"
				"</ul></body></html>",
				"text/html");
			doc->client_pos(position(0, 0, 800, 896));
			doc->render(800);
			const auto* a = element_with_id(doc->root(), "a");
			const auto* b = element_with_id(doc->root(), "b");
			const auto* c = element_with_id(doc->root(), "c");
			const auto* d = element_with_id(doc->root(), "d");
			should::EqualTrue(&a->computed() == &b->computed(), "the same rules, one style");
			should::EqualTrue(&b->computed() != &c->computed(), "another rule, another style");
			should::EqualTrue(&c->computed() != &d->computed(), "a style attribute is the element's own");
			should::equal(255, static_cast<int>(c->computed().inherited.color.blue), "the class's colour");
			should::equal(1, d->computed().margins.left.calc_percent(0), "the attribute's margin");
		});

		// The cascade added to what the last one left: a declaration whose media query stopped matching stayed.
		t.register_test("Style: a restyle forgets rules that stopped applying", []
		{
			silent_view view;
			const auto doc = document::create_from_bytes(
				view, "https://example.invalid/",
				"<html><head><style>#t{width:10px;height:10px}@media (min-width:900px){#t{width:50px}}</style>"
				"</head><body><div id='t'></div></body></html>",
				"text/html");
			const auto width_at = [&](const int viewport)
			{
				doc->client_pos(position(0, 0, viewport, 896));
				doc->render(viewport);
				return box_width(element_with_id(doc->root(), "t"));
			};
			should::equal(50, width_at(1000), "wide");
			should::equal(10, width_at(800), "narrow again");
		});

		// :is() and :where() were not read, so every rule using them was dropped: Wikipedia's red links, styled
		// a:where(.new), were blue.
		t.register_test("Style: :is() and :where() match any compound selector they list", []
		{
			const std::string html =
				"<html><head><style>.a{width:10px}div:where(.a){width:50px}:is(.x,.a){height:7px}"
				"p:where(.b, .c){width:20px;height:3px;margin:0}</style></head><body><div id='t' class='a'></div>"
				"<p id='p' class='c'></p></body></html>";
			const auto box = should_box_of(html, "t");
			should::equal(7, box.height, ":is() matched by its second argument");
			should::equal(10, box.width, ":where() adds nothing to the specificity");
			should::equal(20, should_box_of(html, "p").width, ":where() matched");
		});

		// A combinator is only a combinator between two compounds; whitespace
		// around it must not change which compound is the subject.
		t.register_test("Style: spaced combinators bind the same as tight ones", []
		{
			const std::string spaced = "<html><head><style>p{margin:0;height:5px}div > p{height:40px}</style></head>"
									   "<body><div><p id='t'></p></div><p id='u'></p></body></html>";
			should::equal(40, should_box_of(spaced, "t").height, "child of div matches");
			should::equal(5, should_box_of(spaced, "u").height, "sibling of div does not");

			const std::string sibling = "<html><head><style>p{margin:0;height:5px}#a + p{height:40px}</style></head>"
										"<body><p id='a'></p><p id='b'></p><p id='c'></p></body></html>";
			should::equal(40, should_box_of(sibling, "b").height, "adjacent sibling matches");
			should::equal(5, should_box_of(sibling, "c").height, "next-but-one does not");
		});

		// The cascade weighs origin before specificity. The user-agent sheet's
		// "ul ul" and "a:link" used to beat an author's plainer "ul" and "a", so
		// nested lists lost their margins and links kept the default blue underline.
		t.register_test("Style: author rules outrank the user-agent sheet", []
		{
			const auto page = [](const char* extra)
			{
				return std::string("<html><head><style>body{margin:0}ul{margin:20px 0;padding:0}li{display:block}") +
				       extra + "</style></head><body><ul id='outer'><li>a<ul><li>b</li></ul></li></ul></body></html>";
			};
			should::equal(should_box_of(page("ul ul{margin:20px 0}"), "outer").height,
			              should_box_of(page(""), "outer").height, "nested list keeps the author margin");

			should_check_element("<html><head><style>a{color:#123456;text-decoration:none}</style></head>"
			                     "<body><a id='t' href='page.html'>link</a></body></html>",
			                     "t", [](element& el)
			{
				const auto& style = el.computed().inherited;
				should::equal(0x12, style.color.red, "author link red");
				should::equal(0x34, style.color.green, "author link green");
				should::equal(0x56, style.color.blue, "author link blue");
				should::equal("none", style.text_decoration, "author link decoration");
			});
		});

		// The relative keywords scale the parent's size; they used to resolve to
		// the document default, so <small> inside 16px text was 16px.
		t.register_test("Style: smaller and larger scale the parent font size", []
		{
			const auto width_of = [](const char* parent, const char* own)
			{
				return should_box_of(std::string("<html><body><div style='font-size:") + parent +
				                         "'><span id='t' style='display:inline-block;font-size:" + own +
				                         "'>MMMMMMMMMM</span></div></body></html>",
				                     "t")
				    .width;
			};
			should::equal(width_of("30px", "25px"), width_of("30px", "smaller"), "smaller than 30px");
			should::equal(width_of("10px", "12px"), width_of("10px", "larger"), "larger than 10px");
		});

		// A legacy bgcolor colours its cell, and any CSS rule still wins over it.
		t.register_test("Style: bgcolor attribute sets the background", []
		{
			const auto expect_background =
				[](const char* style, const char* bgcolor, const int red, const int green, const int blue)
			{
				should_check_element(std::string("<html><head><style>") + style +
				                         "</style></head><body><table><tr><td id='t' bgcolor='" + bgcolor +
				                         "'>x</td></tr></table></body></html>",
				                     "t", [&](element& el)
				{
					const auto* bg = el.box()->get_background(true);
					should::EqualTrue(bg != nullptr, "cell has a background");
					should::equal(red, bg->m_color.red, "background red");
					should::equal(green, bg->m_color.green, "background green");
					should::equal(blue, bg->m_color.blue, "background blue");
				});
			};
			expect_background("", "#ff6600", 0xff, 0x66, 0x00);
			expect_background("", "f6f6ef", 0xf6, 0xf6, 0xef);
			expect_background("#t{background-color:#000080}", "#ff6600", 0x00, 0x00, 0x80);
		});

		// A masked background shows only through its mask, which is not drawn. Wikipedia's icons are their text
		// colour cut to a mask's shape; without the mask they were solid black squares.
		t.register_test("Paint: a masked icon paints no background", []
		{
			should_check_element("<html><head><style>.icon{display:inline-block;width:20px;height:20px;"
			                     "background-color:#202122;mask-image:url(menu.svg)}</style></head>"
			                     "<body><span id='t' class='icon'></span></body></html>",
			                     "t", [](element& el)
			{
				const auto* bg = el.box()->get_background(true);
				should::EqualTrue(!bg || bg->m_color.alpha == 0, "no background colour");
			});
		});

		// Once data: URLs loaded, the frame standing in for an SVG covered Wikipedia's search box: its icon is an SVG
		// background. A stand-in sizes an <img>; as a background it would only hide what it decorates.
		t.register_test("Paint: a stand-in for a picture paints no background", []
		{
			struct test_image final : image
			{
				bool is_stand_in = false;
				explicit test_image(const bool stand_in) : is_stand_in(stand_in) {}
				webvis::size dimensions() const override { return {20, 20}; }
				bool stand_in() const override { return is_stand_in; }
			};

			// The current host, but for images: a stand-in for an SVG and a picture for anything else, handed over
			// when the test delivers them, as the UI thread would.
			struct image_host final : host
			{
				host& inner;
				std::vector<std::function<void()>> arrivals;

				explicit image_host(host& h) : inner(h) {}
				font_handle create_font(const font_desc& desc, font_metrics* metrics) override
				{
					return inner.create_font(desc, metrics);
				}
				void destroy_font(const font_handle font) override { inner.destroy_font(font); }
				int text_width(const font_handle font, const std::string_view text) override
				{
					return inner.text_width(font, text);
				}
				void load_resource(resource_kind, const std::string& url,
				                   std::function<void(resource_result)> done) override
				{
					arrivals.emplace_back([url, done = std::move(done)]
					{
						resource_result result;
						result.ok = true;
						result.image = std::make_shared<test_image>(url.ends_with(".svg"));
						done(result);
					});
				}
				webvis::size screen_size() override { return inner.screen_size(); }
				int screen_dpi() override { return inner.screen_dpi(); }
				std::string resolve_url(const std::string_view base, const std::string_view rel) override
				{
					return inner.resolve_url(base, rel);
				}
				bool transcode_to_utf8(const std::string_view bytes, const std::string_view charset,
				                       std::string& out) override
				{
					return inner.transcode_to_utf8(bytes, charset, out);
				}
			};

			struct restore_host
			{
				host* previous = current_host();
				~restore_host() { set_host(previous); }
			} restore;
			// A document outlives its test - the UI queue, never pumped here, holds it - and so must the host it was
			// made with.
			auto& images = *new image_host(*restore.previous);
			set_host(&images);

			silent_view view;
			const auto doc = document::create_from_bytes(
				view, "https://example.invalid/",
				"<html><body style='margin:0'><div style='height:20px;background-image:url(icon.svg)'></div>"
				"<div style='height:20px;background-image:url(icon.png)'></div><img src='frame.svg'></body></html>",
				"text/html");
			const position client(0, 0, 400, 300);
			doc->client_pos(client);
			doc->render(400);
			auto arrivals = std::move(images.arrivals);
			for (const auto& arrive : arrivals) arrive();
			doc->render(400);

			recording_device device;
			renderer painter(device, client);
			doc->draw(painter, 0, 0, &client);
			const auto drawn_between = [&](const int top, const int bottom)
			{
				return static_cast<int>(std::ranges::count_if(device.images, [&](const position& p)
				{ return p.y >= top && p.y < bottom; }));
			};
			should::equal(3, static_cast<int>(arrivals.size()), "every image asked for");
			should::equal(0, drawn_between(0, 20), "a stand-in is no background");
			should::EqualTrue(drawn_between(20, 40) > 0, "a picture is");
			should::equal(1, drawn_between(40, 300), "and an <img> shows its stand-in");
		});

		// In-page links land on the element a fragment names.
		t.register_test("Layout: a fragment finds its element by id or name", []
		{
			silent_view view;
			const auto doc = document::create_from_bytes(
				view, "https://example.invalid/",
				"<html><body style='margin:0'><div style='height:300px'></div>"
				"<h2 id='sec' style='margin:10px 0;border-top:2px solid'>Section</h2>"
				"<p><a name='old'>old style</a></p><div style='display:none'><p id='hidden'>x</p></div>"
				"</body></html>",
				"text/html");
			doc->client_pos(position(0, 0, 1000, 896));
			doc->render(1000);
			should::equal(310, doc->anchor_top("sec"), "id names the border box top");
			should::EqualTrue(doc->anchor_top("old") > 310, "name on an anchor");
			should::equal(-1, doc->anchor_top("hidden"), "nothing to show");
			should::equal(-1, doc->anchor_top("missing"), "unknown fragment");
		});

		// The element sizes a bullet to a third of its font. Painting used to inset
		// that box again, shrinking the disc of an 18px item to a 2px dot.
		t.register_test("Paint: list bullet keeps the size layout gave it", []
		{
			const auto device = should_paint("<html><body><ul style='font-size:18px'><li>item</li></ul></body></html>");
			should::equal(1, static_cast<int>(device.discs.size()), "one bullet");
			should::equal(6, device.discs.front().width, "bullet width");
			should::equal(6, device.discs.front().height, "bullet height");
		});

		// An ordered list drew no numbers at all: Wikipedia's references were a column of unnumbered notes.
		t.register_test("Paint: an ordered list numbers its items", []
		{
			const auto device = should_paint(
				"<html><body><ol start='3'><li>a</li><li value='10'>b</li><li>c</li></ol>"
				"<ol style='list-style-type:upper-roman'><li>d</li><li>e</li></ol>"
				"<ol style='list-style-type:lower-alpha' reversed><li>f</li><li>g</li></ol></body></html>");
			const auto drew = [&](const std::string& marker)
			{
				return std::ranges::find(device.texts, marker) != device.texts.end();
			};
			should::EqualTrue(drew("3. ") && drew("10. ") && drew("11. "), "start and value");
			should::EqualTrue(drew("I. ") && drew("II. "), "upper-roman");
			should::EqualTrue(drew("b. ") && drew("a. "), "reversed lower-alpha");
		});

		// Paint is recorded once a layout and replayed for each draw: scrolled, everything moves but a fixed box,
		// and what is out of the area drawn is not drawn.
		t.register_test("Paint: a display list replays at the page's scroll", []
		{
			silent_view view;
			const auto doc = document::create_from_bytes(
				view, "https://example.invalid/",
				"<html><body style='margin:0'><p style='margin:0;position:fixed;top:0'>fixed</p>"
				"<div style='height:100px'></div><p style='margin:0'>flowing</p><div style='height:900px'></div>"
				"<p style='margin:0'>below</p></body></html>",
				"text/html");
			const position client(0, 0, 400, 300);
			doc->client_pos(client);
			doc->render(400);

			const auto paint = [&](const int scroll)
			{
				recording_device device;
				renderer r(device, client);
				doc->draw(r, 0, -scroll, &client);
				return device;
			};
			const auto top = paint(0);
			const auto scrolled = paint(40);
			should::equal(100, top.text_at.at("flowing").y, "in place");
			should::equal(60, scrolled.text_at.at("flowing").y, "moved up by the scroll");
			should::equal(top.text_at.at("fixed").y, scrolled.text_at.at("fixed").y, "a fixed box stays put");
			should::EqualTrue(!top.text_at.contains("below"), "nothing drawn below the area");
			should::EqualTrue(paint(900).text_at.contains("below"), "until it is scrolled into it");
			should::EqualTrue(doc->paint_list().size() > 0, "recorded once");
		});
	}

	std::unique_ptr<element> parser::create_element(const std::string_view tag_name)
	{
		std::unique_ptr<element> newTag;

		if (!newTag)
		{
			if (is_equal(tag_name, "br"))
			{
				newTag = std::make_unique<element>(m_doc, el_break);
			}
			else if (is_equal(tag_name, "p"))
			{
				newTag = std::make_unique<element>(m_doc, el_para);
			}
			else if (is_equal(tag_name, "img") || is_equal(tag_name, "video"))
			{
				// A video is not played: it shows its poster frame, as a picture.
				newTag = std::make_unique<element>(m_doc, el_image);
			}
			else if (is_equal(tag_name, "table"))
			{
				newTag = std::make_unique<element>(m_doc, el_table);
			}
			else if (is_equal(tag_name, "td") || is_equal(tag_name, "th"))
			{
				newTag = std::make_unique<element>(m_doc, el_td);
			}
			else if (is_equal(tag_name, "link"))
			{
				newTag = std::make_unique<element>(m_doc, el_link);
			}
			else if (is_equal(tag_name, "title"))
			{
				newTag = std::make_unique<element>(m_doc, el_title);
			}
			else if (is_equal(tag_name, "a"))
			{
				newTag = std::make_unique<element>(m_doc, el_anchor);
			}
			else if (is_equal(tag_name, "tr"))
			{
				newTag = std::make_unique<element>(m_doc, el_tr);
			}
			else if (is_equal(tag_name, "style"))
			{
				newTag = std::make_unique<element>(m_doc, el_style);
			}
			else if (is_equal(tag_name, "base"))
			{
				newTag = std::make_unique<element>(m_doc, el_base);
			}
			else if (is_equal(tag_name, "body"))
			{
				newTag = std::make_unique<element>(m_doc, el_body);
			}
			else if (is_equal(tag_name, "div"))
			{
				newTag = std::make_unique<element>(m_doc, el_div);
			}
			else if (is_equal(tag_name, "script"))
			{
				newTag = std::make_unique<element>(m_doc, el_script);
			}
			else if (is_equal(tag_name, "font"))
			{
				newTag = std::make_unique<element>(m_doc, el_font);
			}
			else if (is_equal(tag_name, "svg"))
			{
				newTag = std::make_unique<element>(m_doc, el_svg);
			}
			else
			{
				newTag = std::make_unique<element>(m_doc, el_html);
			}
		}

		if (newTag)
		{
			newTag->set_tag_name(tag_name);
		}

		return newTag;
	}

	void parser::parse_tag_start(const std::string_view tag_name)
	{
		parse_pop_void_element();

		// We add the html(root) element before parsing
		if (is_equal(tag_name, "html"))
		{
			return;
		}

		auto el = create_element(tag_name);

		if (el)
		{
			if (!m_parse_stack.empty() && m_parse_stack.back()->get_tag_name() == "html")
			{
				// if last element is root we have to add head or body
				if (!value_in_list(tag_name, "head;body"))
				{
					parse_push_element(create_element("body"));
				}
			}

			parse_close_omitted_end(tag_name);
			parse_open_omitted_start(tag_name);
			parse_push_element(std::move(el));
		}
	}

	void parser::parse_tag_end(const std::string_view tag_name)
	{
		if (!m_parse_stack.empty())
		{
			if (m_parse_stack.back()->get_tag_name() == tag_name)
			{
				parse_pop_element();
			}
			else
			{
				auto stop_tag = "";

				for (int i = 0; m_stop_tags[i].tags; i++)
				{
					if (value_in_list(tag_name, m_stop_tags[i].tags))
					{
						stop_tag = m_stop_tags[i].stop_parent;
						break;
					}
				}
				parse_pop_element(tag_name, stop_tag);
			}
		}
	}

	void parser::parse_push_element(std::unique_ptr<element> el)
	{
		if (!m_parse_stack.empty())
		{
			const auto raw = el.get();

			if (auto refused = m_parse_stack.back()->append_child(std::move(el)))
			{
				m_detached.push_back(std::move(refused));
			}

			m_parse_stack.push_back(raw);
		}
	}

	void parser::parse_attribute(const std::string_view attr_name, const std::string_view attr_value)
	{
		if (!m_parse_stack.empty())
		{
			m_parse_stack.back()->set_attr(attr_name, attr_value);
		}
	}

	void parser::parse_word(const std::string_view val)
	{
		if (m_parse_stack.empty()) return;

		if (m_parse_stack.back()->get_tag_name() == "html")
		{
			parse_push_element(create_element("body"));
		}

		parse_pop_void_element();

		if (!m_parse_stack.empty())
		{
			m_parse_stack.back()->append_text(val);
		}
	}

	void parser::parse_space(const std::string_view val)
	{
		parse_pop_void_element();
		if (!m_parse_stack.empty())
		{
			m_parse_stack.back()->append_space(val);
		}
	}

	void parser::parse_comment_start()
	{
		parse_pop_void_element();
		parse_push_element(std::make_unique<element>(m_doc, el_comment));
	}

	void parser::parse_comment_end()
	{
		parse_pop_element();
	}

	void parser::parse_cdata_start()
	{
		parse_pop_void_element();
		parse_push_element(std::make_unique<element>(m_doc, el_cdata));
	}

	void parser::parse_cdata_end()
	{
		parse_pop_element();
	}

	void parser::parse_data(const std::string_view val)
	{
		if (!m_parse_stack.empty())
		{
			m_parse_stack.back()->set_data(val);
		}
	}

	bool parser::parse_pop_element()
	{
		if (!m_parse_stack.empty())
		{
			m_parse_stack.pop_back();
			return true;
		}
		return false;
	}

	bool parser::parse_pop_element(const std::string_view tag, const char* stop_tags)
	{
		bool found = false;
		for (auto iel = m_parse_stack.rbegin(); iel != m_parse_stack.rend(); ++iel)
		{
			if ((*iel)->get_tag_name() == tag)
			{
				found = true;
				break;
			}
			if (value_in_list((*iel)->get_tag_name(), stop_tags)) break;
		}

		if (!found) return false;

		while (found)
		{
			if (m_parse_stack.back()->get_tag_name() == tag)
			{
				found = false;
			}
			parse_pop_element();
		}
		return true;
	}

	void parser::parse_pop_void_element()
	{
		if (!m_parse_stack.empty())
		{
			if (value_in_list(m_parse_stack.back()->get_tag_name(), void_elements))
			{
				parse_pop_element();
			}
		}
	}

	void parser::parse_pop_to_parent(const char* parents, const char* stop_parent)
	{
		std::vector<element*>::size_type parent = 0;
		bool found = false;
		auto p = split_string(parents, ';');

		for (int i = static_cast<int>(m_parse_stack.size()) - 1; i >= 0 && !found; i--)
		{
			if (std::find(p.begin(), p.end(), m_parse_stack[i]->get_tag_name()) != p.end())
			{
				found = true;
				parent = i;
				break;
			}
			if (m_parse_stack[i]->get_tag_name() == stop_parent)
			{
				break;
			}
		}
		if (found)
		{
			m_parse_stack.erase(m_parse_stack.begin() + parent + 1, m_parse_stack.end());
		}
		else
		{
			parse_tag_start(p.front());
		}
	}

	void parser::parse_close_omitted_end(const std::string_view tag)
	{
		if (m_parse_stack.empty()) return;

		for (int i = 0; m_omitted_end_tags[i].tag; i++)
		{
			if (m_parse_stack.back()->get_tag_name() == m_omitted_end_tags[i].tag)
			{
				if (value_in_list(tag, m_omitted_end_tags[i].followed_tags))
				{
					parse_pop_element();
					break;
				}
			}
		}
	}

	void parser::parse_open_omitted_start(const std::string_view tag)
	{
		if (is_equal(tag, "col"))
		{
			if (m_parse_stack.back()->get_tag_name() != "colgroup")
			{
				parse_tag_start("colgroup");
			}
		}
		else if (is_equal(tag, "tr"))
		{
			if (m_parse_stack.back()->get_tag_name() != "tbody" && m_parse_stack.back()->get_tag_name() != "thead" &&
			    m_parse_stack.back()->get_tag_name() != "tfoot")
			{
				parse_tag_start("tbody");
			}
		}
	}

	document::document(view_host& v) : m_view(v), m_host(*current_host()), m_over_element(nullptr)
	{
	}

	document::~document()
	{
		clear();

		std::lock_guard lock(m_fonts_mutex);
		for (auto& [key, fi] : m_fonts)
		{
			if (fi.font)
			{
				m_host.destroy_font(fi.font);
				fi.font = 0;
			}
		}
	}

	void document::clear()
	{
		m_display_list.clear();
		m_layout_root.reset();
		m_root.reset();
		m_over_element = nullptr;

		m_styles.clear();
		m_fixed_boxes.clear();
		m_media_lists.clear();
		m_images.clear();
	}

	void document::load_master_stylesheet(const std::string& text)
	{
		auto media_list = media_query_list::create_from_string("screen");
		m_styles.parse_user_agent_stylesheet(text, *this, media_list);
	}

	static void parse_stream(html_scanner& sc, parser& par)
	{
		token_type t;

		while ((t = sc.get_token()) != TT_EOF && !par.is_stack_empty())
		{
			switch (t)
			{
			case TT_CDATA_START: par.parse_cdata_start(); break;
			case TT_CDATA_END: par.parse_cdata_end(); break;
			case TT_COMMENT_START: par.parse_comment_start(); break;
			case TT_COMMENT_END: par.parse_comment_end(); break;
			case TT_DATA: par.parse_data(sc.get_value()); break;
			case TT_TAG_START:
				// Markup declarations we do not model arrive here as "!name".
				if (!sc.get_tag_name().empty() && sc.get_tag_name().front() != '!')
				{
					par.parse_tag_start(sc.get_tag_name());
				}
				break;
			case TT_TAG_END_EMPTY:
			case TT_TAG_END: par.parse_tag_end(sc.get_tag_name()); break;
			case TT_ATTR: par.parse_attribute(sc.get_attr_name(), sc.get_value()); break;
			case TT_WORD: par.parse_word(sc.get_value()); break;
			case TT_SPACE: par.parse_space(sc.get_value()); break;
			default: break;
			}
		}
	}

	std::shared_ptr<document> document::create_from_bytes(view_host& view, const std::string& url,
	                                                      const std::string_view bytes,
	                                                      const std::string_view content_type)
	{
		auto doc = std::make_shared<document>(view);

		doc->set_base_url(url);
		doc->m_source = decode_to_utf8(bytes, content_type);

		view.diagnostic(std::format("HTML parse started: {} ({} bytes)", url, doc->m_source.size()));

		parser par(*doc);
		html_scanner sc(doc->m_source);
		const auto started = std::chrono::steady_clock::now();
		parse_stream(sc, par);

		view.diagnostic(std::format(
			"HTML parse completed: {} us, stylesheets included",
			std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count()));

		doc->load_master_stylesheet(std::string(master_stylesheet()));
		doc->set_root(par.release_root());

		return doc;
	}

	void document::set_root(std::unique_ptr<element> r)
	{
		m_display_list.clear();
		m_layout_root.reset();
		m_root = std::move(r);
		m_styles_dirty = true;
		m_layout_tree_dirty = true;
		auto pThis = shared_from_this();
		dispatch_to_ui([pThis]() { pThis->m_view.layout(); });
	}

	void document::update_styles(element* root_el)
	{
		const auto t0 = std::chrono::steady_clock::now();
		if (root_el)
		{
			root_el->parse_attributes();
		}
		m_styles.sort_selectors();

		get_media_features(m_media);
		update_media_lists(m_media);

		if (root_el)
		{
			const auto t1 = std::chrono::steady_clock::now();
			root_el->apply_stylesheet(m_styles);
			const auto t2 = std::chrono::steady_clock::now();
			m_style_counts = {};
			m_style_cache.clear();
			root_el->parse_styles();
			const auto t3 = std::chrono::steady_clock::now();
			build_layout_tree();
			const auto t4 = std::chrono::steady_clock::now();
			const auto us = [](const auto from, const auto to)
			{
				return std::chrono::duration_cast<std::chrono::microseconds>(to - from).count();
			};
			m_view.diagnostic(std::format(
				"ATTRIBUTES {} us, MATCH {} us, PARSE_STYLES {} us ({} styles computed, {} shared), BOXES {} us",
				us(t0, t1), us(t1, t2), us(t2, t3), m_style_counts.computed, m_style_counts.shared, us(t3, t4)));
		}
	}

	void document::build_layout_tree()
	{
		m_layout_tree_dirty = false;
		m_display_list.clear();
		m_display_list_dirty = true;
		m_layout_root.reset();
		m_anonymous_styles.clear();
		if (m_root) m_layout_root = layout_box::build(*m_root);
	}

	void document::restyled(element& el)
	{
		m_display_list_dirty = true;
		if (m_layout_tree_dirty || !m_layout_root) return;
		switch (layout_box::apply_restyle(el))
		{
		case style_change::boxes: m_layout_tree_dirty = true; break;
		case style_change::layout: m_layout_needed = true; break;
		default: break;
		}
	}

	element* document::element_at(const int x, const int y, const int client_x, const int client_y)
	{
		if (!m_layout_root) return nullptr;
		const auto* box = m_layout_root->get_element_by_point(x, y, client_x, client_y);
		return box ? box->event_target() : nullptr;
	}

	void document::update_styles_if_needed()
	{
		if (!m_root) return;

		// A viewport that crosses a breakpoint changes which rules apply.
		media_features features;
		get_media_features(features);
		if (features != m_media)
		{
			m_media = features;
			if (update_media_lists(features)) m_styles_dirty = true;
		}

		if (!m_styles_dirty) return;
		m_styles_dirty = false;
		update_styles(m_root.get());
	}

	void document::add_stylesheet(const std::string& text, const std::string& baseurl, const std::string& media,
	                              const int sheet)
	{
		auto media_list = media_query_list::create_from_string(media);
		m_styles.parse_stylesheet(text, baseurl, *this, media_list, sheet);
	}

	// Stylesheets often land in a burst. Restyling per arrival costs a full cascade
	// each time, so the next layout restyles once for all that arrived before it.
	void document::request_restyle()
	{
		m_styles_dirty = true;
		m_view.layout();
	}

	font_handle document::add_font(const std::string& name_in, int size, const std::string& weight,
	                               const std::string& style, const std::string& decoration, font_metrics* fm)
	{
		font_handle ret = 0;
		auto name = name_in;

		if (name.empty() || is_equal(name.c_str(), "inherit"))
		{
			name = get_default_font_name();
		}

		if (!size)
		{
			size = get_default_font_size();
		}

		const auto key = std::format("{}:{}:{}:{}:{}", name, size, weight, style, decoration);

		{
			std::lock_guard lock(m_fonts_mutex);
			const auto it = m_fonts.find(key);
			if (it != m_fonts.end())
			{
				if (fm) *fm = it->second.metrics;
				return it->second.font;
			}
		}

		{
			const auto fs = static_cast<font_style>(value_index(style, font_style_strings, font_style_normal));

			int fw = value_index(weight, font_weight_strings, -1);
			if (fw >= 0)
			{
				switch (fw)
				{
				case font_weight_bold: fw = 700; break;
				case font_weight_bolder: fw = 600; break;
				case font_weight_lighter: fw = 300; break;
				default: fw = fw >= font_weight_100 ? (fw - font_weight_100 + 1) * 100 : 400; break;
				}
			}
			else
			{
				fw = safe_stoi(weight, 400);
				if (fw < 100)
				{
					fw = 400;
				}
			}

			unsigned int decor = 0;

			if (!decoration.empty())
			{
				const auto tokens = split_string(decoration);

				for (const auto& tok : tokens)
				{
					if (is_equal(tok.c_str(), "underline"))
					{
						decor |= font_decoration_underline;
					}
					else if (is_equal(tok.c_str(), "line-through"))
					{
						decor |= font_decoration_linethrough;
					}
					else if (is_equal(tok.c_str(), "overline"))
					{
						decor |= font_decoration_overline;
					}
				}
			}

			font_item fi = {};

			// The whole family list goes to the host, which knows which of them this machine has.
			std::string families;
			for (auto family : split_string(name, ','))
			{
				trim(family);
				if (family.size() >= 2 && (family.front() == '"' || family.front() == '\'') &&
				    family.back() == family.front())
					family = family.substr(1, family.size() - 2);
				trim(family);
				if (family.empty()) continue;
				if (!families.empty()) families += ',';
				families += family;
			}

			font_desc def;
			def.face = families.empty() ? get_default_font_name() : families;
			def.size = size;
			def.weight = fw;
			def.italic = fs == font_style_italic;
			def.underline = (decor & font_decoration_underline) != 0;
			def.strikeout = (decor & font_decoration_linethrough) != 0;

			font_metrics m{};
			fi.font = m_host.create_font(def, &m);

			fi.metrics.height = m.height;
			fi.metrics.x_height = m.x_height;
			fi.metrics.ascent = m.ascent;
			fi.metrics.descent = m.descent;
			fi.metrics.draw_spaces = true;

			{
				std::lock_guard lock(m_fonts_mutex);
				// Another thread may have created the same font while the lock was
				// released; keep the existing entry and drop the duplicate handle.
				const auto it = m_fonts.find(key);
				if (it != m_fonts.end())
				{
					if (fi.font) m_host.destroy_font(fi.font);
					fi = it->second;
				}
				else
				{
					m_fonts[key] = fi;
				}
			}
			ret = fi.font;

			if (fm)
			{
				*fm = fi.metrics;
			}
		}
		return ret;
	}

	font_handle document::get_font(const std::string& name_in, int size, const std::string& weight,
	                               const std::string& style, const std::string& decoration, font_metrics* fm)
	{
		auto name = name_in;

		if (name.empty() || is_equal(name, "inherit"))
		{
			name = get_default_font_name();
		}

		if (!size)
		{
			size = get_default_font_size();
		}

		const auto key = std::format("{}:{}:{}:{}:{}", name, size, weight, style, decoration);

		{
			std::lock_guard lock(m_fonts_mutex);
			const auto el = m_fonts.find(key);
			if (el != m_fonts.end())
			{
				if (fm) *fm = el->second.metrics;
				return el->second.font;
			}
		}

		return add_font(name, size, weight, style, decoration, fm);
	}

	int document::render(const int max_width, const render_type rt)
	{
		update_styles_if_needed();
		if (m_layout_tree_dirty) build_layout_tree();
		m_layout_counts = {};
		m_display_list_dirty = true;
		m_layout_needed = false;
		m_last_render_width = max_width;

		const auto started = std::chrono::steady_clock::now();
		int ret = 0;
		if (m_layout_root)
		{
			if (rt == render_fixed_only)
			{
				m_fixed_boxes.clear();
				m_layout_root->render_positioned(rt);
			}
			else
			{
				ret = m_layout_root->render(0, 0, max_width);
				if (m_layout_root->fetch_positioned())
				{
					m_fixed_boxes.clear();
					m_layout_root->render_positioned(rt);
				}
				m_size.width = 0;
				m_size.height = 0;
				m_layout_root->calc_document_size(m_size);
			}
		}
		m_view.diagnostic(std::format(
			"RENDER {} us ({} boxes laid out, {} put back)",
			std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count(),
			m_layout_counts.laid_out, m_layout_counts.reused));
		return ret;
	}

	void document::draw(renderer& renderer, const int x, const int y, const position* clip)
	{
		if ((m_layout_needed || m_layout_tree_dirty) && m_last_render_width > 0) render(m_last_render_width);
		if (!m_layout_root) return;
		if (m_display_list_dirty) record_display_list();
		m_display_list.replay(renderer, x, y, clip);
	}

	void document::record_display_list()
	{
		m_display_list_dirty = false;
		m_display_list.clear();
		if (!m_layout_root) return;

		const auto started = std::chrono::steady_clock::now();
		const auto& everything = display_list::everything();
		m_layout_root->draw(m_display_list, 0, 0, &everything);
		m_layout_root->draw_stacking_context(m_display_list, 0, 0, &everything, true);
		m_view.diagnostic(std::format(
			"PAINT LIST {} us ({} items)",
			std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - started).count(),
			m_display_list.size()));
	}

	int document::cvt_units(const std::string& str, const int fontSize, bool* is_percent /*= 0*/) const
	{
		if (str.empty()) return 0;

		css_length val;
		val.fromString(str);

		if (is_percent && val.units() == css_units_percentage && !val.is_predefined())
		{
			*is_percent = true;
		}
		return cvt_units(val, fontSize);
	}

	int document::cvt_units(css_length& val, const int fontSize, const int size) const
	{
		if (val.is_predefined())
		{
			return 0;
		}
		const float viewport_width = static_cast<float>(m_client_pos.width);
		const float viewport_height = static_cast<float>(m_client_pos.height);
		if (val.is_calc())
		{
			// calc() keeps its own percentage and fixed parts and never sets m_units,
			// so the switch below would read a value that was never stored. Its
			// font- and viewport-relative terms are folded into the fixed part here.
			val.resolve_calc(static_cast<float>(fontSize), static_cast<float>(get_default_font_size()), viewport_width,
			                 viewport_height);
			return val.calc_percent(size);
		}
		int ret = 0;
		switch (val.units())
		{
		case css_units_percentage: ret = val.calc_percent(size); break;
		case css_units_em:
			ret = round_f(val.val() * fontSize);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_ex:
			ret = round_f(val.val() * fontSize / 2.0f);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_rem:
			ret = round_f(val.val() * get_default_font_size());
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_vw:
			ret = round_f(val.val() * viewport_width / 100.0f);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_vh:
			ret = round_f(val.val() * viewport_height / 100.0f);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_vmin:
			ret = round_f(val.val() * std::min(viewport_width, viewport_height) / 100.0f);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_vmax:
			ret = round_f(val.val() * std::max(viewport_width, viewport_height) / 100.0f);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_pt:
			ret = pt_to_px(val.val());
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_pc:
			ret = pt_to_px(val.val() * 12);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_in:
			ret = pt_to_px(val.val() * 72);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_cm:
			ret = pt_to_px(val.val() * 72 / 2.54f);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		case css_units_mm:
			ret = pt_to_px(val.val() * 72 / 25.4f);
			val.set_value(static_cast<float>(ret), css_units_px);
			break;
		default: ret = static_cast<int>(val.val()); break;
		}
		return ret;
	}

	int document::width() const
	{
		return m_size.width;
	}

	int document::height() const
	{
		return m_size.height;
	}

	// Walks the laid-out tree and reports structure plus geometry that no correct
	// layout should produce. Uses box geometry only, so it needs no window and is
	// reproducible whenever the layout is.
	// What the cascade declared for the element a box belongs to, as the diagnostics show it.
	static std::string declared_value(const layout_box* box, const prop_id id, const bool inherited = false,
	                                  const std::string_view def = {})
	{
		const auto* el = box->get_element();
		return el ? el->get_style_property(id, inherited, def) : std::string(def);
	}

	layout_stats document::analyse_layout(std::vector<std::string>* samples) const
	{
		layout_stats st;
		if (!m_layout_root) return st;

		constexpr int max_samples = 12;
		const int viewport = m_client_pos.width;

		const auto note = [&](const std::string& what, const layout_box* el, const int x, const int y)
		{
			if (!samples || static_cast<int>(samples->size()) >= max_samples) return;
			samples->push_back(std::format("{}: <{} id='{}' class='{}'> x={} y={} {}x{} display={}", what, el->tag(),
			                               el->attr("id"), el->attr("class"), x, y, el->width(), el->height(),
			                               declared_value(el, prop_id::display)));
		};

		std::function<void(const layout_box*, int, int, int, bool)> visit =
			[&](const layout_box* el, const int parent_x, const int parent_y, const int depth,
		        const bool ancestors_visible)
		{
			const int x = parent_x + el->left();
			const int y = parent_y + el->top();

			st.max_depth = std::max(st.max_depth, depth);

			// Geometry inside a hidden subtree is never painted, so judging it
			// produces only false positives.
			const bool visible = ancestors_visible && el->is_visible();

			if (ancestors_visible && !visible) ++st.hidden_subtrees;

			if (el->is_text_node())
			{
				++st.text_nodes;

				if (visible && el->width() > 0 && el->height() <= 0 && !el->is_break() &&
				    ++st.zero_area_text <= max_samples)
				{
					note("zero-height text", el, x, y);
				}

				if (visible)
				{
					const int right = x + el->width();
					st.right_edge = std::max(st.right_edge, right);
					const bool parent_is_root = el->parent() && !el->parent()->parent();
					const bool parent_fits = parent_is_root ||
					                         parent_x + (el->parent() ? el->parent()->width() : 0) <= viewport;

					if (right > viewport && parent_fits)
					{
						++st.overflow_x;
						note("overflows viewport", el, x, y);
					}

					if (x < 0 && parent_x >= 0)
					{
						++st.negative_x;
						note("starts left of origin", el, x, y);
					}
				}
			}
			else
			{
				++st.elements;

				if (el->tag() == "img")
				{
					++st.images;
					// Only width is judged: height comes from the bitmap's aspect
					// ratio, and headless runs never receive one.
					if (visible && el->width() <= 0)
					{
						++st.unsized_image;
						note("unsized image", el, x, y);
					}
				}

				if (visible)
				{
					const int right = x + el->width();
					if (el->parent()) st.right_edge = std::max(st.right_edge, right);

					if (el->width() < 0 || el->height() < 0)
					{
						++st.negative_size;
						note("negative size", el, x, y);
					}

					// Only report the outermost offender: a wide ancestor makes
					// every descendant overflow too, which buries the cause.
					const bool parent_is_root = el->parent() && !el->parent()->parent();
					const bool parent_fits = parent_is_root ||
					                         parent_x + (el->parent() ? el->parent()->width() : 0) <= viewport;

					if (el->parent() && right > viewport && parent_fits)
					{
						++st.overflow_x;
						note("overflows viewport", el, x, y);
					}

					if (x < 0 && parent_x >= 0)
					{
						++st.negative_x;
						note("starts left of origin", el, x, y);
					}
				}
			}

			const int content_x = x + el->content_margins_left();
			const int content_y = y + el->content_margins_top();
			for (size_t i = 0; i < el->get_children_count(); ++i)
				visit(el->get_child(static_cast<int>(i)), content_x, content_y, depth + 1, visible);
		};

		visit(m_layout_root.get(), 0, 0, 0, true);

		// What display: none hides generates no box, so its elements are counted instead.
		std::function<void(const element*)> count_hidden = [&](const element* el)
		{
			for (size_t i = 0; i < el->get_children_count(); ++i)
			{
				const auto* child = el->get_child(static_cast<int>(i));
				if (child->is_text_node()) continue;
				if (child->get_display() == display_none) ++st.hidden_subtrees;
				else count_hidden(child);
			}
		};
		if (m_root) count_hidden(m_root.get());
		return st;
	}

	// Indented box tree in document coordinates. Whitespace-only text is skipped
	// because it carries no geometry worth reading.
	std::vector<std::string> document::dump_boxes(const int max_depth) const
	{
		std::vector<std::string> lines;
		if (!m_layout_root) return lines;

		std::function<void(const layout_box*, int, int, int)> visit =
			[&](const layout_box* el, const int parent_x, const int parent_y, const int depth)
		{
			const int x = parent_x + el->left();
			const int y = parent_y + el->top();

			if (depth <= max_depth)
			{
				const auto text = el->is_text_node() ? std::string(el->text()) : std::string();
				const bool blank = el->is_text_node() && text.find_first_not_of(" \t\r\n") == std::string::npos;

				if (!blank)
				{
					std::string label;

					if (el->is_text_node())
					{
						auto t = text.substr(0, 40);
						std::replace(t.begin(), t.end(), '\n', ' ');
						label = std::format("\"{}\"", t);
					}
					else
					{
						label = "<" + el->tag();
						const auto id = el->attr("id");
						const auto cls = el->attr("class");
						if (!id.empty()) label += std::format(" id={}", id);
						if (!cls.empty()) label += std::format(" class={}", cls.substr(0, 40));
						label += ">";
					}

					lines.push_back(
						std::format("{}{} [{},{} {}x{}] {}", std::string(depth * 2, ' '), label, x, y, el->width(),
					                el->height(),
					                el->is_text_node() ? std::string() : declared_value(el, prop_id::display)));
				}
			}

			const int content_x = x + el->content_margins_left();
			const int content_y = y + el->content_margins_top();
			for (size_t i = 0; i < el->get_children_count(); ++i)
				visit(el->get_child(static_cast<int>(i)), content_x, content_y, depth + 1);
		};

		visit(m_layout_root.get(), 0, 0, 0);
		return lines;
	}

	namespace
	{
		void append_json_string(std::string& out, const std::string_view value)
		{
			out.push_back('"');
			for (const unsigned char c : value)
			{
				switch (c)
				{
				case '"': out += "\\\""; break;
				case '\\': out += "\\\\"; break;
				case '\b': out += "\\b"; break;
				case '\f': out += "\\f"; break;
				case '\n': out += "\\n"; break;
				case '\r': out += "\\r"; break;
				case '\t': out += "\\t"; break;
				default:
					if (c < 0x20) out += std::format("\\u{:04x}", c);
					else out.push_back(static_cast<char>(c));
					break;
				}
			}
			out.push_back('"');
		}

		std::string_view indexed_value(const std::string_view values, const int index)
		{
			size_t start = 0;
			for (int current = 0; current < index; ++current)
			{
				start = values.find(';', start);
				if (start == std::string_view::npos) return {};
				++start;
			}
			const auto end = values.find(';', start);
			return values.substr(start, end == std::string_view::npos ? end : end - start);
		}

		void append_edges(std::string& out, const margins& edges)
		{
			out += std::format("{{\"top\":{},\"right\":{},\"bottom\":{},\"left\":{}}}", edges.top, edges.right,
			                   edges.bottom, edges.left);
		}
	}

	std::string document::dump_layout_json() const
	{
		std::string out = std::format("{{\"source\":\"potato\",\"viewport\":{{\"width\":{},\"height\":{},"
		                              "\"devicePixelRatio\":1,\"scrollX\":0,\"scrollY\":0}},"
		                              "\"document\":{{\"width\":{},\"height\":{}}},\"probes\":[",
		                              m_client_pos.width, m_client_pos.height, width(), height());
		bool first = true;

		std::function<void(const layout_box*, int, int)> visit =
			[&](const layout_box* el, const int parent_x, const int parent_y)
		{
			const int outer_x = parent_x + el->left();
			const int outer_y = parent_y + el->top();
			const auto key = el->attr("data-probe");

			if (!key.empty())
			{
				if (!first) out.push_back(',');
				first = false;
				out += "{\"key\":";
				append_json_string(out, key);
				out += ",\"tag\":";
				append_json_string(out, el->tag());
				out += std::format(",\"rect\":{{\"x\":{},\"y\":{},\"width\":{},\"height\":{}}},\"display\":",
				                   outer_x + el->margin_left(), outer_y + el->margin_top(),
				                   el->width() - el->margin_left() - el->margin_right(),
				                   el->height() - el->margin_top() - el->margin_bottom());
				append_json_string(out, indexed_value(style_display_strings, static_cast<int>(el->get_display())));
				out += ",\"position\":";
				append_json_string(out, indexed_value(element_position_strings,
				                                      static_cast<int>(el->get_element_position())));
				out += ",\"boxSizing\":";
				append_json_string(out, declared_value(el, prop_id::box_sizing, false, "content-box"));
				out += ",\"overflowX\":";
				append_json_string(out, indexed_value(overflow_strings, static_cast<int>(el->get_overflow())));
				out += ",\"overflowY\":";
				append_json_string(out, indexed_value(overflow_strings, static_cast<int>(el->get_overflow())));
				out += ",\"margin\":";
				append_edges(out, el->get_margins());
				out += ",\"padding\":";
				append_edges(out, el->get_paddings());
				out += ",\"border\":";
				append_edges(out, el->get_borders());
				out += ",\"fontFamily\":";
				append_json_string(out, declared_value(el, prop_id::font_family, true));
				out += std::format(",\"fontSize\":{},\"lineHeight\":{}}}", el->get_font_size(), el->line_height());
			}

			const int content_x = outer_x + el->content_margins_left();
			const int content_y = outer_y + el->content_margins_top();
			for (size_t i = 0; i < el->get_children_count(); ++i)
				visit(el->get_child(static_cast<int>(i)), content_x, content_y);
		};

		if (m_layout_root) visit(m_layout_root.get(), 0, 0);
		out += "]}";
		return out;
	}

	void document::diagnose_layout() const
	{
		std::vector<std::string> samples;
		const auto st = analyse_layout(&samples);

		m_view.diagnostic(std::format("Nodes: {} elements, {} text, {} images, depth {}; right edge {} (viewport {})",
		                              st.elements, st.text_nodes, st.images, st.max_depth, st.right_edge,
		                              m_client_pos.width));

		if (st.overflow_x || st.negative_x || st.zero_area_text || st.unsized_image || st.negative_size)
		{
			m_view.diagnostic(std::format(
				"Anomalies: {} overflow-x, {} negative-x, {} zero-height-text, {} unsized-image, {} negative-size",
				st.overflow_x, st.negative_x, st.zero_area_text, st.unsized_image, st.negative_size));

			for (const auto& s : samples) m_view.diagnostic("  " + s);
		}
	}

	bool document::on_mouse_over(const int x, const int y, const int client_x, const int client_y,
	                             position::vector& redraw_boxes)
	{
		if (!m_root)
		{
			return false;
		}

		element* over_el = element_at(x, y, client_x, client_y);

		bool state_was_changed = false;

		if (over_el != m_over_element)
		{
			if (m_over_element)
			{
				if (m_over_element->on_mouse_leave())
				{
					state_was_changed = true;
				}
			}
			m_over_element = over_el;
			if (m_over_element)
			{
				if (m_over_element->on_mouse_over())
				{
					state_was_changed = true;
				}
			}
		}

		std::string cursor = "auto";

		if (m_over_element)
		{
			cursor = m_over_element->get_cursor();
		}

		set_cursor(cursor);

		if (state_was_changed)
		{
			return m_root->find_styles_changes(redraw_boxes);
		}

		return false;
	}

	bool document::on_mouse_leave(position::vector& redraw_boxes)
	{
		if (!m_root)
		{
			return false;
		}
		if (m_over_element)
		{
			if (m_over_element->on_mouse_leave())
			{
				return m_root->find_styles_changes(redraw_boxes);
			}
		}
		return false;
	}

	int document::anchor_top(const std::string_view name) const
	{
		if (!m_layout_root || name.empty()) return -1;

		int found = -1;

		// A child's box is relative to its parent's content box, as in dump_boxes.
		std::function<bool(const layout_box*, int)> visit = [&](const layout_box* el, const int parent_content_y)
		{
			if (el->get_display() == display_none) return false;

			const int top = parent_content_y + el->top();

			if (!el->is_text_node() && (el->attr("id") == name || (el->tag() == "a" && el->attr("name") == name)))
			{
				found = top + el->margin_top();
				return true;
			}

			const int content_y = top + el->content_margins_top();

			for (size_t i = 0; i < el->get_children_count(); ++i)
				if (visit(el->get_child(static_cast<int>(i)), content_y)) return true;

			return false;
		};

		visit(m_layout_root.get(), 0);
		return found;
	}

	position document::link_box(const std::string_view text) const
	{
		if (!m_layout_root || text.empty()) return {};

		position found;
		// A child's box is relative to its parent's content box, as in dump_boxes.
		std::function<bool(const layout_box*, int, int, const layout_box*)> visit =
			[&](const layout_box* el, const int parent_x, const int parent_y, const layout_box* link)
		{
			if (!el->is_visible() && !el->is_text_node()) return false;

			const int x = parent_x + el->left();
			const int y = parent_y + el->top();

			if (link && el->is_text_node() && !el->is_white_space() && el->width() > 0)
			{
				found = position(x, y, el->width(), el->height());
				return true;
			}

			if (!link && el->tag() == "a" && !el->attr("href").empty() &&
			    el->get_element()->get_text().find(text) != std::string::npos)
				link = el;

			for (size_t i = 0; i < el->get_children_count(); ++i)
				if (visit(el->get_child(static_cast<int>(i)), x + el->content_margins_left(),
				          y + el->content_margins_top(), link))
					return true;

			return false;
		};

		visit(m_layout_root.get(), 0, 0, nullptr);
		return found;
	}

	std::vector<std::vector<position>> document::find_text(const std::string_view needle)
	{
		std::vector<std::vector<position>> result;
		if (!m_layout_root || needle.empty()) return result;

		// The page's text in reading order, each word and space with where it was laid out and where it starts in
		// the text.
		struct run
		{
			layout_box* box = nullptr;
			position pos;
			size_t start = 0;
			size_t length = 0;
		};
		std::vector<run> runs;
		std::string text;

		std::function<void(layout_box*, int, int)> visit = [&](layout_box* el, const int parent_x, const int parent_y)
		{
			if (!el->is_visible() && !el->is_text_node()) return;
			// A box that hides what overflows it, with no room to show any, as pages hide the labels they keep for
			// screen readers, shows nothing to find.
			if (!el->is_text_node() && el->computed().overflow > overflow_visible &&
			    (el->width() - el->content_margins_left() - el->content_margins_right() <= 1 ||
			     el->height() - el->content_margins_top() - el->content_margins_bottom() <= 1))
				return;
			const int x = parent_x + el->left();
			const int y = parent_y + el->top();

			if (el->is_text_node())
			{
				if (el->width() <= 0) return;
				const position pos(x, y, el->width(), el->height());
				if (el->is_white_space())
				{
					if (text.empty() || text.back() == ' ' || text.back() == '\n') return;
					runs.push_back({el, pos, text.size(), 1});
					text += ' ';
					return;
				}
				// A word below the last with no space between them starts another block of text.
				if (!runs.empty() && text.back() != ' ' && pos.y >= runs.back().pos.bottom()) text += '\n';
				const auto word = el->text();
				runs.push_back({el, pos, text.size(), word.size()});
				text += word;
				return;
			}

			for (size_t i = 0; i < el->get_children_count(); ++i)
				visit(el->get_child(static_cast<int>(i)), x + el->content_margins_left(),
				      y + el->content_margins_top());
		};
		visit(m_layout_root.get(), 0, 0);

		const auto lower = [](std::string_view s)
		{
			std::string out(s);
			for (auto& c : out)
				if (c >= 'A' && c <= 'Z') c = static_cast<char>(c - 'A' + 'a');
			return out;
		};
		const auto haystack = lower(text);
		const auto wanted = lower(needle);

		size_t next_run = 0;
		for (auto at = haystack.find(wanted); at != std::string::npos; at = haystack.find(wanted, at + wanted.size()))
		{
			const auto end = at + wanted.size();
			std::vector<position> boxes;
			while (next_run < runs.size() && runs[next_run].start + runs[next_run].length <= at) ++next_run;

			for (auto i = next_run; i < runs.size() && runs[i].start < end; ++i)
			{
				const auto& r = runs[i];
				const auto from = std::max(at, r.start) - r.start;
				const auto to = std::min(end, r.start + r.length) - r.start;
				if (from >= to) continue;

				auto box = r.pos;
				// Part of a word: as far across as the text before it, as wide as the part.
				if (!r.box->is_white_space() && (from > 0 || to < r.length))
				{
					const auto word = r.box->text();
					const auto font = r.box->get_font();
					const auto before = from > 0 ? text_width(word.substr(0, from), font) : 0;
					const auto through = text_width(word.substr(0, to), font);
					box.x += before;
					box.width = std::max(1, through - before);
				}
				boxes.push_back(box);
			}

			if (!boxes.empty()) result.push_back(std::move(boxes));
		}

		return result;
	}

	bool document::on_lbutton_down(const int x, const int y, const int client_x, const int client_y,
	                               position::vector& redraw_boxes)
	{
		if (!m_root)
		{
			return false;
		}

		element* over_el = element_at(x, y, client_x, client_y);

		bool state_was_changed = false;

		if (over_el != m_over_element)
		{
			if (m_over_element)
			{
				if (m_over_element->on_mouse_leave())
				{
					state_was_changed = true;
				}
			}
			m_over_element = over_el;
			if (m_over_element)
			{
				if (m_over_element->on_mouse_over())
				{
					state_was_changed = true;
				}
			}
		}

		std::string cursor = "auto";

		if (m_over_element)
		{
			if (m_over_element->on_lbutton_down())
			{
				state_was_changed = true;
			}
			cursor = m_over_element->get_cursor();
		}

		set_cursor(cursor);

		if (state_was_changed)
		{
			return m_root->find_styles_changes(redraw_boxes);
		}

		return false;
	}

	bool document::on_lbutton_up(int /*x*/, int /*y*/, int /*client_x*/, int /*client_y*/,
	                             position::vector& redraw_boxes)
	{
		const auto root = m_root;
		if (!root)
		{
			return false;
		}
		if (m_over_element)
		{
			if (m_over_element->on_lbutton_up())
			{
				return root->find_styles_changes(redraw_boxes);
			}
		}
		return false;
	}

	void document::add_fixed_box(const position& pos)
	{
		m_fixed_boxes.push_back(pos);
	}

	bool document::update_media_lists(const media_features& features)
	{
		bool update_styles = false;

		for (const auto& ml : m_media_lists)
		{
			if (ml->apply_media_features(features))
			{
				update_styles = true;
			}
		}

		return update_styles;
	}

	void document::add_media_list(const std::shared_ptr<media_query_list>& list)
	{
		if (list)
		{
			if (std::find(m_media_lists.begin(), m_media_lists.end(), list) == m_media_lists.end())
			{
				m_media_lists.push_back(list);
			}
		}
	}

	void document::set_caption(const std::string& caption)
	{
		// Whitespace in a title collapses, as in its text.
		std::string title;
		for (const auto c : caption)
		{
			const bool space = c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
			if (space && (title.empty() || title.back() == ' ')) continue;
			title.push_back(space ? ' ' : c);
		}
		while (!title.empty() && title.back() == ' ') title.pop_back();

		if (title == m_caption) return;
		m_caption = title;
		m_view.title_changed(m_caption);
	}

	void document::set_base_url(const std::string& base_url)
	{
		if (!base_url.empty())
		{
			if (m_url.empty())
			{
				m_url = base_url;
				m_base_path = base_url;
			}
			else
			{
				m_base_path = m_host.resolve_url(m_url, base_url);
			}
		}
		else
		{
			// m_base_path = m_url;
		}
	}

	void document::link(const element* el)
	{
		const auto& rel = el->get_attr("rel");

		if (rel == "stylesheet")
		{
			const std::string href(el->get_attr("href"));
			if (href.empty()) return;

			const std::string media(el->get_attr("media", "all"));
			// Trigger an asynchronous CSS download. import_css already handles base path
			// resolution, parsing, and applying the rules to the live DOM.
			import_css(href, m_base_path, media, next_sheet());
		}
	}

	void document::import_css(const std::string& url, const std::string& baseurl, const std::string& media,
	                          const int sheet)
	{
		auto base_path = baseurl;

		if (base_path.empty())
		{
			base_path = m_base_path;
		}

		auto css_url = make_url(url, base_path);
		auto pThis = shared_from_this();
		m_view.resource_started("stylesheet", css_url);

		m_host.load_resource(resource_kind::stylesheet, css_url, [pThis, css_url, media, sheet](resource_result result)
		{
			if (!result.ok || result.text.empty())
			{
				pThis->m_view.resource_finished("stylesheet", css_url, false);
				return;
			}

			const auto css_text = std::move(result.text);
			pThis->m_view.diagnostic(std::format("Stylesheet downloaded: {} bytes: {}", css_text.size(), css_url));

			const auto selectors_before = pThis->m_styles.selectors().size();
			pThis->add_stylesheet(css_text, css_url, media, sheet);
			pThis->m_styles.sort_selectors();
			pThis->m_view.diagnostic(std::format("Stylesheet parsed: {} selectors added, {} total: {}",
			                                     pThis->m_styles.selectors().size() - selectors_before,
			                                     pThis->m_styles.selectors().size(), css_url));

			if (pThis->m_root)
			{
				pThis->request_restyle();
			}
			pThis->m_view.resource_finished("stylesheet", css_url, true);
		});
	}

	void document::on_anchor_click(const std::string& url, element* /*el*/)
	{
		auto full = make_url(url, m_base_path);
		view_host* view = &m_view;
		dispatch_to_ui([view, full] { view->open(full); });
	}

	void document::set_cursor(const std::string& cursor)
	{
		m_cursor = cursor;
	}

	void document::load_image(const std::string& url, const std::string& base)
	{
		auto image_url = make_url(url, base.empty() ? m_base_path : base);
		auto pThis = shared_from_this();

		if (!m_images.contains(image_url))
		{
			m_images[image_url] = nullptr; // Indicate loading
			m_view.resource_started("image", image_url);

			m_host.load_resource(resource_kind::image, image_url, [pThis, image_url](resource_result result)
			{
				if (!result.ok || !result.image)
				{
					pThis->m_view.resource_finished("image", image_url, false);
					return;
				}

				const auto dim = result.image->dimensions();
				pThis->m_view.diagnostic(std::format("Image loaded: {}x{}: {}", dim.width, dim.height, image_url));

				pThis->m_images[image_url] = std::move(result.image);
				pThis->m_display_list_dirty = true;
				if (pThis->m_layout_root) pThis->m_layout_root->image_arrived(image_url);
				pThis->m_view.resource_finished("image", image_url, true);
				pThis->m_view.layout();
			});
		}
	}

	image_ptr document::find_image(const std::string& url)
	{
		return find_image(url, m_base_path);
	}

	image_ptr document::find_image(const std::string& url, const std::string& base)
	{
		const auto found = m_images.find(image_url(url, base));
		return found != m_images.end() ? found->second : nullptr;
	}

	std::string document::image_url(const std::string& src, const std::string& base) const
	{
		return make_url(src, base.empty() ? m_base_path : base);
	}

	bool document::is_image_cached(const std::string& src, const std::string& baseurl)
	{
		const auto url = make_url(src, baseurl.empty() ? m_base_path : baseurl);
		return m_images.contains(url);
	}

	int document::text_width(const std::string_view text, const font_handle hFont)
	{
		if (const auto it = m_text_widths.find(std::pair<font_handle, std::string_view>(hFont, text));
		    it != m_text_widths.end())
			return it->second;
		const int width = m_host.text_width(hFont, text);
		m_text_widths.emplace(std::make_pair(hFont, std::string(text)), width);
		return width;
	}

	int document::pt_to_px(const float pt)
	{
		return round_f(pt * 96.0f / 72.0f);
	}

	void document::get_media_features(media_features& media) const
	{
		const auto sz = viewport_size();

		media.type = media_type_screen;
		media.width = m_client_pos.width;
		media.height = m_client_pos.height;
		media.color = 8;
		media.monochrome = 0;
		media.color_index = 0;
		// Layout is in CSS pixels, one to a device pixel.
		media.resolution = 96;
		media.device_width = sz.width;
		media.device_height = sz.height;
	}

} // namespace webvis
