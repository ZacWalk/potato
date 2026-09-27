/* wv_test_helpers.h - shared synthetic host, recorder and DOM helpers for webvis C tests. */

#ifndef WV_TEST_HELPERS_H
#define WV_TEST_HELPERS_H

#include "dd_test.h"
#include "wv_internal.h"

extern const dd_test_suite wv_core_suite;
extern const dd_test_suite wv_style_suite;
extern const dd_test_suite wv_scanner_suite;
extern const dd_test_suite wv_layout_suite;

/* ---- Synthetic offline wv_host ------------------------------------------------------------------------------ */

typedef struct wv_test_host
{
	wv_host host;
	void* real;
} wv_test_host;

bool wv_test_real_host_init(wv_test_host* th, const dd_allocator* alloc);
void wv_test_real_host_fini(wv_test_host* th);

static inline wv_font wv_test_create_font(void* ctx, const wv_font_desc* desc, wv_font_metrics* metrics)
{
	(void)ctx;
	int sz = desc != NULL && desc->size > 0 ? desc->size : 16;
	if (sz > 4096)
	{
		sz = 4096;
	}
	int height = sz + (sz + 4) / 8;
	if (metrics != NULL)
	{
		metrics->height = height;
		metrics->ascent = sz;
		metrics->descent = height - sz;
		metrics->x_height = sz / 2;
		metrics->draw_spaces = true;
	}
	uintptr_t flags = 0;
	if (desc != NULL && desc->weight >= 600)
	{
		flags |= 1u;
	}
	if (desc != NULL && desc->italic)
	{
		flags |= 2u;
	}
	if (desc != NULL && desc->face != NULL && strstr(desc->face, "monospace") != NULL)
	{
		flags |= 4u;
	}
	return ((uintptr_t)(uint32_t)sz << 4) | flags;
}

static inline void wv_test_destroy_font(void* ctx, wv_font font)
{
	(void)ctx;
	(void)font;
}

static inline int wv_test_text_width(void* ctx, wv_font font, dd_string text)
{
	(void)ctx;
	int sz = (int)(font >> 4);
	if (sz <= 0)
	{
		sz = 16;
	}
	int space_w = sz * 3 / 10;
	if (space_w < 1)
	{
		space_w = 1;
	}
	int char_w = sz * 6 / 10;
	if (char_w < 1)
	{
		char_w = 1;
	}
	int total = 0;
	size_t i = 0;
	while (i < text.len)
	{
		uint8_t b = text.p[i];
		uint32_t cp = b;
		size_t step = 1;
		if ((b & 0xE0) == 0xC0 && i + 1 < text.len)
		{
			cp = ((uint32_t)(b & 0x1F) << 6) | (uint32_t)(text.p[i + 1] & 0x3F);
			step = 2;
		}
		else if ((b & 0xF0) == 0xE0 && i + 2 < text.len)
		{
			cp = ((uint32_t)(b & 0x0F) << 12) | ((uint32_t)(text.p[i + 1] & 0x3F) << 6) |
			     (uint32_t)(text.p[i + 2] & 0x3F);
			step = 3;
		}
		else if ((b & 0xF8) == 0xF0 && i + 3 < text.len)
		{
			cp = ((uint32_t)(b & 0x07) << 18) | ((uint32_t)(text.p[i + 1] & 0x3F) << 12) |
			     ((uint32_t)(text.p[i + 2] & 0x3F) << 6) | (uint32_t)(text.p[i + 3] & 0x3F);
			step = 4;
		}
		if (cp == ' ' || cp == '\t')
		{
			total += space_w;
		}
		else if (cp >= 0x3000)
		{
			total += sz;
		}
		else
		{
			total += char_w;
		}
		i += step;
	}
	return total;
}

static inline wv_size wv_test_screen_size(void* ctx)
{
	(void)ctx;
	wv_size s = {1920, 1080};
	return s;
}

static inline int wv_test_screen_dpi(void* ctx)
{
	(void)ctx;
	return 96;
}

static inline dd_string wv_test_resolve_url(void* ctx, dd_string base, dd_string rel, dd_arena* out)
{
	(void)ctx;
	if (rel.len == 0)
	{
		return dd_arena_string(out, base);
	}
	const char* r = (const char*)rel.p;
	if (base.len == 0 || (rel.len >= 7 && wv_nicmp(r, "http://", 7) == 0) ||
	    (rel.len >= 8 && wv_nicmp(r, "https://", 8) == 0) || (rel.len >= 5 && wv_nicmp(r, "data:", 5) == 0) ||
	    (rel.len >= 7 && wv_nicmp(r, "file://", 7) == 0))
	{
		return dd_arena_string(out, rel);
	}
	size_t slash = base.len;
	while (slash > 0 && base.p[slash - 1] != '/')
	{
		--slash;
	}
	wv_sb sb;
	wv_sb_init(&sb, out);
	wv_sb_add(&sb, (const char*)base.p, slash);
	wv_sb_add(&sb, r, rel.len);
	const char* joined = wv_sb_str(&sb);
	return dd_string_make((const uint8_t*)joined, sb.len);
}

static inline bool wv_test_transcode_to_utf8(void* ctx, dd_string bytes, dd_string charset, dd_arena* out,
                                             dd_string* result)
{
	static const uint16_t cp1252_80_9f[32] = {
		0x20AC, 0x0081, 0x201A, 0x0192, 0x201E, 0x2026, 0x2020, 0x2021, 0x02C6, 0x2030, 0x0160,
		0x2039, 0x0152, 0x008D, 0x017D, 0x008F, 0x0090, 0x2018, 0x2019, 0x201C, 0x201D, 0x2022,
		0x2013, 0x2014, 0x02DC, 0x2122, 0x0161, 0x203A, 0x0153, 0x009D, 0x017E, 0x0178,
	};
	(void)ctx;
	const char* cs = (const char*)charset.p;
	if (wv_ieq_n(cs, charset.len, "utf-8") || wv_ieq_n(cs, charset.len, "utf8"))
	{
		*result = dd_arena_string(out, bytes);
		return !out->failed;
	}
	if (wv_ieq_n(cs, charset.len, "windows-1252") || wv_ieq_n(cs, charset.len, "cp1252"))
	{
		wv_sb sb;
		wv_sb_init(&sb, out);
		for (size_t i = 0; i < bytes.len; i++)
		{
			uint8_t b = bytes.p[i];
			uint32_t cp = b;
			if (b >= 0x80 && b <= 0x9F)
			{
				cp = cp1252_80_9f[b - 0x80];
			}
			wv_sb_utf8(&sb, cp);
		}
		*result = dd_string_make((const uint8_t*)wv_sb_str(&sb), sb.len);
		return !out->failed;
	}
	if (wv_ieq_n(cs, charset.len, "iso-8859-1") || wv_ieq_n(cs, charset.len, "latin1"))
	{
		wv_sb sb;
		wv_sb_init(&sb, out);
		for (size_t i = 0; i < bytes.len; i++)
		{
			wv_sb_utf8(&sb, bytes.p[i]);
		}
		*result = dd_string_make((const uint8_t*)wv_sb_str(&sb), sb.len);
		return !out->failed;
	}
	if (wv_ieq_n(cs, charset.len, "utf-16le") || wv_ieq_n(cs, charset.len, "utf-16be"))
	{
		bool le = wv_ieq_n(cs, charset.len, "utf-16le");
		wv_sb sb;
		wv_sb_init(&sb, out);
		for (size_t i = 0; i + 1 < bytes.len; i += 2)
		{
			const uint32_t first = bytes.p[i];
			const uint32_t second = bytes.p[i + 1];
			wv_sb_utf8(&sb, le ? first | (second << 8) : (first << 8) | second);
		}
		*result = dd_string_make((const uint8_t*)wv_sb_str(&sb), sb.len);
		return !out->failed;
	}
	return false;
}

static inline void wv_test_host_init(wv_test_host* th, const dd_allocator* alloc)
{
	memset(th, 0, sizeof *th);
	th->host.ctx = th;
	th->host.alloc = alloc;
	th->host.create_font = wv_test_create_font;
	th->host.destroy_font = wv_test_destroy_font;
	th->host.text_width = wv_test_text_width;
	th->host.screen_size = wv_test_screen_size;
	th->host.screen_dpi = wv_test_screen_dpi;
	th->host.resolve_url = wv_test_resolve_url;
	th->host.transcode_to_utf8 = wv_test_transcode_to_utf8;
}

/* ---- Recording paint device --------------------------------------------------------------------------------- */

typedef struct wv_test_text_draw
{
	char text[64];
	int x;
	int y;
} wv_test_text_draw;

typedef struct wv_test_recorder
{
	wv_device device;
	wv_pos discs[32];
	uint32_t disc_count;
	wv_test_text_draw texts[64];
	uint32_t text_count;
	wv_pos images[32];
	uint32_t image_count;
	wv_pos fills[256];
	wv_color fill_colors[256];
	wv_pos fill_seen[32]; /* What the clips leave of each of the first. */
	uint32_t fill_count;
	wv_pos clips[16];
	uint32_t clip_count;
	wv_pos tinted[8];
	wv_color tints[8];
	uint32_t tinted_count;
} wv_test_recorder;

static inline void wv_test_rec_fill_rect(void* ctx, wv_pos pos, wv_color color)
{
	wv_test_recorder* rec = (wv_test_recorder*)ctx;
	if (rec->fill_count < 256)
	{
		int64_t left = pos.x;
		int64_t top = pos.y;
		int64_t right = left + pos.width;
		int64_t bottom = top + pos.height;
		for (uint32_t i = 0; i < rec->clip_count && i < 16; i++)
		{
			const wv_pos c = rec->clips[i];
			left = left > c.x ? left : c.x;
			top = top > c.y ? top : c.y;
			right = right < (int64_t)c.x + c.width ? right : (int64_t)c.x + c.width;
			bottom = bottom < (int64_t)c.y + c.height ? bottom : (int64_t)c.y + c.height;
		}
		const wv_pos seen = {(int)left, (int)top, (int)(right - left), (int)(bottom - top)};
		const wv_pos nothing = {0, 0, 0, 0};
		if (rec->fill_count < 32)
		{
			rec->fill_seen[rec->fill_count] = right > left && bottom > top ? seen : nothing;
		}
		rec->fills[rec->fill_count] = pos;
		rec->fill_colors[rec->fill_count++] = color;
	}
}

static inline void wv_test_rec_draw_tinted_image(void* ctx, const wv_image* image, wv_pos pos, wv_color color)
{
	(void)image;
	wv_test_recorder* rec = (wv_test_recorder*)ctx;
	if (rec->tinted_count < 8)
	{
		rec->tinted[rec->tinted_count] = pos;
		rec->tints[rec->tinted_count++] = color;
	}
}

static inline void wv_test_rec_draw_text(void* ctx, int x, int y, dd_string text, wv_font font, wv_color color)
{
	(void)font;
	(void)color;
	wv_test_recorder* rec = (wv_test_recorder*)ctx;
	if (rec->text_count < 64)
	{
		wv_test_text_draw* entry = &rec->texts[rec->text_count++];
		size_t n = text.len < sizeof entry->text - 1 ? text.len : sizeof entry->text - 1;
		if (n > 0)
		{
			memcpy(entry->text, text.p, n);
		}
		entry->text[n] = '\0';
		entry->x = x;
		entry->y = y;
	}
}

static inline void wv_test_rec_draw_image(void* ctx, const wv_image* image, wv_pos pos)
{
	(void)image;
	wv_test_recorder* rec = (wv_test_recorder*)ctx;
	if (rec->image_count < 32)
	{
		rec->images[rec->image_count++] = pos;
	}
}

static inline void wv_test_rec_draw_ellipse(void* ctx, wv_pos pos, wv_color color, int line_width)
{
	(void)ctx;
	(void)pos;
	(void)color;
	(void)line_width;
}

static inline void wv_test_rec_fill_ellipse(void* ctx, wv_pos pos, wv_color color)
{
	(void)color;
	wv_test_recorder* rec = (wv_test_recorder*)ctx;
	if (rec->disc_count < 32)
	{
		rec->discs[rec->disc_count++] = pos;
	}
}

static inline void wv_test_rec_push_clip(void* ctx, wv_pos pos)
{
	wv_test_recorder* rec = (wv_test_recorder*)ctx;
	if (rec->clip_count < 16)
	{
		rec->clips[rec->clip_count] = pos;
	}
	rec->clip_count++;
}

static inline void wv_test_rec_pop_clip(void* ctx)
{
	((wv_test_recorder*)ctx)->clip_count--;
}

static inline void wv_test_recorder_init(wv_test_recorder* rec)
{
	memset(rec, 0, sizeof *rec);
	rec->device.ctx = rec;
	rec->device.fill_rect = wv_test_rec_fill_rect;
	rec->device.draw_text = wv_test_rec_draw_text;
	rec->device.draw_image = wv_test_rec_draw_image;
	rec->device.draw_tinted_image = wv_test_rec_draw_tinted_image;
	rec->device.draw_ellipse = wv_test_rec_draw_ellipse;
	rec->device.fill_ellipse = wv_test_rec_fill_ellipse;
	rec->device.push_clip = wv_test_rec_push_clip;
	rec->device.pop_clip = wv_test_rec_pop_clip;
}

static inline bool wv_test_rec_find_text(const wv_test_recorder* rec, const char* expected, wv_pos* out_pos)
{
	for (uint32_t i = 0; i < rec->text_count; i++)
	{
		if (strcmp(rec->texts[i].text, expected) == 0)
		{
			if (out_pos != NULL)
			{
				out_pos->x = rec->texts[i].x;
				out_pos->y = rec->texts[i].y;
				out_pos->width = 0;
				out_pos->height = 0;
			}
			return true;
		}
	}
	return false;
}

/* ---- DOM and box helpers ------------------------------------------------------------------------------------ */

static inline wv_element* wv_test_element_with_id(wv_element* root, const char* id)
{
	if (root == NULL || wv_element_is_text(root))
	{
		return NULL;
	}
	dd_string attr = wv_element_attr(root, "id");
	if (dd_string_eq(attr, dd_string_cstr(id)))
	{
		return root;
	}
	size_t count = wv_element_child_count(root);
	for (size_t i = 0; i < count; i++)
	{
		wv_element* found = wv_test_element_with_id(wv_element_child(root, i), id);
		if (found != NULL)
		{
			return found;
		}
	}
	return NULL;
}

static inline int wv_test_box_width(const wv_element* el)
{
	if (el == NULL)
	{
		return 0;
	}
	const wv_box* box = wv_element_box(el);
	return box != NULL ? wv_box_width(box) : 0;
}

static inline wv_pos wv_test_box_of(const char* html, const char* id, int width)
{
	return wv_layout_html_headless_probe(dd_string_cstr(html), width, id);
}

static inline wv_document* wv_test_create_and_render(const char* html, int width, int height)
{
	wv_view view;
	memset(&view, 0, sizeof view);
	wv_document* doc = wv_document_create(&view, (dd_string)DD_STR("https://example.invalid/"), dd_string_cstr(html),
	                                      (dd_string)DD_STR("text/html"));
	if (doc == NULL)
	{
		return NULL;
	}
	wv_pos client = {0, 0, width, height};
	wv_document_set_client(doc, client);
	wv_document_render(doc, width);
	return doc;
}

#endif
