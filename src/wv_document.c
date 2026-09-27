/* wv_document.c - the document: the HTML scanner and parser, the cascade's driver, layout, paint, pointer events,
   the resources a page asks for, and what a laid-out page reports of itself. */

#include "wv_internal.h"

#include <time.h>

static int64_t now_us(void)
{
	struct timespec ts;
	if (timespec_get(&ts, TIME_UTC) != TIME_UTC)
	{
		return 0;
	}
	return (int64_t)ts.tv_sec * 1000000 + (int64_t)ts.tv_nsec / 1000;
}

static const char* dup_s(dd_arena* a, dd_string s)
{
	return s.len ? wv_dup_str(a, s) : wv_empty;
}

/* A message for the view's diagnostics, formatted in scratch. */
static void diag(wv_document* doc, const char* fmt, ...)
{
	if (doc->view.diagnostic == NULL)
	{
		return;
	}
	va_list args;
	va_start(args, fmt);
	va_list again;
	va_copy(again, args);
	const int n = vsnprintf(NULL, 0, fmt, args);
	va_end(args);
	if (n >= 0)
	{
		const dd_arena_mark mark = dd_arena_save(&doc->scratch);
		char* buf = (char*)dd_arena_alloc_uninit(&doc->scratch, (size_t)n + 1, 1);
		if (buf)
		{
			vsnprintf(buf, (size_t)n + 1, fmt, again);
			doc->view.diagnostic(doc->view.ctx, dd_string_make((const uint8_t*)buf, (size_t)n));
		}
		dd_arena_restore(&doc->scratch, mark);
	}
	va_end(again);
}

/* ---- The HTML scanner -------------------------------------------------------------------------------------- */

typedef struct wv_entity
{
	const char* code;
	uint32_t cp;
} wv_entity;

/* clang-format off */
static const wv_entity g_entities[] = {
{"&quot;", 0x0022},
	{"&amp;", 0x0026},
	{"&lt;", 0x003C},
	{"&gt;", 0x003E},
	{"&apos;", 0x0027},
	{"&AMP;", 0x0026},
	{"&COPY;", 0x00A9},
	{"&GT;", 0x003E},
	{"&LT;", 0x003C},
	{"&QUOT;", 0x0022},
	{"&REG;", 0x00AE},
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

};
/* clang-format on */

static bool scan_is_ws(char c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f';
}

static char scan_lower(char c)
{
	return c >= 'A' && c <= 'Z' ? (char)(c - 'A' + 'a') : c;
}

static bool scan_is_alpha(char c)
{
	return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

static bool scan_is_alnum(char c)
{
	return scan_is_alpha(c) || (c >= '0' && c <= '9');
}

static bool at_end(const wv_scanner* sc)
{
	return sc->pos >= sc->len;
}

static char peek(const wv_scanner* sc)
{
	return sc->pos < sc->len ? sc->src[sc->pos] : '\0';
}

/* The byte length of the UTF-8 sequence at `at`. */
static size_t seq_len(const wv_scanner* sc, size_t at)
{
	const uint8_t b = (uint8_t)sc->src[at];
	const size_t n = b < 0x80 ? 1 : (b & 0xE0) == 0xC0 ? 2 : (b & 0xF0) == 0xE0 ? 3 : (b & 0xF8) == 0xF0 ? 4 : 1;
	return n < sc->len - at ? n : sc->len - at;
}

static uint32_t codepoint_at(const wv_scanner* sc, size_t at)
{
	const size_t n = seq_len(sc, at);
	const uint8_t b0 = (uint8_t)sc->src[at];
	if (n == 1)
	{
		return b0;
	}
	uint32_t cp = (uint32_t)(b0 & (0xFF >> (n + 1)));
	for (size_t i = 1; i < n; ++i)
	{
		cp = (cp << 6) | ((uint8_t)sc->src[at + i] & 0x3Fu);
	}
	return cp;
}

static void skip_ws(wv_scanner* sc)
{
	while (sc->pos < sc->len && scan_is_ws(sc->src[sc->pos]))
	{
		++sc->pos;
	}
}

static bool starts_ci(const wv_scanner* sc, size_t at, const char* with)
{
	const size_t n = strlen(with);
	if (at + n > sc->len)
	{
		return false;
	}
	for (size_t i = 0; i < n; ++i)
	{
		if (scan_lower(sc->src[at + i]) != scan_lower(with[i]))
		{
			return false;
		}
	}
	return true;
}

/* Where "</" and the current tag next start, ignoring case, from `from`; WV_NPOS when nowhere. */
static size_t find_close_tag(const wv_scanner* sc, size_t from)
{
	const char* tag = wv_scanner_tag(sc);
	const size_t n = 2 + strlen(tag);
	if (n > sc->len)
	{
		return WV_NPOS;
	}
	for (size_t i = from; i + n <= sc->len; ++i)
	{
		if (sc->src[i] != '<' || sc->src[i + 1] != '/' || !starts_ci(sc, i + 2, tag))
		{
			continue;
		}
		/* The name must end there, so "</scriptx>" does not close a script. */
		const size_t after = i + n;
		if (after >= sc->len || scan_is_ws(sc->src[after]) || sc->src[after] == '/' || sc->src[after] == '>')
		{
			return i;
		}
	}
	return WV_NPOS;
}

/* Whether the '<' at i opens an svg element that has an end tag. */
static bool opens_svg(const wv_scanner* sc, size_t i)
{
	if (i + 4 >= sc->len || !starts_ci(sc, i + 1, "svg") || (!scan_is_ws(sc->src[i + 4]) && sc->src[i + 4] != '>'))
	{
		return false;
	}
	size_t end = i + 4;
	while (end < sc->len && sc->src[end] != '>')
	{
		++end;
	}
	return sc->src[end - 1] != '/';
}

/* Where the end tag of the svg element just opened is, past those of any inside it, or WV_NPOS. */
static size_t find_svg_end(const wv_scanner* sc)
{
	uint32_t depth = 0;
	for (size_t i = sc->pos; i + 5 <= sc->len; ++i)
	{
		if (sc->src[i] != '<')
		{
			continue;
		}
		if (sc->src[i + 1] != '/')
		{
			depth += opens_svg(sc, i) ? 1 : 0;
		}
		else if (starts_ci(sc, i + 2, "svg") &&
		         (i + 5 == sc->len || scan_is_ws(sc->src[i + 5]) || sc->src[i + 5] == '>') && depth-- == 0)
		{
			return i;
		}
	}
	return WV_NPOS;
}

static size_t find_cs(const wv_scanner* sc, const char* what, size_t from)
{
	const size_t n = strlen(what);
	for (size_t i = from; i + n <= sc->len; ++i)
	{
		if (memcmp(sc->src + i, what, n) == 0)
		{
			return i;
		}
	}
	return WV_NPOS;
}

static void sb_reset(wv_sb* b)
{
	b->len = 0;
	if (b->p)
	{
		b->p[0] = 0;
	}
}

static void set_value(wv_scanner* sc, size_t start, size_t end)
{
	sc->value = sc->src + start;
	sc->value_len = end - start;
}

static void set_decoded(wv_scanner* sc)
{
	sc->value = wv_sb_str(&sc->decoded);
	sc->value_len = sc->value == wv_empty ? 0 : sc->decoded.len;
}

/* The code point of a named reference. HTML matches names exactly, case included; zero when none matches. */
static uint32_t lookup_entity(const char* name, size_t n)
{
	for (size_t i = 0; i < sizeof g_entities / sizeof g_entities[0]; i++)
	{
		/* Entries are stored as "&name;". */
		const char* code = g_entities[i].code + 1;
		if (strlen(code) == n + 1 && code[n] == ';' && memcmp(code, name, n) == 0)
		{
			return g_entities[i].cp;
		}
	}
	return 0;
}

static int hex_digit(char c)
{
	if (c >= '0' && c <= '9')
	{
		return c - '0';
	}
	if (c >= 'a' && c <= 'f')
	{
		return c - 'a' + 10;
	}
	if (c >= 'A' && c <= 'F')
	{
		return c - 'A' + 10;
	}
	return -1;
}

static int numeric_digit(char c, bool hex)
{
	if (c >= '0' && c <= '9')
	{
		return c - '0';
	}
	return hex ? hex_digit(c) : -1;
}

/* The C1 controls, U+0080 to U+009F: a numeric reference to one names the Windows-1252 character of its byte. */
static const uint16_t g_cp1252_c1[32] = {
	0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
	0x2039, 0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
	0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
};

/* The character a numeric reference names, as HTML reads it: zero, a surrogate and anything past U+10FFFF are
   U+FFFD. */
static uint32_t numeric_character(uint32_t cp)
{
	if (cp == 0 || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF))
	{
		return 0xFFFD;
	}
	if (cp >= 0x80 && cp <= 0x9F)
	{
		return g_cp1252_c1[cp - 0x80];
	}
	return cp;
}

/* pos is just past '&'. Appends the replacement to the decoded buffer, or the ampersand when it names nothing. In an
   attribute a name that '=' follows, and no ';', is an address's parameter: "?a=1&copy=2" keeps it as written. */
static bool decode_entity(wv_scanner* sc, bool in_attribute)
{
	const size_t start = sc->pos;
	if (peek(sc) == '#')
	{
		size_t p = sc->pos + 1;
		const bool hex = p < sc->len && (sc->src[p] == 'x' || sc->src[p] == 'X');
		if (hex)
		{
			++p;
		}
		/* Every digit is read, as HTML reads them; the value stops growing past U+10FFFF, which is no character. */
		uint32_t cp = 0;
		bool any = false;
		for (int d; p < sc->len && (d = numeric_digit(sc->src[p], hex)) >= 0; ++p)
		{
			cp = cp > 0x10FFFF ? cp : cp * (hex ? 16u : 10u) + (uint32_t)d;
			any = true;
		}
		if (any)
		{
			if (p < sc->len && sc->src[p] == ';')
			{
				++p;
			}
			sc->pos = p;
			wv_sb_utf8(&sc->decoded, numeric_character(cp));
			return true;
		}
	}
	else
	{
		size_t p = sc->pos;
		while (p < sc->len && scan_is_alnum(sc->src[p]))
		{
			++p;
		}
		if (p > sc->pos)
		{
			const bool parameter = in_attribute && p < sc->len && sc->src[p] == '=';
			const uint32_t cp = parameter ? 0 : lookup_entity(sc->src + sc->pos, p - sc->pos);
			if (cp)
			{
				if (p < sc->len && sc->src[p] == ';')
				{
					++p;
				}
				sc->pos = p;
				wv_sb_utf8(&sc->decoded, cp);
				return true;
			}
		}
	}
	wv_sb_addc(&sc->decoded, '&');
	sc->pos = start;
	return false;
}

static wv_token scan_tag(wv_scanner* sc);
static wv_token scan_run(wv_scanner* sc, bool markup);

static wv_token scan_text(wv_scanner* sc)
{
	if (at_end(sc))
	{
		return WV_TT_EOF;
	}
	const char c0 = sc->src[sc->pos];
	if (c0 == '<')
	{
		/* Only a letter, '/', '!' or '?' after '<' opens markup; any other '<' is text, as HTML reads it. */
		const char next = sc->pos + 1 < sc->len ? sc->src[sc->pos + 1] : '\0';
		const bool markup = scan_is_alpha(next) || next == '/' || next == '!' || next == '?';
		const size_t at = sc->pos++;
		if (!markup)
		{
			set_value(sc, at, sc->pos);
			return WV_TT_WORD;
		}
		return scan_tag(sc);
	}
	return scan_run(sc, true);
}

/* A word or a run of spaces, not at the end: a '<' ends a word where it may open markup. */
static wv_token scan_run(wv_scanner* sc, bool markup)
{
	const char c0 = sc->src[sc->pos];
	if (c0 != '&' && scan_is_ws(c0))
	{
		const size_t ws_start = sc->pos;
		skip_ws(sc);
		set_value(sc, ws_start, sc->pos);
		return WV_TT_SPACE;
	}

	/* A run of non-space text. Only its first character may be an entity - the run ends at the next '&' - so the
	   decode buffer is needed at most once a token. */
	bool decoded = false;
	if (c0 == '&')
	{
		sb_reset(&sc->decoded);
		++sc->pos;
		decode_entity(sc, false);
		decoded = true;
	}
	const size_t start = sc->pos;
	while (sc->pos < sc->len)
	{
		const char c = sc->src[sc->pos];
		if ((c == '<' && markup) || c == '&' || scan_is_ws(c))
		{
			break;
		}
		const size_t n = seq_len(sc, sc->pos);
		const uint32_t cp = n > 1 ? codepoint_at(sc, sc->pos) : (uint8_t)c;
		sc->pos += n;
		/* One token a CJK codepoint, so lines can break between them. */
		if (cp >= 0x4E00 && cp <= 0x9FCC)
		{
			break;
		}
	}
	if (decoded)
	{
		wv_sb_add(&sc->decoded, sc->src + start, sc->pos - start);
		set_decoded(sc);
	}
	else
	{
		set_value(sc, start, sc->pos);
	}
	return WV_TT_WORD;
}

/* '<' has been consumed. */
static wv_token scan_tag(wv_scanner* sc)
{
	const bool is_tail = peek(sc) == '/';
	if (is_tail)
	{
		++sc->pos;
	}
	else
	{
		if (starts_ci(sc, sc->pos, "!--"))
		{
			sc->pos += 3;
			sc->close = "-->";
			sc->end_token = WV_TT_COMMENT_END;
			sc->state = WV_SCAN_DELIMITED;
			return WV_TT_COMMENT_START;
		}
		if (starts_ci(sc, sc->pos, "![CDATA["))
		{
			sc->pos += 8;
			sc->close = "]]>";
			sc->end_token = WV_TT_CDATA_END;
			sc->state = WV_SCAN_DELIMITED;
			return WV_TT_CDATA_START;
		}
		if (starts_ci(sc, sc->pos, "!DOCTYPE"))
		{
			sc->pos += 8;
			sc->end_token = WV_TT_DOCTYPE_END;
			sc->state = WV_SCAN_MARKUP_DECL;
			return WV_TT_DOCTYPE_START;
		}
		if (starts_ci(sc, sc->pos, "!ENTITY"))
		{
			sc->pos += 7;
			sc->end_token = WV_TT_ENTITY_END;
			sc->state = WV_SCAN_MARKUP_DECL;
			return WV_TT_ENTITY_START;
		}
		if (peek(sc) == '?')
		{
			++sc->pos;
			sc->close = "?>";
			sc->end_token = WV_TT_PI_END;
			sc->state = WV_SCAN_DELIMITED;
			return WV_TT_PI_START;
		}
	}

	sb_reset(&sc->tag);
	while (!at_end(sc))
	{
		const char c = sc->src[sc->pos];
		if (scan_is_ws(c) || c == '/' || c == '>')
		{
			break;
		}
		wv_sb_addc(&sc->tag, scan_lower(c));
		++sc->pos;
	}

	if (is_tail)
	{
		while (!at_end(sc) && sc->src[sc->pos] != '>')
		{
			++sc->pos;
		}
		if (!at_end(sc))
		{
			++sc->pos;
		}
		sc->state = WV_SCAN_TEXT;
		return WV_TT_TAG_END;
	}
	sc->state = WV_SCAN_ATTRIBUTES;
	return WV_TT_TAG_START;
}

static wv_token scan_raw_text(wv_scanner* sc);
static wv_token take_raw_text(wv_scanner* sc, size_t at);
static wv_token scan_escapable_text(wv_scanner* sc);

static wv_token enter_content(wv_scanner* sc)
{
	/* Raw text elements: everything up to the matching close tag is data. */
	const char* tag = wv_scanner_tag(sc);
	if (wv_eq(tag, "script") || wv_eq(tag, "style"))
	{
		sc->state = WV_SCAN_RAW_TEXT;
		return scan_raw_text(sc);
	}
	/* An SVG's markup is kept whole, for the host to draw. Once one has no end, no other's is looked for. */
	if (wv_eq(tag, "svg") && !sc->svg_unclosed)
	{
		const size_t at = find_svg_end(sc);
		if (at != WV_NPOS)
		{
			sc->state = WV_SCAN_RAW_TEXT;
			return take_raw_text(sc, at);
		}
		sc->svg_unclosed = true;
	}
	/* Here entities are read but tags are not, up to the matching close tag. */
	if (wv_eq(tag, "title") || wv_eq(tag, "textarea"))
	{
		const size_t at = find_close_tag(sc, sc->pos);
		sc->text_end = at == WV_NPOS ? sc->len : at;
		sc->state = WV_SCAN_ESCAPABLE_TEXT;
		return scan_escapable_text(sc);
	}
	sc->state = WV_SCAN_TEXT;
	return scan_text(sc);
}

static void scan_attr_value(wv_scanner* sc)
{
	const char q = peek(sc);
	const bool quoted = q == '"' || q == '\'';
	if (quoted)
	{
		++sc->pos;
	}
	const size_t start = sc->pos;
	size_t copied = start;
	bool decoded = false;
	while (!at_end(sc))
	{
		const char c = sc->src[sc->pos];
		if (quoted ? c == q : scan_is_ws(c) || c == '>')
		{
			break;
		}
		if (c == '&')
		{
			if (!decoded)
			{
				sb_reset(&sc->decoded);
				decoded = true;
			}
			wv_sb_add(&sc->decoded, sc->src + copied, sc->pos - copied);
			++sc->pos;
			decode_entity(sc, true);
			copied = sc->pos;
			continue;
		}
		++sc->pos;
	}
	if (decoded)
	{
		wv_sb_add(&sc->decoded, sc->src + copied, sc->pos - copied);
		set_decoded(sc);
	}
	else
	{
		set_value(sc, start, sc->pos);
	}
	if (quoted && peek(sc) == q)
	{
		++sc->pos;
	}
}

static wv_token scan_attributes(wv_scanner* sc)
{
	for (;;)
	{
		skip_ws(sc);
		if (at_end(sc))
		{
			return WV_TT_EOF;
		}
		const char c = sc->src[sc->pos];
		if (c == '>')
		{
			++sc->pos;
			return enter_content(sc);
		}
		if (c == '/')
		{
			++sc->pos;
			skip_ws(sc);
			/* These hold text whatever their start tag ends in. */
			if (peek(sc) == '>' && !wv_value_in_list(wv_scanner_tag(sc), "script;style;textarea;title"))
			{
				++sc->pos;
				sc->state = WV_SCAN_TEXT;
				return WV_TT_TAG_END_EMPTY;
			}
			continue;
		}
		if (c == '=' || c == '<')
		{
			/* A stray delimiter: resync. */
			++sc->pos;
			continue;
		}

		sb_reset(&sc->attr);
		while (!at_end(sc))
		{
			const char n = sc->src[sc->pos];
			if (scan_is_ws(n) || n == '=' || n == '>' || n == '/')
			{
				break;
			}
			wv_sb_addc(&sc->attr, scan_lower(n));
			++sc->pos;
		}
		sc->value = wv_empty;
		sc->value_len = 0;

		const size_t after_name = sc->pos;
		skip_ws(sc);
		if (peek(sc) != '=')
		{
			/* A valueless attribute. */
			sc->pos = after_name;
			return WV_TT_ATTR;
		}
		++sc->pos;
		skip_ws(sc);
		scan_attr_value(sc);
		return WV_TT_ATTR;
	}
}

/* Past the close tag at `at`, whose name is the current tag's. */
static void skip_close_tag(wv_scanner* sc, size_t at)
{
	sc->pos = at + 2 + strlen(wv_scanner_tag(sc));
	while (!at_end(sc) && sc->src[sc->pos] != '>')
	{
		++sc->pos;
	}
	if (!at_end(sc))
	{
		++sc->pos;
	}
}

static wv_token scan_escapable_text(wv_scanner* sc)
{
	if (sc->pos >= sc->text_end)
	{
		if (!at_end(sc))
		{
			skip_close_tag(sc, sc->pos);
		}
		sc->state = WV_SCAN_TEXT;
		return WV_TT_TAG_END;
	}
	const size_t len = sc->len;
	sc->len = sc->text_end;
	const wv_token t = scan_run(sc, false);
	sc->len = len;
	return t;
}

static wv_token scan_raw_text(wv_scanner* sc)
{
	if (sc->got_tail)
	{
		sc->got_tail = false;
		sc->state = WV_SCAN_TEXT;
		return WV_TT_TAG_END;
	}
	return take_raw_text(sc, find_close_tag(sc, sc->pos));
}

static wv_token take_raw_text(wv_scanner* sc, size_t at)
{
	set_value(sc, sc->pos, at == WV_NPOS ? sc->len : at);
	if (at == WV_NPOS)
	{
		sc->pos = sc->len;
	}
	else
	{
		skip_close_tag(sc, at);
	}
	sc->got_tail = true;
	return WV_TT_DATA;
}

static wv_token scan_delimited(wv_scanner* sc)
{
	if (sc->got_tail)
	{
		sc->got_tail = false;
		sc->state = WV_SCAN_TEXT;
		return sc->end_token;
	}
	const size_t at = find_cs(sc, sc->close, sc->pos);
	set_value(sc, sc->pos, at == WV_NPOS ? sc->len : at);
	sc->pos = at == WV_NPOS ? sc->len : at + strlen(sc->close);
	sc->got_tail = true;
	return WV_TT_DATA;
}

static wv_token scan_markup_decl(wv_scanner* sc)
{
	if (sc->got_tail)
	{
		sc->got_tail = false;
		sc->state = WV_SCAN_TEXT;
		return sc->end_token;
	}
	const size_t start = sc->pos;
	bool in_quote = false;
	while (!at_end(sc))
	{
		const char c = sc->src[sc->pos];
		if (c == '"')
		{
			in_quote = !in_quote;
		}
		else if (c == '>' && !in_quote)
		{
			break;
		}
		++sc->pos;
	}
	set_value(sc, start, sc->pos);
	if (!at_end(sc))
	{
		++sc->pos;
	}
	sc->got_tail = true;
	return WV_TT_DATA;
}

void wv_scanner_init(wv_scanner* sc, const char* src, size_t len, dd_arena* a)
{
	memset(sc, 0, sizeof *sc);
	sc->src = src;
	sc->len = src ? len : 0;
	sc->value = wv_empty;
	sc->close = wv_empty;
	sc->state = WV_SCAN_TEXT;
	sc->end_token = WV_TT_EOF;
	wv_sb_init(&sc->decoded, a);
	wv_sb_init(&sc->tag, a);
	wv_sb_init(&sc->attr, a);
}

wv_token wv_scanner_next(wv_scanner* sc)
{
	switch (sc->state)
	{
	case WV_SCAN_TEXT: return scan_text(sc);
	case WV_SCAN_ATTRIBUTES: return scan_attributes(sc);
	case WV_SCAN_RAW_TEXT: return scan_raw_text(sc);
	case WV_SCAN_ESCAPABLE_TEXT: return scan_escapable_text(sc);
	case WV_SCAN_DELIMITED: return scan_delimited(sc);
	case WV_SCAN_MARKUP_DECL: return scan_markup_decl(sc);
	}
	return WV_TT_EOF;
}

/* ---- The HTML parser --------------------------------------------------------------------------------------- */

typedef struct wv_parser
{
	wv_document* doc;
	dd_arena* a;
	WV_VEC(wv_element*) stack;
	wv_element* root;
	/* The one body, once one has begun, and whether a head has: HTML keeps one of each. */
	wv_element* body;
	bool head_seen;
	/* The element the current start tag's attributes go to: NULL for a tag that is ignored, and for none. */
	wv_element* attr_target;
	/* A space in a table has just been read, that belongs before it if text follows. */
	bool table_space;
} wv_parser;

typedef struct tag_type
{
	const char* tag;
	wv_element_type type;
} tag_type;

static const tag_type g_tag_types[] = {
	{"br", WV_EL_BREAK},
	{"p", WV_EL_PARA},
	/* A video is not played: it shows its poster frame, as a picture. */
	{"img", WV_EL_IMAGE},
	{"video", WV_EL_IMAGE},
	{"table", WV_EL_TABLE},
	{"td", WV_EL_TD},
	{"th", WV_EL_TD},
	{"link", WV_EL_LINK},
	{"title", WV_EL_TITLE},
	{"a", WV_EL_ANCHOR},
	{"tr", WV_EL_TR},
	{"style", WV_EL_STYLE},
	{"base", WV_EL_BASE},
	{"body", WV_EL_BODY},
	{"div", WV_EL_DIV},
	{"input", WV_EL_FIELD},
	{"select", WV_EL_FIELD},
	{"script", WV_EL_SCRIPT},
	{"font", WV_EL_FONT},
	{"svg", WV_EL_SVG},
};

typedef struct stop_tags
{
	const char* tags;
	const char* stop_parent;
} stop_tags;

static const stop_tags g_stop_tags[] = {
	{"body;head", "html"},
	{"td;th;tr;tbody;thead;tfoot", "table"},
	{"table", ""},
};

typedef struct omitted_end_tags
{
	const char* tag;
	const char* followed_tags;
} omitted_end_tags;

static const omitted_end_tags g_omitted_end_tags[] = {
	{"rb", "rb;rt;rtc;rp"}, {"rt", "rb;rt;rtc;rp"},   {"rtc", "rb;rt;rtc;rp"},
	{"rp", "rb;rt;rtc;rp"}, {"optgroup", "optgroup"}, {"option", "optgroup;option"},
};

/* The start of one of tags closes the outermost of closes that is open, and what lies in it, looking no further out
   than an element in stops. */
typedef struct closing_start
{
	const char* tags;
	const char* closes;
	const char* stops;
} closing_start;

static const char g_table_scope[] = "html;table;template";
/* An item's end may be left out whatever it holds, so long as no block other than a p or div is still open in it. */
static const char g_item_scope[] =
	"address;applet;article;aside;blockquote;body;button;caption;center;dd;details;dir;dl;dt;fieldset;figcaption;"
	"figure;footer;form;h1;h2;h3;h4;h5;h6;header;hgroup;html;li;main;marquee;menu;nav;object;ol;pre;section;"
	"summary;table;tbody;td;template;tfoot;th;thead;tr;ul";

static const closing_start g_closing_starts[] = {
	{"td;th", "td;th;caption;colgroup", g_table_scope},
	{"tr", "tr;td;th;caption;colgroup", g_table_scope},
	{"tbody;thead;tfoot;caption;colgroup", "tbody;thead;tfoot;tr;td;th;caption;colgroup", g_table_scope},
	{"li", "li", g_item_scope},
	{"dt;dd", "dt;dd", g_item_scope},
};

static const char g_table_parts[] = "caption;col;colgroup;tbody;td;tfoot;th;thead;tr";
/* Where a table's own markup goes. Anything else found there goes before the table: HTML's foster parenting. */
static const char g_table_context[] = "table;tbody;tfoot;thead;tr";
static const char g_table_content[] = "caption;col;colgroup;script;style;tbody;td;template;tfoot;th;thead;tr";

static const char g_void_elements[] =
	"area;base;br;col;command;embed;hr;img;input;keygen;link;meta;param;source;track;wbr";

/* The head's content: a start tag for one of these, before any body, belongs in a head. */
static const char g_head_content[] = "base;link;meta;noscript;script;style;template;title";

/* The start of one of these closes an open p, and what lies in it, unless a table cell, table, object, button or
   template lies between them: HTML's button scope. */
static const char g_closes_paragraph[] =
	"address;article;aside;blockquote;center;details;dialog;dir;div;dl;fieldset;figcaption;figure;footer;form;h1;h2;"
	"h3;h4;h5;h6;header;hgroup;hr;listing;main;menu;nav;ol;p;pre;search;section;summary;table;ul";
static const char g_scope_stops[] = "applet;button;caption;html;marquee;object;table;td;template;th";

static wv_element* create_element(wv_parser* p, const char* tag)
{
	wv_element_type type = WV_EL_HTML;
	for (size_t i = 0; i < sizeof g_tag_types / sizeof g_tag_types[0]; i++)
	{
		if (wv_ieq(tag, g_tag_types[i].tag))
		{
			type = g_tag_types[i].type;
			break;
		}
	}
	wv_element* el = wv_element_make(p->doc, type, NULL);
	if (el)
	{
		wv_el_set_tag_name(el, tag, strlen(tag));
	}
	return el;
}

static const char* top_tag(const wv_parser* p)
{
	return p->stack.len ? WV_BACK(&p->stack)->tag : wv_empty;
}

static bool in_table_context(const wv_parser* p)
{
	return wv_value_in_list(top_tag(p), g_table_context);
}

/* Before the innermost open table, or in what opened it when that is out of the tree. */
static void foster_child(wv_parser* p, wv_element* el)
{
	uint32_t at = p->stack.len;
	while (at > 0 && !wv_eq(p->stack.p[at - 1]->tag, "table"))
	{
		--at;
	}
	wv_element* table = at > 0 ? p->stack.p[at - 1] : NULL;
	wv_element* parent = table ? table->parent : NULL;
	if (parent == NULL)
	{
		wv_el_append_child(at > 1 ? p->stack.p[at - 2] : WV_BACK(&p->stack), el);
		return;
	}
	if (!wv_el_append_child(parent, el))
	{
		return;
	}
	/* The table is the last there, or nearly. */
	wv_element** children = parent->children.p;
	for (uint32_t i = parent->children.len - 1; i > 0 && children[i] != table; i--)
	{
		children[i] = children[i - 1];
		children[i - 1] = el;
		if (children[i] == table)
		{
			break;
		}
	}
}

static void push_element(wv_parser* p, wv_element* el)
{
	if (el == NULL || p->stack.len == 0)
	{
		return;
	}
	/* A refused child stays on the stack, out of the tree, so what it holds goes nowhere too. Past WV_MAX_TREE_DEPTH
	   an element joins the deepest element allowed, as its sibling would, rather than going deeper: the cascade,
	   layout and painting recurse through the tree, and the tree's depth must not be the page's to choose. The stack
	   keeps every open element, so end tags still match. */
	if (el->tag != NULL && el->tag[0] != '\0' && in_table_context(p) && !wv_value_in_list(el->tag, g_table_content))
	{
		foster_child(p, el);
	}
	else
	{
		wv_element* parent = p->stack.len >= WV_MAX_TREE_DEPTH ? p->stack.p[WV_MAX_TREE_DEPTH - 1] : WV_BACK(&p->stack);
		wv_el_append_child(parent, el);
	}
	WV_PUSH(p->a, &p->stack, el);
}

static void pop_element(wv_parser* p)
{
	if (p->stack.len)
	{
		p->stack.len--;
	}
}

/* Pops to and including the nearest tag, unless an element in stops comes first. */
static void pop_element_to(wv_parser* p, const char* tag, const char* stops)
{
	bool found = false;
	for (uint32_t i = p->stack.len; i-- > 0;)
	{
		const char* t = p->stack.p[i]->tag;
		if (wv_eq(t, tag))
		{
			found = true;
			break;
		}
		if (wv_value_in_list(t, stops))
		{
			break;
		}
	}
	while (found)
	{
		if (wv_eq(top_tag(p), tag))
		{
			found = false;
		}
		pop_element(p);
	}
}

static void pop_void_element(wv_parser* p)
{
	if (p->stack.len && wv_value_in_list(top_tag(p), g_void_elements))
	{
		pop_element(p);
	}
}

static void close_omitted_end(wv_parser* p, const char* tag)
{
	if (p->stack.len == 0)
	{
		return;
	}
	for (size_t i = 0; i < sizeof g_closing_starts / sizeof g_closing_starts[0]; i++)
	{
		const closing_start* start = &g_closing_starts[i];
		if (!wv_value_in_list(tag, start->tags))
		{
			continue;
		}
		uint32_t len = p->stack.len;
		for (uint32_t k = p->stack.len; k-- > 0;)
		{
			const char* open = p->stack.p[k]->tag;
			if (wv_value_in_list(open, start->closes))
			{
				len = k;
			}
			if (wv_value_in_list(open, start->stops))
			{
				break;
			}
		}
		p->stack.len = len;
		return;
	}
	for (size_t i = 0; i < sizeof g_omitted_end_tags / sizeof g_omitted_end_tags[0]; i++)
	{
		if (wv_eq(top_tag(p), g_omitted_end_tags[i].tag) && wv_value_in_list(tag, g_omitted_end_tags[i].followed_tags))
		{
			pop_element(p);
			break;
		}
	}
}

/* The start of a table's part ends what was moved out of the table, and is still open: "<table><div><tr>". */
static void close_fostered(wv_parser* p)
{
	for (uint32_t i = p->stack.len; i-- > 0;)
	{
		const char* open = p->stack.p[i]->tag;
		if (wv_value_in_list(open, g_table_context))
		{
			p->stack.len = i + 1;
			return;
		}
		if (wv_value_in_list(open, "td;th;caption;colgroup;template;html"))
		{
			return;
		}
	}
}

/* HTML's close a p element: the open p in button scope of a start tag from g_closes_paragraph is closed with everything
   opened inside it. */
static void close_paragraph(wv_parser* p)
{
	/* Most often none is open, so the scope is looked at only once one is found. */
	uint32_t at = p->stack.len;
	while (at > 0 && !wv_eq(p->stack.p[at - 1]->tag, "p"))
	{
		--at;
	}
	if (at == 0)
	{
		return;
	}
	for (uint32_t i = p->stack.len; i > at; i--)
	{
		if (wv_value_in_list(p->stack.p[i - 1]->tag, g_scope_stops))
		{
			return;
		}
	}
	p->stack.len = at - 1;
}

/* Begins the body that content under the root takes. */
static void open_implicit_body(wv_parser* p)
{
	wv_element* body = create_element(p, "body");
	if (body != NULL)
	{
		push_element(p, body);
		p->body = body;
	}
}

static wv_element* parse_tag_start(wv_parser* p, const char* tag);

static void open_omitted_start(wv_parser* p, const char* tag)
{
	if (wv_ieq(tag, "col"))
	{
		if (!wv_eq(top_tag(p), "colgroup"))
		{
			parse_tag_start(p, "colgroup");
		}
	}
	else if (wv_ieq(tag, "tr"))
	{
		const char* top = top_tag(p);
		if (!wv_eq(top, "tbody") && !wv_eq(top, "thead") && !wv_eq(top, "tfoot"))
		{
			parse_tag_start(p, "tbody");
		}
	}
	else if (wv_value_in_list(tag, "td;th") && in_table_context(p) && !wv_eq(top_tag(p), "tr"))
	{
		parse_tag_start(p, "tr");
	}
}

static wv_element* parse_tag_start(wv_parser* p, const char* tag)
{
	pop_void_element(p);
	/* The root html element is made before parsing, and its attributes come with its own start tag. */
	if (wv_ieq(tag, "html"))
	{
		return p->root;
	}
	/* One body: a later body start tag adds the attributes it lacks. One head, before the body: a later one is ignored. */
	if (wv_ieq(tag, "body") && p->body != NULL)
	{
		return p->body;
	}
	if (wv_ieq(tag, "head") && (p->head_seen || p->body != NULL))
	{
		return NULL;
	}
	/* Anything but head content ends an open head, as a body begins with it. */
	if (wv_eq(top_tag(p), "head") && !wv_value_in_list(tag, g_head_content))
	{
		pop_element_to(p, "head", wv_empty);
	}
	/* Under the root, head content opens a head while no body has begun; anything else that is not a head or a body
	   opens the body. */
	if (p->stack.len && wv_eq(top_tag(p), "html") && !wv_ieq(tag, "head") && !wv_ieq(tag, "body"))
	{
		if (wv_value_in_list(tag, g_head_content) && !p->head_seen && p->body == NULL)
		{
			wv_element* head = create_element(p, "head");
			if (head != NULL)
			{
				push_element(p, head);
				p->head_seen = true;
			}
		}
		else
		{
			open_implicit_body(p);
		}
	}
	/* What a table's columns cannot hold ends them, and a table that starts among another's parts ends that one. */
	if (wv_eq(top_tag(p), "colgroup") && !wv_value_in_list(tag, "col;template"))
	{
		pop_element(p);
	}
	if (wv_ieq(tag, "table") && in_table_context(p))
	{
		pop_element_to(p, "table", wv_empty);
	}
	wv_element* el = create_element(p, tag);
	if (el == NULL)
	{
		return NULL;
	}
	/* A form around a table's rows has nothing in it, and shows nothing. */
	if (wv_ieq(tag, "form") && in_table_context(p))
	{
		return el;
	}
	if (wv_ieq(tag, "head"))
	{
		p->head_seen = true;
	}
	else if (wv_ieq(tag, "body"))
	{
		p->body = el;
	}
	if (wv_value_in_list(tag, g_closes_paragraph))
	{
		close_paragraph(p);
	}
	close_omitted_end(p, tag);
	if (wv_value_in_list(tag, g_table_parts))
	{
		close_fostered(p);
	}
	open_omitted_start(p, tag);
	push_element(p, el);
	return el;
}

static void parse_tag_end(wv_parser* p, const char* tag)
{
	if (p->stack.len == 0)
	{
		return;
	}
	/* As in HTML, an end tag for the body or the root closes nothing, so what follows still belongs to the body. */
	if (wv_eq(tag, "html") || wv_eq(tag, "body"))
	{
		return;
	}
	if (wv_eq(top_tag(p), tag))
	{
		pop_element(p);
		return;
	}
	/* Any other end tag closes nothing beyond the cell or other scope it is in: a stray </div> in a cell leaves the
	   table alone. */
	const char* stop = g_scope_stops;
	for (size_t i = 0; i < sizeof g_stop_tags / sizeof g_stop_tags[0]; i++)
	{
		if (wv_value_in_list(tag, g_stop_tags[i].tags))
		{
			stop = g_stop_tags[i].stop_parent;
			break;
		}
	}
	pop_element_to(p, tag, stop);
}

static void parse_word(wv_parser* p, const char* val, size_t n)
{
	if (p->stack.len == 0)
	{
		return;
	}
	/* A void element ends first: the text after it, in a head, still ends the head. */
	pop_void_element(p);
	/* Text ends a head, and begins the body that holds it. */
	if (wv_eq(top_tag(p), "head"))
	{
		pop_element_to(p, "head", wv_empty);
	}
	if (wv_eq(top_tag(p), "html"))
	{
		open_implicit_body(p);
	}
	if (p->stack.len == 0)
	{
		return;
	}
	if (!in_table_context(p))
	{
		wv_el_append_text(WV_BACK(&p->stack), val, n);
		return;
	}
	if (p->table_space)
	{
		p->table_space = false;
		foster_child(p, wv_el_make_text(WV_BACK(&p->stack), WV_EL_SPACE, " ", 1));
	}
	foster_child(p, wv_el_make_text(WV_BACK(&p->stack), WV_EL_TEXT, val, n));
}

static void parse_space(wv_parser* p, const char* val, size_t n)
{
	pop_void_element(p);
	if (p->stack.len)
	{
		p->table_space = in_table_context(p);
		wv_el_append_space(WV_BACK(&p->stack), val, n);
	}
}

static void parse_open(wv_parser* p, wv_element_type type)
{
	pop_void_element(p);
	push_element(p, wv_element_make(p->doc, type, NULL));
}

/* Whether el has the attribute name: wv_el_get_attr answers with the default it is given when it has none. */
static bool attr_present(const wv_element* el, const char* name)
{
	static const char absent[] = "";
	return wv_el_get_attr(el, name, absent) != absent;
}

/* Whether the open element is SVG's or MathML's, looked for only as deep as formulas nest. */
static bool takes_empty_tags(const wv_parser* p)
{
	const uint32_t deepest = 64;
	const uint32_t outermost = p->stack.len > deepest ? p->stack.len - deepest : 0;
	for (uint32_t i = p->stack.len; i-- > outermost;)
	{
		if (wv_value_in_list(p->stack.p[i]->tag, "svg;math"))
		{
			return true;
		}
	}
	return false;
}

static void parse_stream(wv_scanner* sc, wv_parser* p)
{
	for (;;)
	{
		const wv_token t = wv_scanner_next(sc);
		if (t == WV_TT_EOF || p->stack.len == 0)
		{
			break;
		}
		switch (t)
		{
		case WV_TT_CDATA_START: parse_open(p, WV_EL_CDATA); break;
		case WV_TT_COMMENT_START: parse_open(p, WV_EL_COMMENT); break;
		case WV_TT_CDATA_END:
		case WV_TT_COMMENT_END: pop_element(p); break;
		case WV_TT_DATA:
			if (p->stack.len)
			{
				wv_el_set_data(WV_BACK(&p->stack), sc->value, sc->value_len);
			}
			break;
		case WV_TT_TAG_START:
		{
			/* Markup declarations not modelled arrive as "!name". */
			const char* tag = wv_scanner_tag(sc);
			p->attr_target = NULL;
			p->table_space = false;
			if (tag[0] && tag[0] != '!')
			{
				p->attr_target = parse_tag_start(p, tag);
			}
			break;
		}
		case WV_TT_TAG_END_EMPTY:
			p->attr_target = NULL;
			/* The slash means something in SVG and MathML alone: "<div/>" opens a div. */
			if (takes_empty_tags(p))
			{
				parse_tag_end(p, wv_scanner_tag(sc));
			}
			break;
		case WV_TT_TAG_END:
			p->attr_target = NULL;
			p->table_space = false;
			parse_tag_end(p, wv_scanner_tag(sc));
			break;
		case WV_TT_ATTR:
			if (p->attr_target != NULL)
			{
				const char* name = wv_scanner_attr(sc);
				/* An attribute keeps the first value given, in one tag and where a body is begun again. */
				if (!attr_present(p->attr_target, name))
				{
					wv_el_set_attr(p->attr_target, name, strlen(name), sc->value, sc->value_len);
				}
			}
			break;
		case WV_TT_WORD: parse_word(p, sc->value, sc->value_len); break;
		case WV_TT_SPACE: parse_space(p, sc->value, sc->value_len); break;
		case WV_TT_EOF:
		case WV_TT_PI_START:
		case WV_TT_PI_END:
		case WV_TT_ENTITY_START:
		case WV_TT_ENTITY_END:
		case WV_TT_DOCTYPE_START:
		case WV_TT_DOCTYPE_END: break;
		}
	}
}

/* ---- Creating and destroying ------------------------------------------------------------------------------- */

wv_document* wv_document_create(const wv_view* view, dd_string url, dd_string bytes, dd_string content_type)
{
	const wv_host* host = wv_current_host();
	if (host == NULL || host->alloc == NULL)
	{
		return NULL;
	}
	wv_document* doc = (wv_document*)dd_alloc(host->alloc, sizeof *doc);
	if (doc == NULL)
	{
		return NULL;
	}
	memset(doc, 0, sizeof *doc);
	doc->host = host;
	if (view)
	{
		doc->view = *view;
	}
	dd_arena_init_growable(&doc->arena, host->alloc, 0);
	dd_arena_init_growable(&doc->styles, host->alloc, 0);
	dd_arena_init_growable(&doc->boxes, host->alloc, 0);
	dd_arena_init_growable(&doc->paint, host->alloc, 0);
	dd_arena_init_growable(&doc->scratch, host->alloc, 0);
	doc->display_list.arena = &doc->paint;
	doc->url = wv_empty;
	doc->base_path = wv_empty;
	doc->caption = wv_empty;
	doc->cursor = "auto";
	doc->def_color = wv_rgba(0, 0, 0, 255);
	doc->next_sheet = 1;

	const char* doc_url = dup_s(&doc->arena, url);
	wv_doc_set_base_url(doc, doc_url);

	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	const dd_string source = wv_decode_to_utf8(bytes, content_type, &doc->scratch);
	diag(doc, "HTML parse started: %s (%zu bytes)", doc_url, source.len);

	wv_parser par;
	memset(&par, 0, sizeof par);
	par.doc = doc;
	par.a = &doc->scratch;
	par.root = create_element(&par, "html");
	if (par.root)
	{
		WV_PUSH(par.a, &par.stack, par.root);
	}
	wv_scanner sc;
	wv_scanner_init(&sc, (const char*)source.p, source.len, &doc->scratch);
	const int64_t started = now_us();
	parse_stream(&sc, &par);
	diag(doc, "HTML parse completed: %lld us, stylesheets included", (long long)(now_us() - started));
	dd_arena_restore(&doc->scratch, mark);

	wv_css_parse_user_agent(&doc->css, doc, (const char*)wv_master_stylesheet().p);
	doc->root = par.root;
	doc->styles_dirty = true;
	doc->layout_tree_dirty = true;
	return doc;
}

void wv_document_destroy(wv_document* doc)
{
	if (doc == NULL)
	{
		return;
	}
	const wv_host* host = doc->host;
	if (host->cancel_resources)
	{
		host->cancel_resources(host->ctx, doc);
	}
	for (uint32_t i = 0; i < doc->images.cap; i++)
	{
		const wv_map_slot* s = &doc->images.slots[i];
		if (s->key && s->value && host->release_image)
		{
			host->release_image(host->ctx, (wv_image*)s->value);
		}
	}
	wv_doc_destroy_fonts(doc);
	dd_arena_free(&doc->scratch);
	dd_arena_free(&doc->paint);
	dd_arena_free(&doc->boxes);
	dd_arena_free(&doc->styles);
	dd_arena_free(&doc->arena);
	dd_free(host->alloc, doc, sizeof *doc);
}

/* ---- Resources --------------------------------------------------------------------------------------------- */

static const char* kind_name(wv_resource_kind kind)
{
	switch (kind)
	{
	case WV_RESOURCE_STYLESHEET: return "stylesheet";
	case WV_RESOURCE_IMAGE: return "image";
	}
	return "resource";
}

static void finished(wv_document* doc, wv_resource_kind kind, const char* url, bool ok)
{
	if (doc->view.resource_finished)
	{
		doc->view.resource_finished(doc->view.ctx, wv_s(kind_name(kind)), wv_s(url), ok);
	}
}

/* url and media live in doc->arena. */
static void request(wv_document* doc, wv_resource_kind kind, const char* url, const char* media, wv_media_list* outer,
                    uint64_t sheet)
{
	if (doc->view.resource_started)
	{
		doc->view.resource_started(doc->view.ctx, wv_s(kind_name(kind)), wv_s(url));
	}
	wv_request r;
	r.kind = kind;
	r.url = url;
	r.media = media;
	r.outer = outer;
	r.sheet = sheet;
	r.answered = false;
	const uint32_t index = doc->requests.len;
	if (doc->host->load_resource == NULL || !WV_PUSH(&doc->arena, &doc->requests, r))
	{
		finished(doc, kind, url, false);
		return;
	}
	if (!doc->host->load_resource(doc->host->ctx, doc, index, kind, wv_s(url)))
	{
		wv_document_resource_arrived(doc, index, false, (dd_string){0}, (dd_string){0}, NULL);
	}
}

static void release_image(const wv_document* doc, wv_image* image)
{
	if (image && doc->host->release_image)
	{
		doc->host->release_image(doc->host->ctx, image);
	}
}

/* Stylesheets often land in a burst. Restyling for each costs a full cascade, so the next layout restyles once for
   all that arrived before it. */
static void request_restyle(wv_document* doc)
{
	doc->styles_dirty = true;
	if (doc->view.layout)
	{
		doc->view.layout(doc->view.ctx);
	}
}

void wv_document_resource_arrived(wv_document* doc, uint32_t request_index, bool ok, dd_string url, dd_string text,
                                  wv_image* image)
{
	if (request_index >= doc->requests.len || doc->requests.p[request_index].answered)
	{
		release_image(doc, image);
		return;
	}
	/* Copied: a stylesheet's @imports grow the requests. */
	const wv_request r = doc->requests.p[request_index];
	doc->requests.p[request_index].answered = true;

	switch (r.kind)
	{
	case WV_RESOURCE_STYLESHEET:
	{
		release_image(doc, image);
		if (!ok || text.len == 0)
		{
			finished(doc, r.kind, r.url, false);
			return;
		}
		const char* css = dup_s(&doc->arena, text);
		if (css == wv_empty)
		{
			finished(doc, r.kind, r.url, false);
			return;
		}
		/* Its own relative URLs and @imports resolve against where it came from, past any redirect. */
		const char* base = url.len != 0 ? dup_s(&doc->arena, url) : r.url;
		if (base == wv_empty)
		{
			finished(doc, r.kind, r.url, false);
			return;
		}
		diag(doc, "Stylesheet downloaded: %zu bytes: %s", text.len, base);
		const uint32_t before = doc->css.selectors.len;
		wv_css_parse(&doc->css, doc, css, base, wv_media_list_parse(&doc->arena, r.media, r.outer), r.sheet);
		wv_css_sort(&doc->css, &doc->arena);
		diag(doc, "Stylesheet parsed: %u selectors added, %u total: %s", (unsigned)(doc->css.selectors.len - before),
		     (unsigned)doc->css.selectors.len, r.url);
		if (doc->root)
		{
			request_restyle(doc);
		}
		finished(doc, r.kind, r.url, true);
		return;
	}
	case WV_RESOURCE_IMAGE:
	{
		if (!ok || image == NULL)
		{
			release_image(doc, image);
			finished(doc, r.kind, r.url, false);
			return;
		}
		const wv_size dim = wv_image_size(image);
		diag(doc, "Image loaded: %dx%d: %s", dim.width, dim.height, r.url);
		void** slot = wv_map_put(&doc->images, &doc->arena, r.url, strlen(r.url));
		if (slot == NULL)
		{
			release_image(doc, image);
			finished(doc, r.kind, r.url, false);
			return;
		}
		release_image(doc, (wv_image*)*slot);
		*slot = image;
		doc->display_list_dirty = true;
		if (doc->layout_root)
		{
			wv_box_image_arrived(doc->layout_root, r.url);
		}
		finished(doc, r.kind, r.url, true);
		if (doc->view.layout)
		{
			doc->view.layout(doc->view.ctx);
		}
		return;
	}
	}
}

void wv_doc_import_css(wv_document* doc, const char* url, const char* baseurl, const char* media, wv_media_list* outer,
                       uint64_t sheet)
{
	const char* base = wv_empty_s(baseurl) ? doc->base_path : baseurl;
	const char* css_url = wv_make_url(&doc->arena, url, base);
	if (css_url == url)
	{
		css_url = wv_strdup(&doc->arena, url);
	}
	/* A sheet that imports itself, directly or through others, is not fetched again. */
	for (uint32_t i = 0; i < doc->requests.len; i++)
	{
		const wv_request* r = &doc->requests.p[i];
		if (r->kind == WV_RESOURCE_STYLESHEET && wv_sheet_holds(r->sheet, sheet) && wv_eq(r->url, css_url))
		{
			diag(doc, "Stylesheet imports itself: %s", css_url);
			return;
		}
	}
	request(doc, WV_RESOURCE_STYLESHEET, css_url, wv_strdup(&doc->arena, media), outer, sheet);
}

void wv_doc_link(wv_document* doc, const wv_element* el)
{
	if (!wv_eq(wv_el_get_attr(el, "rel", wv_empty), "stylesheet"))
	{
		return;
	}
	const char* href = wv_el_get_attr(el, "href", wv_empty);
	if (!href[0])
	{
		return;
	}
	const char* media = wv_el_get_attr(el, "media", "all");
	wv_doc_import_css(doc, href, doc->base_path, media, NULL, wv_doc_next_sheet(doc));
}

void wv_doc_load_image(wv_document* doc, const char* url, const char* base)
{
	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	const char* image_url = wv_make_url(&doc->scratch, url, wv_empty_s(base) ? doc->base_path : base);
	const bool known = wv_map_find_s(&doc->images, image_url) != NULL;
	const char* kept = known ? NULL : wv_strdup(&doc->arena, image_url);
	dd_arena_restore(&doc->scratch, mark);
	if (kept == NULL)
	{
		return;
	}
	/* Null: loading. */
	void** slot = wv_map_put(&doc->images, &doc->arena, kept, strlen(kept));
	if (slot == NULL)
	{
		return;
	}
	*slot = NULL;
	request(doc, WV_RESOURCE_IMAGE, kept, wv_empty, NULL, 0);
}

const char* wv_doc_image_url(const wv_document* doc, const char* src, const char* base, dd_arena* a)
{
	const char* url = wv_make_url(a, src, wv_empty_s(base) ? doc->base_path : base);
	return url == src ? wv_strdup(a, src) : url;
}

const wv_image* wv_doc_find_image(wv_document* doc, const char* src, const char* base)
{
	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	const char* url = wv_make_url(&doc->scratch, src, wv_empty_s(base) ? doc->base_path : base);
	void** found = wv_map_find_s(&doc->images, url);
	const wv_image* image = found ? (const wv_image*)*found : NULL;
	dd_arena_restore(&doc->scratch, mark);
	return image;
}

int wv_doc_text_width(wv_document* doc, const char* text, size_t len, wv_font font)
{
	const wv_host* host = doc->host;
	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	const size_t key_len = sizeof font + len;
	uint8_t* key = (uint8_t*)dd_arena_alloc_uninit(&doc->scratch, key_len, 1);
	if (key)
	{
		memcpy(key, &font, sizeof font);
		if (len)
		{
			memcpy(key + sizeof font, text, len);
		}
		void** found = wv_map_find(&doc->text_widths, key, key_len);
		if (found)
		{
			const int width = (int)(intptr_t)*found;
			dd_arena_restore(&doc->scratch, mark);
			return width;
		}
	}
	const int width = host->text_width ? host->text_width(host->ctx, font, dd_string_make((const uint8_t*)text, len))
	                                   : 0;
	if (key)
	{
		void** slot = wv_map_put(&doc->text_widths, &doc->arena, key, key_len);
		if (slot)
		{
			*slot = (void*)(intptr_t)width;
		}
	}
	dd_arena_restore(&doc->scratch, mark);
	return width;
}

/* ---- The DOM's side ---------------------------------------------------------------------------------------- */

void wv_doc_set_caption(wv_document* doc, const char* caption)
{
	/* Whitespace in a title collapses, as in its text. */
	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	wv_sb title;
	wv_sb_init(&title, &doc->scratch);
	for (const char* c = caption; *c; ++c)
	{
		const bool space = *c == ' ' || *c == '\t' || *c == '\n' || *c == '\r' || *c == '\f';
		if (space && (title.len == 0 || title.p[title.len - 1] == ' '))
		{
			continue;
		}
		wv_sb_addc(&title, space ? ' ' : *c);
	}
	while (title.len && title.p[title.len - 1] == ' ')
	{
		title.p[--title.len] = 0;
	}
	const char* text = wv_sb_str(&title);
	if (!wv_eq(text, doc->caption))
	{
		doc->caption = wv_strdup(&doc->arena, text);
		if (doc->view.title_changed)
		{
			doc->view.title_changed(doc->view.ctx, wv_s(doc->caption));
		}
	}
	dd_arena_restore(&doc->scratch, mark);
}

void wv_doc_add_stylesheet(wv_document* doc, const char* text, const char* baseurl, const char* media, uint64_t sheet)
{
	wv_media_list* list = wv_media_list_parse(&doc->arena, media, NULL);
	wv_css_parse(&doc->css, doc, text, baseurl, list, sheet);
}

uint64_t wv_doc_next_sheet(wv_document* doc)
{
	const int number = doc->next_sheet;
	if (number < 0xFFFF)
	{
		doc->next_sheet++;
	}
	return wv_sheet_place(number);
}

void wv_doc_set_base_url(wv_document* doc, const char* base_url)
{
	if (wv_empty_s(base_url))
	{
		return;
	}
	if (wv_empty_s(doc->url))
	{
		doc->url = wv_strdup(&doc->arena, base_url);
		doc->base_path = doc->url;
		return;
	}
	const char* resolved = wv_make_url(&doc->arena, base_url, doc->url);
	doc->base_path = resolved == base_url ? wv_strdup(&doc->arena, base_url) : resolved;
}

void wv_doc_add_media_list(wv_document* doc, wv_media_list* media)
{
	if (media == NULL)
	{
		return;
	}
	for (uint32_t i = 0; i < doc->media_lists.len; i++)
	{
		if (doc->media_lists.p[i] == media)
		{
			return;
		}
	}
	WV_PUSH(&doc->arena, &doc->media_lists, media);
}

void wv_doc_add_fixed_box(wv_document* doc, wv_pos pos)
{
	WV_PUSH(&doc->boxes, &doc->fixed_boxes, pos);
}

void wv_doc_restyled(wv_document* doc, wv_element* el)
{
	doc->display_list_dirty = true;
	if (doc->layout_tree_dirty || !doc->layout_root)
	{
		return;
	}
	switch (wv_box_apply_restyle(el))
	{
	case WV_CHANGE_BOXES: doc->layout_tree_dirty = true; break;
	case WV_CHANGE_LAYOUT: doc->layout_needed = true; break;
	case WV_CHANGE_NONE:
	case WV_CHANGE_PAINT: break;
	}
}

void wv_doc_on_anchor_click(wv_document* doc, const char* url, wv_element* el)
{
	(void)el;
	if (doc->view.open == NULL)
	{
		return;
	}
	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	doc->view.open(doc->view.ctx, wv_s(wv_make_url(&doc->scratch, url, doc->base_path)));
	dd_arena_restore(&doc->scratch, mark);
}

/* ---- The cascade ------------------------------------------------------------------------------------------- */

static void get_media_features(const wv_document* doc, wv_media_features* media)
{
	memset(media, 0, sizeof *media);
	wv_size screen = {0, 0};
	if (doc->host->screen_size)
	{
		screen = doc->host->screen_size(doc->host->ctx);
	}
	media->type = WV_MEDIA_TYPE_SCREEN;
	media->width = doc->client_pos.width;
	media->height = doc->client_pos.height;
	media->color = 8;
	media->monochrome = 0;
	media->color_index = 0;
	/* Layout is in CSS pixels, one to a device pixel. */
	media->resolution = 96;
	media->device_width = screen.width;
	media->device_height = screen.height;
}

static bool media_eq(const wv_media_features* a, const wv_media_features* b)
{
	return a->type == b->type && a->width == b->width && a->height == b->height && a->device_width == b->device_width &&
	       a->device_height == b->device_height && a->color == b->color && a->color_index == b->color_index &&
	       a->monochrome == b->monochrome && a->resolution == b->resolution;
}

static bool update_media_lists(wv_document* doc, const wv_media_features* features)
{
	bool changed = false;
	for (uint32_t i = 0; i < doc->media_lists.len; i++)
	{
		if (wv_media_list_apply(doc->media_lists.p[i], features))
		{
			changed = true;
		}
	}
	return changed;
}

/* Every element back to the initial style, so nothing reads the last cascade's once its arena is given back. */
static void forget_styles(wv_element* el)
{
	el->css = wv_computed_initial();
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		forget_styles(el->children.p[i]);
	}
}

static void build_layout_tree(wv_document* doc)
{
	doc->layout_tree_dirty = false;
	wv_list_clear(&doc->display_list);
	doc->display_list_dirty = true;
	doc->layout_root = NULL;
	memset(&doc->fixed_boxes, 0, sizeof doc->fixed_boxes);
	dd_arena_free(&doc->boxes);
	doc->empty_cells = 0;
	wv_map_clear(&doc->anonymous_styles);
	if (doc->root)
	{
		doc->layout_root = wv_box_build(doc->root);
	}
}

static void update_styles(wv_document* doc)
{
	const int64_t t0 = now_us();
	if (doc->root)
	{
		wv_el_parse_attributes(doc->root);
	}
	wv_css_sort(&doc->css, &doc->arena);
	get_media_features(doc, &doc->media);
	update_media_lists(doc, &doc->media);
	if (doc->root == NULL)
	{
		return;
	}

	const int64_t t1 = now_us();
	/* The last cascade's styles go: the boxes that use them are built again below. */
	doc->layout_root = NULL;
	dd_arena_free(&doc->styles);
	memset(&doc->style_cache, 0, sizeof doc->style_cache);
	memset(&doc->expansion, 0, sizeof doc->expansion);
	memset(&doc->anonymous_styles, 0, sizeof doc->anonymous_styles);
	forget_styles(doc->root);
	wv_ancestor_filter filter;
	memset(&filter, 0, sizeof filter);
	wv_el_apply_stylesheet(doc->root, &doc->css, &filter);
	const int64_t t2 = now_us();
	doc->style_counts.computed = 0;
	doc->style_counts.shared = 0;
	wv_el_parse_styles(doc->root);
	const int64_t t3 = now_us();
	build_layout_tree(doc);
	const int64_t t4 = now_us();
	diag(doc, "ATTRIBUTES %lld us, MATCH %lld us, PARSE_STYLES %lld us (%d styles computed, %d shared), BOXES %lld us",
	     (long long)(t1 - t0), (long long)(t2 - t1), (long long)(t3 - t2), doc->style_counts.computed,
	     doc->style_counts.shared, (long long)(t4 - t3));
}

void wv_document_update_styles(wv_document* doc)
{
	if (doc->root == NULL)
	{
		return;
	}
	/* A viewport that crosses a breakpoint changes which rules apply. */
	wv_media_features features;
	get_media_features(doc, &features);
	if (!media_eq(&features, &doc->media))
	{
		doc->media = features;
		if (update_media_lists(doc, &features))
		{
			doc->styles_dirty = true;
		}
	}
	if (!doc->styles_dirty)
	{
		return;
	}
	doc->styles_dirty = false;
	update_styles(doc);
}

/* ---- Layout and paint -------------------------------------------------------------------------------------- */

void wv_document_set_client(wv_document* doc, wv_pos client)
{
	const wv_pos old = doc->client_pos;
	if (client.x != old.x || client.y != old.y || client.width != old.width || client.height != old.height)
	{
		++doc->layout_epoch;
	}
	doc->client_pos = client;
}

wv_pos wv_document_client(const wv_document* doc)
{
	return doc->client_pos;
}

int wv_document_render(wv_document* doc, int max_width)
{
	wv_document_update_styles(doc);
	if (doc->layout_tree_dirty)
	{
		build_layout_tree(doc);
	}
	doc->layout_counts.laid_out = 0;
	doc->layout_counts.reused = 0;
	doc->display_list_dirty = true;
	doc->layout_needed = false;
	doc->last_render_width = max_width;

	const int64_t started = now_us();
	int ret = 0;
	if (doc->layout_root)
	{
		ret = wv_box_render(doc->layout_root, 0, 0, max_width, false);
		if (wv_box_fetch_positioned(doc->layout_root))
		{
			doc->fixed_boxes.len = 0;
			wv_box_render_positioned(doc->layout_root, WV_RENDER_ALL);
		}
		doc->size.width = 0;
		doc->size.height = 0;
		wv_box_calc_document_size(doc->layout_root, &doc->size, 0, 0);
	}
	diag(doc, "RENDER %lld us (%d boxes laid out, %d put back)", (long long)(now_us() - started),
	     doc->layout_counts.laid_out, doc->layout_counts.reused);
	return ret;
}

static bool record_display_list(wv_document* doc)
{
	dd_arena_free(&doc->paint);
	memset(&doc->display_list, 0, sizeof doc->display_list);
	doc->display_list.arena = &doc->paint;
	const int64_t started = now_us();
	const wv_pos* everything = wv_list_everything();
	wv_box_draw(doc->layout_root, &doc->display_list, 0, 0, everything);
	wv_box_draw_stacking_context(doc->layout_root, &doc->display_list, 0, 0, everything, true);
	if (doc->paint.failed)
	{
		diag(doc, "Paint recording stopped: out of memory.");
		return false;
	}
	doc->display_list_dirty = false;
	diag(doc, "PAINT LIST %lld us (%u items)", (long long)(now_us() - started), (unsigned)doc->display_list.items.len);
	return true;
}

void wv_document_draw(wv_document* doc, const wv_device* device, int x, int y, const wv_pos* clip)
{
	if ((doc->layout_needed || doc->layout_tree_dirty) && doc->last_render_width > 0)
	{
		wv_document_render(doc, doc->last_render_width);
	}
	if (doc->layout_root == NULL)
	{
		return;
	}
	if (doc->display_list_dirty && !record_display_list(doc))
	{
		return;
	}
	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	wv_renderer r;
	memset(&r, 0, sizeof r);
	r.dc = device;
	r.client_pos = doc->client_pos;
	r.arena = &doc->scratch;
	wv_list_replay(&doc->display_list, &r, x, y, clip);
	const bool replay_failed = doc->scratch.failed;
	dd_arena_restore(&doc->scratch, mark);
	if (replay_failed && doc->view.diagnostic != NULL)
	{
		doc->view.diagnostic(doc->view.ctx, (dd_string)DD_STR("Paint replay stopped: out of memory."));
	}
}

int wv_document_width(const wv_document* doc)
{
	return doc->size.width;
}

int wv_document_height(const wv_document* doc)
{
	return doc->size.height;
}

dd_string wv_document_url(const wv_document* doc)
{
	return wv_s(doc->url);
}

dd_string wv_document_caption(const wv_document* doc)
{
	return wv_s(doc->caption);
}

dd_string wv_document_cursor(const wv_document* doc)
{
	return wv_s(doc->cursor);
}

wv_element* wv_document_root(wv_document* doc)
{
	return doc->root;
}

wv_box* wv_document_layout_root(wv_document* doc)
{
	return doc->layout_root;
}

void wv_document_style_counts(const wv_document* doc, int* computed, int* shared)
{
	*computed = doc->style_counts.computed;
	*shared = doc->style_counts.shared;
}

void wv_document_layout_counts(const wv_document* doc, int* laid_out, int* reused)
{
	*laid_out = doc->layout_counts.laid_out;
	*reused = doc->layout_counts.reused;
}

/* ---- Pointer events ---------------------------------------------------------------------------------------- */

static wv_element* element_at(wv_document* doc, int x, int y, int client_x, int client_y)
{
	if (doc->layout_root == NULL)
	{
		return NULL;
	}
	const wv_box* box = wv_box_get_element_by_point(doc->layout_root, x, y, client_x, client_y);
	return box ? wv_box_event_target(box) : NULL;
}

static void set_cursor(wv_document* doc, const char* cursor)
{
	/* Kept in the document's arena, which only grows when the cursor changes. */
	if (!wv_eq(cursor, doc->cursor))
	{
		doc->cursor = wv_eq(cursor, "auto") ? "auto" : wv_strdup(&doc->arena, cursor);
	}
}

/* The element under the pointer, told it is left or entered; true when that changed a state styles read. */
static bool track_over(wv_document* doc, wv_element* over_el)
{
	bool changed = false;
	if (over_el != doc->over_element)
	{
		if (doc->over_element && wv_el_on_mouse_leave(doc->over_element))
		{
			changed = true;
		}
		doc->over_element = over_el;
		if (doc->over_element && wv_el_on_mouse_over(doc->over_element))
		{
			changed = true;
		}
	}
	return changed;
}

bool wv_document_mouse_over(wv_document* doc, int x, int y, int client_x, int client_y, wv_boxes* redraw)
{
	if (doc->root == NULL)
	{
		return false;
	}
	const bool changed = track_over(doc, element_at(doc, x, y, client_x, client_y));
	set_cursor(doc, doc->over_element ? wv_el_get_cursor(doc->over_element) : "auto");
	return changed ? wv_el_find_styles_changes(doc->root, redraw) : false;
}

bool wv_document_lbutton_down(wv_document* doc, int x, int y, int client_x, int client_y, wv_boxes* redraw)
{
	if (doc->root == NULL)
	{
		return false;
	}
	bool changed = track_over(doc, element_at(doc, x, y, client_x, client_y));
	const char* cursor = "auto";
	if (doc->over_element)
	{
		if (wv_el_on_lbutton_down(doc->over_element))
		{
			changed = true;
		}
		cursor = wv_el_get_cursor(doc->over_element);
	}
	set_cursor(doc, cursor);
	return changed ? wv_el_find_styles_changes(doc->root, redraw) : false;
}

bool wv_document_lbutton_up(wv_document* doc, int x, int y, int client_x, int client_y, wv_boxes* redraw)
{
	(void)x;
	(void)y;
	(void)client_x;
	(void)client_y;
	if (doc->root == NULL)
	{
		return false;
	}
	if (doc->over_element && wv_el_on_lbutton_up(doc->over_element))
	{
		return wv_el_find_styles_changes(doc->root, redraw);
	}
	return false;
}

bool wv_document_mouse_leave(wv_document* doc, wv_boxes* redraw)
{
	if (doc->root == NULL)
	{
		return false;
	}
	/* The pointer is out of the document, so the next position enters its element again and sets :hover. */
	wv_element* left = doc->over_element;
	doc->over_element = NULL;
	if (left && wv_el_on_mouse_leave(left))
	{
		return wv_el_find_styles_changes(doc->root, redraw);
	}
	return false;
}

/* ---- Finding what a page shows ----------------------------------------------------------------------------- */

static bool eq_s(const char* a, dd_string b)
{
	const size_t n = strlen(a);
	return n == b.len && (n == 0 || memcmp(a, b.p, n) == 0);
}

static size_t mem_find(const char* hay, size_t hay_len, const char* needle, size_t needle_len, size_t from)
{
	if (needle_len == 0 || needle_len > hay_len)
	{
		return WV_NPOS;
	}
	for (size_t i = from; i + needle_len <= hay_len; ++i)
	{
		if (hay[i] == needle[0] && memcmp(hay + i, needle, needle_len) == 0)
		{
			return i;
		}
	}
	return WV_NPOS;
}

/* A child's box is relative to its parent's content box, as in dump_boxes. */
static bool anchor_visit(const wv_box* b, int parent_content_y, dd_string name, int* found)
{
	if (wv_box_display(b) == WV_DISPLAY_NONE)
	{
		return false;
	}
	const int top = parent_content_y + wv_box_top(b);
	if (!wv_box_is_text(b) && (eq_s(wv_box_attr(b, "id", wv_empty), name) ||
	                           (wv_eq(wv_box_tag(b), "a") && eq_s(wv_box_attr(b, "name", wv_empty), name))))
	{
		*found = top + b->margins.top;
		return true;
	}
	const int content_y = top + wv_box_cm_top(b);
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		if (anchor_visit(b->children.p[i], content_y, name, found))
		{
			return true;
		}
	}
	return false;
}

int wv_document_anchor_top(wv_document* doc, dd_string name)
{
	if (doc->layout_root == NULL || name.len == 0)
	{
		return -1;
	}
	int found = -1;
	anchor_visit(doc->layout_root, 0, name, &found);
	return found;
}

static bool link_visit(wv_document* doc, const wv_box* b, int parent_x, int parent_y, const wv_box* link,
                       dd_string text, wv_pos* found)
{
	if (!wv_box_is_visible(b) && !wv_box_is_text(b))
	{
		return false;
	}
	const int x = parent_x + wv_box_left(b);
	const int y = parent_y + wv_box_top(b);
	if (link && wv_box_is_text(b) && !wv_box_is_white_space(b) && wv_box_width(b) > 0)
	{
		found->x = x;
		found->y = y;
		found->width = wv_box_width(b);
		found->height = wv_box_height(b);
		return true;
	}
	if (!link && b->element && wv_eq(wv_box_tag(b), "a") && wv_box_attr(b, "href", wv_empty)[0])
	{
		const dd_arena_mark mark = dd_arena_save(&doc->scratch);
		const char* all = wv_el_get_text(b->element, &doc->scratch);
		if (mem_find(all, strlen(all), (const char*)text.p, text.len, 0) != WV_NPOS)
		{
			link = b;
		}
		dd_arena_restore(&doc->scratch, mark);
	}
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		if (link_visit(doc, b->children.p[i], x + wv_box_cm_left(b), y + wv_box_cm_top(b), link, text, found))
		{
			return true;
		}
	}
	return false;
}

wv_pos wv_document_link_box(wv_document* doc, dd_string text)
{
	wv_pos found = {0, 0, 0, 0};
	if (doc->layout_root && text.len)
	{
		link_visit(doc, doc->layout_root, 0, 0, NULL, text, &found);
	}
	return found;
}

/* The page's text in reading order: each word and space with where it was laid out and where it starts in the
   text. */
typedef struct text_run
{
	wv_box* box;
	wv_pos pos;
	size_t start;
	size_t length;
} text_run;

typedef struct find_ctx
{
	dd_arena* a;
	WV_VEC(text_run) runs;
	wv_sb text;
} find_ctx;

static char last_char(const find_ctx* c)
{
	return c->text.len ? c->text.p[c->text.len - 1] : '\0';
}

static void collect_runs(find_ctx* c, wv_box* b, int parent_x, int parent_y)
{
	const bool is_text = wv_box_is_text(b);
	if (!wv_box_is_visible(b) && !is_text)
	{
		return;
	}
	/* A box that hides what overflows it, with no room to show any, as pages hide the labels they keep for screen
	   readers, shows nothing to find. */
	if (!is_text && (int)b->css->overflow > (int)WV_OVERFLOW_VISIBLE &&
	    (wv_box_width(b) - wv_box_cm_left(b) - wv_box_cm_right(b) <= 1 ||
	     wv_box_height(b) - wv_box_cm_top(b) - wv_box_cm_bottom(b) <= 1))
	{
		return;
	}
	const int x = parent_x + wv_box_left(b);
	const int y = parent_y + wv_box_top(b);
	if (is_text)
	{
		if (wv_box_width(b) <= 0)
		{
			return;
		}
		const wv_pos pos = {x, y, wv_box_width(b), wv_box_height(b)};
		text_run run = {b, pos, c->text.len, 1};
		if (wv_box_is_white_space(b))
		{
			const char last = last_char(c);
			if (c->text.len == 0 || last == ' ' || last == '\n')
			{
				return;
			}
			if (WV_PUSH(c->a, &c->runs, run))
			{
				wv_sb_addc(&c->text, ' ');
			}
			return;
		}
		/* A word below the last with no space between them starts another block of text. */
		if (c->runs.len && last_char(c) != ' ' && pos.y >= wv_pos_bottom(WV_BACK(&c->runs).pos))
		{
			wv_sb_addc(&c->text, '\n');
		}
		run.start = c->text.len;
		run.length = b->text_len;
		if (WV_PUSH(c->a, &c->runs, run))
		{
			wv_sb_add(&c->text, b->text, b->text_len);
		}
		return;
	}
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		collect_runs(c, b->children.p[i], x + wv_box_cm_left(b), y + wv_box_cm_top(b));
	}
}

wv_matches wv_document_find_text(wv_document* doc, dd_string needle, dd_arena* out)
{
	wv_matches result;
	memset(&result, 0, sizeof result);
	if (doc->layout_root == NULL || needle.len == 0)
	{
		return result;
	}
	const dd_arena_mark mark = dd_arena_save(&doc->scratch);
	find_ctx c;
	memset(&c, 0, sizeof c);
	c.a = &doc->scratch;
	wv_sb_init(&c.text, &doc->scratch);
	collect_runs(&c, doc->layout_root, 0, 0);

	const char* text = wv_sb_str(&c.text);
	const size_t text_len = text == wv_empty ? 0 : c.text.len;
	char* haystack = (char*)dd_arena_alloc_uninit(&doc->scratch, text_len + 1, 1);
	char* wanted = (char*)dd_arena_alloc_uninit(&doc->scratch, needle.len + 1, 1);
	WV_VEC(wv_pos) boxes = {NULL, 0, 0};
	WV_VEC(size_t) first = {NULL, 0, 0};
	if (haystack && wanted)
	{
		for (size_t i = 0; i < text_len; i++)
		{
			haystack[i] = (char)wv_ascii_lower((unsigned char)text[i]);
		}
		for (size_t i = 0; i < needle.len; i++)
		{
			wanted[i] = (char)wv_ascii_lower(needle.p[i]);
		}
		uint32_t next_run = 0;
		for (size_t at = mem_find(haystack, text_len, wanted, needle.len, 0); at != WV_NPOS;
		     at = mem_find(haystack, text_len, wanted, needle.len, at + needle.len))
		{
			const size_t end = at + needle.len;
			const uint32_t first_box = boxes.len;
			while (next_run < c.runs.len && c.runs.p[next_run].start + c.runs.p[next_run].length <= at)
			{
				++next_run;
			}
			for (uint32_t i = next_run; i < c.runs.len && c.runs.p[i].start < end; ++i)
			{
				const text_run* r = &c.runs.p[i];
				const size_t from = (at > r->start ? at : r->start) - r->start;
				const size_t to = (end < r->start + r->length ? end : r->start + r->length) - r->start;
				if (from >= to)
				{
					continue;
				}
				wv_pos box = r->pos;
				/* Part of a word: as far across as the text before it, as wide as the part. */
				if (!wv_box_is_white_space(r->box) && (from > 0 || to < r->length))
				{
					const wv_font font = wv_box_get_font(r->box, NULL);
					const int before = from > 0 ? wv_doc_text_width(doc, r->box->text, from, font) : 0;
					const int through = wv_doc_text_width(doc, r->box->text, to, font);
					box.x += before;
					box.width = wv_max(1, through - before);
				}
				WV_PUSH(out, &boxes, box);
			}
			if (boxes.len > first_box)
			{
				WV_PUSH(out, &first, (size_t)first_box);
			}
		}
	}
	WV_PUSH(out, &first, (size_t)boxes.len);
	dd_arena_restore(&doc->scratch, mark);
	result.boxes = boxes.p;
	result.box_count = boxes.len;
	result.first = first.p;
	result.count = first.len ? first.len - 1 : 0;
	return result;
}

/* ---- What a laid-out page reports -------------------------------------------------------------------------- */

typedef WV_VEC(dd_string) line_vec;

static void add_line(line_vec* lines, dd_arena* out, const char* text)
{
	WV_PUSH(out, lines, wv_s(text));
}

/* What the cascade declared for the element a box belongs to, as the diagnostics show it. */
static const char* declared_value(const wv_box* b, wv_prop id, bool inherited, const char* def)
{
	return b->element ? wv_el_get_style_property(b->element, id, inherited, def) : def;
}

enum
{
	MAX_SAMPLES = 12
};

typedef struct analyse_ctx
{
	wv_layout_stats st;
	line_vec* samples;
	dd_arena* out;
	int viewport;
} analyse_ctx;

static void note(analyse_ctx* c, const char* what, const wv_box* b, int x, int y)
{
	if (c->samples == NULL || c->samples->len >= MAX_SAMPLES)
	{
		return;
	}
	add_line(c->samples, c->out,
	         wv_printf(c->out, "%s: <%s id='%s' class='%s'> x=%d y=%d %dx%d display=%s", what, wv_box_tag(b),
	                   wv_box_attr(b, "id", wv_empty), wv_box_attr(b, "class", wv_empty), x, y, wv_box_width(b),
	                   wv_box_height(b), declared_value(b, WV_PROP_DISPLAY, false, wv_empty)));
}

static void analyse_visit(analyse_ctx* c, const wv_box* b, int parent_x, int parent_y, int depth,
                          bool ancestors_visible)
{
	wv_layout_stats* st = &c->st;
	const int x = parent_x + wv_box_left(b);
	const int y = parent_y + wv_box_top(b);
	st->max_depth = wv_max(st->max_depth, depth);

	/* Geometry inside a hidden subtree is never painted: judging it finds only false positives. */
	const bool visible = ancestors_visible && wv_box_is_visible(b);
	if (ancestors_visible && !visible)
	{
		++st->hidden_subtrees;
	}
	const bool parent_is_root = b->parent && !b->parent->parent;
	const bool parent_fits = parent_is_root || parent_x + (b->parent ? wv_box_width(b->parent) : 0) <= c->viewport;

	if (wv_box_is_text(b))
	{
		++st->text_nodes;
		if (visible && wv_box_width(b) > 0 && wv_box_height(b) <= 0 && !wv_box_is_break(b) &&
		    ++st->zero_area_text <= MAX_SAMPLES)
		{
			note(c, "zero-height text", b, x, y);
		}
		if (visible)
		{
			const int right = x + wv_box_width(b);
			st->right_edge = wv_max(st->right_edge, right);
			if (right > c->viewport && parent_fits)
			{
				++st->overflow_x;
				note(c, "overflows viewport", b, x, y);
			}
			if (x < 0 && parent_x >= 0)
			{
				++st->negative_x;
				note(c, "starts left of origin", b, x, y);
			}
		}
	}
	else
	{
		++st->elements;
		if (wv_eq(wv_box_tag(b), "img"))
		{
			++st->images;
			/* Only width is judged: height comes from the bitmap's aspect ratio, and headless runs never get one. */
			if (visible && wv_box_width(b) <= 0)
			{
				++st->unsized_image;
				note(c, "unsized image", b, x, y);
			}
		}
		if (visible)
		{
			const int right = x + wv_box_width(b);
			if (b->parent)
			{
				st->right_edge = wv_max(st->right_edge, right);
			}
			if (wv_box_width(b) < 0 || wv_box_height(b) < 0)
			{
				++st->negative_size;
				note(c, "negative size", b, x, y);
			}
			/* Only the outermost offender: a wide ancestor makes every descendant overflow too, which buries the
			   cause. */
			if (b->parent && right > c->viewport && parent_fits)
			{
				++st->overflow_x;
				note(c, "overflows viewport", b, x, y);
			}
			if (x < 0 && parent_x >= 0)
			{
				++st->negative_x;
				note(c, "starts left of origin", b, x, y);
			}
		}
	}

	const int content_x = x + wv_box_cm_left(b);
	const int content_y = y + wv_box_cm_top(b);
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		analyse_visit(c, b->children.p[i], content_x, content_y, depth + 1, visible);
	}
}

/* What display: none hides generates no box, so its elements are counted instead. */
static void count_hidden(const wv_element* el, wv_layout_stats* st)
{
	for (uint32_t i = 0; i < el->children.len; i++)
	{
		const wv_element* child = el->children.p[i];
		if (wv_el_is_text(child))
		{
			continue;
		}
		if (wv_el_display(child) == WV_DISPLAY_NONE)
		{
			++st->hidden_subtrees;
		}
		else
		{
			count_hidden(child, st);
		}
	}
}

wv_layout_stats wv_document_analyse(const wv_document* doc, dd_view_string* samples, dd_arena* out)
{
	analyse_ctx c;
	memset(&c, 0, sizeof c);
	line_vec lines = {NULL, 0, 0};
	c.samples = samples ? &lines : NULL;
	c.out = out;
	c.viewport = doc->client_pos.width;
	if (doc->layout_root)
	{
		analyse_visit(&c, doc->layout_root, 0, 0, 0, true);
		if (doc->root)
		{
			count_hidden(doc->root, &c.st);
		}
	}
	if (samples)
	{
		*samples = dd_view_string_make(lines.p, lines.len);
	}
	return c.st;
}

typedef struct dump_ctx
{
	line_vec lines;
	dd_arena* out;
	int max_depth;
} dump_ctx;

/* An indented box tree in document coordinates. Whitespace alone is skipped: it has no geometry worth reading. */
static void dump_visit(dump_ctx* c, const wv_box* b, int parent_x, int parent_y, int depth)
{
	const int x = parent_x + wv_box_left(b);
	const int y = parent_y + wv_box_top(b);
	if (depth <= c->max_depth)
	{
		const bool is_text = wv_box_is_text(b);
		bool blank = is_text;
		for (size_t i = 0; blank && i < b->text_len; i++)
		{
			const char ch = b->text[i];
			blank = ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
		}
		if (!blank)
		{
			wv_sb line;
			wv_sb_init(&line, c->out);
			for (int i = 0; i < depth * 2; i++)
			{
				wv_sb_addc(&line, ' ');
			}
			if (is_text)
			{
				wv_sb_addc(&line, '"');
				for (size_t i = 0; i < b->text_len && i < 40; i++)
				{
					wv_sb_addc(&line, b->text[i] == '\n' ? ' ' : b->text[i]);
				}
				wv_sb_addc(&line, '"');
			}
			else
			{
				wv_sb_addc(&line, '<');
				wv_sb_adds(&line, wv_box_tag(b));
				const char* id = wv_box_attr(b, "id", wv_empty);
				const char* cls = wv_box_attr(b, "class", wv_empty);
				if (id[0])
				{
					wv_sb_addf(&line, " id=%s", id);
				}
				if (cls[0])
				{
					wv_sb_addf(&line, " class=%.40s", cls);
				}
				wv_sb_addc(&line, '>');
			}
			wv_sb_addf(&line, " [%d,%d %dx%d] %s", x, y, wv_box_width(b), wv_box_height(b),
			           is_text ? wv_empty : declared_value(b, WV_PROP_DISPLAY, false, wv_empty));
			add_line(&c->lines, c->out, wv_sb_str(&line));
		}
	}
	const int content_x = x + wv_box_cm_left(b);
	const int content_y = y + wv_box_cm_top(b);
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		dump_visit(c, b->children.p[i], content_x, content_y, depth + 1);
	}
}

dd_view_string wv_document_dump_boxes(const wv_document* doc, int max_depth, dd_arena* out)
{
	dump_ctx c;
	memset(&c, 0, sizeof c);
	c.out = out;
	c.max_depth = max_depth;
	if (doc->layout_root)
	{
		dump_visit(&c, doc->layout_root, 0, 0, 0);
	}
	return dd_view_string_make(c.lines.p, c.lines.len);
}

static void json_string_n(wv_sb* out, const char* p, size_t n)
{
	wv_sb_addc(out, '"');
	for (size_t i = 0; i < n; i++)
	{
		const unsigned char c = (unsigned char)p[i];
		switch (c)
		{
		case '"': wv_sb_adds(out, "\\\""); break;
		case '\\': wv_sb_adds(out, "\\\\"); break;
		case '\b': wv_sb_adds(out, "\\b"); break;
		case '\f': wv_sb_adds(out, "\\f"); break;
		case '\n': wv_sb_adds(out, "\\n"); break;
		case '\r': wv_sb_adds(out, "\\r"); break;
		case '\t': wv_sb_adds(out, "\\t"); break;
		default:
			if (c < 0x20)
			{
				wv_sb_addf(out, "\\u%04x", (unsigned)c);
			}
			else
			{
				wv_sb_addc(out, (char)c);
			}
			break;
		}
	}
	wv_sb_addc(out, '"');
}

static void json_string(wv_sb* out, const char* s)
{
	json_string_n(out, s, strlen(s));
}

/* The index'th of the ';'-separated values, as JSON; "" when there are fewer. */
static void json_indexed(wv_sb* out, const char* values, int index)
{
	const char* start = values;
	for (int current = 0; current < index; ++current)
	{
		start = strchr(start, ';');
		if (start == NULL)
		{
			json_string_n(out, wv_empty, 0);
			return;
		}
		++start;
	}
	const char* end = strchr(start, ';');
	json_string_n(out, start, end ? (size_t)(end - start) : strlen(start));
}

static void json_edges(wv_sb* out, wv_margins edges)
{
	wv_sb_addf(out, "{\"top\":%d,\"right\":%d,\"bottom\":%d,\"left\":%d}", edges.top, edges.right, edges.bottom,
	           edges.left);
}

static void json_visit(wv_sb* out, bool* first, const wv_box* b, int parent_x, int parent_y)
{
	const int outer_x = parent_x + wv_box_left(b);
	const int outer_y = parent_y + wv_box_top(b);
	const char* key = wv_box_attr(b, "data-probe", wv_empty);
	if (key[0])
	{
		if (!*first)
		{
			wv_sb_addc(out, ',');
		}
		*first = false;
		wv_sb_adds(out, "{\"key\":");
		json_string(out, key);
		wv_sb_adds(out, ",\"tag\":");
		json_string(out, wv_box_tag(b));
		wv_sb_addf(out,
		           ",\"rect\":{\"x\":%d,\"y\":%d,\"width\":%d,\"height\":%d},\"display\":", outer_x + b->margins.left,
		           outer_y + b->margins.top, wv_box_width(b) - b->margins.left - b->margins.right,
		           wv_box_height(b) - b->margins.top - b->margins.bottom);
		json_indexed(out, WV_STYLE_DISPLAY_STRINGS, (int)wv_box_display(b));
		wv_sb_adds(out, ",\"position\":");
		json_indexed(out, WV_ELEMENT_POSITION_STRINGS, (int)wv_box_position(b, NULL));
		wv_sb_adds(out, ",\"boxSizing\":");
		json_string(out, declared_value(b, WV_PROP_BOX_SIZING, false, "content-box"));
		wv_sb_adds(out, ",\"overflowX\":");
		json_indexed(out, WV_OVERFLOW_STRINGS, (int)wv_box_overflow(b));
		wv_sb_adds(out, ",\"overflowY\":");
		json_indexed(out, WV_OVERFLOW_STRINGS, (int)wv_box_overflow(b));
		wv_sb_adds(out, ",\"margin\":");
		json_edges(out, b->margins);
		wv_sb_adds(out, ",\"padding\":");
		json_edges(out, b->padding);
		wv_sb_adds(out, ",\"border\":");
		json_edges(out, b->borders);
		wv_sb_adds(out, ",\"fontFamily\":");
		json_string(out, declared_value(b, WV_PROP_FONT_FAMILY, true, wv_empty));
		wv_sb_addf(out, ",\"fontSize\":%d,\"lineHeight\":%d}", b->css->font_size, wv_box_line_height(b));
	}
	const int content_x = outer_x + wv_box_cm_left(b);
	const int content_y = outer_y + wv_box_cm_top(b);
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		json_visit(out, first, b->children.p[i], content_x, content_y);
	}
}

dd_string wv_document_dump_json(const wv_document* doc, dd_arena* out)
{
	wv_sb json;
	wv_sb_init(&json, out);
	wv_sb_addf(&json,
	           "{\"source\":\"potato\",\"viewport\":{\"width\":%d,\"height\":%d,\"devicePixelRatio\":1,\"scrollX\":0,"
	           "\"scrollY\":0},\"document\":{\"width\":%d,\"height\":%d},\"probes\":[",
	           doc->client_pos.width, doc->client_pos.height, doc->size.width, doc->size.height);
	bool first = true;
	if (doc->layout_root)
	{
		json_visit(&json, &first, doc->layout_root, 0, 0);
	}
	wv_sb_adds(&json, "]}");
	return wv_s(wv_sb_str(&json));
}

dd_view_string wv_document_anomalies(const wv_document* doc, dd_arena* out)
{
	dd_view_string samples;
	const wv_layout_stats st = wv_document_analyse(doc, &samples, out);
	line_vec lines = {NULL, 0, 0};
	add_line(&lines, out,
	         wv_printf(out, "Nodes: %d elements, %d text, %d images, depth %d; right edge %d (viewport %d)",
	                   st.elements, st.text_nodes, st.images, st.max_depth, st.right_edge, doc->client_pos.width));
	if (st.overflow_x || st.negative_x || st.zero_area_text || st.unsized_image || st.negative_size)
	{
		add_line(&lines, out,
		         wv_printf(out,
		                   "Anomalies: %d overflow-x, %d negative-x, %d zero-height-text, %d unsized-image, "
		                   "%d negative-size",
		                   st.overflow_x, st.negative_x, st.zero_area_text, st.unsized_image, st.negative_size));
		for (size_t i = 0; i < samples.len; i++)
		{
			add_line(&lines, out, wv_printf(out, "  %.*s", (int)samples.p[i].len, (const char*)samples.p[i].p));
		}
	}
	return dd_view_string_make(lines.p, lines.len);
}

/* ---- Headless layout --------------------------------------------------------------------------------------- */

/* A view that accepts everything and shows nothing, so a document can be laid out with no window behind it; it
   prints what it is told when ctx points at true. */
static const char* text_of(dd_string s)
{
	return s.p ? (const char*)s.p : wv_empty;
}

static void silent_diagnostic(void* ctx, dd_string message)
{
	if (*(const bool*)ctx)
	{
		printf("  %.*s\n", (int)message.len, text_of(message));
	}
}

static void silent_started(void* ctx, dd_string kind, dd_string url)
{
	if (*(const bool*)ctx)
	{
		printf("  %.*s requested: %.*s\n", (int)kind.len, text_of(kind), (int)url.len, text_of(url));
	}
}

static void silent_finished(void* ctx, dd_string kind, dd_string url, bool ok)
{
	if (*(const bool*)ctx)
	{
		printf("  %.*s %s: %.*s\n", (int)kind.len, text_of(kind), ok ? "loaded" : "failed", (int)url.len, text_of(url));
	}
}

static wv_view silent_view(bool* verbose)
{
	wv_view v;
	memset(&v, 0, sizeof v);
	v.ctx = verbose;
	v.diagnostic = silent_diagnostic;
	v.resource_started = silent_started;
	v.resource_finished = silent_finished;
	return v;
}

static const char g_headless_url[] = "https://example.invalid/";

/* Parse, cascade and layout with no window and no message loop, so no stylesheet or image ever lands: the same input
   gives the same output. */
wv_layout_result wv_layout_html_headless(dd_string html, int width, int height, bool verbose, int dump_depth,
                                         bool dump_json, dd_arena* out)
{
	wv_layout_result result;
	memset(&result, 0, sizeof result);
	bool quiet = verbose;
	const wv_view view = silent_view(&quiet);

	const int64_t t0 = now_us();
	wv_document* doc = wv_document_create(&view, dd_string_cstr(g_headless_url), html, dd_string_cstr("text/html"));
	if (doc == NULL)
	{
		return result;
	}
	const wv_pos client = {0, 0, width, height};
	wv_document_set_client(doc, client);
	wv_document_update_styles(doc);
	const int64_t t1 = now_us();
	wv_document_render(doc, width);
	const int64_t t2 = now_us();

	result.width = doc->size.width;
	result.height = doc->size.height;
	result.parse_style_us = t1 - t0;
	result.layout_us = t2 - t1;
	result.stats = wv_document_analyse(doc, &result.anomalies, out);
	if (dump_depth > 0)
	{
		result.box_dump = wv_document_dump_boxes(doc, dump_depth, out);
	}
	if (dump_json)
	{
		result.layout_json = wv_document_dump_json(doc, out);
	}
	wv_document_destroy(doc);
	return result;
}

static bool probe_visit(const wv_box* b, int parent_x, int parent_y, const char* id, wv_pos* found)
{
	const int x = parent_x + wv_box_left(b);
	const int y = parent_y + wv_box_top(b);
	if (wv_eq(wv_box_attr(b, "id", wv_empty), id))
	{
		found->x = x;
		found->y = y;
		found->width = wv_box_width(b);
		found->height = wv_box_height(b);
		return true;
	}
	/* A child's box is relative to its parent's content box. */
	const int content_x = x + wv_box_cm_left(b);
	const int content_y = y + wv_box_cm_top(b);
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		if (probe_visit(b->children.p[i], content_x, content_y, id, found))
		{
			return true;
		}
	}
	return false;
}

wv_pos wv_layout_html_headless_probe(dd_string html, int width, const char* id)
{
	wv_pos found = {0, 0, 0, 0};
	bool quiet = false;
	const wv_view view = silent_view(&quiet);
	wv_document* doc = wv_document_create(&view, dd_string_cstr(g_headless_url), html, dd_string_cstr("text/html"));
	if (doc == NULL)
	{
		return found;
	}
	const wv_pos client = {0, 0, width, 896};
	wv_document_set_client(doc, client);
	wv_document_render(doc, width);
	if (doc->layout_root)
	{
		probe_visit(doc->layout_root, 0, 0, id, &found);
	}
	wv_document_destroy(doc);
	return found;
}
