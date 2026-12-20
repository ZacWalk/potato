/* wv_real_text.c - wv_host text measurement over libdesktop draw_text_cache for webvis fixture tests. */

#include "wv_real_text.h"

#include "libdesktop/draw/text.h"

#include <ctype.h>
#include <string.h>

enum
{
	WV_RT_MAX_FONTS = 1024,
	WV_RT_WORD_LIMIT = 200000
};

typedef struct wv_rt_font
{
	draw_font face;
	char family[256];
	float size;
	int32_t weight;
	bool italic;
	bool underline;
	bool strikeout;
} wv_rt_font;

typedef struct wv_rt_word
{
	uint64_t hash;
	wv_font font;
	uint32_t len;
	int32_t width;
	char* text;
} wv_rt_word;

typedef struct wv_rt_state
{
	const dd_allocator* alloc;
	dd_arena scratch;
	draw_text_host text_host;
	bool text_host_open;
	draw_text_cache* cache;
	wv_rt_font fonts[WV_RT_MAX_FONTS];
	uint32_t font_count;
	wv_rt_word* words;
	size_t word_cap;
	size_t word_count;
	dd_arena word_arena;
} wv_rt_state;

static bool rt_ascii_ieq(dd_string a, dd_string b)
{
	if (a.len != b.len)
	{
		return false;
	}
	for (size_t i = 0; i < a.len; ++i)
	{
		const uint8_t ca = (uint8_t)(a.p[i] >= 'A' && a.p[i] <= 'Z' ? a.p[i] + 32 : a.p[i]);
		const uint8_t cb = (uint8_t)(b.p[i] >= 'A' && b.p[i] <= 'Z' ? b.p[i] + 32 : b.p[i]);
		if (ca != cb)
		{
			return false;
		}
	}
	return true;
}

typedef struct wv_rt_pair
{
	dd_string key;
	dd_string val;
} wv_rt_pair;

static void rt_append_family(dd_arena* out, char** buf, size_t* len, size_t* cap, dd_string family, bool* has_generic)
{
	static const dd_string generics[] = {
		DD_STR("serif"),   DD_STR("sans-serif"), DD_STR("monospace"), DD_STR("cursive"),
		DD_STR("fantasy"), DD_STR("system-ui"),  DD_STR("emoji"),     DD_STR("math"),
	};
	const size_t need = (*len != 0 ? 1u : 0u) + family.len + 1u;
	if (*len + need > *cap)
	{
		size_t new_cap = (*cap == 0 ? 256u : *cap * 2u);
		while (new_cap < *len + need)
		{
			new_cap *= 2u;
		}
		char* next = (char*)dd_arena_alloc_uninit(out, new_cap, 1);
		if (next == NULL)
		{
			return;
		}
		if (*len != 0)
		{
			memcpy(next, *buf, *len);
		}
		*buf = next;
		*cap = new_cap;
	}
	if (*len != 0)
	{
		(*buf)[(*len)++] = ',';
	}
	if (family.len != 0)
	{
		memcpy(*buf + *len, family.p, family.len);
		*len += family.len;
	}
	(*buf)[*len] = 0;
	for (size_t i = 0; i < sizeof generics / sizeof generics[0]; ++i)
	{
		if (rt_ascii_ieq(family, generics[i]))
		{
			*has_generic = true;
			break;
		}
	}
}

static dd_string rt_platform_font_families(dd_string css_families, dd_arena* out)
{
	static const wv_rt_pair alternates[] = {
		{DD_STR("arial"), DD_STR("Helvetica")},       {DD_STR("helvetica"), DD_STR("Arial")},
		{DD_STR("courier"), DD_STR("Courier New")},   {DD_STR("courier new"), DD_STR("Courier")},
		{DD_STR("times"), DD_STR("Times New Roman")}, {DD_STR("times new roman"), DD_STR("Times")},
	};
	static const wv_rt_pair css_generics[] = {
		{DD_STR("ui-serif"), DD_STR("serif")},
		{DD_STR("ui-sans-serif"), DD_STR("sans-serif")},
		{DD_STR("ui-monospace"), DD_STR("monospace")},
		{DD_STR("ui-rounded"), DD_STR("sans-serif")},
	};

	char* buf = NULL;
	size_t len = 0;
	size_t cap = 0;
	bool has_generic = false;
	size_t start = 0;

	while (start <= css_families.len)
	{
		size_t comma = css_families.len;
		for (size_t i = start; i < css_families.len; ++i)
		{
			if (css_families.p[i] == ',')
			{
				comma = i;
				break;
			}
		}
		size_t f_start = start;
		size_t f_end = comma;
		while (f_start < f_end && isspace(css_families.p[f_start]))
		{
			f_start++;
		}
		while (f_end > f_start && isspace(css_families.p[f_end - 1]))
		{
			f_end--;
		}
		const dd_string family = dd_string_make(css_families.p + f_start, f_end - f_start);
		if (family.len != 0)
		{
			bool matched_generic = false;
			for (size_t i = 0; i < sizeof css_generics / sizeof css_generics[0]; ++i)
			{
				if (rt_ascii_ieq(family, css_generics[i].key))
				{
					rt_append_family(out, &buf, &len, &cap, css_generics[i].val, &has_generic);
					matched_generic = true;
					break;
				}
			}
			if (!matched_generic)
			{
				rt_append_family(out, &buf, &len, &cap, family, &has_generic);
				for (size_t i = 0; i < sizeof alternates / sizeof alternates[0]; ++i)
				{
					if (rt_ascii_ieq(family, alternates[i].key))
					{
						rt_append_family(out, &buf, &len, &cap, alternates[i].val, &has_generic);
					}
				}
			}
		}
		if (comma >= css_families.len)
		{
			break;
		}
		start = comma + 1;
	}

	if (!has_generic)
	{
		rt_append_family(out, &buf, &len, &cap, dd_string_cstr("serif"), &has_generic);
	}
	if (buf == NULL)
	{
		return dd_string_cstr("serif");
	}
	return dd_string_make((const uint8_t*)buf, len);
}

static wv_font rt_create_font(void* ctx, const wv_font_desc* desc, wv_font_metrics* metrics)
{
	wv_test_host* th = (wv_test_host*)ctx;
	wv_rt_state* st = (wv_rt_state*)th->real;
	if (st == NULL || st->cache == NULL || desc == NULL)
	{
		return 0;
	}
	const dd_arena_mark mark = dd_arena_save(&st->scratch);
	const dd_string raw = desc->face != NULL ? dd_string_cstr(desc->face) : dd_string_make(NULL, 0);
	const dd_string list = rt_platform_font_families(raw, &st->scratch);
	uint8_t resolved_buf[256];
	size_t resolved_len = 0;
	dd_string family = dd_string_cstr("serif");
	if (draw_font_family_resolve(st->cache, list, dd_slice_u8_make(resolved_buf, sizeof resolved_buf), &resolved_len) ==
	        DD_OK &&
	    resolved_len > 0 && resolved_len < sizeof resolved_buf)
	{
		resolved_buf[resolved_len] = 0;
		family = dd_string_make(resolved_buf, resolved_len);
	}
	const float size = (float)(desc->size > 0 ? desc->size : 1);
	const int32_t weight = desc->weight > 0 ? desc->weight : 400;

	for (uint32_t i = 0; i < st->font_count; ++i)
	{
		const wv_rt_font* e = &st->fonts[i];
		if (e->size == size && e->weight == weight && e->italic == desc->italic && e->underline == desc->underline &&
		    e->strikeout == desc->strikeout && dd_string_eq(dd_string_cstr(e->family), family))
		{
			if (metrics != NULL)
			{
				draw_font_info info;
				memset(&info, 0, sizeof info);
				(void)draw_font_metrics(st->cache, e->face, &info);
				metrics->height = info.height;
				metrics->ascent = info.ascent;
				metrics->descent = info.descent;
				metrics->x_height = info.x_height;
				metrics->draw_spaces = true;
			}
			dd_arena_restore(&st->scratch, mark);
			return (wv_font)(i + 1);
		}
	}

	draw_font_desc dfd;
	memset(&dfd, 0, sizeof dfd);
	dfd.family = family;
	dfd.size = size;
	dfd.weight = weight;
	dfd.italic = desc->italic;
	dfd.exact_size = true;
	draw_font face = 0;
	if (draw_font_make(st->cache, &dfd, &face) != DD_OK || face == 0)
	{
		dd_arena_restore(&st->scratch, mark);
		return 0;
	}
	if (metrics != NULL)
	{
		draw_font_info info;
		memset(&info, 0, sizeof info);
		(void)draw_font_metrics(st->cache, face, &info);
		metrics->height = info.height;
		metrics->ascent = info.ascent;
		metrics->descent = info.descent;
		metrics->x_height = info.x_height;
		metrics->draw_spaces = true;
	}
	if (st->font_count < WV_RT_MAX_FONTS)
	{
		wv_rt_font* e = &st->fonts[st->font_count++];
		memset(e, 0, sizeof *e);
		e->face = face;
		const size_t copy = family.len < sizeof e->family - 1 ? family.len : sizeof e->family - 1;
		memcpy(e->family, family.p, copy);
		e->family[copy] = 0;
		e->size = size;
		e->weight = weight;
		e->italic = desc->italic;
		e->underline = desc->underline;
		e->strikeout = desc->strikeout;
		dd_arena_restore(&st->scratch, mark);
		return (wv_font)st->font_count;
	}
	dd_arena_restore(&st->scratch, mark);
	return 0;
}

static void rt_destroy_font(void* ctx, wv_font font)
{
	(void)ctx;
	(void)font;
}

static uint64_t rt_hash_word(wv_font font, dd_string text)
{
	uint64_t h = UINT64_C(14695981039346656037);
	for (size_t i = 0; i < sizeof font; ++i)
	{
		h ^= (uint8_t)((font >> (i * 8)) & 0xFFu);
		h *= UINT64_C(1099511628211);
	}
	for (size_t i = 0; i < text.len; ++i)
	{
		h ^= text.p[i];
		h *= UINT64_C(1099511628211);
	}
	return h == 0 ? 1 : h;
}

static void rt_word_cache_reset(wv_rt_state* st)
{
	if (st->words != NULL)
	{
		memset(st->words, 0, st->word_cap * sizeof st->words[0]);
	}
	st->word_count = 0;
	dd_arena_free(&st->word_arena);
	dd_arena_init_growable(&st->word_arena, st->alloc, 64 * 1024);
}

static bool rt_word_cache_grow(wv_rt_state* st)
{
	const size_t new_cap = st->word_cap == 0 ? 8192 : st->word_cap * 2;
	wv_rt_word* next = (wv_rt_word*)dd_alloc(st->alloc, new_cap * sizeof *next);
	if (next == NULL)
	{
		return false;
	}
	memset(next, 0, new_cap * sizeof *next);
	for (size_t i = 0; i < st->word_cap; ++i)
	{
		const wv_rt_word* s = &st->words[i];
		if (s->hash == 0)
		{
			continue;
		}
		size_t idx = (size_t)s->hash & (new_cap - 1);
		while (next[idx].hash != 0)
		{
			idx = (idx + 1) & (new_cap - 1);
		}
		next[idx] = *s;
	}
	if (st->words != NULL)
	{
		dd_free(st->alloc, st->words, st->word_cap * sizeof *next);
	}
	st->words = next;
	st->word_cap = new_cap;
	return true;
}

static int rt_text_width(void* ctx, wv_font font, dd_string text)
{
	const wv_test_host* th = (const wv_test_host*)ctx;
	wv_rt_state* st = (wv_rt_state*)th->real;
	if (st == NULL || st->cache == NULL || font == 0 || font > st->font_count || text.len == 0)
	{
		return 0;
	}
	const wv_rt_font* entry = &st->fonts[font - 1];
	if (st->word_count > WV_RT_WORD_LIMIT)
	{
		rt_word_cache_reset(st);
	}
	if (st->word_cap == 0 || (st->word_count + 1) * 2 > st->word_cap)
	{
		if (!rt_word_cache_grow(st))
		{
			ld_size sz = {0, 0};
			(void)draw_text_measure(st->cache, entry->face, DRAW_TEXT_SINGLE_LINE, text, 1000000, 1000, &sz);
			return sz.width;
		}
	}
	const uint64_t h = rt_hash_word(font, text);
	size_t idx = (size_t)h & (st->word_cap - 1);
	while (st->words[idx].hash != 0)
	{
		const wv_rt_word* s = &st->words[idx];
		if (s->hash == h && s->font == font && s->len == text.len && memcmp(s->text, text.p, text.len) == 0)
		{
			return s->width;
		}
		idx = (idx + 1) & (st->word_cap - 1);
	}

	ld_size sz = {0, 0};
	(void)draw_text_measure(st->cache, entry->face, DRAW_TEXT_SINGLE_LINE, text, 1000000, 1000, &sz);
	char* copy = (char*)dd_arena_alloc_uninit(&st->word_arena, text.len + 1, 1);
	if (copy != NULL)
	{
		memcpy(copy, text.p, text.len);
		copy[text.len] = 0;
		st->words[idx].hash = h;
		st->words[idx].font = font;
		st->words[idx].len = (uint32_t)text.len;
		st->words[idx].width = sz.width;
		st->words[idx].text = copy;
		st->word_count++;
	}
	return sz.width;
}

bool wv_test_real_host_init(wv_test_host* th, const dd_allocator* alloc)
{
	wv_test_host_init(th, alloc);
	wv_rt_state* st = (wv_rt_state*)dd_alloc(alloc, sizeof *st);
	if (st == NULL)
	{
		return false;
	}
	memset(st, 0, sizeof *st);
	st->alloc = alloc;
	dd_arena_init_growable(&st->scratch, alloc, 16 * 1024);
	dd_arena_init_growable(&st->word_arena, alloc, 64 * 1024);

	if (wv_real_text_engine_create(alloc, &st->text_host) != DD_OK)
	{
		dd_arena_free(&st->word_arena);
		dd_arena_free(&st->scratch);
		dd_free(alloc, st, sizeof *st);
		return false;
	}
	st->text_host_open = true;

	draw_text_cache_config cfg;
	memset(&cfg, 0, sizeof cfg);
	cfg.fonts = 512;
	cfg.entries = 4096;
	cfg.arena_bytes = (size_t)4 * 1024 * 1024;
	cfg.scratch_glyphs = 16384;
	cfg.scratch_lines = 2048;
	if (draw_text_cache_create(&st->text_host, &cfg, alloc, &st->cache) != DD_OK || st->cache == NULL)
	{
		wv_real_text_engine_destroy(&st->text_host, alloc);
		dd_arena_free(&st->word_arena);
		dd_arena_free(&st->scratch);
		dd_free(alloc, st, sizeof *st);
		return false;
	}

	th->real = st;
	th->host.create_font = rt_create_font;
	th->host.destroy_font = rt_destroy_font;
	th->host.text_width = rt_text_width;
	return true;
}

void wv_test_real_host_fini(wv_test_host* th)
{
	if (th == NULL || th->real == NULL)
	{
		return;
	}
	wv_rt_state* st = (wv_rt_state*)th->real;
	const dd_allocator* alloc = st->alloc;
	if (st->words != NULL)
	{
		dd_free(alloc, st->words, st->word_cap * sizeof st->words[0]);
		st->words = NULL;
	}
	dd_arena_free(&st->word_arena);
	dd_arena_free(&st->scratch);
	if (st->cache != NULL)
	{
		draw_text_cache_destroy(st->cache, alloc);
		st->cache = NULL;
	}
	if (st->text_host_open)
	{
		wv_real_text_engine_destroy(&st->text_host, alloc);
		st->text_host_open = false;
	}
	dd_free(alloc, st, sizeof *st);
	th->real = NULL;
}
