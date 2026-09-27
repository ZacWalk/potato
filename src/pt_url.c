/* pt_url.c - URL resolution, path identity, escaping, command-line splitting and address suggestions. */

#include "pt.h"

#include "libdesktop/sys/file.h"
#include "libdesktop/sys/info.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/text/case.h"
#include "libdesktop/text/strings.h"
#include "libdesktop/text/utf.h"

#include <ctype.h>
#include <stdio.h>
#include <string.h>

const pt_bookmark pt_bookmarks[PT_BOOKMARK_COUNT] = {
	{DD_STR("Google"), DD_STR("https://www.google.com/")},
	{DD_STR("Wikipedia"), DD_STR("https://en.wikipedia.org/wiki/Main_Page")},
	{DD_STR("BBC News"), DD_STR("https://www.bbc.com/news")},
	{DD_STR("Hacker News"), DD_STR("https://news.ycombinator.com/")},
	{DD_STR("GitHub"), DD_STR("https://github.com/")},
	{DD_STR("Stack Overflow"), DD_STR("https://stackoverflow.com/")},
	{DD_STR("Reddit"), DD_STR("https://www.reddit.com/")},
	{DD_STR("Diffractor"), DD_STR("https://diffractor.com/")},
};

const int32_t pt_zoom_levels[PT_ZOOM_COUNT] = {
	25, 33, 50, 67, 75, 80, 90, 100, 110, 125, 150, 175, 200, 250, 300, 400, 500,
};

static uint8_t ascii_lower(uint8_t c)
{
	return (uint8_t)(c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c);
}

static bool ascii_ieq_n(const uint8_t* a, const uint8_t* b, size_t len)
{
	for (size_t i = 0; i < len; ++i)
	{
		if (ascii_lower(a[i]) != ascii_lower(b[i]))
		{
			return false;
		}
	}
	return true;
}

static bool is_sep(uint8_t c)
{
	return c == '/' || c == '\\';
}

bool pt_windows_path_semantics(void)
{
	return sys_environment_facts_now().family == (uint8_t)SYS_FAMILY_WINDOWS;
}

bool pt_case_insensitive_paths(void)
{
	const uint8_t fam = sys_environment_facts_now().family;
	return fam == (uint8_t)SYS_FAMILY_WINDOWS || fam == (uint8_t)SYS_FAMILY_MAC;
}

bool pt_is_web_url(dd_string url)
{
	if (url.len >= 7 && ascii_ieq_n(url.p, (const uint8_t*)"http://", 7))
	{
		return true;
	}
	return url.len >= 8 && ascii_ieq_n(url.p, (const uint8_t*)"https://", 8);
}

/* The index of the colon that ends text's scheme, or SIZE_MAX when it has none: one letter is a drive. */
static size_t scheme_colon(dd_string text)
{
	size_t colon = SIZE_MAX;
	for (size_t i = 0; i < text.len; ++i)
	{
		if (text.p[i] == ':')
		{
			colon = i;
			break;
		}
	}
	if (colon == SIZE_MAX || colon < 2)
	{
		return SIZE_MAX;
	}
	if (!isalpha(text.p[0]))
	{
		return SIZE_MAX;
	}
	for (size_t i = 1; i < colon; ++i)
	{
		const uint8_t c = text.p[i];
		if (!isalnum(c) && c != '+' && c != '-' && c != '.')
		{
			return SIZE_MAX;
		}
	}
	return colon;
}

bool pt_is_absolute_url(dd_string url)
{
	return scheme_colon(url) != SIZE_MAX;
}

bool pt_has_scheme(dd_string text)
{
	const size_t colon = scheme_colon(text);
	if (colon == SIZE_MAX)
	{
		return false;
	}
	size_t port_end = text.len;
	for (size_t i = colon + 1; i < text.len; ++i)
	{
		if (text.p[i] == '/' || text.p[i] == '?' || text.p[i] == '#')
		{
			port_end = i;
			break;
		}
	}
	const size_t port_len = port_end - (colon + 1);
	if (port_len > 0)
	{
		bool all_digits = true;
		for (size_t i = colon + 1; i < port_end; ++i)
		{
			if (text.p[i] < '0' || text.p[i] > '9')
			{
				all_digits = false;
				break;
			}
		}
		if (all_digits)
		{
			return false;
		}
	}
	return true;
}

bool pt_is_switch(dd_string arg)
{
	if (arg.len > 0 && arg.p[0] == '-')
	{
		return true;
	}
	return arg.len > 0 && arg.p[0] == '/' && pt_windows_path_semantics();
}

static dd_string trim_fragment(dd_string s)
{
	for (size_t i = 0; i < s.len; ++i)
	{
		if (s.p[i] == '#')
		{
			return dd_string_make(s.p, i);
		}
	}
	return s;
}

bool pt_same_document(dd_string a, dd_string b)
{
	a = trim_fragment(a);
	b = trim_fragment(b);
	if (pt_is_web_url(a) || pt_is_web_url(b))
	{
		return dd_string_eq(a, b);
	}
	if (a.len != b.len)
	{
		return false;
	}
	const bool fold_case = pt_case_insensitive_paths();
	for (size_t i = 0; i < a.len; ++i)
	{
		uint8_t ca = a.p[i] == '\\' ? (uint8_t)'/' : a.p[i];
		uint8_t cb = b.p[i] == '\\' ? (uint8_t)'/' : b.p[i];
		if (fold_case)
		{
			ca = ascii_lower(ca);
			cb = ascii_lower(cb);
		}
		if (ca != cb)
		{
			return false;
		}
	}
	return true;
}

static bool http_space(uint8_t c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool pt_is_plain_text(dd_string content_type)
{
	size_t end = content_type.len;
	for (size_t i = 0; i < content_type.len; ++i)
	{
		if (content_type.p[i] == ';')
		{
			end = i;
			break;
		}
	}
	/* HTTP whitespace (space, tab, CR, LF) may surround the media type. */
	size_t start = 0;
	while (start < end && http_space(content_type.p[start]))
	{
		start++;
	}
	while (end > start && http_space(content_type.p[end - 1]))
	{
		end--;
	}
	const dd_string media = dd_string_make(content_type.p + start, end - start);
	return media.len == 10 && ascii_ieq_n(media.p, (const uint8_t*)"text/plain", 10);
}

size_t pt_find_ignoring_case(dd_string text, dd_string needle)
{
	if (needle.len == 0)
	{
		return 0;
	}
	if (needle.len > text.len)
	{
		return SIZE_MAX;
	}
	for (size_t i = 0; i + needle.len <= text.len; ++i)
	{
		if (ascii_ieq_n(text.p + i, needle.p, needle.len))
		{
			return i;
		}
	}
	return SIZE_MAX;
}

static int hex_val(uint8_t c)
{
	if (c >= '0' && c <= '9')
	{
		return (int)(c - '0');
	}
	if (c >= 'a' && c <= 'f')
	{
		return (int)(c - 'a' + 10);
	}
	if (c >= 'A' && c <= 'F')
	{
		return (int)(c - 'A' + 10);
	}
	return -1;
}

dd_string pt_percent_decode(dd_string text, dd_arena* out)
{
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, text.len + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	size_t len = 0;
	for (size_t i = 0; i < text.len; ++i)
	{
		if (text.p[i] == '%' && i + 2 < text.len)
		{
			const int hi = hex_val(text.p[i + 1]);
			const int lo = hex_val(text.p[i + 2]);
			if (hi >= 0 && lo >= 0)
			{
				buf[len++] = (uint8_t)(hi * 16 + lo);
				i += 2;
				continue;
			}
		}
		buf[len++] = text.p[i];
	}
	buf[len] = 0;
	return dd_string_make(buf, len);
}

void pt_split_fragment(dd_string url, dd_string* out_doc, dd_string* out_fragment)
{
	for (size_t i = 0; i < url.len; ++i)
	{
		if (url.p[i] == '#')
		{
			*out_doc = dd_string_make(url.p, i);
			*out_fragment = dd_string_make(url.p + i + 1, url.len - (i + 1));
			return;
		}
	}
	*out_doc = url;
	*out_fragment = dd_string_make(NULL, 0);
}

static bool has_hash(dd_string s)
{
	for (size_t i = 0; i < s.len; ++i)
	{
		if (s.p[i] == '#')
		{
			return true;
		}
	}
	return false;
}

dd_string pt_redirected_url(dd_string asked, dd_string landed, dd_arena* out)
{
	dd_string doc;
	dd_string frag;
	pt_split_fragment(asked, &doc, &frag);
	if (landed.len == 0 || dd_string_eq(landed, doc))
	{
		return dd_arena_string(out, asked);
	}
	if (frag.len == 0 || has_hash(landed))
	{
		return dd_arena_string(out, landed);
	}
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, landed.len + 1 + frag.len + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	memcpy(buf, landed.p, landed.len);
	buf[landed.len] = '#';
	memcpy(buf + landed.len + 1, frag.p, frag.len);
	buf[landed.len + 1 + frag.len] = 0;
	return dd_string_make(buf, landed.len + 1 + frag.len);
}

static dd_string arena_concat2(dd_arena* out, dd_string a, dd_string b)
{
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, a.len + b.len + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	if (a.len != 0)
	{
		memcpy(buf, a.p, a.len);
	}
	if (b.len != 0)
	{
		memcpy(buf + a.len, b.p, b.len);
	}
	buf[a.len + b.len] = 0;
	return dd_string_make(buf, a.len + b.len);
}

/* Resolves the "." and ".." segments. An empty segment ("//") is part of a web address, and nothing in a file's. */
static dd_string normalize_url_path(dd_string path, bool web, dd_arena* out)
{
	if (path.len == 0)
	{
		return dd_string_cstr("/");
	}
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, path.len + 2, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	size_t out_len = 0;
	size_t i = 0;
	const bool leading_slash = path.p[0] == '/';
	if (leading_slash)
	{
		buf[out_len++] = '/';
		i = 1;
	}
	while (i < path.len)
	{
		size_t seg_start = i;
		while (i < path.len && path.p[i] != '/')
		{
			i++;
		}
		const size_t seg_len = i - seg_start;
		const bool trailing_slash = i < path.len && path.p[i] == '/';
		if (trailing_slash)
		{
			i++;
		}
		if (seg_len == 0 && web && trailing_slash)
		{
			buf[out_len++] = '/';
			continue;
		}
		if (seg_len == 0 || (seg_len == 1 && path.p[seg_start] == '.'))
		{
			continue;
		}
		if (seg_len == 2 && path.p[seg_start] == '.' && path.p[seg_start + 1] == '.')
		{
			if (out_len > (leading_slash ? 1u : 0u))
			{
				if (buf[out_len - 1] == '/')
				{
					out_len--;
				}
				while (out_len > (leading_slash ? 1u : 0u) && buf[out_len - 1] != '/')
				{
					out_len--;
				}
			}
			continue;
		}
		if (out_len > 0 && buf[out_len - 1] != '/')
		{
			buf[out_len++] = '/';
		}
		memcpy(buf + out_len, path.p + seg_start, seg_len);
		out_len += seg_len;
		if (trailing_slash)
		{
			buf[out_len++] = '/';
		}
	}
	if (out_len == 0 && leading_slash)
	{
		buf[out_len++] = '/';
	}
	buf[out_len] = 0;
	return dd_string_make(buf, out_len);
}

static bool is_drive_path(dd_string p)
{
	return p.len >= 2 && isalpha(p.p[0]) && p.p[1] == ':';
}

static bool is_file_url(dd_string url)
{
	return url.len >= 7 && ascii_ieq_n(url.p, (const uint8_t*)"file://", 7);
}

bool pt_is_file_url(dd_string url)
{
	return is_file_url(url);
}

/* The index of the query or fragment that begins value, or its length when it has neither. A '?' or '#' here is a
   delimiter of the URL, which an encoded one (%3F, %23) never is. */
static size_t tail_index(dd_string value)
{
	for (size_t i = 0; i < value.len; ++i)
	{
		if (value.p[i] == '?' || value.p[i] == '#')
		{
			return i;
		}
	}
	return value.len;
}

/* The path of a file URL. The query and fragment are cut off before the path is decoded, and the path is decoded once:
   a %23 names a '#' in the file's name. */
static dd_string file_url_to_path(dd_string url, dd_arena* out)
{
	if (!is_file_url(url))
	{
		return dd_string_make(NULL, 0);
	}
	dd_string rest = dd_string_make(url.p + 7, url.len - 7);
	rest = dd_string_make(rest.p, tail_index(rest));
	if (rest.len >= 10 && ascii_ieq_n(rest.p, (const uint8_t*)"localhost", 9) && rest.p[9] == '/')
	{
		rest = dd_string_make(rest.p + 9, rest.len - 9);
	}
	if (pt_windows_path_semantics())
	{
		if (rest.len >= 3 && rest.p[0] == '/' && isalpha(rest.p[1]) && rest.p[2] == ':')
		{
			rest = dd_string_make(rest.p + 1, rest.len - 1);
		}
		else if (rest.len > 0 && rest.p[0] != '/' && !is_drive_path(rest))
		{
			rest = arena_concat2(out, dd_string_cstr("\\\\"), rest);
		}
	}
	dd_string decoded = pt_percent_decode(rest, out);
	if (pt_windows_path_semantics())
	{
		uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, decoded.len + 1, 1);
		if (buf == NULL)
		{
			return dd_string_make(NULL, 0);
		}
		for (size_t i = 0; i < decoded.len; ++i)
		{
			buf[i] = decoded.p[i] == '/' ? (uint8_t)'\\' : decoded.p[i];
		}
		buf[decoded.len] = 0;
		return dd_string_make(buf, decoded.len);
	}
	return decoded;
}

dd_string pt_file_url_path(dd_string url, dd_arena* out)
{
	return file_url_to_path(url, out);
}

static dd_string normalize_local_join(dd_string base_dir, dd_string rel, dd_arena* out)
{
	const bool win = pt_windows_path_semantics();
	const uint8_t sep = win ? (uint8_t)'\\' : (uint8_t)'/';
	size_t prefix_len = 0;
	if (win && is_drive_path(base_dir))
	{
		prefix_len = 2;
	}
	const dd_string prefix = dd_string_make(base_dir.p, prefix_len);
	const dd_string base_tail = dd_string_make(base_dir.p + prefix_len, base_dir.len - prefix_len);
	uint8_t* joined = (uint8_t*)dd_arena_alloc_uninit(out, base_tail.len + 1 + rel.len + 2, 1);
	if (joined == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	size_t jlen = 0;
	for (size_t i = 0; i < base_tail.len; ++i)
	{
		joined[jlen++] = base_tail.p[i] == '\\' ? (uint8_t)'/' : base_tail.p[i];
	}
	if (jlen == 0 || joined[jlen - 1] != '/')
	{
		joined[jlen++] = '/';
	}
	for (size_t i = 0; i < rel.len; ++i)
	{
		joined[jlen++] = rel.p[i] == '\\' ? (uint8_t)'/' : rel.p[i];
	}
	const dd_string norm = normalize_url_path(dd_string_make(joined, jlen), false, out);
	dd_string full = arena_concat2(out, prefix, norm);
	if (win)
	{
		uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, full.len + 1, 1);
		if (buf == NULL)
		{
			return dd_string_make(NULL, 0);
		}
		for (size_t i = 0; i < full.len; ++i)
		{
			buf[i] = full.p[i] == '/' ? sep : full.p[i];
		}
		buf[full.len] = 0;
		return dd_string_make(buf, full.len);
	}
	return full;
}

/* A local address: its path, then the query and fragment it had. A path with a '#' or '?', or a query, is written as a
   file URL with those escaped, so that its delimiters are never taken for the address's own. */
static dd_string local_target(dd_string path, dd_string tail, dd_arena* out)
{
	const bool query = tail.len != 0 && tail.p[0] == '?';
	if (path.len == 0 || (tail_index(path) == path.len && !query))
	{
		return arena_concat2(out, path, tail);
	}
	const bool unc = path.len >= 2 && is_sep(path.p[0]) && is_sep(path.p[1]);
	const dd_string prefix = unc                 ? dd_string_cstr("file:")
	                         : is_sep(path.p[0]) ? dd_string_cstr("file://")
	                                             : dd_string_cstr("file:///");
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, prefix.len + 3 * path.len + tail.len + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	size_t n = 0;
	memcpy(buf, prefix.p, prefix.len);
	n = prefix.len;
	for (size_t i = 0; i < path.len; ++i)
	{
		const uint8_t c = path.p[i];
		if (c == '\\')
		{
			buf[n++] = '/';
		}
		else if (c == '%' || c == '#' || c == '?')
		{
			const char* code = c == '%' ? "%25" : (c == '#' ? "%23" : "%3F");
			memcpy(buf + n, code, 3);
			n += 3;
		}
		else
		{
			buf[n++] = c;
		}
	}
	if (tail.len != 0)
	{
		memcpy(buf + n, tail.p, tail.len);
		n += tail.len;
	}
	buf[n] = 0;
	return dd_string_make(buf, n);
}

dd_string pt_resolve_url(dd_string base, dd_string rel, dd_arena* out)
{
	/* The spaces around an attribute's address are not part of it. */
	rel = txt_str_trim(rel);
	if (rel.len == 0)
	{
		return dd_arena_string(out, base);
	}
	if (is_file_url(rel))
	{
		const size_t cut = tail_index(rel);
		return local_target(file_url_to_path(rel, out), dd_string_make(rel.p + cut, rel.len - cut), out);
	}
	if (pt_is_absolute_url(rel))
	{
		return dd_arena_string(out, rel);
	}
	if (pt_windows_path_semantics() && is_drive_path(rel))
	{
		return dd_arena_string(out, rel);
	}
	if (rel.p[0] == '#')
	{
		dd_string base_doc;
		dd_string unused;
		pt_split_fragment(base, &base_doc, &unused);
		return arena_concat2(out, base_doc, rel);
	}

	if (pt_is_web_url(base))
	{
		size_t scheme_end = 0;
		while (scheme_end < base.len && base.p[scheme_end] != ':')
		{
			scheme_end++;
		}
		const dd_string scheme = dd_string_make(base.p, scheme_end);
		if (rel.len >= 2 && rel.p[0] == '/' && rel.p[1] == '/')
		{
			dd_string with_colon = arena_concat2(out, scheme, dd_string_cstr(":"));
			return arena_concat2(out, with_colon, rel);
		}
		const size_t auth_start = scheme_end + 3;
		size_t path_start = auth_start;
		while (path_start < base.len && base.p[path_start] != '/' && base.p[path_start] != '?' &&
		       base.p[path_start] != '#')
		{
			path_start++;
		}
		const dd_string origin = dd_string_make(base.p, path_start);
		if (rel.p[0] == '/')
		{
			dd_string rel_path = rel;
			dd_string rel_tail = dd_string_make(NULL, 0);
			for (size_t i = 0; i < rel.len; ++i)
			{
				if (rel.p[i] == '?' || rel.p[i] == '#')
				{
					rel_path = dd_string_make(rel.p, i);
					rel_tail = dd_string_make(rel.p + i, rel.len - i);
					break;
				}
			}
			dd_string norm = normalize_url_path(rel_path, true, out);
			return arena_concat2(out, origin, arena_concat2(out, norm, rel_tail));
		}
		size_t base_q = base.len;
		for (size_t i = path_start; i < base.len; ++i)
		{
			if (base.p[i] == '?' || base.p[i] == '#')
			{
				base_q = i;
				break;
			}
		}
		const dd_string base_path = path_start < base_q ? dd_string_make(base.p + path_start, base_q - path_start)
		                                                : dd_string_cstr("/");
		if (rel.p[0] == '?')
		{
			return arena_concat2(out, origin, arena_concat2(out, base_path, rel));
		}
		size_t dir_end = base_path.len;
		while (dir_end > 0 && base_path.p[dir_end - 1] != '/')
		{
			dir_end--;
		}
		const dd_string dir = dir_end > 0 ? dd_string_make(base_path.p, dir_end) : dd_string_cstr("/");
		dd_string rel_path = rel;
		dd_string rel_tail = dd_string_make(NULL, 0);
		for (size_t i = 0; i < rel.len; ++i)
		{
			if (rel.p[i] == '?' || rel.p[i] == '#')
			{
				rel_path = dd_string_make(rel.p, i);
				rel_tail = dd_string_make(rel.p + i, rel.len - i);
				break;
			}
		}
		dd_string combined = arena_concat2(out, dir, rel_path);
		dd_string norm = normalize_url_path(combined, true, out);
		return arena_concat2(out, origin, arena_concat2(out, norm, rel_tail));
	}

	/* A local base: the reference's path decodes once, as a URL's does; its query and fragment are kept as written. */
	if (base.len > 0)
	{
		dd_string base_doc;
		dd_string unused;
		pt_split_fragment(base, &base_doc, &unused);
		const dd_string base_path = is_file_url(base_doc) ? file_url_to_path(base_doc, out) : base_doc;
		const size_t cut = tail_index(rel);
		const dd_string rel_path = dd_string_make(rel.p, cut);
		const dd_string rel_tail = dd_string_make(rel.p + cut, rel.len - cut);
		if (rel_path.len == 0)
		{
			return local_target(base_path, rel_tail, out);
		}
		const dd_string decoded = pt_percent_decode(rel_path, out);
		if (decoded.len == 0)
		{
			return dd_string_make(NULL, 0);
		}
		if (is_sep(decoded.p[0]))
		{
			if (pt_windows_path_semantics() && is_drive_path(base_path))
			{
				return local_target(normalize_local_join(dd_string_make(base_path.p, 2), decoded, out), rel_tail, out);
			}
			return local_target(decoded, rel_tail, out);
		}
		size_t dir_end = base_path.len;
		while (dir_end > 0 && !is_sep(base_path.p[dir_end - 1]))
		{
			dir_end--;
		}
		if (dir_end > 0)
		{
			return local_target(normalize_local_join(dd_string_make(base_path.p, dir_end), decoded, out), rel_tail,
			                    out);
		}
		return local_target(decoded, rel_tail, out);
	}

	return dd_arena_string(out, rel);
}

bool pt_is_text_file_path(dd_string path)
{
	const dd_string ext = sys_path_extension(path);
	return ext.len == 4 && pt_find_ignoring_case(ext, (dd_string)DD_STR(".txt")) == 0;
}

/* Windows opens a path that names another machine through the file-sharing client, so such a path is network
   access: \\host\share and //host/share, \\?\UNC\..., \??\UNC\..., and any other device-namespace path that is
   not a drive's (\\?\C:\ and \\.\C:\ stay local). */
static bool windows_remote_path(dd_string p)
{
	if (p.len < 2 || !is_sep(p.p[0]))
	{
		return false;
	}
	const bool nt_prefix = p.len >= 4 && p.p[1] == '?' && p.p[2] == '?' && is_sep(p.p[3]);
	if (!is_sep(p.p[1]) && !nt_prefix)
	{
		return false;
	}
	/* \\?\X:, \\.\X: and \??\X: are a drive's own paths. */
	const bool device = nt_prefix || (p.len >= 4 && (p.p[2] == '?' || p.p[2] == '.') && is_sep(p.p[3]));
	if (device && p.len >= 6 && isalpha(p.p[4]) && p.p[5] == ':')
	{
		return false;
	}
	return true;
}

bool pt_is_remote_file_path(dd_string value)
{
	if (value.len >= 7 && ascii_ieq_n(value.p, (const uint8_t*)"file://", 7))
	{
		size_t host_end = 7;
		while (host_end < value.len && value.p[host_end] != '/' && value.p[host_end] != '\\')
		{
			host_end++;
		}
		const size_t host_len = host_end - 7;
		const bool local_host = host_len == 0 ||
		                        (host_len == 9 && ascii_ieq_n(value.p + 7, (const uint8_t*)"localhost", 9));
		if (!local_host)
		{
			return true;
		}
	}
	if (!pt_windows_path_semantics())
	{
		return false;
	}
	/* Room for a path and the current folder before it, within the compiler's limit on a frame; one that does not fit
	   is refused. */
	uint8_t storage[4 * PT_URL_CAP - 1024];
	dd_arena scratch;
	dd_arena_init(&scratch, dd_slice_u8_make(storage, sizeof storage));
	const dd_string path = pt_absolute_file_path(value, &scratch);
	return scratch.failed || windows_remote_path(path);
}

dd_string pt_absolute_file_path(dd_string value, dd_arena* out)
{
	dd_string path = value;
	if (path.len >= 7 && ascii_ieq_n(path.p, (const uint8_t*)"file://", 7))
	{
		path = file_url_to_path(path, out);
	}
	const bool drive = path.len >= 3 && isalpha(path.p[0]) && path.p[1] == ':' && is_sep(path.p[2]);
	const bool rooted = path.len > 0 && is_sep(path.p[0]);
	if (drive || rooted)
	{
		return dd_arena_string(out, path);
	}
	uint8_t cur_buf[PT_URL_CAP];
	dd_string cur;
	if (sys_folder_path(SYS_FOLDER_CURRENT, dd_slice_u8_make(cur_buf, sizeof cur_buf), &cur, NULL) != DD_OK ||
	    cur.len == 0)
	{
		return dd_arena_string(out, path);
	}
	const uint8_t sep = pt_windows_path_semantics() ? (uint8_t)'\\' : (uint8_t)'/';
	const bool need_sep = !is_sep(cur.p[cur.len - 1]);
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, cur.len + (need_sep ? 1u : 0u) + path.len + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	memcpy(buf, cur.p, cur.len);
	size_t len = cur.len;
	if (need_sep)
	{
		buf[len++] = sep;
	}
	memcpy(buf + len, path.p, path.len);
	len += path.len;
	buf[len] = 0;
	return dd_string_make(buf, len);
}

bool pt_url_copy(char dst[PT_URL_CAP], dd_string url)
{
	if (url.len >= PT_URL_CAP)
	{
		return false;
	}
	if (url.len != 0)
	{
		memcpy(dst, url.p, url.len);
	}
	dst[url.len] = 0;
	return true;
}

dd_status pt_read_local_file(dd_string path, size_t max_bytes, dd_arena* out, dd_string* bytes)
{
	*bytes = dd_string_make(NULL, 0);
	size_t size = 0;
	const dd_status probe = sys_file_read_all(path, dd_slice_u8_make(NULL, 0), &size, NULL);
	if (probe == DD_OK)
	{
		return size == 0 ? DD_OK : DD_CHANGED;
	}
	if (probe != DD_TOO_SMALL)
	{
		return probe;
	}
	if (size > max_bytes)
	{
		return DD_TOO_LARGE;
	}
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, size + 1, 1);
	if (buf == NULL)
	{
		return DD_NO_MEMORY;
	}
	size_t got = 0;
	const dd_status st = sys_file_read_all(path, dd_slice_u8_make(buf, size), &got, NULL);
	if (st != DD_OK)
	{
		return st;
	}
	buf[got] = 0;
	*bytes = dd_string_make(buf, got);
	return DD_OK;
}

dd_string pt_typed_url(dd_string text, dd_arena* out)
{
	const dd_string trimmed = txt_str_trim(text);
	if (trimmed.len == 0)
	{
		return dd_string_make(NULL, 0);
	}
	if (pt_has_scheme(trimmed))
	{
		uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, trimmed.len + 1, 1);
		if (buf == NULL)
		{
			return dd_string_make(NULL, 0);
		}
		memcpy(buf, trimmed.p, trimmed.len);
		for (size_t i = 0; i < trimmed.len && buf[i] != ':'; ++i)
		{
			buf[i] = ascii_lower(buf[i]);
		}
		buf[trimmed.len] = 0;
		return dd_string_make(buf, trimmed.len);
	}
	if (is_drive_path(trimmed) || is_sep(trimmed.p[0]))
	{
		return dd_arena_string(out, trimmed);
	}
	const dd_arena_mark mark = dd_arena_save(out);
	const dd_string local = pt_absolute_file_path(trimmed, out);
	sys_file_info info;
	if (local.len != 0 && sys_path_info(local, &info, NULL) == DD_OK)
	{
		return local;
	}
	dd_arena_restore(out, mark);
	return arena_concat2(out, dd_string_cstr("https://"), trimmed);
}

dd_string pt_html_escape(dd_string text, dd_arena* out)
{
	size_t needed = 0;
	for (size_t i = 0; i < text.len; ++i)
	{
		switch (text.p[i])
		{
		case '&': needed += 5; break;
		case '<':
		case '>': needed += 4; break;
		case '"': needed += 6; break;
		default: needed += 1; break;
		}
	}
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, needed + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	size_t pos = 0;
	for (size_t i = 0; i < text.len; ++i)
	{
		switch (text.p[i])
		{
		case '&':
			memcpy(buf + pos, "&amp;", 5);
			pos += 5;
			break;
		case '<':
			memcpy(buf + pos, "&lt;", 4);
			pos += 4;
			break;
		case '>':
			memcpy(buf + pos, "&gt;", 4);
			pos += 4;
			break;
		case '"':
			memcpy(buf + pos, "&quot;", 6);
			pos += 6;
			break;
		default: buf[pos++] = text.p[i]; break;
		}
	}
	buf[pos] = 0;
	return dd_string_make(buf, pos);
}

dd_string pt_plain_text_page(dd_string bytes, dd_string content_type, dd_arena* out)
{
	const dd_string utf8 = wv_decode_to_utf8(bytes, content_type, out);
	const dd_string escaped = pt_html_escape(utf8, out);
	const dd_string head = dd_string_cstr("<html><body><pre style=\"white-space:pre-wrap\">");
	const dd_string tail = dd_string_cstr("</pre></body></html>");
	return arena_concat2(out, head, arena_concat2(out, escaped, tail));
}

size_t pt_suggest_urls(const pt_history_entry* history, size_t history_count, dd_string text, dd_slice_string out,
                       size_t* match_offsets, size_t* match_lengths)
{
	size_t count = 0;
	const size_t cap = out.len < PT_MAX_SUGGESTIONS ? out.len : PT_MAX_SUGGESTIONS;
	for (size_t i = history_count; i-- > 0 && count < cap;)
	{
		const dd_string url = dd_string_cstr(history[i].url);
		if (url.len == 0)
		{
			continue;
		}
		const size_t at = text.len == 0 ? 0 : pt_find_ignoring_case(url, text);
		if (at == SIZE_MAX)
		{
			continue;
		}
		bool dup = false;
		for (size_t k = 0; k < count; ++k)
		{
			if (dd_string_eq(out.p[k], url))
			{
				dup = true;
				break;
			}
		}
		if (!dup)
		{
			out.p[count] = url;
			if (match_offsets != NULL)
			{
				match_offsets[count] = at;
			}
			if (match_lengths != NULL)
			{
				match_lengths[count] = text.len;
			}
			count++;
		}
	}
	for (size_t i = 0; i < PT_BOOKMARK_COUNT && count < cap; ++i)
	{
		const dd_string url = pt_bookmarks[i].url;
		const size_t at = text.len == 0 ? 0 : pt_find_ignoring_case(url, text);
		if (at == SIZE_MAX)
		{
			continue;
		}
		bool dup = false;
		for (size_t k = 0; k < count; ++k)
		{
			if (dd_string_eq(out.p[k], url))
			{
				dup = true;
				break;
			}
		}
		if (!dup)
		{
			out.p[count] = url;
			if (match_offsets != NULL)
			{
				match_offsets[count] = at;
			}
			if (match_lengths != NULL)
			{
				match_lengths[count] = text.len;
			}
			count++;
		}
	}
	return count;
}

size_t pt_command_line_tokens(dd_string command_line, dd_slice_u8 storage, dd_slice_string out)
{
	size_t count = 0;
	size_t used = 0;
	size_t i = 0;
	while (i < command_line.len && count < out.len)
	{
		while (i < command_line.len && (command_line.p[i] == ' ' || command_line.p[i] == '\t'))
		{
			i++;
		}
		if (i >= command_line.len)
		{
			break;
		}
		uint8_t quote = 0;
		const size_t start = used;
		if (command_line.p[i] == '"' || command_line.p[i] == '\'')
		{
			quote = command_line.p[i++];
		}
		while (i < command_line.len)
		{
			const uint8_t c = command_line.p[i];
			if (quote != 0)
			{
				if (c == quote)
				{
					i++;
					break;
				}
			}
			else if (c == ' ' || c == '\t')
			{
				break;
			}
			if (used + 1 < storage.len)
			{
				storage.p[used++] = c;
			}
			i++;
		}
		if (used < storage.len)
		{
			storage.p[used++] = 0;
		}
		out.p[count++] = dd_string_make(storage.p + start, used > start ? used - start - 1 : 0);
	}
	return count;
}

static dd_string escape_mnemonic(dd_string s, dd_arena* out)
{
	size_t extra = 0;
	for (size_t i = 0; i < s.len; ++i)
	{
		if (s.p[i] == '&')
		{
			extra++;
		}
	}
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, s.len + extra + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	size_t pos = 0;
	for (size_t i = 0; i < s.len; ++i)
	{
		buf[pos++] = s.p[i];
		if (s.p[i] == '&')
		{
			buf[pos++] = '&';
		}
	}
	buf[pos] = 0;
	return dd_string_make(buf, pos);
}

dd_string pt_menu_text(dd_string text, dd_arena* out)
{
	enum
	{
		LONGEST = 60
	};
	if (text.len >= 8 && memcmp(text.p, "https://", 8) == 0)
	{
		text = dd_string_make(text.p + 8, text.len - 8);
	}
	else if (text.len >= 7 && memcmp(text.p, "http://", 7) == 0)
	{
		text = dd_string_make(text.p + 7, text.len - 7);
	}
	if (text.len <= LONGEST)
	{
		return escape_mnemonic(text, out);
	}
	size_t head = LONGEST / 3;
	while (head > 0 && txt_utf8_is_continuation(text.p[head]))
	{
		head--;
	}
	size_t tail = text.len - (LONGEST - head - 1);
	while (tail < text.len && txt_utf8_is_continuation(text.p[tail]))
	{
		tail++;
	}
	const size_t tail_len = text.len - tail;
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, head + 3 + tail_len + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	memcpy(buf, text.p, head);
	buf[head] = 0xE2;
	buf[head + 1] = 0x80;
	buf[head + 2] = 0xA6;
	memcpy(buf + head + 3, text.p + tail, tail_len);
	const size_t n = head + 3 + tail_len;
	buf[n] = 0;
	return escape_mnemonic(dd_string_make(buf, n), out);
}
