/* pt_agent.c - Potato's MCP server tools, help topics and view/busy hooks for libdesktop's ui_agent. */

#include "pt.h"

#include "libdesktop/sys/path.h"
#include "libdesktop/text/utf.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

static void ensure_page_laid_out(pt_app_state* a)
{
	if (a->page.doc != NULL && a->page.last_layout_width == 0)
	{
		const int32_t w = a->page_view.canvas.control.bounds.width > 1.0f
		                      ? (int32_t)a->page_view.canvas.control.bounds.width
		                      : 1200;
		const int32_t h = a->page_view.canvas.control.bounds.height > 1.0f
		                      ? (int32_t)a->page_view.canvas.control.bounds.height
		                      : 760;
		pt_page_do_layout(&a->page, w, h);
	}
}

dd_string pt_agent_write_view(txt_json_writer* json, dd_slice_u8 text_storage, size_t listed)
{
	(void)listed;
	pt_app_state* a = pt_app();
	const int32_t pct = pt_zoom_levels[a->zoom_index];
	const bool back = a->history_pos > 0;
	const bool forward = a->history_pos + 1 < a->history_count;
	const dd_string cur_url = dd_string_cstr(a->current_url);
	const dd_string addr = dd_string_cstr(a->title_view.address_buf);
	const dd_string title = dd_string_cstr(a->page_title);

	txt_json_writer_member_text(json, (dd_string)DD_STR("url"), cur_url);
	txt_json_writer_member_text(json, (dd_string)DD_STR("title"), title);
	if (!dd_string_eq(addr, cur_url))
	{
		txt_json_writer_member_text(json, (dd_string)DD_STR("address"), addr);
	}
	txt_json_writer_member_boolean(json, (dd_string)DD_STR("back"), back);
	txt_json_writer_member_boolean(json, (dd_string)DD_STR("forward"), forward);
	txt_json_writer_member_integer(json, (dd_string)DD_STR("zoom"), pct);
	txt_json_writer_member_boolean(json, (dd_string)DD_STR("full_screen"), a->full_screen);
	txt_json_writer_member_boolean(json, (dd_string)DD_STR("finding"), a->finding);
	if (a->finding)
	{
		txt_json_writer_member_text(json, (dd_string)DD_STR("find"), dd_string_cstr(a->find_view.find_buf));
		txt_json_writer_member_text(json, (dd_string)DD_STR("matches"), dd_string_cstr(a->find_view.count_buf));
	}
	txt_json_writer_member_integer(json, (dd_string)DD_STR("scroll_y"), a->page.scroll_y);
	txt_json_writer_member_integer(json, (dd_string)DD_STR("content_height"), a->page.content_height);

	if (text_storage.len == 0)
	{
		return (dd_string){0};
	}
	LD_CHECK(text_storage.p != NULL);
	ld_string_buf buf = ld_string_buf_make(text_storage);
	ld_string_buf_add(&buf, title.len != 0 ? title : (dd_string)DD_STR("A page with no title"));
	ld_string_buf_add(&buf, (dd_string)DD_STR(" at "));
	ld_string_buf_add(&buf, cur_url);
	if (pct != 100)
	{
		char zbuf[32];
		(void)snprintf(zbuf, sizeof zbuf, ", zoomed to %d%%", pct);
		ld_string_buf_add(&buf, dd_string_cstr(zbuf));
	}
	if (a->full_screen)
	{
		ld_string_buf_add(&buf, (dd_string)DD_STR(", full screen"));
	}
	if (a->finding)
	{
		ld_string_buf_add(&buf, (dd_string)DD_STR("; finding \""));
		ld_string_buf_add(&buf, dd_string_cstr(a->find_view.find_buf));
		ld_string_buf_add(&buf, (dd_string)DD_STR("\", "));
		ld_string_buf_add(&buf, dd_string_cstr(a->find_view.count_buf));
	}
	return ld_string_buf_text(&buf);
}

/* ---- Wait helpers for navigate and click_link --------------------------------------------------------------- */

static bool nav_ready(void* ctx)
{
	const pt_app_state* a = (const pt_app_state*)ctx;
	return a->eval.page_loaded && !a->page_loading && a->eval.pending_resources == 0;
}

static void nav_answer(void* ctx, bool ready, ui_agent_result* result)
{
	pt_app_state* a = (pt_app_state*)ctx;
	ensure_page_laid_out(a);
	uint8_t text_buf[1024];
	txt_json_writer* jw = ui_agent_result_json(result);
	txt_json_writer_object(jw);
	const dd_string summary = pt_agent_write_view(jw, dd_slice_u8_make(text_buf, sizeof text_buf), 20);
	txt_json_writer_member_boolean(jw, (dd_string)DD_STR("settled"), ready);
	txt_json_writer_end_object(jw);
	ui_agent_result_say(result, summary);
}

static bool network_allowed(const pt_app_state* a)
{
	return !a->agent_mode || a->agent_options.allow.network;
}

/* ---- Tools -------------------------------------------------------------------------------------------------- */

static void tool_navigate(void* ctx, ui_agent_call* call)
{
	pt_app_state* a = (pt_app_state*)ctx;
	ui_agent_result* res = ui_agent_call_result(call);
	const dd_string raw_url = ui_agent_arg_text(call, (dd_string)DD_STR("url"), dd_string_make(NULL, 0));
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	const dd_string target = pt_typed_url(raw_url, &a->scratch);
	if (target.len == 0)
	{
		dd_arena_restore(&a->scratch, mark);
		ui_agent_result_fail(res, (dd_string)DD_STR("Give a URL or file path."));
		return;
	}
	if (pt_is_web_url(target) && !network_allowed(a))
	{
		dd_arena_restore(&a->scratch, mark);
		ui_agent_result_fail(res, (dd_string)DD_STR(
									  "Opening web URLs needs -mcp-allow:network (local files and res://test.htm "
									  "need none)."));
		return;
	}
	const bool is_res = target.len >= 6 &&
	                    pt_find_ignoring_case(dd_string_make(target.p, 6), (dd_string)DD_STR("res://")) == 0;
	if (!pt_is_web_url(target) && !is_res && pt_is_remote_file_path(target) && !network_allowed(a))
	{
		dd_arena_restore(&a->scratch, mark);
		ui_agent_result_fail(res,
		                     (dd_string)DD_STR("Opening a file on another machine (a UNC path or file://host/) needs "
		                                       "-mcp-allow:network."));
		return;
	}
	if (!pt_is_web_url(target) && !is_res)
	{
		dd_string doc_part;
		dd_string unused_frag;
		pt_split_fragment(target, &doc_part, &unused_frag);
		const dd_string full_path = pt_absolute_file_path(target, &a->scratch);
		const dd_string doc_path = pt_absolute_file_path(doc_part, &a->scratch);
		sys_file_info info_full;
		sys_file_info info_doc;
		const bool has_full = sys_path_info(full_path, &info_full, NULL) == DD_OK;
		const bool has_doc = sys_path_info(doc_path, &info_doc, NULL) == DD_OK;
		if ((has_full && info_full.kind == SYS_KIND_DIRECTORY) || (has_doc && info_doc.kind == SYS_KIND_DIRECTORY))
		{
			char msg[1024];
			(void)snprintf(msg, sizeof msg, "Cannot open a folder: %.*s", (int)target.len, (const char*)target.p);
			dd_arena_restore(&a->scratch, mark);
			ui_agent_result_fail(res, dd_string_cstr(msg));
			return;
		}
		if (!has_full && !has_doc)
		{
			char msg[1024];
			(void)snprintf(msg, sizeof msg, "File not found: %.*s", (int)target.len, (const char*)target.p);
			dd_arena_restore(&a->scratch, mark);
			ui_agent_result_fail(res, dd_string_cstr(msg));
			return;
		}
	}
	const bool opened = pt_navigate(target, false);
	dd_arena_restore(&a->scratch, mark);
	if (!opened)
	{
		ui_agent_result_fail(res, (dd_string)DD_STR("The address is too long for Potato to keep."));
		return;
	}

	double wait_s = 20.0;
	(void)ui_agent_arg_number(call, (dd_string)DD_STR("wait_s"), &wait_s);
	if (wait_s < 0.0)
	{
		wait_s = 0.0;
	}
	if (wait_s > 60.0)
	{
		wait_s = 60.0;
	}
	ui_agent_call_answer_when(call, nav_ready, a, 150, (uint32_t)llround(wait_s * 1000.0), false, nav_answer, a);
}

static void tool_click_link(void* ctx, ui_agent_call* call)
{
	pt_app_state* a = (pt_app_state*)ctx;
	ui_agent_result* res = ui_agent_call_result(call);
	ensure_page_laid_out(a);
	if (a->page.doc == NULL)
	{
		ui_agent_result_fail(res, (dd_string)DD_STR("No page is loaded."));
		return;
	}
	const dd_string text = ui_agent_arg_text(call, (dd_string)DD_STR("text"), dd_string_make(NULL, 0));
	const dd_string href = ui_agent_arg_text(call, (dd_string)DD_STR("href"), dd_string_make(NULL, 0));
	if (text.len == 0 && href.len == 0)
	{
		ui_agent_result_fail(res, (dd_string)DD_STR("Specify text or href to click."));
		return;
	}
	if (href.len != 0)
	{
		const dd_arena_mark mark = dd_arena_save(&a->scratch);
		dd_string resolved = a->current_url[0] == 0 ? href
		                                            : pt_resolve_url(dd_string_cstr(a->current_url), href, &a->scratch);
		if (resolved.len == 0)
		{
			resolved = href;
		}
		if ((pt_is_web_url(resolved) || pt_is_remote_file_path(resolved)) && !network_allowed(a))
		{
			dd_arena_restore(&a->scratch, mark);
			ui_agent_result_fail(res, (dd_string)DD_STR("Following a web link, or a link to a file on another "
			                                            "machine, needs -mcp-allow:network."));
			return;
		}
		if (!pt_page_may_open(&a->page, resolved))
		{
			dd_arena_restore(&a->scratch, mark);
			ui_agent_result_fail(res, (dd_string)DD_STR("A web page opens only web addresses."));
			return;
		}
		const bool opened = pt_navigate(resolved, false);
		dd_arena_restore(&a->scratch, mark);
		if (!opened)
		{
			ui_agent_result_fail(res, (dd_string)DD_STR("The address is too long for Potato to keep."));
			return;
		}
	}
	else if (!pt_page_click_link(&a->page, text))
	{
		char msg[512];
		(void)snprintf(msg, sizeof msg, "No visible link contains '%.*s'.", (int)text.len, (const char*)text.p);
		ui_agent_result_fail(res, dd_string_cstr(msg));
		return;
	}

	double wait_s = 20.0;
	(void)ui_agent_arg_number(call, (dd_string)DD_STR("wait_s"), &wait_s);
	if (wait_s < 0.0)
	{
		wait_s = 0.0;
	}
	if (wait_s > 60.0)
	{
		wait_s = 60.0;
	}
	ui_agent_call_answer_when(call, nav_ready, a, 150, (uint32_t)llround(wait_s * 1000.0), false, nav_answer, a);
}

static void tool_page_text(void* ctx, ui_agent_call* call)
{
	pt_app_state* a = (pt_app_state*)ctx;
	ui_agent_result* res = ui_agent_call_result(call);
	ensure_page_laid_out(a);
	wv_element* root = a->page.doc != NULL ? wv_document_root(a->page.doc) : NULL;
	if (root == NULL)
	{
		ui_agent_result_fail(res, (dd_string)DD_STR("No page is loaded."));
		return;
	}
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	const pt_visible_text vt = pt_collect_visible_text(root, &a->scratch);

	double d_off = 0.0;
	double d_max = 12000.0;
	(void)ui_agent_arg_number(call, (dd_string)DD_STR("offset"), &d_off);
	(void)ui_agent_arg_number(call, (dd_string)DD_STR("max_chars"), &d_max);
	/* Offsets and counts are in characters, code points, so a slice never splits one. */
	const size_t total = txt_utf8_count(vt.text);
	const size_t first = d_off > 0.0 ? d_off < (double)total ? (size_t)d_off : total : 0;
	const size_t max_chars = d_max >= 100.0 ? (size_t)fmin(d_max, 100000.0) : 12000;
	const size_t start = txt_utf8_truncate(vt.text, first);
	dd_string slice = {0};
	if (start < vt.text.len)
	{
		const dd_string rest = dd_string_make(vt.text.p + start, vt.text.len - start);
		slice = dd_string_make(rest.p, txt_utf8_truncate(rest, max_chars));
	}

	txt_json_writer* jw = ui_agent_result_json(res);
	txt_json_writer_object(jw);
	txt_json_writer_member_text(jw, (dd_string)DD_STR("url"), dd_string_cstr(a->current_url));
	txt_json_writer_member_text(jw, (dd_string)DD_STR("title"), dd_string_cstr(a->page_title));
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("total_chars"), (int64_t)total);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("offset"), (int64_t)first);
	txt_json_writer_member_boolean(jw, (dd_string)DD_STR("more"), slice.len < vt.text.len - start);
	txt_json_writer_key(jw, (dd_string)DD_STR("headings"));
	txt_json_writer_array(jw);
	for (size_t i = 0; i < vt.heading_count; ++i)
	{
		txt_json_writer_object(jw);
		txt_json_writer_member_integer(jw, (dd_string)DD_STR("level"), vt.headings[i].level);
		txt_json_writer_member_text(jw, (dd_string)DD_STR("text"), vt.headings[i].text);
		if (vt.headings[i].id.len != 0)
		{
			txt_json_writer_member_text(jw, (dd_string)DD_STR("id"), vt.headings[i].id);
		}
		txt_json_writer_end_object(jw);
	}
	txt_json_writer_end_array(jw);
	txt_json_writer_member_text(jw, (dd_string)DD_STR("text"), slice);
	txt_json_writer_end_object(jw);

	ui_agent_result_say(res, a->page_title[0] != 0 ? dd_string_cstr(a->page_title) : dd_string_cstr(a->current_url));
	ui_agent_result_say(res, (dd_string)DD_STR(" ("));
	ui_agent_result_say(res, dd_string_cstr(a->current_url));
	ui_agent_result_say(res, (dd_string)DD_STR(")\n\n"));
	ui_agent_result_say(res, slice);
	dd_arena_restore(&a->scratch, mark);
}

static void tool_page_links(void* ctx, ui_agent_call* call)
{
	pt_app_state* a = (pt_app_state*)ctx;
	ui_agent_result* res = ui_agent_call_result(call);
	ensure_page_laid_out(a);
	wv_element* root = a->page.doc != NULL ? wv_document_root(a->page.doc) : NULL;
	if (root == NULL)
	{
		ui_agent_result_fail(res, (dd_string)DD_STR("No page is loaded."));
		return;
	}
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	const dd_string filter = ui_agent_arg_text(call, (dd_string)DD_STR("contains"), dd_string_make(NULL, 0));
	double d_limit = 100.0;
	(void)ui_agent_arg_number(call, (dd_string)DD_STR("limit"), &d_limit);
	const size_t limit = d_limit >= 1.0 ? (size_t)d_limit : 100;
	const pt_link_list links = pt_collect_links(root, dd_string_cstr(a->current_url), filter, limit, &a->scratch);

	txt_json_writer* jw = ui_agent_result_json(res);
	txt_json_writer_object(jw);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("total"), (int64_t)links.total);
	txt_json_writer_key(jw, (dd_string)DD_STR("links"));
	txt_json_writer_array(jw);
	char hdr[128];
	(void)snprintf(hdr, sizeof hdr, "%zu links (showing %zu):", links.total, links.count);
	ui_agent_result_say(res, dd_string_cstr(hdr));
	for (size_t i = 0; i < links.count; ++i)
	{
		txt_json_writer_object(jw);
		txt_json_writer_member_text(jw, (dd_string)DD_STR("text"), links.items[i].text);
		txt_json_writer_member_text(jw, (dd_string)DD_STR("href"), links.items[i].href);
		txt_json_writer_member_text(jw, (dd_string)DD_STR("raw_href"), links.items[i].raw_href);
		txt_json_writer_end_object(jw);

		ui_agent_result_say(res, (dd_string)DD_STR("\n  ["));
		ui_agent_result_say(res, links.items[i].text.len != 0 ? links.items[i].text : (dd_string)DD_STR("(no text)"));
		ui_agent_result_say(res, (dd_string)DD_STR("] -> "));
		ui_agent_result_say(res, links.items[i].href);
	}
	txt_json_writer_end_array(jw);
	txt_json_writer_end_object(jw);
	dd_arena_restore(&a->scratch, mark);
}

/* A position in CSS pixels held to what an int32_t holds: the schema bounds neither y nor delta. */
static int32_t scroll_pixels(double y)
{
	if (y >= (double)INT32_MAX)
	{
		return INT32_MAX;
	}
	return y > (double)INT32_MIN ? (int32_t)y : INT32_MIN;
}

static void tool_page_scroll(void* ctx, ui_agent_call* call)
{
	pt_app_state* a = (pt_app_state*)ctx;
	ui_agent_result* res = ui_agent_call_result(call);
	ensure_page_laid_out(a);
	if (a->page.doc == NULL)
	{
		ui_agent_result_fail(res, (dd_string)DD_STR("No page is loaded."));
		return;
	}
	const int32_t max_y = a->page.content_height > a->page.viewport_h ? a->page.content_height - a->page.viewport_h : 0;
	const dd_string anchor = ui_agent_arg_text(call, (dd_string)DD_STR("anchor"), dd_string_make(NULL, 0));
	const dd_string to = ui_agent_arg_text(call, (dd_string)DD_STR("to"), dd_string_make(NULL, 0));
	double num = 0.0;
	if (anchor.len != 0)
	{
		const dd_string clean = anchor.p[0] == '#' ? dd_string_make(anchor.p + 1, anchor.len - 1) : anchor;
		pt_page_scroll_to_anchor(&a->page, clean);
	}
	else if (to.len != 0)
	{
		pt_page_scroll_by_reader(&a->page, dd_string_eq(to, (dd_string)DD_STR("bottom")) ? max_y : 0);
	}
	else if (ui_agent_arg_number(call, (dd_string)DD_STR("fraction"), &num))
	{
		pt_page_scroll_by_reader(&a->page, (int32_t)llround(num * (double)max_y));
	}
	else if (ui_agent_arg_number(call, (dd_string)DD_STR("y"), &num))
	{
		pt_page_scroll_by_reader(&a->page, scroll_pixels(num));
	}
	else if (ui_agent_arg_number(call, (dd_string)DD_STR("delta"), &num))
	{
		pt_page_scroll_by_reader(&a->page, scroll_pixels((double)a->page.scroll_y + num));
	}

	const int32_t pos = a->page.scroll_y;
	const double frac = max_y > 0 ? (double)pos / (double)max_y : 0.0;
	txt_json_writer* jw = ui_agent_result_json(res);
	txt_json_writer_object(jw);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("scroll_y"), pos);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("viewport_height"), a->page.viewport_h);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("content_height"), a->page.content_height);
	txt_json_writer_member_number(jw, (dd_string)DD_STR("fraction"), round(frac * 1000.0) / 1000.0);
	txt_json_writer_end_object(jw);

	char summary[128];
	(void)snprintf(summary, sizeof summary, "Scrolled to y=%d of %d (%.0f%%)", pos, max_y, frac * 100.0);
	ui_agent_result_say(res, dd_string_cstr(summary));
}

static void tool_page_find(void* ctx, ui_agent_call* call)
{
	pt_app_state* a = (pt_app_state*)ctx;
	ui_agent_result* res = ui_agent_call_result(call);
	ensure_page_laid_out(a);
	if (a->page.doc == NULL)
	{
		ui_agent_result_fail(res, (dd_string)DD_STR("No page is loaded."));
		return;
	}
	if (ui_agent_arg_flag(call, (dd_string)DD_STR("clear"), false))
	{
		pt_close_find();
	}
	else
	{
		if (ui_agent_arg_has(call, (dd_string)DD_STR("query")))
		{
			const dd_string q = ui_agent_arg_text(call, (dd_string)DD_STR("query"), dd_string_make(NULL, 0));
			if (!a->finding)
			{
				pt_open_find();
			}
			if (ui_view_shown(&a->find_view.view))
			{
				(void)ui_set_text(&a->find_view.view, PT_ID_FIND_EDIT, q);
			}
			pt_page_find(&a->page, q);
		}
		const dd_string step = ui_agent_arg_text(call, (dd_string)DD_STR("step"), dd_string_make(NULL, 0));
		if (step.len != 0)
		{
			pt_find_step(!dd_string_eq(step, (dd_string)DD_STR("previous")));
		}
	}

	const int32_t count = (int32_t)a->page.matches.count;
	const int32_t current = count > 0 && a->page.match_index >= 0 ? a->page.match_index + 1 : 0;
	txt_json_writer* jw = ui_agent_result_json(res);
	txt_json_writer_object(jw);
	txt_json_writer_member_boolean(jw, (dd_string)DD_STR("finding"), a->finding);
	txt_json_writer_member_text(jw, (dd_string)DD_STR("query"), dd_string_cstr(a->page.find_query));
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("matches"), count);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("current"), current);
	txt_json_writer_end_object(jw);

	if (a->finding)
	{
		char summary[384];
		(void)snprintf(summary, sizeof summary, "Find '%s': match %d of %d", a->page.find_query, current, count);
		ui_agent_result_say(res, dd_string_cstr(summary));
	}
	else
	{
		ui_agent_result_say(res, (dd_string)DD_STR("Find cleared"));
	}
}

static void tool_page_inspect(void* ctx, ui_agent_call* call)
{
	pt_app_state* a = (pt_app_state*)ctx;
	ui_agent_result* res = ui_agent_call_result(call);
	ensure_page_laid_out(a);
	if (a->page.doc == NULL)
	{
		ui_agent_result_fail(res, (dd_string)DD_STR("No page is loaded."));
		return;
	}
	double d_depth = 4.0;
	double d_boxes = 200.0;
	(void)ui_agent_arg_number(call, (dd_string)DD_STR("max_depth"), &d_depth);
	(void)ui_agent_arg_number(call, (dd_string)DD_STR("max_boxes"), &d_boxes);
	const int32_t max_depth = (int32_t)d_depth;
	const size_t max_boxes = d_boxes >= 1.0 ? (size_t)d_boxes : 200;

	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	dd_view_string anomalies;
	memset(&anomalies, 0, sizeof anomalies);
	const wv_layout_stats stats = wv_document_analyse(a->page.doc, &anomalies, &a->scratch);
	dd_view_string boxes;
	memset(&boxes, 0, sizeof boxes);
	if (max_depth > 0)
	{
		boxes = wv_document_dump_boxes(a->page.doc, max_depth, &a->scratch);
	}

	const int32_t doc_w = wv_document_width(a->page.doc);
	const int32_t doc_h = wv_document_height(a->page.doc);
	txt_json_writer* jw = ui_agent_result_json(res);
	txt_json_writer_object(jw);
	txt_json_writer_member_text(jw, (dd_string)DD_STR("url"), dd_string_cstr(a->current_url));
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("width"), doc_w);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("height"), doc_h);
	txt_json_writer_key(jw, (dd_string)DD_STR("stats"));
	txt_json_writer_object(jw);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("elements"), stats.elements);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("text_nodes"), stats.text_nodes);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("images"), stats.images);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("max_depth"), stats.max_depth);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("right_edge"), stats.right_edge);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("overflow_x"), stats.overflow_x);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("negative_x"), stats.negative_x);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("zero_area_text"), stats.zero_area_text);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("unsized_image"), stats.unsized_image);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("negative_size"), stats.negative_size);
	txt_json_writer_member_integer(jw, (dd_string)DD_STR("hidden_subtrees"), stats.hidden_subtrees);
	txt_json_writer_end_object(jw);

	txt_json_writer_key(jw, (dd_string)DD_STR("anomalies"));
	txt_json_writer_array(jw);
	for (size_t i = 0; i < anomalies.len; ++i)
	{
		txt_json_writer_text(jw, anomalies.p[i]);
	}
	txt_json_writer_end_array(jw);

	txt_json_writer_key(jw, (dd_string)DD_STR("boxes"));
	txt_json_writer_array(jw);
	for (size_t i = 0; i < boxes.len && i < max_boxes; ++i)
	{
		txt_json_writer_text(jw, boxes.p[i]);
	}
	txt_json_writer_end_array(jw);
	txt_json_writer_end_object(jw);

	char summary[256];
	(void)snprintf(summary, sizeof summary, "Layout %dx%d: %d elements, %d text, %d images, %zu anomalies", doc_w,
	               doc_h, stats.elements, stats.text_nodes, stats.images, anomalies.len);
	ui_agent_result_say(res, dd_string_cstr(summary));
	for (size_t i = 0; i < anomalies.len && i < 20; ++i)
	{
		ui_agent_result_say(res, (dd_string)DD_STR("\n  ! "));
		ui_agent_result_say(res, anomalies.p[i]);
	}
	dd_arena_restore(&a->scratch, mark);
}

/* ---- Agent app table ---------------------------------------------------------------------------------------- */

static void agent_update(void* ctx)
{
	(void)ctx;
	pt_update_commands();
}

static void agent_busy(void* ctx, ui_agent_list* out)
{
	const pt_app_state* a = (const pt_app_state*)ctx;
	if (a->page_loading)
	{
		ui_agent_list_add(out, (dd_string)DD_STR("loading the page"));
	}
	if (a->eval.pending_resources > 0)
	{
		char msg[128];
		(void)snprintf(msg, sizeof msg, "loading %d of the page's stylesheets and pictures", a->eval.pending_resources);
		ui_agent_list_add(out, dd_string_cstr(msg));
	}
}

static void agent_view(void* ctx, ui_agent_out* out, size_t listed)
{
	(void)ctx;
	uint8_t buf[1024];
	const dd_string text = pt_agent_write_view(out->json, dd_slice_u8_make(buf, sizeof buf), listed);
	ld_string_buf_add(out->text, text);
}

static const ui_agent_topic pt_topics[] = {
	{DD_STR("overview"),
     DD_STR("Browsing and inspecting HTML/CSS in Potato:\n"
            "- navigate opens a local file, res://test.htm, or http(s) URL (network tier required for web URLs) "
            "and waits for stylesheets and images to finish loading.\n"
            "- page_text extracts visible rendered text (paginated by offset/max_chars) and document headings.\n"
            "- page_links lists visible <a> links with text and resolved hrefs.\n"
            "- click_link clicks a link by text (through the pointer) or follows a link by href.\n"
            "- page_scroll scrolls by y, delta, fraction (0..1), anchor (#id), or top/bottom.\n"
            "- page_find searches in the page and steps through matches.\n"
            "- page_inspect reports layout stats, layout anomalies (overflow, negative boxes, unsized images) "
            "and the box tree up to max_depth.\n"
            "- run_command runs history_back, history_forward, zoom_in, zoom_out, reset_zoom, full_screen, etc.")},
};

static const ui_agent_tool pt_tools[] = {
	{.name = DD_STR("navigate"),
     .title = DD_STR("Open a URL or local file"),
     .description = DD_STR(
		 "Navigates to a local HTML/text file, res://test.htm, or an http(s) URL (web URLs require "
		 "-mcp-allow:network), waits for the page and its stylesheets/images to settle, and returns the "
		 "updated page state."),
     .input_schema = DD_STR(
		 "{\"type\":\"object\",\"properties\":{\"url\":{\"type\":\"string\",\"minLength\":1,\"description\":\"URL, "
		 "bare hostname, res://test.htm, or local file path\"},\"wait_s\":{\"type\":\"number\",\"minimum\":0,"
		 "\"maximum\":60,\"description\":\"Max seconds to wait for resources to load (default 20)\"}},"
		 "\"required\":[\"url\"],\"additionalProperties\":false}"),
     .tier = UI_AGENT_TIER_READ,
     .flags = UI_AGENT_TOOL_OPEN_WORLD | UI_AGENT_TOOL_NEEDS_WINDOW,
     .run = tool_navigate,
     .ctx = NULL},
	{.name = DD_STR("page_text"),
     .title = DD_STR("Read visible page text and headings"),
     .description = DD_STR("Extracts the visible text of the current page (skipping hidden elements, scripts and "
                           "styles) and lists its headings (h1-h6). Supports offset and max_chars pagination."),
     .input_schema = DD_STR(
		 "{\"type\":\"object\",\"properties\":{\"offset\":{\"type\":\"integer\",\"minimum\":0,\"description\":"
		 "\"Character offset to start from (default 0)\"},\"max_chars\":{\"type\":\"integer\",\"minimum\":100,"
		 "\"maximum\":100000,\"description\":\"Maximum characters to return (default 12000)\"}},"
		 "\"additionalProperties\":false}"),
     .tier = UI_AGENT_TIER_READ,
     .flags = UI_AGENT_TOOL_READ_ONLY | UI_AGENT_TOOL_IDEMPOTENT | UI_AGENT_TOOL_NEEDS_WINDOW,
     .run = tool_page_text,
     .ctx = NULL},
	{.name = DD_STR("page_links"),
     .title = DD_STR("List links on the page"),
     .description = DD_STR("Lists visible links (<a href=...>) on the current page with their text and resolved URLs. "
                           "Optionally narrows by contains and caps by limit."),
     .input_schema = DD_STR(
		 "{\"type\":\"object\",\"properties\":{\"contains\":{\"type\":\"string\",\"description\":\"Optional "
		 "case-insensitive filter on link text or href\"},\"limit\":{\"type\":\"integer\",\"minimum\":1,"
		 "\"maximum\":1000,\"description\":\"Maximum links to return (default 100)\"}},"
		 "\"additionalProperties\":false}"),
     .tier = UI_AGENT_TIER_READ,
     .flags = UI_AGENT_TOOL_READ_ONLY | UI_AGENT_TOOL_IDEMPOTENT | UI_AGENT_TOOL_NEEDS_WINDOW,
     .run = tool_page_links,
     .ctx = NULL},
	{.name = DD_STR("click_link"),
     .title = DD_STR("Follow a link on the page"),
     .description = DD_STR("Follows a link on the current page by its visible text (clicked through the pointer) or by "
                           "its href (resolved URL or raw href), waits for navigation to settle, and returns the "
                           "updated page state."),
     .input_schema = DD_STR(
		 "{\"type\":\"object\",\"properties\":{\"text\":{\"type\":\"string\",\"description\":\"Visible link text "
		 "substring to click\"},\"href\":{\"type\":\"string\",\"description\":\"Exact or relative href to follow\"},"
		 "\"wait_s\":{\"type\":\"number\",\"minimum\":0,\"maximum\":60,\"description\":\"Max seconds to wait for "
		 "navigation (default 20)\"}},\"additionalProperties\":false}"),
     .tier = UI_AGENT_TIER_READ,
     .flags = UI_AGENT_TOOL_NEEDS_WINDOW,
     .run = tool_click_link,
     .ctx = NULL},
	{.name = DD_STR("page_scroll"),
     .title = DD_STR("Scroll the page"),
     .description = DD_STR("Scrolls the page by absolute CSS pixels (y), relative CSS pixels (delta), fraction of "
                           "scrollable height (fraction 0..1), fragment anchor id (anchor), or to='top'/'bottom'."),
     .input_schema = DD_STR(
		 "{\"type\":\"object\",\"properties\":{\"y\":{\"type\":\"integer\",\"minimum\":0,\"description\":\"Absolute "
		 "scroll offset in CSS pixels\"},\"delta\":{\"type\":\"integer\",\"description\":\"Relative scroll change in "
		 "CSS pixels (positive scrolls down)\"},\"fraction\":{\"type\":\"number\",\"minimum\":0,\"maximum\":1,"
		 "\"description\":\"Scroll position as a fraction 0..1\"},\"anchor\":{\"type\":\"string\",\"description\":"
		 "\"Element id or <a name> to scroll to\"},\"to\":{\"type\":\"string\",\"enum\":[\"top\",\"bottom\"],"
		 "\"description\":\"Jump to top or bottom\"}},\"additionalProperties\":false}"),
     .tier = UI_AGENT_TIER_READ,
     .flags = UI_AGENT_TOOL_READ_ONLY | UI_AGENT_TOOL_NEEDS_WINDOW,
     .run = tool_page_scroll,
     .ctx = NULL},
	{.name = DD_STR("page_find"),
     .title = DD_STR("Find text in the page"),
     .description = DD_STR("Finds text in the current page, highlights matches, scrolls the current match into view, "
                           "and returns match counts. Pass step='next' or 'previous' to move between matches, or "
                           "clear=true to close the find bar."),
     .input_schema = DD_STR(
		 "{\"type\":\"object\",\"properties\":{\"query\":{\"type\":\"string\",\"description\":\"Text to find in the "
		 "page\"},\"step\":{\"type\":\"string\",\"enum\":[\"next\",\"previous\"],\"description\":\"Step to next or "
		 "previous match\"},\"clear\":{\"type\":\"boolean\",\"description\":\"Close the find bar and clear "
		 "highlights\"}},\"additionalProperties\":false}"),
     .tier = UI_AGENT_TIER_READ,
     .flags = UI_AGENT_TOOL_READ_ONLY | UI_AGENT_TOOL_NEEDS_WINDOW,
     .run = tool_page_find,
     .ctx = NULL},
	{.name = DD_STR("page_inspect"),
     .title = DD_STR("Inspect CSS layout stats and box tree"),
     .description = DD_STR("Runs webvis layout analysis on the current page: reports dimensions, element/text/image "
                           "counts, layout anomalies (overflow, negative boxes, unsized images) and the laid-out box "
                           "tree up to max_depth."),
     .input_schema = DD_STR(
		 "{\"type\":\"object\",\"properties\":{\"max_depth\":{\"type\":\"integer\",\"minimum\":0,\"maximum\":16,"
		 "\"description\":\"Box tree depth to dump (0 omits box lines; default 4)\"},\"max_boxes\":{\"type\":"
		 "\"integer\",\"minimum\":1,\"maximum\":2000,\"description\":\"Maximum box lines to return (default 200)\"}},"
		 "\"additionalProperties\":false}"),
     .tier = UI_AGENT_TIER_READ,
     .flags = UI_AGENT_TOOL_READ_ONLY | UI_AGENT_TOOL_IDEMPOTENT | UI_AGENT_TOOL_NEEDS_WINDOW,
     .run = tool_page_inspect,
     .ctx = NULL},
};

static ui_agent_tool pt_bound_tools[sizeof pt_tools / sizeof pt_tools[0]];

static ui_agent_app pt_agent_desc = {
	.name = DD_STR("Potato"),
	.version = DD_STR("1.1.0"),
	.instructions = DD_STR("Potato is a lightweight HTML/CSS web browser built on its own webvis layout engine. "
                           "Use navigate to open local HTML/text files, res://test.htm, or web URLs (web URLs require "
                           "-mcp-allow:network). Use page_text to read visible text and headings, page_links to list "
                           "links, click_link to follow a link by text or href, page_scroll to scroll or jump to an "
                           "anchor, page_find to search in the page, page_inspect to inspect CSS layout boxes and "
                           "anomalies, and screenshot (with -mcp-allow:capture) to see rendered pages."),
	.topics = pt_topics,
	.topic_count = sizeof pt_topics / sizeof pt_topics[0],
	.tools = pt_bound_tools,
	.tool_count = sizeof pt_tools / sizeof pt_tools[0],
	.update = agent_update,
	.busy = agent_busy,
	.view = agent_view,
};

const ui_agent_app* pt_agent_app(void)
{
	pt_app_state* a = pt_app();
	for (size_t i = 0; i < sizeof pt_tools / sizeof pt_tools[0]; ++i)
	{
		pt_bound_tools[i] = pt_tools[i];
		pt_bound_tools[i].ctx = a;
	}
	pt_agent_desc.ctx = a;
	return &pt_agent_desc;
}
