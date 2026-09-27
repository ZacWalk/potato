/* wv_core.c - what the rest of the engine builds with: vectors, maps and strings in arenas, CSS lengths and
   calc(), colours, keyword tables, charset decoding, and the host global. */

#include "wv_internal.h"

static const wv_host* g_host;

void wv_set_host(const wv_host* host)
{
	g_host = host;
}

const wv_host* wv_current_host(void)
{
	return g_host;
}

const char wv_empty[] = "";

/* ---- Vectors and maps -------------------------------------------------------------------------------------- */

void* wv_grow_(dd_arena* a, void* p, uint32_t* cap, uint32_t need, size_t size)
{
	uint32_t grown = *cap < 4 ? 4 : *cap;
	while (grown < need)
	{
		if (grown > UINT32_MAX / 2)
		{
			grown = need;
			break;
		}
		grown *= 2;
	}
	if ((uint64_t)grown * size > SIZE_MAX / 2)
	{
		a->failed = true;
		return p;
	}
	void* q = dd_arena_grow(a, p, (size_t)*cap * size, (size_t)grown * size, 8);
	if (q == NULL)
	{
		return p;
	}
	*cap = grown;
	return q;
}

uint32_t wv_hash_bytes(const void* p, size_t len, bool icase)
{
	const uint8_t* b = (const uint8_t*)p;
	uint32_t h = 2166136261u;
	for (size_t i = 0; i < len; i++)
	{
		h = (h ^ (uint32_t)(icase ? wv_ascii_lower(b[i]) : b[i])) * 16777619u;
	}
	return h;
}

static bool map_key_eq(const wv_map* m, const wv_map_slot* s, const void* key, size_t len, uint32_t hash)
{
	if (s->hash != hash || s->len != len)
	{
		return false;
	}
	if (!m->icase)
	{
		return memcmp(s->key, key, len) == 0;
	}
	const uint8_t* x = (const uint8_t*)s->key;
	const uint8_t* y = (const uint8_t*)key;
	for (size_t i = 0; i < len; i++)
	{
		if (wv_ascii_lower(x[i]) != wv_ascii_lower(y[i]))
		{
			return false;
		}
	}
	return true;
}

void** wv_map_find(const wv_map* m, const void* key, size_t len)
{
	if (m->cap == 0)
	{
		return NULL;
	}
	uint32_t hash = wv_hash_bytes(key, len, m->icase);
	for (uint32_t i = hash & (m->cap - 1);; i = (i + 1) & (m->cap - 1))
	{
		wv_map_slot* s = &m->slots[i];
		if (s->key == NULL)
		{
			return NULL;
		}
		if (map_key_eq(m, s, key, len, hash))
		{
			return &s->value;
		}
	}
}

static bool map_rehash(wv_map* m, dd_arena* a, uint32_t cap)
{
	wv_map_slot* slots = (wv_map_slot*)dd_arena_array(a, cap, sizeof *slots, 8);
	if (slots == NULL)
	{
		return false;
	}
	for (uint32_t i = 0; i < m->cap; i++)
	{
		wv_map_slot* s = &m->slots[i];
		if (s->key == NULL)
		{
			continue;
		}
		uint32_t j = s->hash & (cap - 1);
		while (slots[j].key != NULL)
		{
			j = (j + 1) & (cap - 1);
		}
		slots[j] = *s;
	}
	m->slots = slots;
	m->cap = cap;
	return true;
}

void** wv_map_put(wv_map* m, dd_arena* a, const void* key, size_t len)
{
	void** found = wv_map_find(m, key, len);
	if (found != NULL)
	{
		return found;
	}
	if ((m->count + 1) * 10 > m->cap * 7 && !map_rehash(m, a, m->cap ? m->cap * 2 : 16))
	{
		return NULL;
	}
	char* copy = (char*)dd_arena_alloc_uninit(a, len + 1, 1);
	if (copy == NULL)
	{
		return NULL;
	}
	if (len)
	{
		memcpy(copy, key, len);
	}
	copy[len] = 0;
	uint32_t hash = wv_hash_bytes(key, len, m->icase);
	uint32_t i = hash & (m->cap - 1);
	while (m->slots[i].key != NULL)
	{
		i = (i + 1) & (m->cap - 1);
	}
	m->slots[i].key = copy;
	m->slots[i].len = (uint32_t)len;
	m->slots[i].hash = hash;
	m->slots[i].value = NULL;
	m->count++;
	return &m->slots[i].value;
}

/* ---- Strings ----------------------------------------------------------------------------------------------- */

const char* wv_strndup(dd_arena* a, const char* p, size_t n)
{
	char* s = (char*)dd_arena_alloc_uninit(a, n + 1, 1);
	if (s == NULL)
	{
		return wv_empty;
	}
	if (n)
	{
		memcpy(s, p, n);
	}
	s[n] = 0;
	return s;
}

const char* wv_concat(dd_arena* a, const char* x, const char* y)
{
	size_t nx = strlen(x);
	size_t ny = strlen(y);
	char* s = (char*)dd_arena_alloc_uninit(a, nx + ny + 1, 1);
	if (s == NULL)
	{
		return wv_empty;
	}
	memcpy(s, x, nx);
	memcpy(s + nx, y, ny + 1);
	return s;
}

const char* wv_concat3(dd_arena* a, const char* x, const char* y, const char* z)
{
	wv_sb b;
	wv_sb_init(&b, a);
	wv_sb_adds(&b, x);
	wv_sb_adds(&b, y);
	wv_sb_adds(&b, z);
	return wv_sb_str(&b);
}

static const char* vprintf_in(dd_arena* a, const char* fmt, va_list args)
{
	va_list measure;
	va_copy(measure, args);
	int n = vsnprintf(NULL, 0, fmt, measure);
	va_end(measure);
	if (n < 0)
	{
		return wv_empty;
	}
	char* s = (char*)dd_arena_alloc_uninit(a, (size_t)n + 1, 1);
	if (s == NULL)
	{
		return wv_empty;
	}
	(void)vsnprintf(s, (size_t)n + 1, fmt, args);
	return s;
}

const char* wv_printf(dd_arena* a, const char* fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	const char* s = vprintf_in(a, fmt, args);
	va_end(args);
	return s;
}

void wv_sb_init(wv_sb* b, dd_arena* a)
{
	b->p = NULL;
	b->len = 0;
	b->cap = 0;
	b->a = a;
}

static bool sb_reserve(wv_sb* b, size_t more)
{
	if (b->len + more + 1 <= b->cap)
	{
		return true;
	}
	size_t cap = b->cap ? b->cap : 32;
	while (cap < b->len + more + 1)
	{
		cap *= 2;
	}
	char* p = (char*)dd_arena_grow(b->a, b->p, b->cap, cap, 1);
	if (p == NULL)
	{
		return false;
	}
	b->p = p;
	b->cap = cap;
	return true;
}

void wv_sb_add(wv_sb* b, const char* p, size_t n)
{
	if (n == 0 || !sb_reserve(b, n))
	{
		return;
	}
	memcpy(b->p + b->len, p, n);
	b->len += n;
	b->p[b->len] = 0;
}

void wv_sb_addc(wv_sb* b, char c)
{
	wv_sb_add(b, &c, 1);
}

void wv_sb_addf(wv_sb* b, const char* fmt, ...)
{
	char small[256];
	va_list args;
	va_start(args, fmt);
	va_list again;
	va_copy(again, args);
	int n = vsnprintf(small, sizeof small, fmt, args);
	va_end(args);
	if (n < 0)
	{
		va_end(again);
		return;
	}
	if ((size_t)n < sizeof small)
	{
		wv_sb_add(b, small, (size_t)n);
	}
	else if (sb_reserve(b, (size_t)n))
	{
		(void)vsnprintf(b->p + b->len, (size_t)n + 1, fmt, again);
		b->len += (size_t)n;
	}
	va_end(again);
}

void wv_sb_utf8(wv_sb* b, uint32_t ch)
{
	char out[4];
	size_t n;
	if (ch < 0x80)
	{
		out[0] = (char)ch;
		n = 1;
	}
	else if (ch < 0x800)
	{
		out[0] = (char)(0xC0 | ch >> 6);
		out[1] = (char)(0x80 | (ch & 0x3F));
		n = 2;
	}
	else if (ch < 0x10000)
	{
		out[0] = (char)(0xE0 | ch >> 12);
		out[1] = (char)(0x80 | (ch >> 6 & 0x3F));
		out[2] = (char)(0x80 | (ch & 0x3F));
		n = 3;
	}
	else
	{
		out[0] = (char)(0xF0 | ch >> 18);
		out[1] = (char)(0x80 | (ch >> 12 & 0x3F));
		out[2] = (char)(0x80 | (ch >> 6 & 0x3F));
		out[3] = (char)(0x80 | (ch & 0x3F));
		n = 4;
	}
	wv_sb_add(b, out, n);
}

const char* wv_sb_str(wv_sb* b)
{
	return b->p && !b->a->failed ? b->p : wv_empty;
}

int wv_nicmp(const char* l, const char* r, size_t count)
{
	for (size_t i = 0; i < count; ++i)
	{
		int left = wv_ascii_lower((unsigned char)l[i]);
		int right = wv_ascii_lower((unsigned char)r[i]);
		if (left != right)
		{
			return left - right;
		}
		if (left == 0)
		{
			return 0;
		}
	}
	return 0;
}

int wv_icmp(const char* l, const char* r)
{
	if (l == r)
	{
		return 0;
	}
	if (l == NULL)
	{
		return 1;
	}
	if (r == NULL)
	{
		return -1;
	}
	for (;; ++l, ++r)
	{
		int left = wv_ascii_lower((unsigned char)*l);
		int right = wv_ascii_lower((unsigned char)*r);
		if (left != right)
		{
			return left - right;
		}
		if (left == 0)
		{
			return 0;
		}
	}
}

bool wv_ieq_n(const char* l, size_t n, const char* r)
{
	size_t rn = strlen(r);
	return rn == n && (n == 0 || wv_nicmp(l, r, n) == 0);
}

bool wv_starts(const char* text, const char* with)
{
	while (*with != 0)
	{
		if (tolower((unsigned char)*text) != tolower((unsigned char)*with))
		{
			return false;
		}
		++text;
		++with;
	}
	return true;
}

bool wv_ends_with(const char* text, const char* with)
{
	size_t n = strlen(text);
	size_t w = strlen(with);
	return n >= w && memcmp(text + n - w, with, w) == 0;
}

void wv_trim_view(const char** p, size_t* n)
{
	while (*n && wv_is_space_char((unsigned char)**p))
	{
		++*p;
		--*n;
	}
	while (*n && wv_is_space_char((unsigned char)(*p)[*n - 1]))
	{
		--*n;
	}
}

const char* wv_trim_n(dd_arena* a, const char* p, size_t n)
{
	wv_trim_view(&p, &n);
	return wv_strndup(a, p, n);
}

const char* wv_trim(dd_arena* a, const char* s)
{
	return wv_trim_n(a, s, strlen(s));
}

const char* wv_trim_lower_n(dd_arena* a, const char* p, size_t n)
{
	wv_trim_view(&p, &n);
	char* s = (char*)dd_arena_alloc_uninit(a, n + 1, 1);
	if (s == NULL)
	{
		return wv_empty;
	}
	for (size_t i = 0; i < n; i++)
	{
		s[i] = (char)tolower((unsigned char)p[i]);
	}
	s[n] = 0;
	return s;
}

const char* wv_trim_lower(dd_arena* a, const char* s)
{
	return wv_trim_lower_n(a, s, strlen(s));
}

const char* wv_lower(dd_arena* a, const char* s)
{
	size_t n = strlen(s);
	char* r = (char*)dd_arena_alloc_uninit(a, n + 1, 1);
	if (r == NULL)
	{
		return wv_empty;
	}
	for (size_t i = 0; i <= n; i++)
	{
		r[i] = (char)wv_ascii_lower((unsigned char)s[i]);
	}
	return r;
}

const char* wv_substr(dd_arena* a, const char* s, size_t from, size_t count)
{
	size_t n = strlen(s);
	if (from >= n)
	{
		return wv_empty;
	}
	if (count == WV_NPOS || count > n - from)
	{
		count = n - from;
	}
	return wv_strndup(a, s + from, count);
}

size_t wv_find(const char* s, const char* what, size_t from)
{
	size_t n = strlen(s);
	if (from > n)
	{
		return WV_NPOS;
	}
	const char* f = strstr(s + from, what);
	return f ? (size_t)(f - s) : WV_NPOS;
}

size_t wv_find_c(const char* s, char c, size_t from)
{
	size_t n = strlen(s);
	if (from >= n)
	{
		return WV_NPOS;
	}
	const char* f = memchr(s + from, c, n - from);
	return f ? (size_t)(f - s) : WV_NPOS;
}

size_t wv_find_first_of(const char* s, const char* chars, size_t from)
{
	size_t n = strlen(s);
	for (size_t i = from; i < n; i++)
	{
		if (strchr(chars, s[i]))
		{
			return i;
		}
	}
	return WV_NPOS;
}

size_t wv_find_first_not_of(const char* s, const char* chars, size_t from)
{
	size_t n = strlen(s);
	for (size_t i = from; i < n; i++)
	{
		if (!strchr(chars, s[i]))
		{
			return i;
		}
	}
	return WV_NPOS;
}

size_t wv_find_last_of(const char* s, char c)
{
	const char* f = strrchr(s, c);
	return f ? (size_t)(f - s) : WV_NPOS;
}

int wv_stoi(const char* s, int def)
{
	char* end = NULL;
	const int64_t v = strtoll(s, &end, 10);
	if (end == s)
	{
		return def;
	}
	return v > INT32_MAX ? INT32_MAX : v < INT32_MIN ? INT32_MIN : (int)v;
}

long wv_stol(const char* s, int base, long def)
{
	char* end = NULL;
	long v = strtol(s, &end, base);
	return end != s ? v : def;
}

/* ---- CSS numbers and dimensions ----------------------------------------------------------------------------- */

enum
{
	/* The longest number text read; a longer one has no float it needs to be, and is refused. */
	WV_NUMBER_TEXT_MAX = 64
};

static bool css_digit_at(const char* s, size_t len, size_t i)
{
	return i < len && s[i] >= '0' && s[i] <= '9';
}

bool wv_css_scan_number(const char* s, size_t len, size_t* pos, float* out)
{
	const size_t start = *pos;
	size_t i = start;
	if (i < len && (s[i] == '+' || s[i] == '-'))
	{
		++i;
	}
	size_t digits = 0;
	while (css_digit_at(s, len, i))
	{
		++i;
		++digits;
	}
	if (i < len && s[i] == '.')
	{
		++i;
		size_t fraction = 0;
		while (css_digit_at(s, len, i))
		{
			++i;
			++fraction;
		}
		if (fraction == 0)
		{
			return false;
		}
		digits += fraction;
	}
	if (digits == 0 || i - start > WV_NUMBER_TEXT_MAX)
	{
		return false;
	}
	/* An 'e' that begins an exponent is refused; one that begins a unit, as in 2em or 1ex, is left for the unit. */
	if (i < len && (s[i] == 'e' || s[i] == 'E'))
	{
		const size_t exponent = i + 1 < len && (s[i + 1] == '+' || s[i + 1] == '-') ? i + 2 : i + 1;
		if (css_digit_at(s, len, exponent))
		{
			return false;
		}
	}
	char text[WV_NUMBER_TEXT_MAX + 1];
	memcpy(text, s + start, i - start);
	text[i - start] = 0;
	char* end = NULL;
	const double v = strtod(text, &end);
	if (end != text + (i - start) || v > WV_MAX_PX || v < -WV_MAX_PX)
	{
		return false;
	}
	*out = (float)v;
	*pos = i;
	return true;
}

bool wv_css_scan_unit(const char* s, size_t len, size_t* pos, wv_css_units* units)
{
	size_t i = *pos;
	if (i < len && s[i] == '%')
	{
		*units = WV_CSS_UNITS_PERCENTAGE;
		*pos = i + 1;
		return true;
	}
	const size_t start = i;
	while (i < len && ((s[i] >= 'a' && s[i] <= 'z') || (s[i] >= 'A' && s[i] <= 'Z')))
	{
		++i;
	}
	if (i == start)
	{
		*units = WV_CSS_UNITS_NONE;
		return true;
	}
	const int index = wv_value_index_n(s + start, i - start, WV_CSS_UNITS_STRINGS, -1, ';');
	if (index <= (int)WV_CSS_UNITS_NONE)
	{
		return false;
	}
	*units = (wv_css_units)index;
	*pos = i;
	return true;
}

bool wv_css_parse_number(const char* s, size_t len, float* out)
{
	size_t pos = 0;
	return wv_css_scan_number(s, len, &pos, out) && pos == len;
}

bool wv_css_parse_dimension(const char* s, size_t len, float* value, wv_css_units* units)
{
	size_t pos = 0;
	return wv_css_scan_number(s, len, &pos, value) && wv_css_scan_unit(s, len, &pos, units) && pos == len;
}

int wv_value_index_n(const char* val, size_t len, const char* strings, int def, char delim)
{
	int idx = 0;
	const char* start = strings;
	const char* strings_end = strings + strlen(strings);
	while (start < strings_end)
	{
		const char* end = start;
		while (*end && *end != delim)
		{
			end++;
		}
		size_t n = (size_t)(end - start);
		if (n == len && (n == 0 || wv_nicmp(start, val, n) == 0))
		{
			return idx;
		}
		idx++;
		if (end == strings_end)
		{
			break;
		}
		start = end + 1;
	}
	return def;
}

static bool one_of(char c, const char* chars)
{
	for (; *chars; chars++)
	{
		if (*chars == c)
		{
			return true;
		}
	}
	return false;
}

/* A delimiter inside quotes or inside a parenthesised group never splits. CSS values rely on both:
   `url(data:image/svg+xml;base64,..)` carries the declaration separator, and `margin: calc(1px + 2px) 0` the
   value separator. */
wv_strs wv_split(dd_arena* a, const char* s, const char* delims, const char* quotes)
{
	wv_strs out = {0};
	if (s == NULL || s[0] == 0)
	{
		return out;
	}
	if (wv_find_first_not_of(s, delims, 0) == WV_NPOS)
	{
		WV_PUSH(a, &out, wv_strdup(a, s));
		return out;
	}
	char quote = 0;
	int depth = 0;
	const char* start = s;
	const char* p = s;
	for (; *p; p++)
	{
		char c = *p;
		if (quote)
		{
			if (c == quote)
			{
				quote = 0;
			}
			continue;
		}
		if (one_of(c, quotes))
		{
			quote = c;
			continue;
		}
		if (c == '(')
		{
			++depth;
		}
		else if (c == ')' && depth)
		{
			--depth;
		}
		if (depth || !one_of(c, delims))
		{
			continue;
		}
		const char* q = start;
		size_t n = (size_t)(p - start);
		wv_trim_view(&q, &n);
		if (n)
		{
			WV_PUSH(a, &out, wv_strndup(a, q, n));
		}
		start = p + 1;
	}
	const char* q = start;
	size_t n = (size_t)(p - start);
	wv_trim_view(&q, &n);
	if (n)
	{
		WV_PUSH(a, &out, wv_strndup(a, q, n));
	}
	return out;
}

size_t wv_find_close_bracket(const char* s, size_t off, char open_b, char close_b)
{
	int cnt = 0;
	size_t n = strlen(s);
	for (size_t i = off; i < n; i++)
	{
		if (s[i] == open_b)
		{
			cnt++;
		}
		else if (s[i] == close_b)
		{
			cnt--;
			if (!cnt)
			{
				return i;
			}
		}
	}
	return WV_NPOS;
}

const char* wv_make_url(dd_arena* a, const char* url, const char* base)
{
	const wv_host* h = g_host;
	if (h == NULL || h->resolve_url == NULL)
	{
		return url;
	}
	dd_string r = h->resolve_url(h->ctx, wv_s(base), wv_s(url), a);
	return r.p ? (const char*)r.p : url;
}

void wv_transform_text(char* text, wv_text_transform tt)
{
	if (text == NULL || text[0] == 0)
	{
		return;
	}
	switch (tt)
	{
	case WV_TEXT_TRANSFORM_CAPITALIZE: text[0] = (char)toupper((unsigned char)text[0]); break;
	case WV_TEXT_TRANSFORM_UPPERCASE:
		for (char* c = text; *c; c++)
		{
			*c = (char)toupper((unsigned char)*c);
		}
		break;
	case WV_TEXT_TRANSFORM_LOWERCASE:
		for (char* c = text; *c; c++)
		{
			*c = (char)tolower((unsigned char)*c);
		}
		break;
	case WV_TEXT_TRANSFORM_NONE: break;
	}
}

/* ---- Lengths and calc() ------------------------------------------------------------------------------------ */

int wv_length_calc_percent(const wv_length* l, int width)
{
	if (l->calc)
	{
		double v = (double)l->calc_percent / 100.0 * width + (double)l->calc_fixed;
		if (l->calc_has_hi)
		{
			v = fmin(v, (double)l->calc_hi.percent / 100.0 * width + (double)l->calc_hi.fixed);
		}
		if (l->calc_has_lo)
		{
			v = fmax(v, (double)l->calc_lo.percent / 100.0 * width + (double)l->calc_lo.fixed);
		}
		return wv_px_d(v);
	}
	if (!wv_length_is_predefined(l))
	{
		if (l->units == WV_CSS_UNITS_PERCENTAGE)
		{
			return wv_px_d((double)width * (double)wv_length_val(l) / 100.0);
		}
		return (int)wv_length_val(l);
	}
	return 0;
}

static bool bound_eq(const wv_calc_bound* a, const wv_calc_bound* b)
{
	return a->percent == b->percent && a->fixed == b->fixed && a->em == b->em && a->rem == b->rem && a->vw == b->vw &&
	       a->vh == b->vh;
}

bool wv_length_eq(const wv_length* a, const wv_length* b)
{
	if (a->predefined != b->predefined || a->calc != b->calc)
	{
		return false;
	}
	if (a->calc)
	{
		return a->calc_percent == b->calc_percent && a->calc_fixed == b->calc_fixed && a->calc_em == b->calc_em &&
		       a->calc_rem == b->calc_rem && a->calc_vw == b->calc_vw && a->calc_vh == b->calc_vh &&
		       a->calc_has_lo == b->calc_has_lo && a->calc_has_hi == b->calc_has_hi &&
		       (!a->calc_has_lo || bound_eq(&a->calc_lo, &b->calc_lo)) &&
		       (!a->calc_has_hi || bound_eq(&a->calc_hi, &b->calc_hi));
	}
	if (a->predefined)
	{
		return a->predef_value == b->predef_value;
	}
	return a->value == b->value && a->units == b->units;
}

static void resolve_bound(wv_calc_bound* b, float font_size, float root_font_size, float vw, float vh)
{
	b->fixed = wv_px_clamp_f(b->fixed + b->em * (font_size - 16.0f) + b->rem * (root_font_size - 16.0f) +
	                         b->vw * vw / 100.0f + b->vh * vh / 100.0f);
	b->em = b->rem = b->vw = b->vh = 0;
}

void wv_length_resolve_calc(wv_length* l, float font_size, float root_font_size, float vw, float vh)
{
	if (!l->calc)
	{
		return;
	}
	l->calc_fixed = wv_px_clamp_f(l->calc_fixed + l->calc_em * (font_size - 16.0f) +
	                              l->calc_rem * (root_font_size - 16.0f) + l->calc_vw * vw / 100.0f +
	                              l->calc_vh * vh / 100.0f);
	l->calc_em = l->calc_rem = l->calc_vw = l->calc_vh = 0;
	resolve_bound(&l->calc_lo, font_size, root_font_size, vw, vh);
	resolve_bound(&l->calc_hi, font_size, root_font_size, vw, vh);
}

bool wv_is_calc(const char* text)
{
	return wv_starts(text, "calc(") || wv_starts(text, "min(") || wv_starts(text, "max(") || wv_starts(text, "clamp(");
}

float wv_resolve_term_to_px(float value, wv_css_units units)
{
	switch (units)
	{
	case WV_CSS_UNITS_EM: return value * 16.0f;
	case WV_CSS_UNITS_REM: return value * 16.0f;
	case WV_CSS_UNITS_EX: return value * 8.0f;
	case WV_CSS_UNITS_PT: return value * 96.0f / 72.0f;
	case WV_CSS_UNITS_PC: return value * 16.0f;
	case WV_CSS_UNITS_IN: return value * 96.0f;
	case WV_CSS_UNITS_CM: return value * 96.0f / 2.54f;
	case WV_CSS_UNITS_MM: return value * 96.0f / 25.4f;
	case WV_CSS_UNITS_VW:
	case WV_CSS_UNITS_VH: return 0;
	case WV_CSS_UNITS_NONE:
	case WV_CSS_UNITS_PERCENTAGE:
	case WV_CSS_UNITS_PX:
	case WV_CSS_UNITS_DPI:
	case WV_CSS_UNITS_DPCM:
	case WV_CSS_UNITS_VMIN:
	case WV_CSS_UNITS_VMAX: return value;
	}
	return value;
}

void wv_length_from_string(wv_length* l, const char* str, const char* predefs, int def)
{
	size_t len = strlen(str);
	if (wv_is_calc(str))
	{
		/* A calc() that does not read whole is refused like any other value. */
		if (!wv_length_parse_calc(l, str))
		{
			l->calc = false;
			l->predefined = true;
			l->predef_value = def;
		}
		return;
	}
	int predef = wv_value_index_n(str, len, predefs ? predefs : "", -1, ';');
	if (predef >= 0)
	{
		l->predefined = true;
		l->predef_value = predef;
		return;
	}
	float value = 0.0f;
	wv_css_units units = WV_CSS_UNITS_NONE;
	if (wv_css_parse_dimension(str, len, &value, &units))
	{
		l->predefined = false;
		l->value = value;
		l->units = units;
		return;
	}
	l->predefined = true;
	l->predef_value = def;
}

/* A calc() value as a sum of terms, each in its own unit: a length mixes them freely, and only resolve_calc knows
   what an em or a vw is. */
typedef struct calc_sum
{
	float number;
	float percent;
	float px;
	float em;
	float rem;
	float vw;
	float vh;
	/* Holds a length or a percentage, not only a number. */
	bool dimension;
} calc_sum;

static void calc_add(calc_sum* s, const calc_sum* o, float sign)
{
	s->number += sign * o->number;
	s->percent += sign * o->percent;
	s->px += sign * o->px;
	s->em += sign * o->em;
	s->rem += sign * o->rem;
	s->vw += sign * o->vw;
	s->vh += sign * o->vh;
	s->dimension = s->dimension || o->dimension;
}

static void calc_scale(calc_sum* s, float f)
{
	s->number *= f;
	s->percent *= f;
	s->px *= f;
	s->em *= f;
	s->rem *= f;
	s->vw *= f;
	s->vh *= f;
}

typedef struct calc_reader
{
	const char* text;
	size_t len;
	size_t pos;
	int depth;
} calc_reader;

static void calc_skip(calc_reader* r)
{
	while (r->pos < r->len && isspace((unsigned char)r->text[r->pos]))
	{
		++r->pos;
	}
}

/* A sum held between bounds; the lower wins. */
typedef struct calc_value
{
	calc_sum sum;
	calc_sum lo;
	calc_sum hi;
	bool has_lo;
	bool has_hi;
} calc_value;

static calc_value calc_value_of(const calc_sum* sum)
{
	calc_value v;
	memset(&v, 0, sizeof v);
	v.sum = *sum;
	return v;
}

static void calc_value_scale(calc_value* v, float f)
{
	calc_scale(&v->sum, f);
	calc_scale(&v->lo, f);
	calc_scale(&v->hi, f);
	if (f < 0.0f)
	{
		const calc_value old = *v;
		v->lo = old.hi;
		v->hi = old.lo;
		v->has_lo = old.has_hi;
		v->has_hi = old.has_lo;
	}
}

/* The sum of two values. Bounds on both sides cannot be kept apart: the right one is then its sum alone. */
static void calc_value_add(calc_value* v, const calc_value* right, float sign)
{
	calc_value other = *right;
	calc_value_scale(&other, sign);
	if (!v->has_lo && !v->has_hi && (other.has_lo || other.has_hi))
	{
		const calc_value left = *v;
		*v = other;
		other = left;
	}
	calc_add(&v->sum, &other.sum, 1.0f);
	calc_add(&v->lo, &other.sum, 1.0f);
	calc_add(&v->hi, &other.sum, 1.0f);
}

/* Compares two sums of a single unit, the same in both: -1, 0 or 1, or 2 where only layout can tell. */
static int calc_compare(const calc_sum* a, const calc_sum* b)
{
	const float x[7] = {a->number, a->percent, a->px, a->em, a->rem, a->vw, a->vh};
	const float y[7] = {b->number, b->percent, b->px, b->em, b->rem, b->vw, b->vh};
	int unit = -1;
	for (int i = 0; i < 7; i++)
	{
		if (x[i] == y[i])
		{
			continue;
		}
		if (unit >= 0)
		{
			return 2;
		}
		unit = i;
	}
	return unit < 0 ? 0 : x[unit] < y[unit] ? -1 : 1;
}

/* v held at most (upper) or at least to a limit. Two limits of one side that cannot be compared keep the first. */
static void calc_limit(calc_value* v, const calc_sum* limit, bool upper)
{
	bool* has = upper ? &v->has_hi : &v->has_lo;
	calc_sum* bound = upper ? &v->hi : &v->lo;
	const int tighter = upper ? -1 : 1;
	if (!v->has_lo && !v->has_hi)
	{
		const int order = calc_compare(limit, &v->sum);
		if (order != 2)
		{
			if (order == tighter)
			{
				v->sum = *limit;
			}
			return;
		}
	}
	if (!*has || calc_compare(limit, bound) == tighter)
	{
		*bound = *limit;
		*has = true;
	}
}

static bool calc_sum_read(calc_reader* r, calc_value* out);

static bool calc_function(const calc_reader* r, const char* name)
{
	const size_t n = strlen(name);
	return r->len - r->pos >= n && wv_nicmp(r->text + r->pos, name, n) == 0;
}

static bool calc_factor(calc_reader* r, calc_value* out)
{
	calc_skip(r);
	if (r->pos >= r->len)
	{
		return false;
	}
	const bool is_min = calc_function(r, "min(");
	const bool is_max = calc_function(r, "max(");
	const bool is_clamp = calc_function(r, "clamp(");
	if (is_min || is_max || is_clamp || r->text[r->pos] == '(' || calc_function(r, "calc("))
	{
		if (r->depth > 64)
		{
			return false;
		}
		while (r->text[r->pos] != '(')
		{
			r->pos++;
		}
		r->pos++;
		r->depth++;
		bool ok = calc_sum_read(r, out);
		int count = 1;
		calc_sum least = out->sum;
		while (ok && (is_min || is_max || is_clamp))
		{
			calc_skip(r);
			if (r->pos >= r->len || r->text[r->pos] != ',')
			{
				break;
			}
			r->pos++;
			calc_value next;
			if (!calc_sum_read(r, &next))
			{
				ok = false;
				break;
			}
			count++;
			if (is_clamp && count == 2)
			{
				*out = next;
			}
			else
			{
				calc_limit(out, &next.sum, is_min || is_clamp);
			}
		}
		if (ok && is_clamp)
		{
			ok = count == 3;
			calc_limit(out, &least, false);
		}
		r->depth--;
		if (!ok)
		{
			return false;
		}
		calc_skip(r);
		if (r->pos >= r->len || r->text[r->pos] != ')')
		{
			return false;
		}
		++r->pos;
		return true;
	}

	float value = 0.0f;
	wv_css_units u = WV_CSS_UNITS_NONE;
	if (!wv_css_scan_number(r->text, r->len, &r->pos, &value) || !wv_css_scan_unit(r->text, r->len, &r->pos, &u))
	{
		return false;
	}

	memset(out, 0, sizeof *out);
	calc_sum* sum = &out->sum;
	sum->dimension = u != WV_CSS_UNITS_NONE;
	switch (u)
	{
	case WV_CSS_UNITS_NONE: sum->number = value; break;
	case WV_CSS_UNITS_PERCENTAGE: sum->percent = value; break;
	case WV_CSS_UNITS_EM: sum->em = value; break;
	case WV_CSS_UNITS_REM: sum->rem = value; break;
	case WV_CSS_UNITS_VW: sum->vw = value; break;
	case WV_CSS_UNITS_VH: sum->vh = value; break;
	case WV_CSS_UNITS_VMIN:
	case WV_CSS_UNITS_VMAX: sum->vw = value; break;
	case WV_CSS_UNITS_IN:
	case WV_CSS_UNITS_CM:
	case WV_CSS_UNITS_MM:
	case WV_CSS_UNITS_EX:
	case WV_CSS_UNITS_PT:
	case WV_CSS_UNITS_PC:
	case WV_CSS_UNITS_PX:
	case WV_CSS_UNITS_DPI:
	case WV_CSS_UNITS_DPCM: sum->px = wv_resolve_term_to_px(value, u); break;
	}
	return true;
}

static bool calc_product(calc_reader* r, calc_value* out)
{
	if (!calc_factor(r, out))
	{
		return false;
	}
	for (;;)
	{
		calc_skip(r);
		if (r->pos >= r->len || (r->text[r->pos] != '*' && r->text[r->pos] != '/'))
		{
			return true;
		}
		bool divide = r->text[r->pos++] == '/';
		calc_value right;
		if (!calc_factor(r, &right))
		{
			return false;
		}
		/* One side of a product is a plain number, and a divisor always is. */
		if (divide)
		{
			if (right.sum.dimension || right.sum.number == 0)
			{
				return false;
			}
			calc_value_scale(out, 1.0f / right.sum.number);
		}
		else if (!right.sum.dimension)
		{
			calc_value_scale(out, right.sum.number);
		}
		else if (!out->sum.dimension)
		{
			calc_value_scale(&right, out->sum.number);
			*out = right;
		}
		else
		{
			return false;
		}
	}
}

static bool calc_sum_read(calc_reader* r, calc_value* out)
{
	if (!calc_product(r, out))
	{
		return false;
	}
	for (;;)
	{
		calc_skip(r);
		if (r->pos >= r->len || (r->text[r->pos] != '+' && r->text[r->pos] != '-'))
		{
			return true;
		}
		float sign = r->text[r->pos++] == '-' ? -1.0f : 1.0f;
		calc_value right;
		if (!calc_product(r, &right))
		{
			return false;
		}
		calc_value_add(out, &right, sign);
	}
}

/* A bare number in a length context is pixels. Each part is held finite and within WV_MAX_PX: the terms can overflow,
   and an infinite or NaN part would poison every sum it reaches. */
static wv_calc_bound calc_bound_of(const calc_sum* s)
{
	const wv_calc_bound b = {
		.percent = wv_px_clamp_f(s->percent),
		.fixed = wv_px_clamp_f(s->px + s->number + (s->em + s->rem) * 16.0f),
		.em = wv_px_clamp_f(s->em),
		.rem = wv_px_clamp_f(s->rem),
		.vw = wv_px_clamp_f(s->vw),
		.vh = wv_px_clamp_f(s->vh),
	};
	return b;
}

bool wv_length_parse_calc(wv_length* l, const char* str)
{
	memset(l, 0, sizeof *l);
	l->calc = true;
	l->predefined = true;

	calc_reader r = {str, strlen(str), 0, 0};
	const calc_sum zero = {0};
	calc_value value = calc_value_of(&zero);
	if (!calc_factor(&r, &value))
	{
		return false;
	}
	calc_skip(&r);
	if (r.pos < r.len)
	{
		return false;
	}
	const wv_calc_bound sum = calc_bound_of(&value.sum);
	l->calc_percent = sum.percent;
	l->calc_fixed = sum.fixed;
	l->calc_em = sum.em;
	l->calc_rem = sum.rem;
	l->calc_vw = sum.vw;
	l->calc_vh = sum.vh;
	l->calc_has_lo = value.has_lo;
	l->calc_has_hi = value.has_hi;
	if (value.has_lo)
	{
		l->calc_lo = calc_bound_of(&value.lo);
	}
	if (value.has_hi)
	{
		l->calc_hi = calc_bound_of(&value.hi);
	}
	return true;
}

/* ---- Colours ----------------------------------------------------------------------------------------------- */

typedef struct def_color
{
	const char* name;
	const char* rgb;
} def_color;

static const def_color g_def_colors[] = {
	{"transparent", "rgba(0, 0, 0, 0)"},
	{"AliceBlue", "#F0F8FF"},
	{"AntiqueWhite", "#FAEBD7"},
	{"Aqua", "#00FFFF"},
	{"Aquamarine", "#7FFFD4"},
	{"Azure", "#F0FFFF"},
	{"Beige", "#F5F5DC"},
	{"Bisque", "#FFE4C4"},
	{"Black", "#000000"},
	{"BlanchedAlmond", "#FFEBCD"},
	{"Blue", "#0000FF"},
	{"BlueViolet", "#8A2BE2"},
	{"Brown", "#A52A2A"},
	{"BurlyWood", "#DEB887"},
	{"CadetBlue", "#5F9EA0"},
	{"Chartreuse", "#7FFF00"},
	{"Chocolate", "#D2691E"},
	{"Coral", "#FF7F50"},
	{"CornflowerBlue", "#6495ED"},
	{"Cornsilk", "#FFF8DC"},
	{"Crimson", "#DC143C"},
	{"Cyan", "#00FFFF"},
	{"DarkBlue", "#00008B"},
	{"DarkCyan", "#008B8B"},
	{"DarkGoldenRod", "#B8860B"},
	{"DarkGray", "#A9A9A9"},
	{"DarkGrey", "#A9A9A9"},
	{"DarkGreen", "#006400"},
	{"DarkKhaki", "#BDB76B"},
	{"DarkMagenta", "#8B008B"},
	{"DarkOliveGreen", "#556B2F"},
	{"Darkorange", "#FF8C00"},
	{"DarkOrchid", "#9932CC"},
	{"DarkRed", "#8B0000"},
	{"DarkSalmon", "#E9967A"},
	{"DarkSeaGreen", "#8FBC8F"},
	{"DarkSlateBlue", "#483D8B"},
	{"DarkSlateGray", "#2F4F4F"},
	{"DarkSlateGrey", "#2F4F4F"},
	{"DarkTurquoise", "#00CED1"},
	{"DarkViolet", "#9400D3"},
	{"DeepPink", "#FF1493"},
	{"DeepSkyBlue", "#00BFFF"},
	{"DimGray", "#696969"},
	{"DimGrey", "#696969"},
	{"DodgerBlue", "#1E90FF"},
	{"FireBrick", "#B22222"},
	{"FloralWhite", "#FFFAF0"},
	{"ForestGreen", "#228B22"},
	{"Fuchsia", "#FF00FF"},
	{"Gainsboro", "#DCDCDC"},
	{"GhostWhite", "#F8F8FF"},
	{"Gold", "#FFD700"},
	{"GoldenRod", "#DAA520"},
	{"Gray", "#808080"},
	{"Grey", "#808080"},
	{"Green", "#008000"},
	{"GreenYellow", "#ADFF2F"},
	{"HoneyDew", "#F0FFF0"},
	{"HotPink", "#FF69B4"},
	{"Ivory", "#FFFFF0"},
	{"Khaki", "#F0E68C"},
	{"Lavender", "#E6E6FA"},
	{"LavenderBlush", "#FFF0F5"},
	{"LawnGreen", "#7CFC00"},
	{"LemonChiffon", "#FFFACD"},
	{"LightBlue", "#ADD8E6"},
	{"LightCoral", "#F08080"},
	{"LightCyan", "#E0FFFF"},
	{"LightGoldenRodYellow", "#FAFAD2"},
	{"LightGray", "#D3D3D3"},
	{"LightGrey", "#D3D3D3"},
	{"LightGreen", "#90EE90"},
	{"LightPink", "#FFB6C1"},
	{"LightSalmon", "#FFA07A"},
	{"LightSeaGreen", "#20B2AA"},
	{"LightSkyBlue", "#87CEFA"},
	{"LightSlateGray", "#778899"},
	{"LightSlateGrey", "#778899"},
	{"LightSteelBlue", "#B0C4DE"},
	{"LightYellow", "#FFFFE0"},
	{"Lime", "#00FF00"},
	{"LimeGreen", "#32CD32"},
	{"Linen", "#FAF0E6"},
	{"Magenta", "#FF00FF"},
	{"Maroon", "#800000"},
	{"MediumAquaMarine", "#66CDAA"},
	{"MediumBlue", "#0000CD"},
	{"MediumOrchid", "#BA55D3"},
	{"MediumPurple", "#9370D8"},
	{"MediumSeaGreen", "#3CB371"},
	{"MediumSlateBlue", "#7B68EE"},
	{"MediumSpringGreen", "#00FA9A"},
	{"MediumTurquoise", "#48D1CC"},
	{"MediumVioletRed", "#C71585"},
	{"MidnightBlue", "#191970"},
	{"MintCream", "#F5FFFA"},
	{"MistyRose", "#FFE4E1"},
	{"Moccasin", "#FFE4B5"},
	{"NavajoWhite", "#FFDEAD"},
	{"Navy", "#000080"},
	{"OldLace", "#FDF5E6"},
	{"Olive", "#808000"},
	{"OliveDrab", "#6B8E23"},
	{"Orange", "#FFA500"},
	{"OrangeRed", "#FF4500"},
	{"Orchid", "#DA70D6"},
	{"PaleGoldenRod", "#EEE8AA"},
	{"PaleGreen", "#98FB98"},
	{"PaleTurquoise", "#AFEEEE"},
	{"PaleVioletRed", "#D87093"},
	{"PapayaWhip", "#FFEFD5"},
	{"PeachPuff", "#FFDAB9"},
	{"Peru", "#CD853F"},
	{"Pink", "#FFC0CB"},
	{"Plum", "#DDA0DD"},
	{"PowderBlue", "#B0E0E6"},
	{"Purple", "#800080"},
	{"Red", "#FF0000"},
	{"RosyBrown", "#BC8F8F"},
	{"RoyalBlue", "#4169E1"},
	{"SaddleBrown", "#8B4513"},
	{"Salmon", "#FA8072"},
	{"SandyBrown", "#F4A460"},
	{"SeaGreen", "#2E8B57"},
	{"SeaShell", "#FFF5EE"},
	{"Sienna", "#A0522D"},
	{"Silver", "#C0C0C0"},
	{"SkyBlue", "#87CEEB"},
	{"SlateBlue", "#6A5ACD"},
	{"SlateGray", "#708090"},
	{"SlateGrey", "#708090"},
	{"Snow", "#FFFAFA"},
	{"SpringGreen", "#00FF7F"},
	{"SteelBlue", "#4682B4"},
	{"Tan", "#D2B48C"},
	{"Teal", "#008080"},
	{"Thistle", "#D8BFD8"},
	{"Tomato", "#FF6347"},
	{"Turquoise", "#40E0D0"},
	{"Violet", "#EE82EE"},
	{"Wheat", "#F5DEB3"},
	{"White", "#FFFFFF"},
	{"WhiteSmoke", "#F5F5F5"},
	{"Yellow", "#FFFF00"},
	{"YellowGreen", "#9ACD32"},
};

static bool can_parse(const char* s)
{
	return s != NULL && (s[0] == '#' || wv_nicmp(s, "rgb", 3) == 0 || wv_nicmp(s, "hsl", 3) == 0);
}

/* The tokens between ( and the last ), split on delims, written into a fixed table: no arena is needed. */
static int color_tokens(const char* s, const char* delims, char tokens[4][32])
{
	const char* open = strchr(s, '(');
	const char* from = open ? open + 1 : s;
	const char* close = strrchr(from, ')');
	const char* to = close ? close : from + strlen(from);
	int count = 0;
	const char* p = from;
	while (p < to && count < 4)
	{
		while (p < to && one_of(*p, delims))
		{
			p++;
		}
		const char* start = p;
		while (p < to && !one_of(*p, delims))
		{
			p++;
		}
		if (p > start)
		{
			size_t n = (size_t)(p - start);
			if (n > 31)
			{
				n = 31;
			}
			memcpy(tokens[count], start, n);
			tokens[count][n] = 0;
			count++;
		}
	}
	return count;
}

/* A colour's number, read as a CSS number with an optional percent sign; text that is not one reads as 0. */
static float color_number(const char* tok, bool* percent)
{
	float value = 0.0f;
	wv_css_units units = WV_CSS_UNITS_NONE;
	*percent = false;
	if (!wv_css_parse_dimension(tok, strlen(tok), &value, &units) ||
	    (units != WV_CSS_UNITS_NONE && units != WV_CSS_UNITS_PERCENTAGE))
	{
		return 0.0f;
	}
	*percent = units == WV_CSS_UNITS_PERCENTAGE;
	return value;
}

/* A hue in degrees: a number alone, or with the unit "deg", which is not a length's. */
static float hue_number(char* tok)
{
	const size_t len = strlen(tok);
	bool percent = false;
	if (len > 3 && wv_icmp(tok + len - 3, "deg") == 0)
	{
		tok[len - 3] = 0;
	}
	return color_number(tok, &percent);
}

/* What separates a colour function's components: CSS white space, the comma of the older syntax, and the solidus
   before an alpha. */
static const char g_color_delims[] = ", \t\r\n\f/";

/* A channel of 0 to 255 from a float, clamped before it is converted. */
static uint8_t byte_of(float v)
{
	return v <= 0.0f ? 0 : v >= 255.0f ? 255 : (uint8_t)v;
}

static uint8_t parse_alpha(const char* tok)
{
	bool percent = false;
	const float a = color_number(tok, &percent);
	return byte_of(percent ? a * 255.0f / 100.0f : a * 255.0f);
}

static float hue2rgb(float p, float q, float t)
{
	if (t < 0.0f)
	{
		t += 1.0f;
	}
	if (t > 1.0f)
	{
		t -= 1.0f;
	}
	if (t < 1.0f / 6.0f)
	{
		return p + (q - p) * 6.0f * t;
	}
	if (t < 1.0f / 2.0f)
	{
		return q;
	}
	if (t < 2.0f / 3.0f)
	{
		return p + (q - p) * (2.0f / 3.0f - t) * 6.0f;
	}
	return p;
}

static wv_color parse_rgb(const char* str)
{
	wv_color result = wv_rgba(0, 0, 0, 255);
	if (str[0] == '#')
	{
		char red[3] = {0};
		char green[3] = {0};
		char blue[3] = {0};
		char alpha[3] = {0};
		size_t len = strlen(str + 1);
		if (len == 3 || len == 4)
		{
			red[0] = red[1] = str[1];
			green[0] = green[1] = str[2];
			blue[0] = blue[1] = str[3];
			if (len == 4)
			{
				alpha[0] = alpha[1] = str[4];
			}
		}
		else if (len == 6 || len == 8)
		{
			red[0] = str[1];
			red[1] = str[2];
			green[0] = str[3];
			green[1] = str[4];
			blue[0] = str[5];
			blue[1] = str[6];
			if (len == 8)
			{
				alpha[0] = str[7];
				alpha[1] = str[8];
			}
		}
		result.red = (uint8_t)wv_stol(red, 16, 0);
		result.green = (uint8_t)wv_stol(green, 16, 0);
		result.blue = (uint8_t)wv_stol(blue, 16, 0);
		if (alpha[0])
		{
			result.alpha = (uint8_t)wv_stol(alpha, 16, 0);
		}
	}
	else if (!wv_nicmp(str, "rgb", 3))
	{
		char tokens[4][32];
		int count = color_tokens(str, g_color_delims, tokens);
		uint8_t* channels[3] = {&result.red, &result.green, &result.blue};
		for (int i = 0; i < count && i < 3; i++)
		{
			bool percent = false;
			const float v = color_number(tokens[i], &percent);
			*channels[i] = byte_of(percent ? v * 255.0f / 100.0f : v);
		}
		if (count >= 4)
		{
			result.alpha = parse_alpha(tokens[3]);
		}
	}
	else if (!wv_nicmp(str, "hsl", 3))
	{
		char tokens[4][32];
		int count = color_tokens(str, g_color_delims, tokens);
		if (count >= 3)
		{
			bool percent = false;
			float h = hue_number(tokens[0]);
			float sat = color_number(tokens[1], &percent) / 100.0f;
			float lit = color_number(tokens[2], &percent) / 100.0f;
			h = fmodf(h, 360.0f);
			if (h < 0)
			{
				h += 360.0f;
			}
			sat = sat < 0 ? 0 : sat > 1 ? 1 : sat;
			lit = lit < 0 ? 0 : lit > 1 ? 1 : lit;
			if (sat == 0.0f)
			{
				result.red = result.green = result.blue = (uint8_t)(lit * 255.0f);
			}
			else
			{
				float q = lit < 0.5f ? lit * (1.0f + sat) : lit + sat - lit * sat;
				float p = 2.0f * lit - q;
				float hn = h / 360.0f;
				result.red = (uint8_t)(hue2rgb(p, q, hn + 1.0f / 3.0f) * 255.0f);
				result.green = (uint8_t)(hue2rgb(p, q, hn) * 255.0f);
				result.blue = (uint8_t)(hue2rgb(p, q, hn - 1.0f / 3.0f) * 255.0f);
			}
			if (count >= 4)
			{
				result.alpha = parse_alpha(tokens[3]);
			}
		}
	}
	return result;
}

static const def_color* named_color(const char* str)
{
	for (size_t i = 0; i < sizeof g_def_colors / sizeof g_def_colors[0]; i++)
	{
		if (wv_icmp(g_def_colors[i].name, str) == 0)
		{
			return &g_def_colors[i];
		}
	}
	return NULL;
}

/* The first colour of light-dark(), as the engine draws pages in the light scheme; the text itself otherwise. */
static const char* light_color(const char* str, char* buffer, size_t size)
{
	if (str == NULL || wv_nicmp(str, "light-dark(", 11) != 0)
	{
		return str;
	}
	const char* p = str + 11;
	int depth = 0;
	size_t n = 0;
	while (*p && (depth > 0 || (*p != ',' && *p != ')')))
	{
		depth += *p == '(' ? 1 : *p == ')' ? -1 : 0;
		if (n + 1 == size)
		{
			return wv_empty;
		}
		if (n || !isspace((unsigned char)*p))
		{
			buffer[n++] = *p;
		}
		p++;
	}
	while (n && isspace((unsigned char)buffer[n - 1]))
	{
		n--;
	}
	buffer[n] = 0;
	return buffer;
}

wv_color wv_color_from_string(const char* str)
{
	char buffer[128];
	str = light_color(str, buffer, sizeof buffer);
	if (str == NULL)
	{
		return wv_rgba(0, 0, 0, 255);
	}
	if (can_parse(str))
	{
		return parse_rgb(str);
	}
	const def_color* named = named_color(str);
	return named ? parse_rgb(named->rgb) : wv_rgba(0, 0, 0, 255);
}

bool wv_is_color(const char* str)
{
	char buffer[128];
	str = light_color(str, buffer, sizeof buffer);
	return can_parse(str) || (str != NULL && named_color(str) != NULL);
}

/* ---- Charsets ---------------------------------------------------------------------------------------------- */

static bool is_valid_utf8(const uint8_t* s, size_t len)
{
	size_t i = 0;
	while (i < len)
	{
		uint8_t b = s[i];
		size_t n;
		if (b < 0x80)
		{
			n = 1;
		}
		else if ((b & 0xE0) == 0xC0 && b >= 0xC2)
		{
			n = 2;
		}
		else if ((b & 0xF0) == 0xE0)
		{
			n = 3;
		}
		else if ((b & 0xF8) == 0xF0 && b <= 0xF4)
		{
			n = 4;
		}
		else
		{
			return false;
		}
		if (i + n > len)
		{
			return false;
		}
		for (size_t k = 1; k < n; ++k)
		{
			if ((s[i + k] & 0xC0) != 0x80)
			{
				return false;
			}
		}
		i += n;
	}
	return true;
}

/* Through the host, which may not know the label. */
static bool transcode(dd_string bytes, const char* charset, size_t charset_len, dd_arena* out, dd_string* result)
{
	const wv_host* h = g_host;
	return h && h->transcode_to_utf8 &&
	       h->transcode_to_utf8(h->ctx, bytes, dd_string_make((const uint8_t*)charset, charset_len), out, result);
}

/* The value of a `charset=` parameter in a Content-Type header or a <meta http-equiv> content attribute. */
static dd_string charset_param(const char* text, size_t len)
{
	for (size_t i = 0; i + 8 <= len; ++i)
	{
		if (wv_nicmp(text + i, "charset", 7) != 0)
		{
			continue;
		}
		size_t p = i + 7;
		while (p < len && (text[p] == ' ' || text[p] == '\t'))
		{
			++p;
		}
		if (p >= len || text[p] != '=')
		{
			continue;
		}
		++p;
		while (p < len && (text[p] == ' ' || text[p] == '\t'))
		{
			++p;
		}
		char quote = 0;
		if (p < len && (text[p] == '"' || text[p] == '\''))
		{
			quote = text[p++];
		}
		size_t start = p;
		while (p < len)
		{
			char c = text[p];
			if (quote ? c == quote : c == ';' || c == ' ' || c == '\t' || c == '"' || c == '\'' || c == '>')
			{
				break;
			}
			++p;
		}
		return dd_string_make((const uint8_t*)text + start, p - start);
	}
	return dd_string_make(NULL, 0);
}

/* <meta charset=..> or <meta http-equiv=content-type content=..> in the leading bytes, as HTML prescribes. */
static dd_string sniff_meta_charset(const char* bytes, size_t len)
{
	size_t head = len < 1024 ? len : 1024;
	for (size_t i = 0; i + 6 < head; ++i)
	{
		if (bytes[i] != '<' || wv_nicmp(bytes + i + 1, "meta", 4) != 0)
		{
			continue;
		}
		size_t end = i;
		while (end < head && bytes[end] != '>')
		{
			end++;
		}
		dd_string cs = charset_param(bytes + i, end - i);
		if (cs.len)
		{
			return cs;
		}
		i = end;
	}
	return dd_string_make(NULL, 0);
}

static dd_string copy_bytes(dd_arena* out, const uint8_t* p, size_t n)
{
	return dd_arena_string(out, dd_string_make(p, n));
}

dd_string wv_decode_to_utf8(dd_string bytes, dd_string content_type, dd_arena* out)
{
	const uint8_t* b = bytes.p;
	size_t n = bytes.len;
	dd_string decoded;
	/* 1. A byte-order mark wins over everything else. */
	if (n >= 3 && memcmp(b, "\xEF\xBB\xBF", 3) == 0)
	{
		return copy_bytes(out, b + 3, n - 3);
	}
	if (n >= 2)
	{
		dd_string rest = dd_string_make(b + 2, n - 2);
		if (b[0] == 0xFF && b[1] == 0xFE && transcode(rest, "utf-16le", 8, out, &decoded))
		{
			return decoded;
		}
		if (b[0] == 0xFE && b[1] == 0xFF && transcode(rest, "utf-16be", 8, out, &decoded))
		{
			return decoded;
		}
	}
	/* 2. The transport's charset, then the document's own declaration. */
	dd_string charset = charset_param((const char*)content_type.p, content_type.len);
	if (charset.len == 0)
	{
		charset = sniff_meta_charset((const char*)b, n);
	}
	if (charset.len && transcode(bytes, (const char*)charset.p, charset.len, out, &decoded))
	{
		return decoded;
	}
	/* 3. Nothing usable declared: the bytes if they are UTF-8, else the de-facto legacy default. */
	if (is_valid_utf8(b, n))
	{
		return copy_bytes(out, b, n);
	}
	if (transcode(bytes, "windows-1252", 12, out, &decoded))
	{
		return decoded;
	}
	return copy_bytes(out, b, n);
}
