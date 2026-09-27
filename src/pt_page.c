/* pt_page.c - Page canvas logic: layout, paint, find-in-page, scrolling, pointer hit-testing and DOM walkers. */

#include "pt.h"

#include "libdesktop/draw/list.h"
#include "libdesktop/platform/input.h"
#include "libdesktop/text/compare.h"
#include "libdesktop/text/utf.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

enum
{
	/* In DIPs, like the canvas bounds it is cut from: the paint scales it to pixels, once. */
	PT_BASE_SCROLLBAR_W = 24,
	PT_WHEEL_STEP = 60,
	PT_LINE_STEP = 40
};

static int32_t mul_div_i32(int32_t a, int32_t b, int32_t c)
{
	return c == 0 ? 0 : (int32_t)((int64_t)a * b / c);
}

static void invalidate_canvas(void)
{
	pt_app_state* a = pt_app();
	if (ui_view_shown(&a->page_view.view))
	{
		ui_update(&a->page_view.view, PT_ID_PAGE_CANVAS);
	}
}

static int32_t doc_width_for(const pt_page_state* p, int32_t viewport_w)
{
	const int32_t gutter = (int32_t)ceil((double)PT_BASE_SCROLLBAR_W / p->zoom);
	return viewport_w > gutter ? viewport_w - gutter : viewport_w;
}

static ld_point css_point(const pt_page_state* p, ld_pointf loc_dips)
{
	ld_point pt;
	pt.x = (int32_t)floor((double)loc_dips.x / p->zoom);
	pt.y = (int32_t)floor((double)loc_dips.y / p->zoom);
	return pt;
}

static ld_rect window_rect_of(const pt_page_state* p, wv_pos box, ld_point origin, float scale)
{
	const double s = p->zoom * (double)scale;
	ld_rect r;
	r.left = origin.x + (int32_t)llround((double)box.x * s);
	r.top = origin.y + (int32_t)llround((double)(box.y - p->scroll_y) * s);
	r.right = origin.x + (int32_t)llround((double)wv_pos_right(box) * s);
	r.bottom = origin.y + (int32_t)llround((double)(wv_pos_bottom(box) - p->scroll_y) * s);
	return r;
}

static bool needs_scrollbar(const pt_page_state* p)
{
	return p->content_height > p->viewport_h && p->viewport_h > 0;
}

static ld_rectf scrollbar_track_dips(ld_rectf bounds)
{
	const float width = (float)PT_BASE_SCROLLBAR_W;
	return (ld_rectf){bounds.width - width, 0.0f, width, bounds.height};
}

static ld_rectf scrollbar_thumb_dips(const pt_page_state* p, ld_rectf bounds)
{
	const ld_rectf track = scrollbar_track_dips(bounds);
	if (p->content_height <= 0 || p->viewport_h <= 0 || track.height <= 0.0f)
	{
		return track;
	}
	const int32_t track_h = (int32_t)track.height;
	int32_t thumb_h = mul_div_i32(track_h, p->viewport_h, p->content_height);
	if (thumb_h < 20)
	{
		thumb_h = 20;
	}
	if (thumb_h > track_h)
	{
		thumb_h = track_h;
	}
	const int32_t max_scroll = p->content_height > p->viewport_h ? p->content_height - p->viewport_h : 0;
	const int32_t thumb_y = max_scroll == 0 ? 0 : mul_div_i32(track_h - thumb_h, p->scroll_y, max_scroll);
	return (ld_rectf){track.x, (float)thumb_y, track.width, (float)thumb_h};
}

static void clamp_scroll(pt_page_state* p)
{
	const int32_t max_scroll = p->content_height > p->viewport_h ? p->content_height - p->viewport_h : 0;
	if (p->scroll_y < 0)
	{
		p->scroll_y = 0;
	}
	if (p->scroll_y > max_scroll)
	{
		p->scroll_y = max_scroll;
	}
}

static void scroll_to(pt_page_state* p, int32_t y)
{
	const int32_t old = p->scroll_y;
	p->scroll_y = y;
	clamp_scroll(p);
	if (p->scroll_y != old)
	{
		invalidate_canvas();
	}
}

void pt_page_scroll_by_reader(pt_page_state* p, int32_t y)
{
	p->anchor[0] = 0;
	p->restore_scroll = -1;
	scroll_to(p, y);
}

static void apply_anchor(pt_page_state* p)
{
	if (p->doc == NULL || p->last_layout_width == 0)
	{
		return;
	}
	if (p->restore_scroll >= 0)
	{
		scroll_to(p, p->restore_scroll);
		return;
	}
	if (p->anchor[0] == 0)
	{
		return;
	}
	const dd_string anchor_str = dd_string_cstr(p->anchor);
	int32_t y = wv_document_anchor_top(p->doc, anchor_str);
	if (y < 0)
	{
		const dd_arena_mark mark = dd_arena_save(&pt_app()->scratch);
		const dd_string decoded = pt_percent_decode(anchor_str, &pt_app()->scratch);
		if (!dd_string_eq(decoded, anchor_str))
		{
			y = wv_document_anchor_top(p->doc, decoded);
		}
		dd_arena_restore(&pt_app()->scratch, mark);
	}
	if (y < 0 && txt_icmp(anchor_str, (dd_string)DD_STR("top")) == 0)
	{
		y = 0;
	}
	if (y >= 0)
	{
		scroll_to(p, y);
	}
}

static void report_find(const pt_page_state* p)
{
	pt_app_state* a = pt_app();
	if (p->find_query[0] == 0)
	{
		a->find_view.count_buf[0] = 0;
		a->find_view.total_buf[0] = 0;
	}
	else
	{
		const size_t count = p->matches.count;
		const int32_t cur = count > 0 && p->match_index >= 0 ? p->match_index + 1 : 0;
		(void)snprintf(a->find_view.count_buf, sizeof a->find_view.count_buf, "%d/%zu", cur, count);
		(void)snprintf(a->find_view.total_buf, sizeof a->find_view.total_buf, "%zu", count);
	}
	if (ui_view_shown(&a->find_view.view))
	{
		ui_update(&a->find_view.view, PT_ID_FIND_COUNT);
		ui_update(&a->find_view.view, PT_ID_FIND_TOTAL);
	}
}

static void refind(pt_page_state* p)
{
	dd_arena_free(&p->find_arena);
	dd_arena_init_growable(&p->find_arena, pt_app()->alloc, 16 * 1024);
	memset(&p->matches, 0, sizeof p->matches);
	if (p->doc != NULL && p->find_query[0] != 0)
	{
		p->matches = wv_document_find_text(p->doc, dd_string_cstr(p->find_query), &p->find_arena);
	}
	if (p->match_index >= (int32_t)p->matches.count)
	{
		p->match_index = (int32_t)p->matches.count - 1;
	}
}

static void show_match(pt_page_state* p)
{
	if (p->match_index < 0 || (size_t)p->match_index >= p->matches.count)
	{
		return;
	}
	const size_t first = p->matches.first[p->match_index];
	const size_t last = p->matches.first[p->match_index + 1];
	if (first >= last)
	{
		return;
	}
	const int32_t top = p->matches.boxes[first].y;
	const int32_t bottom = wv_pos_bottom(p->matches.boxes[last - 1]);
	if (top < p->scroll_y || bottom > p->scroll_y + p->viewport_h)
	{
		pt_page_scroll_by_reader(p, top - p->viewport_h / 3);
	}
}

/* ---- wv_view callbacks -------------------------------------------------------------------------------------- */

static void page_wv_layout(void* ctx)
{
	pt_page_state* p = (pt_page_state*)ctx;
	p->last_layout_width = 0;
	invalidate_canvas();
}

static void page_wv_invalidate(void* ctx)
{
	(void)ctx;
	invalidate_canvas();
}

static void page_wv_open(void* ctx, dd_string url)
{
	pt_page_state* p = (pt_page_state*)ctx;
	if (!pt_url_copy(p->open_url, url))
	{
		pt_eval_log((dd_string)DD_STR("Link not followed: its address is too long"));
		return;
	}
	p->open_pending = true;
}

bool pt_page_may_open(const pt_page_state* p, dd_string link)
{
	return p->doc == NULL || !pt_is_web_url(wv_document_url(p->doc)) || pt_is_web_url(link);
}

/* Navigating destroys the document, so a clicked link is followed only after the document's call has returned. A web
   page's link is resolved against the page, and followed only where it names a web address. */
static void follow_open_link(pt_page_state* p)
{
	if (!p->open_pending)
	{
		return;
	}
	p->open_pending = false;
	pt_app_state* a = pt_app();
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	dd_string link = dd_arena_string(&a->scratch, dd_string_cstr(p->open_url));
	if (p->doc != NULL && pt_is_web_url(wv_document_url(p->doc)))
	{
		link = pt_resolve_url(wv_document_url(p->doc), link, &a->scratch);
	}
	if (pt_page_may_open(p, link))
	{
		pt_navigate(link, true);
	}
	else
	{
		pt_eval_log((dd_string)DD_STR("Link not followed: a web page opens only web addresses"));
	}
	dd_arena_restore(&a->scratch, mark);
}

static void page_wv_diagnostic(void* ctx, dd_string message)
{
	(void)ctx;
	pt_eval_log(message);
}

static void page_wv_title_changed(void* ctx, dd_string title)
{
	(void)ctx;
	pt_show_title(title);
}

static void page_wv_resource_started(void* ctx, dd_string kind, dd_string url)
{
	(void)ctx;
	pt_app_state* a = pt_app();
	a->eval.pending_resources++;
	if (a->eval.active)
	{
		char msg[1024];
		(void)snprintf(msg, sizeof msg, "%.*s request: %.*s", (int)kind.len, (const char*)kind.p, (int)url.len,
		               (const char*)url.p);
		pt_eval_log(dd_string_cstr(msg));
	}
}

static void page_wv_resource_finished(void* ctx, dd_string kind, dd_string url, bool ok)
{
	(void)ctx;
	pt_app_state* a = pt_app();
	if (a->eval.pending_resources > 0)
	{
		a->eval.pending_resources--;
	}
	if (!ok)
	{
		a->eval.failed_resources++;
	}
	if (a->eval.active)
	{
		char msg[1024];
		(void)snprintf(msg, sizeof msg, "%.*s %s: %.*s", (int)kind.len, (const char*)kind.p, ok ? "loaded" : "failed",
		               (int)url.len, (const char*)url.p);
		pt_eval_log(dd_string_cstr(msg));
	}
}

static const wv_view page_wv_callbacks = {
	.ctx = NULL,
	.layout = page_wv_layout,
	.invalidate = page_wv_invalidate,
	.open = page_wv_open,
	.diagnostic = page_wv_diagnostic,
	.title_changed = page_wv_title_changed,
	.resource_started = page_wv_resource_started,
	.resource_finished = page_wv_resource_finished,
};

/* ---- Public page API ---------------------------------------------------------------------------------------- */

void pt_page_init(pt_page_state* p, const dd_allocator* alloc)
{
	memset(p, 0, sizeof *p);
	p->zoom = 1.0;
	p->match_index = -1;
	p->restore_scroll = -1;
	dd_arena_init_growable(&p->find_arena, alloc, 16 * 1024);
}

void pt_page_close(pt_page_state* p)
{
	if (p->doc != NULL)
	{
		wv_document_destroy(p->doc);
		p->doc = NULL;
	}
	memset(&p->matches, 0, sizeof p->matches);
	p->match_index = -1;
}

void pt_page_fini(pt_page_state* p)
{
	pt_page_close(p);
	dd_arena_free(&p->find_arena);
}

void pt_page_load_html(pt_page_state* p, dd_string url, dd_string html, dd_string content_type, dd_string anchor,
                       int32_t restore_scroll)
{
	p->last_layout_width = 0;
	p->scroll_y = 0;
	p->content_height = 0;
	p->restore_scroll = restore_scroll;
	const size_t alen = anchor.len < sizeof p->anchor - 1 ? anchor.len : sizeof p->anchor - 1;
	if (alen != 0)
	{
		memcpy(p->anchor, anchor.p, alen);
	}
	p->anchor[alen] = 0;

	memset(&p->matches, 0, sizeof p->matches);
	p->match_index = -1;
	report_find(p);

	if (p->doc != NULL)
	{
		wv_document_destroy(p->doc);
		p->doc = NULL;
	}
	/* The counts are the page's own: the requests of the page it replaces went with it, unanswered. */
	pt_app()->eval.pending_resources = 0;
	pt_app()->eval.failed_resources = 0;
	pt_show_title(dd_string_make(NULL, 0));

	if (html.len != 0)
	{
		wv_view cb = page_wv_callbacks;
		cb.ctx = p;
		p->doc = wv_document_create(&cb, url, html, content_type);
	}
	invalidate_canvas();
}

void pt_page_do_layout(pt_page_state* p, int32_t window_w, int32_t window_h)
{
	if (p->doc == NULL || window_w <= 0 || window_h <= 0)
	{
		return;
	}
	const int32_t avail_w = (int32_t)((double)window_w / p->zoom);
	const int32_t avail_safe = avail_w > 1 ? avail_w : 1;
	const int32_t vp_h = (int32_t)((double)window_h / p->zoom);
	p->viewport_w = window_w;
	p->viewport_h = vp_h > 1 ? vp_h : 1;

	/* The height counts as much as the width: it decides height media queries, vh lengths and the scrollbar. */
	if (p->last_layout_width != 0 && p->last_viewport_w == avail_safe && p->last_viewport_h == p->viewport_h)
	{
		return;
	}

	int32_t layout_w = avail_safe;
	wv_document_set_client(p->doc, (wv_pos){0, 0, layout_w, p->viewport_h});
	(void)wv_document_render(p->doc, layout_w);
	p->content_height = wv_document_height(p->doc);

	if (p->content_height > p->viewport_h)
	{
		layout_w = doc_width_for(p, avail_safe);
		wv_document_set_client(p->doc, (wv_pos){0, 0, layout_w, p->viewport_h});
		(void)wv_document_render(p->doc, layout_w);
		p->content_height = wv_document_height(p->doc);
	}

	p->last_layout_width = layout_w;
	p->last_viewport_w = avail_safe;
	p->last_viewport_h = p->viewport_h;
	clamp_scroll(p);
	p->layout_pass++;

	if (pt_app()->eval.active)
	{
		char msg[256];
		(void)snprintf(msg, sizeof msg, "Layout %d: viewport=%dx%d, document=%dx%d", p->layout_pass, avail_safe,
		               p->viewport_h, wv_document_width(p->doc), wv_document_height(p->doc));
		pt_eval_log(dd_string_cstr(msg));
	}

	if (p->find_query[0] != 0)
	{
		refind(p);
		if (p->match_index < 0 && p->matches.count > 0)
		{
			p->match_index = 0;
		}
		report_find(p);
	}
	apply_anchor(p);
}

void pt_page_paint(pt_page_state* p, const ui_paint_event* paint)
{
	const ld_rect page = paint->pixels;
	draw_list_fill_rect(paint->rec, page, draw_color_rgba8(255, 255, 255, 255));
	if (p->doc == NULL)
	{
		return;
	}
	const float scale = paint->scale > 0.0f ? paint->scale : 1.0f;
	const int32_t px_w = page.right - page.left;
	const int32_t px_h = page.bottom - page.top;
	const int32_t w_dips = (int32_t)llround((double)px_w / (double)scale);
	const int32_t h_dips = (int32_t)llround((double)px_h / (double)scale);
	pt_page_do_layout(p, w_dips, h_dips);

	const int32_t layout_w = p->last_layout_width;
	const wv_pos client_pos = {0, 0, layout_w, p->viewport_h};
	wv_document_set_client(p->doc, client_pos);

	pt_device dev;
	pt_device_init(&dev, paint->rec, (ld_point){page.left, page.top}, p->zoom * (double)scale);
	const wv_pos clip = {0, 0, layout_w, p->viewport_h};
	draw_list_clip_push(paint->rec, page);
	wv_document_draw(p->doc, &dev.base, 0, -p->scroll_y, &clip);

	for (size_t i = 0; i < p->matches.count; ++i)
	{
		const draw_color fill = (int32_t)i == p->match_index ? draw_color_rgba8(255, 150, 50, 153)
		                                                     : draw_color_rgba8(255, 230, 0, 102);
		const size_t first = p->matches.first[i];
		const size_t last = p->matches.first[i + 1];
		for (size_t b = first; b < last; ++b)
		{
			const ld_rect lit = window_rect_of(p, p->matches.boxes[b], (ld_point){page.left, page.top}, scale);
			if (lit.bottom >= page.top && lit.top <= page.bottom)
			{
				draw_list_fill_rect(paint->rec, lit, fill);
			}
		}
	}
	draw_list_clip_pop(paint->rec);

	p->content_height = wv_document_height(p->doc);

	if (needs_scrollbar(p))
	{
		const ld_rectf bounds_dips = {0.0f, 0.0f, (float)w_dips, (float)h_dips};
		const ld_rectf tr = scrollbar_track_dips(bounds_dips);
		const ld_rectf th = scrollbar_thumb_dips(p, bounds_dips);
		const ld_rect track_px = {
			page.left + (int32_t)llround((double)tr.x * (double)scale),
			page.top + (int32_t)llround((double)tr.y * (double)scale),
			page.left + (int32_t)llround((double)(tr.x + tr.width) * (double)scale),
			page.top + (int32_t)llround((double)(tr.y + tr.height) * (double)scale),
		};
		const ld_rect thumb_px = {
			page.left + (int32_t)llround((double)th.x * (double)scale),
			page.top + (int32_t)llround((double)th.y * (double)scale),
			page.left + (int32_t)llround((double)(th.x + th.width) * (double)scale),
			page.top + (int32_t)llround((double)(th.y + th.height) * (double)scale),
		};
		draw_list_fill_rect(paint->rec, track_px, draw_color_rgba8(240, 240, 240, 255));
		draw_list_fill_rect(paint->rec, thumb_px, draw_color_rgba8(180, 180, 180, 255));
	}
}

static ui_cursor map_cursor(dd_string css)
{
	if (dd_string_eq(css, (dd_string)DD_STR("pointer")))
	{
		return UI_CURSOR_LINK;
	}
	if (dd_string_eq(css, (dd_string)DD_STR("text")))
	{
		return UI_CURSOR_TEXT;
	}
	if (dd_string_eq(css, (dd_string)DD_STR("ew-resize")) || dd_string_eq(css, (dd_string)DD_STR("col-resize")) ||
	    dd_string_eq(css, (dd_string)DD_STR("w-resize")) || dd_string_eq(css, (dd_string)DD_STR("e-resize")))
	{
		return UI_CURSOR_SIZE_H;
	}
	if (dd_string_eq(css, (dd_string)DD_STR("ns-resize")) || dd_string_eq(css, (dd_string)DD_STR("row-resize")) ||
	    dd_string_eq(css, (dd_string)DD_STR("n-resize")) || dd_string_eq(css, (dd_string)DD_STR("s-resize")))
	{
		return UI_CURSOR_SIZE_V;
	}
	return UI_CURSOR_ARROW;
}

static void report_redraw(const wv_boxes* boxes)
{
	if (boxes->len != 0)
	{
		invalidate_canvas();
	}
}

bool pt_page_pointer(pt_page_state* p, const ui_input* in, ui_canvas_state* canvas)
{
	const ld_rectf bounds = canvas->control.bounds;
	const ld_rectf local_bounds = {0.0f, 0.0f, bounds.width, bounds.height};
	const ld_rectf track = scrollbar_track_dips(local_bounds);
	const ld_rectf thumb = scrollbar_thumb_dips(p, local_bounds);
	const bool has_sb = needs_scrollbar(p);
	const dd_arena_mark mark = dd_arena_save(&pt_app()->scratch);
	wv_boxes redraw;
	memset(&redraw, 0, sizeof redraw);
	redraw.arena = &pt_app()->scratch;

	switch ((ui_input_kind)in->kind)
	{
	case UI_IN_POINTER_MOVE:
		if (p->dragging_thumb && has_sb)
		{
			const int32_t max_scroll = p->content_height > p->viewport_h ? p->content_height - p->viewport_h : 0;
			const int32_t span = (int32_t)(track.height - thumb.height) > 1 ? (int32_t)(track.height - thumb.height)
			                                                                : 1;
			pt_page_scroll_by_reader(p, mul_div_i32((int32_t)in->at.y - p->drag_offset, max_scroll, span));
			canvas->cursor = (uint32_t)UI_CURSOR_ARROW;
			dd_arena_restore(&pt_app()->scratch, mark);
			return true;
		}
		if (has_sb && ld_rectf_contains(track, in->at))
		{
			canvas->cursor = (uint32_t)UI_CURSOR_ARROW;
			dd_arena_restore(&pt_app()->scratch, mark);
			return true;
		}
		if (p->doc != NULL)
		{
			const ld_point css = css_point(p, in->at);
			if (wv_document_mouse_over(p->doc, css.x, css.y + p->scroll_y, css.x, css.y, &redraw))
			{
				report_redraw(&redraw);
			}
			canvas->cursor = (uint32_t)map_cursor(wv_document_cursor(p->doc));
		}
		dd_arena_restore(&pt_app()->scratch, mark);
		return true;

	case UI_IN_POINTER_DOWN:
		if (in->button != UI_POINTER_LEFT)
		{
			dd_arena_restore(&pt_app()->scratch, mark);
			return false;
		}
		if (p->doc != NULL && has_sb && ld_rectf_contains(track, in->at))
		{
			p->anchor[0] = 0;
			if (ld_rectf_contains(thumb, in->at))
			{
				p->dragging_thumb = true;
				p->drag_offset = (int32_t)in->at.y - (int32_t)thumb.y;
			}
			else
			{
				const int32_t delta = p->viewport_h - 20 > 40 ? p->viewport_h - 20 : 40;
				pt_page_scroll_by_reader(p, in->at.y < thumb.y ? p->scroll_y - delta : p->scroll_y + delta);
			}
			dd_arena_restore(&pt_app()->scratch, mark);
			return true;
		}
		if (p->doc != NULL)
		{
			const ld_point css = css_point(p, in->at);
			if (wv_document_lbutton_down(p->doc, css.x, css.y + p->scroll_y, css.x, css.y, &redraw))
			{
				report_redraw(&redraw);
			}
		}
		dd_arena_restore(&pt_app()->scratch, mark);
		return true;

	case UI_IN_POINTER_UP:
		if (in->button != UI_POINTER_LEFT)
		{
			dd_arena_restore(&pt_app()->scratch, mark);
			return false;
		}
		if (p->dragging_thumb)
		{
			p->dragging_thumb = false;
			dd_arena_restore(&pt_app()->scratch, mark);
			return true;
		}
		if (p->doc != NULL)
		{
			const ld_point css = css_point(p, in->at);
			if (wv_document_lbutton_up(p->doc, css.x, css.y + p->scroll_y, css.x, css.y, &redraw))
			{
				report_redraw(&redraw);
			}
		}
		dd_arena_restore(&pt_app()->scratch, mark);
		follow_open_link(p);
		return true;

	case UI_IN_CAPTURE_LOST:
	case UI_IN_POINTER_LEAVE:
		p->dragging_thumb = false;
		if (p->doc != NULL && wv_document_mouse_leave(p->doc, &redraw))
		{
			report_redraw(&redraw);
		}
		canvas->cursor = (uint32_t)UI_CURSOR_ARROW;
		dd_arena_restore(&pt_app()->scratch, mark);
		return true;

	case UI_IN_WHEEL: dd_arena_restore(&pt_app()->scratch, mark); return pt_page_wheel(p, in->delta.y);

	case UI_IN_ZOOM: dd_arena_restore(&pt_app()->scratch, mark); return false;

	case UI_IN_KEY_DOWN:
	case UI_IN_KEY_UP:
	case UI_IN_TEXT:
	case UI_IN_COMPOSE:
	case UI_IN_FOCUS:
	case UI_IN_DRAG_ENTER:
	case UI_IN_DRAG_OVER:
	case UI_IN_DRAG_LEAVE:
	case UI_IN_DROP:
	case UI_IN_DRAG_DONE:
	case UI_IN_CLOSED:
	case UI_IN_MOVED: break;
	}
	dd_arena_restore(&pt_app()->scratch, mark);
	return false;
}

bool pt_page_wheel(pt_page_state* p, float delta_y)
{
	if (p->doc == NULL)
	{
		return false;
	}
	const int32_t old = p->scroll_y;
	/* ui's wheel delta is in dips to scroll down (positive moves down). */
	pt_page_scroll_by_reader(p, p->scroll_y + (int32_t)llround((double)delta_y * (double)PT_WHEEL_STEP / 48.0));
	return p->scroll_y != old;
}

bool pt_page_key_down(pt_page_state* p, uint16_t key, uint16_t mods)
{
	if (p->doc == NULL)
	{
		return false;
	}
	const int32_t page = p->viewport_h - 40 > 40 ? p->viewport_h - 40 : 40;
	const bool shift = (mods & UI_MOD_SHIFT) != 0;
	switch (key)
	{
	case UI_KEY_UP: pt_page_scroll_by_reader(p, p->scroll_y - PT_LINE_STEP); return true;
	case UI_KEY_DOWN: pt_page_scroll_by_reader(p, p->scroll_y + PT_LINE_STEP); return true;
	case UI_KEY_PAGE_UP: pt_page_scroll_by_reader(p, p->scroll_y - page); return true;
	case UI_KEY_PAGE_DOWN: pt_page_scroll_by_reader(p, p->scroll_y + page); return true;
	case UI_KEY_SPACE: pt_page_scroll_by_reader(p, p->scroll_y + (shift ? -page : page)); return true;
	case UI_KEY_HOME: pt_page_scroll_by_reader(p, 0); return true;
	case UI_KEY_END: pt_page_scroll_by_reader(p, p->content_height); return true;
	default: return false;
	}
}

void pt_page_set_zoom(pt_page_state* p, double zoom)
{
	if (zoom <= 0.0 || zoom == p->zoom)
	{
		return;
	}
	p->zoom = zoom;
	p->last_layout_width = 0;
	invalidate_canvas();
}

void pt_page_find(pt_page_state* p, dd_string query)
{
	const size_t qlen = query.len < sizeof p->find_query ? query.len : txt_utf8_floor(query, sizeof p->find_query - 1);
	if (qlen != 0)
	{
		memcpy(p->find_query, query.p, qlen);
	}
	p->find_query[qlen] = 0;
	p->match_index = -1;
	refind(p);
	for (size_t i = 0; i < p->matches.count; ++i)
	{
		const size_t first = p->matches.first[i];
		if (first < p->matches.box_count && wv_pos_bottom(p->matches.boxes[first]) > p->scroll_y)
		{
			p->match_index = (int32_t)i;
			break;
		}
	}
	if (p->match_index < 0 && p->matches.count > 0)
	{
		p->match_index = 0;
	}
	show_match(p);
	report_find(p);
	invalidate_canvas();
}

void pt_page_find_step(pt_page_state* p, bool forward)
{
	const int32_t count = (int32_t)p->matches.count;
	if (count <= 0)
	{
		return;
	}
	if (p->match_index < 0)
	{
		p->match_index = forward ? 0 : count - 1;
	}
	else
	{
		p->match_index = (p->match_index + (forward ? 1 : count - 1)) % count;
	}
	show_match(p);
	report_find(p);
	invalidate_canvas();
}

bool pt_page_click_link(pt_page_state* p, dd_string text)
{
	if (p->doc == NULL)
	{
		return false;
	}
	const wv_pos box = wv_document_link_box(p->doc, text);
	if (box.width <= 0)
	{
		return false;
	}
	const int32_t margin = p->viewport_h / 3 > 0 ? p->viewport_h / 3 : 0;
	pt_page_scroll_by_reader(p, box.y - margin);
	const ld_pointf at = {
		(float)((box.x + box.width / 2) * p->zoom),
		(float)((box.y - p->scroll_y + box.height / 2) * p->zoom),
	};
	ui_input in;
	memset(&in, 0, sizeof in);
	in.via = (uint16_t)UI_VIA_POINTER;
	in.button = (uint16_t)UI_POINTER_LEFT;
	in.clicks = 1;
	in.at = at;
	ui_canvas_state* cs = &pt_app()->page_view.canvas;
	in.kind = (uint16_t)UI_IN_POINTER_MOVE;
	(void)pt_page_pointer(p, &in, cs);
	in.kind = (uint16_t)UI_IN_POINTER_DOWN;
	(void)pt_page_pointer(p, &in, cs);
	in.kind = (uint16_t)UI_IN_POINTER_UP;
	(void)pt_page_pointer(p, &in, cs);
	return true;
}

void pt_page_scroll_to_anchor(pt_page_state* p, dd_string anchor)
{
	const size_t len = anchor.len < sizeof p->anchor - 1 ? anchor.len : sizeof p->anchor - 1;
	if (len != 0)
	{
		memcpy(p->anchor, anchor.p, len);
	}
	p->anchor[len] = 0;
	p->restore_scroll = -1;
	if (len == 0)
	{
		scroll_to(p, 0);
	}
	else
	{
		apply_anchor(p);
	}
}

void pt_page_scroll_to_position(pt_page_state* p, int32_t y)
{
	p->anchor[0] = 0;
	p->restore_scroll = y;
	apply_anchor(p);
}

/* ---- Iterative DOM walkers (visible text & links) ----------------------------------------------------------- */

typedef struct pt_text_buf
{
	uint8_t* p;
	size_t len;
	size_t cap;
} pt_text_buf;

static void tb_grow(pt_text_buf* tb, dd_arena* a, size_t need)
{
	if (tb->len + need <= tb->cap)
	{
		return;
	}
	size_t ncap = tb->cap == 0 ? 4096 : tb->cap * 2;
	while (ncap < tb->len + need)
	{
		ncap *= 2;
	}
	uint8_t* next = (uint8_t*)dd_arena_alloc_uninit(a, ncap, 1);
	if (next == NULL)
	{
		return;
	}
	if (tb->len != 0)
	{
		memcpy(next, tb->p, tb->len);
	}
	tb->p = next;
	tb->cap = ncap;
}

static void tb_add(pt_text_buf* tb, dd_arena* a, dd_string s)
{
	if (s.len == 0)
	{
		return;
	}
	tb_grow(tb, a, s.len + 1);
	if (tb->len + s.len >= tb->cap)
	{
		return;
	}
	memcpy(tb->p + tb->len, s.p, s.len);
	tb->len += s.len;
}

static void tb_line_break(pt_text_buf* tb, dd_arena* a)
{
	while (tb->len > 0 && tb->p[tb->len - 1] == ' ')
	{
		tb->len--;
	}
	if (tb->len > 0 && tb->p[tb->len - 1] != '\n')
	{
		tb_add(tb, a, (dd_string)DD_STR("\n"));
	}
}

static void tb_space(pt_text_buf* tb, dd_arena* a)
{
	if (tb->len > 0 && tb->p[tb->len - 1] != ' ' && tb->p[tb->len - 1] != '\n')
	{
		tb_add(tb, a, (dd_string)DD_STR(" "));
	}
}

static bool is_block_tag(dd_string tag)
{
	static const dd_string blocks[] = {
		DD_STR("p"),       DD_STR("div"),     DD_STR("li"),     DD_STR("tr"),     DD_STR("blockquote"), DD_STR("pre"),
		DD_STR("section"), DD_STR("article"), DD_STR("header"), DD_STR("footer"), DD_STR("nav"),        DD_STR("main"),
		DD_STR("hr"),      DD_STR("br"),      DD_STR("dt"),     DD_STR("dd"),     DD_STR("h1"),         DD_STR("h2"),
		DD_STR("h3"),      DD_STR("h4"),      DD_STR("h5"),     DD_STR("h6"),
	};
	for (size_t i = 0; i < sizeof blocks / sizeof blocks[0]; ++i)
	{
		if (dd_string_eq(tag, blocks[i]))
		{
			return true;
		}
	}
	return false;
}

/* An element that only marks up part of a run of text, and never sets it apart. */
static bool is_run_tag(dd_string tag)
{
	static const dd_string runs[] = {
		DD_STR("b"),   DD_STR("strong"), DD_STR("i"),   DD_STR("em"),   DD_STR("u"),    DD_STR("s"),    DD_STR("small"),
		DD_STR("big"), DD_STR("sub"),    DD_STR("sup"), DD_STR("code"), DD_STR("mark"), DD_STR("abbr"), DD_STR("cite"),
		DD_STR("q"),   DD_STR("var"),    DD_STR("kbd"), DD_STR("samp"), DD_STR("wbr"),  DD_STR("font"), DD_STR("ins"),
		DD_STR("del"), DD_STR("time"),   DD_STR("tt"),  DD_STR("rb"),   DD_STR("ruby"),
	};
	for (size_t i = 0; i < sizeof runs / sizeof runs[0]; ++i)
	{
		if (dd_string_eq(tag, runs[i]))
		{
			return true;
		}
	}
	return false;
}

/* Text whose first character belongs to what is before it, as the comma after a link does. */
static bool starts_closing(dd_string s)
{
	return s.len != 0 && memchr(",.;:!?)]}'", s.p[0], 10) != NULL;
}

static bool ends_opening(const pt_text_buf* tb)
{
	return tb->len != 0 && memchr("([{", tb->p[tb->len - 1], 3) != NULL;
}

static int32_t heading_level(dd_string tag)
{
	if (tag.len == 2 && tag.p[0] == 'h' && tag.p[1] >= '1' && tag.p[1] <= '6')
	{
		return (int32_t)(tag.p[1] - '0');
	}
	return 0;
}

typedef struct pt_walk_frame
{
	const wv_element* el;
	size_t child;
	bool block;
} pt_walk_frame;

pt_visible_text pt_collect_visible_text(const wv_element* root, dd_arena* out)
{
	pt_visible_text res;
	memset(&res, 0, sizeof res);
	if (root == NULL)
	{
		return res;
	}
	pt_text_buf tb = {NULL, 0, 0};
	size_t head_cap = 32;
	res.headings = (pt_heading*)dd_arena_alloc_uninit(out, head_cap * sizeof(pt_heading), _Alignof(pt_heading));
	if (res.headings == NULL)
	{
		return res;
	}
	size_t stack_cap = 256;
	pt_walk_frame* stack = (pt_walk_frame*)dd_arena_alloc_uninit(out, stack_cap * sizeof(pt_walk_frame),
	                                                             _Alignof(pt_walk_frame));
	if (stack == NULL)
	{
		return res;
	}
	size_t sp = 0;
	stack[sp++] = (pt_walk_frame){root, 0, false};
	/* An element that may lie apart from the text before, as a cell or a menu's link does, began or ended. */
	bool apart = false;

	while (sp > 0)
	{
		pt_walk_frame* top = &stack[sp - 1];
		const wv_element* el = top->el;
		if (top->child == 0)
		{
			if (wv_element_hidden(el))
			{
				sp--;
				continue;
			}
			if (wv_element_is_space(el))
			{
				tb_space(&tb, out);
				sp--;
				continue;
			}
			if (wv_element_is_text(el))
			{
				const dd_string w = wv_element_text(el);
				if (w.len != 0)
				{
					if (apart && !starts_closing(w) && !ends_opening(&tb))
					{
						tb_space(&tb, out);
					}
					tb_add(&tb, out, w);
					apart = false;
				}
				sp--;
				continue;
			}
			const dd_string tag = wv_element_tag(el);
			if (dd_string_eq(tag, (dd_string)DD_STR("br")))
			{
				tb_line_break(&tb, out);
				sp--;
				continue;
			}
			top->block = is_block_tag(tag);
			apart = apart || !is_run_tag(tag);
			if (top->block)
			{
				tb_line_break(&tb, out);
			}
			const int32_t lvl = heading_level(tag);
			if (lvl > 0)
			{
				dd_string h = wv_element_all_text(el, out);
				while (h.len > 0 && (h.p[h.len - 1] == ' ' || h.p[h.len - 1] == '\n'))
				{
					h.len--;
				}
				if (h.len != 0)
				{
					if (res.heading_count == head_cap)
					{
						const size_t next_cap = head_cap * 2;
						pt_heading* next = (pt_heading*)dd_arena_alloc_uninit(out, next_cap * sizeof(pt_heading),
						                                                      _Alignof(pt_heading));
						if (next != NULL)
						{
							memcpy(next, res.headings, res.heading_count * sizeof(pt_heading));
							res.headings = next;
							head_cap = next_cap;
						}
					}
					if (res.heading_count < head_cap)
					{
						res.headings[res.heading_count].level = lvl;
						res.headings[res.heading_count].text = h;
						res.headings[res.heading_count].id = wv_element_attr(el, "id");
						res.heading_count++;
					}
				}
			}
		}

		const size_t n = wv_element_child_count(el);
		if (top->child < n)
		{
			const wv_element* ch = wv_element_child(el, top->child++);
			if (ch != NULL)
			{
				if (sp == stack_cap)
				{
					const size_t next_cap = stack_cap * 2;
					pt_walk_frame* next = (pt_walk_frame*)dd_arena_alloc_uninit(out, next_cap * sizeof(pt_walk_frame),
					                                                            _Alignof(pt_walk_frame));
					if (next != NULL)
					{
						memcpy(next, stack, sp * sizeof(pt_walk_frame));
						stack = next;
						stack_cap = next_cap;
					}
				}
				if (sp < stack_cap)
				{
					stack[sp++] = (pt_walk_frame){ch, 0, false};
				}
			}
		}
		else
		{
			if (top->block)
			{
				tb_line_break(&tb, out);
			}
			apart = apart || !is_run_tag(wv_element_tag(el));
			sp--;
		}
	}

	while (tb.len > 0 && (tb.p[tb.len - 1] == '\n' || tb.p[tb.len - 1] == ' '))
	{
		tb.len--;
	}
	if (tb.p != NULL)
	{
		tb_grow(&tb, out, 1);
		if (tb.len < tb.cap)
		{
			tb.p[tb.len] = 0;
		}
	}
	res.text = dd_string_make(tb.p, tb.len);
	return res;
}

static dd_string collapse_spaces(dd_string text, dd_arena* out)
{
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, text.len + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	size_t len = 0;
	bool space = false;
	for (size_t i = 0; i < text.len; ++i)
	{
		const uint8_t c = text.p[i];
		if (c == ' ' || c == '\t' || c == '\r' || c == '\n')
		{
			space = len > 0;
		}
		else
		{
			if (space)
			{
				buf[len++] = ' ';
				space = false;
			}
			buf[len++] = c;
		}
	}
	buf[len] = 0;
	return dd_string_make(buf, len);
}

pt_link_list pt_collect_links(const wv_element* root, dd_string base_url, dd_string filter, size_t limit, dd_arena* out)
{
	pt_link_list res;
	memset(&res, 0, sizeof res);
	if (root == NULL)
	{
		return res;
	}
	const size_t cap = limit > 0 ? limit : 100;
	size_t items_size = 0;
	if (!dd_mul_size(cap, sizeof(pt_link_entry), &items_size))
	{
		return res;
	}
	res.items = (pt_link_entry*)dd_arena_alloc_uninit(out, items_size, _Alignof(pt_link_entry));
	if (res.items == NULL)
	{
		return res;
	}
	size_t stack_cap = 256;
	pt_walk_frame* stack = (pt_walk_frame*)dd_arena_alloc_uninit(out, stack_cap * sizeof(pt_walk_frame),
	                                                             _Alignof(pt_walk_frame));
	if (stack == NULL)
	{
		return res;
	}
	size_t sp = 0;
	stack[sp++] = (pt_walk_frame){root, 0, false};

	while (sp > 0)
	{
		pt_walk_frame* top = &stack[sp - 1];
		const wv_element* el = top->el;
		if (top->child == 0)
		{
			if (wv_element_hidden(el))
			{
				sp--;
				continue;
			}
			if (dd_string_eq(wv_element_tag(el), (dd_string)DD_STR("a")))
			{
				const dd_string raw = wv_element_attr(el, "href");
				if (raw.len != 0)
				{
					const dd_string all = wv_element_all_text(el, out);
					const dd_string clean = collapse_spaces(all, out);
					dd_string resolved = base_url.len == 0 ? raw : pt_resolve_url(base_url, raw, out);
					if (resolved.len == 0)
					{
						resolved = raw;
					}
					const bool match = filter.len == 0 || pt_find_ignoring_case(clean, filter) != SIZE_MAX ||
					                   pt_find_ignoring_case(resolved, filter) != SIZE_MAX;
					if (match)
					{
						res.total++;
						if (res.count < cap)
						{
							res.items[res.count].text = clean;
							res.items[res.count].href = resolved;
							res.items[res.count].raw_href = raw;
							res.count++;
						}
					}
				}
			}
		}
		const size_t n = wv_element_child_count(el);
		if (top->child < n)
		{
			const wv_element* ch = wv_element_child(el, top->child++);
			if (ch != NULL)
			{
				if (sp == stack_cap)
				{
					const size_t next_cap = stack_cap * 2;
					pt_walk_frame* next = (pt_walk_frame*)dd_arena_alloc_uninit(out, next_cap * sizeof(pt_walk_frame),
					                                                            _Alignof(pt_walk_frame));
					if (next != NULL)
					{
						memcpy(next, stack, sp * sizeof(pt_walk_frame));
						stack = next;
						stack_cap = next_cap;
					}
				}
				if (sp < stack_cap)
				{
					stack[sp++] = (pt_walk_frame){ch, 0, false};
				}
			}
		}
		else
		{
			sp--;
		}
	}
	return res;
}
