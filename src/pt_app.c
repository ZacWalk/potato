/* pt_app.c - Browser application state, navigation, history, commands, keys, eval mode and self-test. */

#include "pt.h"

#include "libdesktop/platform/clipboard.h"
#include "libdesktop/platform/dialogs.h"
#include "libdesktop/platform/input.h"
#include "libdesktop/platform/system.h"
#include "libdesktop/sys/console.h"
#include "libdesktop/sys/file.h"
#include "libdesktop/sys/log.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/sys/resources.h"
#include "libdesktop/sys/settings.h"
#include "libdesktop/sys/sync.h"
#include "libdesktop/sys/time.h"
#include "libdesktop/text/utf.h"
#include "libdesktop/web/client.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static pt_app_state g_app;

pt_app_state* pt_app(void)
{
	return &g_app;
}

static void write_out(dd_string s)
{
	(void)sys_stream_write(SYS_STREAM_OUT, dd_string_bytes(s), NULL);
}

static void print_cstr(const char* s)
{
	write_out(dd_string_cstr(s));
}

/* ---- Option parsing ----------------------------------------------------------------------------------------- */

static bool eq_ci(dd_string a, const char* b)
{
	const size_t n = strlen(b);
	return a.len == n && pt_find_ignoring_case(a, dd_string_make((const uint8_t*)b, n)) == 0;
}

static bool starts_ci(dd_string s, const char* prefix, dd_string* rest)
{
	const size_t n = strlen(prefix);
	if (s.len < n || pt_find_ignoring_case(dd_string_make(s.p, n), dd_string_make((const uint8_t*)prefix, n)) != 0)
	{
		return false;
	}
	if (rest != NULL)
	{
		*rest = dd_string_make(s.p + n, s.len - n);
	}
	return true;
}

static int32_t safe_i32(dd_string s, int32_t fallback)
{
	if (s.len == 0)
	{
		return fallback;
	}
	char buf[32];
	const size_t n = s.len < sizeof buf - 1 ? s.len : sizeof buf - 1;
	memcpy(buf, s.p, n);
	buf[n] = 0;
	char* end = NULL;
	const long long v = strtoll(buf, &end, 10);
	if (end == buf || *end != 0 || v < INT32_MIN || v > INT32_MAX)
	{
		return fallback;
	}
	return (int32_t)v;
}

void pt_parse_options(dd_view_string args, pt_options* out)
{
	ui_agent_command_line seen;
	memset(out, 0, sizeof *out);
	memset(&seen, 0, sizeof seen);
	out->network_test = true;
	out->layout_width = 1902;
	out->layout_repeats = 1;
	out->capture.width = 1280;

	for (size_t i = 1; i < args.len; ++i)
	{
		const dd_string p = args.p[i];
		dd_string val = dd_string_make(NULL, 0);
		if (p.len == 0)
		{
			continue;
		}
		if (ui_agent_command_line_read(&seen, p))
		{
			if (starts_ci(p, "-tool:", NULL) || starts_ci(p, "--tool:", NULL) || starts_ci(p, "/tool:", NULL))
			{
				break;
			}
			continue;
		}
		if (eq_ci(p, "/test") || eq_ci(p, "--test") || eq_ci(p, "-test"))
		{
			out->console = true;
			out->self_test = true;
			out->network_test = true;
		}
		else if (eq_ci(p, "/test-offline") || eq_ci(p, "--test-offline") || eq_ci(p, "-test-offline"))
		{
			out->console = true;
			out->self_test = true;
			out->network_test = false;
		}
		else if (starts_ci(p, "/layout:", &val) || starts_ci(p, "--layout:", &val))
		{
			out->console = true;
			out->layout_path = val;
		}
		else if (eq_ci(p, "--layout") && i + 1 < args.len)
		{
			out->console = true;
			out->layout_path = args.p[++i];
		}
		else if (starts_ci(p, "--render:", &val))
		{
			out->console = true;
			out->capture.source = val;
		}
		else if (starts_ci(p, "--png:", &val))
		{
			out->capture.png_path = val;
		}
		else if (starts_ci(p, "--height:", &val))
		{
			out->capture.height = safe_i32(val, 0);
		}
		else if (starts_ci(p, "--preview:", &val))
		{
			out->capture.preview_width = safe_i32(val, 0);
		}
		else if (eq_ci(p, "--verbose") || eq_ci(p, "-v"))
		{
			out->layout_verbose = true;
		}
		else if (starts_ci(p, "--width:", &val))
		{
			out->layout_width = safe_i32(val, 1902);
			out->width_given = true;
		}
		else if (starts_ci(p, "--repeat:", &val))
		{
			out->layout_repeats = safe_i32(val, 1);
		}
		else if (eq_ci(p, "--dump"))
		{
			out->layout_dump = 64;
		}
		else if (starts_ci(p, "--dump:", &val))
		{
			out->layout_dump = safe_i32(val, 64);
		}
		else if (eq_ci(p, "--dump-json"))
		{
			out->layout_dump_json = true;
		}
		else if (starts_ci(p, "/eval:", &val) || starts_ci(p, "--eval:", &val))
		{
			out->eval_url = val;
		}
		else if (starts_ci(p, "--then:", &val))
		{
			if (out->eval_step_count < PT_EVAL_STEPS_CAP)
			{
				out->eval_steps[out->eval_step_count++] = val;
			}
		}
		else if (!pt_is_switch(p) && out->startup_url.len == 0)
		{
			out->startup_url = p;
		}
	}
	if (out->layout_path.len != 0)
	{
		out->console = true;
	}
}

bool pt_unseen_run(int argc, char** argv)
{
	dd_string parts[128];
	size_t count = 0;
	for (int i = 0; i < argc && count < sizeof parts / sizeof parts[0]; ++i)
	{
		parts[count] = dd_string_cstr(argv[i]);
		if (i > 0 && starts_ci(parts[count], "--eval:", NULL))
		{
			return true;
		}
		if (i > 0 && starts_ci(parts[count], "/eval:", NULL))
		{
			return true;
		}
		count++;
	}
	ui_agent_command_line line;
	ui_agent_options opts;
	ui_agent_command_line_parse(dd_view_string_make(parts, count), &line);
	ui_agent_command_line_options(&line, &opts);
	return ui_agent_command_line_wanted(&line) && opts.presence != (uint32_t)UI_AGENT_PRESENCE_VISIBLE;
}

/* ---- Helpers ------------------------------------------------------------------------------------------------ */

static ui_window* main_window_ui(void)
{
	pt_app_state* a = &g_app;
	if (a->page_view.view.window != NULL)
	{
		return a->page_view.view.window;
	}
	if (pf_is_running())
	{
		return pf_window_ui(PT_WINDOW_MAIN);
	}
	return NULL;
}

static bool can_go_back(const pt_app_state* a)
{
	return a->history_pos > 0;
}

static bool can_go_forward(const pt_app_state* a)
{
	return a->history_pos + 1 < a->history_count;
}

static void set_cmd_state(uint32_t cmd_id, bool disabled, bool checked)
{
	g_app.command_states[cmd_id - 1] = (uint8_t)((disabled ? UI_COMMAND_DISABLED : 0) |
	                                             (checked ? UI_COMMAND_CHECKED : 0));
}

static const dd_string appearance_section = DD_STR("appearance");
static const dd_string appearance_key = DD_STR("theme");

static void set_appearance(pt_appearance choice)
{
	pt_app_state* a = &g_app;
	const bool dark = choice == PT_APPEARANCE_DARK ||
	                  (choice == PT_APPEARANCE_SYSTEM && pf_is_running() && pf_system_appearance().dark);
	a->appearance = choice;
	ui_theme_defaults(dark, &a->theme_override);
	/* With no override, libdesktop applies subsequent system theme changes itself. */
	a->tables.theme = choice == PT_APPEARANCE_SYSTEM ? NULL : &a->theme_override;
	ui_window* w = main_window_ui();
	if (w != NULL)
	{
		ui_window_set_theme(w, &a->theme_override);
		if (pf_is_running())
		{
			(void)pf_window_set_dark_caption(PT_WINDOW_MAIN, dark);
		}
	}
	pt_update_commands();
}

void pt_load_appearance(void)
{
	uint32_t saved = PT_APPEARANCE_SYSTEM;
	const sys_settings* settings = pf_settings();
	if (settings != NULL && sys_settings_get_u32(settings, appearance_section, appearance_key, &saved) &&
	    saved <= PT_APPEARANCE_DARK)
	{
		set_appearance((pt_appearance)saved);
	}
}

void pt_update_commands(void)
{
	pt_app_state* a = &g_app;
	const bool addr_foc = (a->title_view.address.control.live & UI_FOCUSED) != 0;
	const bool find_foc = (a->find_view.edit.control.live & UI_FOCUSED) != 0;
	const ui_line* active_line = addr_foc ? &a->title_view.address.line : (find_foc ? &a->find_view.edit.line : NULL);
	const bool has_sel = active_line != NULL && active_line->caret != active_line->anchor;
	const bool can_paste = active_line != NULL && (!pf_is_running() || (pf_clipboard_formats() & PF_CLIP_TEXT) != 0);

	set_cmd_state(PT_CMD_BACK, !can_go_back(a), false);
	set_cmd_state(PT_CMD_FORWARD, !can_go_forward(a), false);
	set_cmd_state(PT_CMD_CUT, !has_sel, false);
	set_cmd_state(PT_CMD_COPY, !has_sel, false);
	set_cmd_state(PT_CMD_PASTE, !can_paste, false);
	set_cmd_state(PT_CMD_ZOOM_OUT, a->zoom_index == 0, false);
	set_cmd_state(PT_CMD_ZOOM_IN, a->zoom_index + 1 >= PT_ZOOM_COUNT, false);
	set_cmd_state(PT_CMD_FULL_SCREEN, false, a->full_screen);
	set_cmd_state(PT_CMD_THEME_SYSTEM, false, a->appearance == PT_APPEARANCE_SYSTEM);
	set_cmd_state(PT_CMD_THEME_LIGHT, false, a->appearance == PT_APPEARANCE_LIGHT);
	set_cmd_state(PT_CMD_THEME_DARK, false, a->appearance == PT_APPEARANCE_DARK);

	ui_window* w = main_window_ui();
	if (w != NULL)
	{
		ui_commands_changed(w);
	}
}

static void show_address(dd_string url)
{
	if (ui_view_shown(&g_app.title_view.view))
	{
		(void)ui_set_text(&g_app.title_view.view, PT_ID_ADDRESS, url);
	}
	else
	{
		if (!pt_url_copy(g_app.title_view.address_buf, url))
		{
			g_app.title_view.address_buf[0] = 0;
		}
		g_app.title_view.address.line.len = (uint32_t)strlen(g_app.title_view.address_buf);
	}
}

void pt_focus_address(void)
{
	if (ui_view_shown(&g_app.title_view.view))
	{
		if (ui_focus(&g_app.title_view.view, PT_ID_ADDRESS))
		{
			ui_update(&g_app.title_view.view, PT_ID_ADDRESS);
			g_app.title_view.address.line.anchor = 0;
			g_app.title_view.address.line.caret = g_app.title_view.address.line.len;
		}
	}
}

void pt_restore_address(void)
{
	const dd_string cur = g_app.current_url[0] != 0
	                          ? dd_string_cstr(g_app.current_url)
	                          : (g_app.history_count != 0 ? dd_string_cstr(g_app.history[g_app.history_pos].url)
	                                                      : dd_string_make(NULL, 0));
	if (cur.len != 0)
	{
		show_address(cur);
	}
}

void pt_show_title(dd_string title)
{
	pt_app_state* a = &g_app;
	const size_t tlen = title.len < PT_TITLE_CAP ? title.len : txt_utf8_floor(title, PT_TITLE_CAP - 1);
	if (tlen == strlen(a->page_title) && (tlen == 0 || memcmp(title.p, a->page_title, tlen) == 0))
	{
		return;
	}
	if (tlen != 0)
	{
		memcpy(a->page_title, title.p, tlen);
	}
	a->page_title[tlen] = 0;

	if (tlen != 0 && a->history_pos < a->history_count &&
	    pt_same_document(dd_string_cstr(a->history[a->history_pos].url), dd_string_cstr(a->current_url)))
	{
		memcpy(a->history[a->history_pos].title, a->page_title, tlen + 1);
	}

	if (a->eval.active && tlen != 0)
	{
		char msg[600];
		(void)snprintf(msg, sizeof msg, "Title: %s", a->page_title);
		pt_eval_log(dd_string_cstr(msg));
	}

	if (pf_is_running() && pf_window_exists(PT_WINDOW_MAIN))
	{
		char win_title[600];
		if (tlen == 0)
		{
			(void)snprintf(win_title, sizeof win_title, "Potato");
		}
		else
		{
			(void)snprintf(win_title, sizeof win_title, "%s - Potato", a->page_title);
		}
		(void)pf_window_set_title(PT_WINDOW_MAIN, dd_string_cstr(win_title));
	}
}

/* ---- Error page and page download --------------------------------------------------------------------------- */

/* The address of the page shown. An address that does not fit PT_URL_CAP is not kept, so the address is left empty
   rather than cut short. */
static void set_current_url(pt_app_state* a, dd_string url)
{
	if (!pt_url_copy(a->current_url, url))
	{
		a->current_url[0] = 0;
	}
}

static void show_error(dd_string url, dd_string title, dd_string detail)
{
	pt_app_state* a = &g_app;
	set_current_url(a, url);

	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	const dd_string et = pt_html_escape(title, &a->scratch);
	const dd_string eu = pt_html_escape(url, &a->scratch);
	const dd_string ed = pt_html_escape(detail, &a->scratch);
	const size_t cap = et.len * 2 + eu.len + ed.len + 512;
	char* html = (char*)dd_arena_alloc_uninit(&a->scratch, cap, 1);
	if (html != NULL)
	{
		int n = snprintf(html, cap,
		                 "<html><head><title>%.*s</title><style>body{font-family:\"Segoe UI\",Arial,sans-serif;"
		                 "margin:64px 48px;color:#333;line-height:1.5}h1{font-size:1.6em;font-weight:600;"
		                 "color:#6b3410;margin:0 0 8px}.address{color:#666}.detail{max-width:720px;"
		                 "white-space:pre-wrap}</style></head><body><h1>%.*s</h1><p class=\"address\">%.*s</p>",
		                 (int)et.len, (const char*)et.p, (int)et.len, (const char*)et.p, (int)eu.len,
		                 (const char*)eu.p);
		if (n > 0 && (size_t)n < cap && ed.len != 0)
		{
			const int m = snprintf(html + n, cap - (size_t)n, "<p class=\"detail\">%.*s</p>", (int)ed.len,
			                       (const char*)ed.p);
			if (m > 0)
			{
				n += m;
			}
		}
		if (n > 0 && (size_t)n + 15 < cap)
		{
			memcpy(html + n, "</body></html>", 15);
			n += 14;
		}
		pt_page_load_html(&a->page, url, dd_string_make((const uint8_t*)html, (size_t)n),
		                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	}
	dd_arena_restore(&a->scratch, mark);
	a->eval.page_loaded = true;
}

typedef struct pt_page_dl
{
	const dd_allocator* alloc;
	ui_view* view;
	uint64_t view_gen;
	uint64_t token;
	char* asked;
	size_t asked_len;
	char* landed;
	size_t landed_len;
	char* content_type;
	size_t content_type_len;
	uint8_t* body;
	size_t body_len;
	size_t body_cap;
	/* Part of the response could not be kept: do not show a partial page or resolve its links against a wrong URL. */
	bool response_lost;
} pt_page_dl;

_Static_assert(sizeof(pt_page_headers_msg) <= PF_POST_PAYLOAD, "page headers are copied into a post");
_Static_assert(sizeof(uint64_t) <= PF_POST_PAYLOAD, "a page's token is copied into a post");

static void dl_url(void* ctx, dd_string url)
{
	pt_page_dl* d = (pt_page_dl*)ctx;
	if (d->landed != NULL)
	{
		dd_free(d->alloc, d->landed, d->landed_len + 1);
		d->landed = NULL;
		d->landed_len = 0;
	}
	d->landed = (char*)dd_alloc(d->alloc, url.len + 1);
	if (d->landed != NULL)
	{
		if (url.len != 0)
		{
			memcpy(d->landed, url.p, url.len);
		}
		d->landed[url.len] = 0;
		d->landed_len = url.len;
	}
	else
	{
		d->response_lost = true;
	}
}

static void dl_headers(void* ctx, int32_t status, dd_string content_type, uint64_t content_length,
                       dd_string content_range)
{
	(void)content_range;
	pt_page_dl* d = (pt_page_dl*)ctx;
	if (d->content_type != NULL)
	{
		dd_free(d->alloc, d->content_type, d->content_type_len + 1);
		d->content_type = NULL;
		d->content_type_len = 0;
	}
	d->content_type = (char*)dd_alloc(d->alloc, content_type.len + 1);
	if (d->content_type != NULL)
	{
		if (content_type.len != 0)
		{
			memcpy(d->content_type, content_type.p, content_type.len);
		}
		d->content_type[content_type.len] = 0;
		d->content_type_len = content_type.len;
	}
	else
	{
		d->response_lost = true;
	}

	pt_page_headers_msg msg;
	memset(&msg, 0, sizeof msg);
	msg.token = d->token;
	msg.status = status;
	msg.content_length = content_length;
	/* Only the evaluation log hears the headers: a refused post costs it a line, and the load ends all the same. */
	(void)pf_post(d->view, PT_POST_PAGE_HEADERS, d->view_gen, dd_view_of(&msg, sizeof msg));
}

static void dl_data(void* ctx, dd_view_u8 bytes)
{
	pt_page_dl* d = (pt_page_dl*)ctx;
	if (bytes.len == 0 || d->response_lost)
	{
		return;
	}
	size_t need = 0;
	if (!dd_add_size(d->body_len, bytes.len, &need))
	{
		d->response_lost = true;
		return;
	}
	if (need > d->body_cap)
	{
		size_t ncap = d->body_cap == 0 ? 16384 : d->body_cap;
		while (ncap < need)
		{
			if (!dd_mul_size(ncap, 2, &ncap))
			{
				ncap = need;
			}
		}
		uint8_t* next = (uint8_t*)dd_alloc(d->alloc, ncap);
		if (next == NULL)
		{
			d->response_lost = true;
			return;
		}
		if (d->body_len != 0)
		{
			memcpy(next, d->body, d->body_len);
		}
		if (d->body != NULL)
		{
			dd_free(d->alloc, d->body, d->body_cap);
		}
		d->body = next;
		d->body_cap = ncap;
	}
	memcpy(d->body + d->body_len, bytes.p, bytes.len);
	d->body_len = need;
}

typedef struct pt_page_done_draft
{
	uint64_t token;
	dd_string asked;
	dd_string landed;
	dd_string ctype;
	dd_view_u8 body;
	dd_string err;
} pt_page_done_draft;

static void dl_pack_layout(dd_packer* p, const void* ctx)
{
	const pt_page_done_draft* d = (const pt_page_done_draft*)ctx;
	const dd_ref hdr_ref = dd_pack_space(p, sizeof(pt_page_done_header), _Alignof(pt_page_done_header));
	const dd_ref r_asked = dd_pack_string(p, d->asked);
	const dd_ref r_landed = dd_pack_string(p, d->landed);
	const dd_ref r_ctype = dd_pack_string(p, d->ctype);
	const dd_ref r_body = dd_pack_bytes(p, d->body);
	const dd_ref r_err = dd_pack_string(p, d->err);
	pt_page_done_header* h = (pt_page_done_header*)dd_packer_at(p, hdr_ref);
	if (h != NULL)
	{
		h->token = d->token;
		h->asked_url = r_asked;
		h->landed_url = r_landed;
		h->content_type = r_ctype;
		h->body = r_body;
		h->error = r_err;
	}
}

static pt_page_dl g_page_dl;

/* A page's outcome whose post the platform refused: the download's thread parks it here, under the lock, and the page
   view's sweep takes it on the UI thread, so the load still ends. At most one is parked: a download ends once. */
static struct
{
	sys_mutex lock;
	const dd_block* block;
	uint64_t failed_token;
} g_page_parked;

static void park_page_outcome(const dd_block* block, uint64_t failed_token, const dd_allocator* alloc)
{
	sys_mutex_lock_exclusive(&g_page_parked.lock);
	const dd_block* older = g_page_parked.block;
	g_page_parked.block = block;
	g_page_parked.failed_token = block != NULL ? 0 : failed_token;
	sys_mutex_unlock_exclusive(&g_page_parked.lock);
	dd_block_free(older, alloc);
}

bool pt_page_take_parked(const dd_block** block, uint64_t* failed_token)
{
	sys_mutex_lock_exclusive(&g_page_parked.lock);
	*block = g_page_parked.block;
	*failed_token = g_page_parked.failed_token;
	g_page_parked.block = NULL;
	g_page_parked.failed_token = 0;
	sys_mutex_unlock_exclusive(&g_page_parked.lock);
	return *block != NULL || *failed_token != 0;
}

/* Once no callback is running or to come: what was parked belongs to a load that is over. */
static void discard_parked_page(const dd_allocator* alloc)
{
	const dd_block* block = NULL;
	uint64_t failed_token = 0;
	if (pt_page_take_parked(&block, &failed_token))
	{
		dd_block_free(block, alloc);
	}
}

static void page_dl_free_buffers(pt_page_dl* d)
{
	if (d->alloc == NULL)
	{
		return;
	}
	if (d->asked != NULL)
	{
		dd_free(d->alloc, d->asked, d->asked_len + 1);
		d->asked = NULL;
		d->asked_len = 0;
	}
	if (d->landed != NULL)
	{
		dd_free(d->alloc, d->landed, d->landed_len + 1);
		d->landed = NULL;
		d->landed_len = 0;
	}
	if (d->content_type != NULL)
	{
		dd_free(d->alloc, d->content_type, d->content_type_len + 1);
		d->content_type = NULL;
		d->content_type_len = 0;
	}
	if (d->body != NULL)
	{
		dd_free(d->alloc, d->body, d->body_cap);
		d->body = NULL;
		d->body_len = 0;
		d->body_cap = 0;
	}
}

static void stop_page_download(pt_app_state* a)
{
	/* A callback may already have posted an outcome that stopping the session cannot take back. */
	a->load_token = a->load_token == UINT64_MAX ? 1 : a->load_token + 1;
	if (a->http != NULL)
	{
		web_async_stop(a->http);
	}
	a->pending_http_id = 0;
	a->page_loading = false;
	page_dl_free_buffers(&g_page_dl);
	discard_parked_page(a->alloc);
}

/* The page, or why there is none, packed for the page view: null when the block could not be made. */
static const dd_block* dl_make_done(const pt_page_dl* d, dd_view_u8 body, dd_string err)
{
	pt_page_done_draft draft;
	draft.token = d->token;
	draft.asked = dd_string_make((const uint8_t*)d->asked, d->asked_len);
	draft.landed = dd_string_make((const uint8_t*)d->landed, d->landed_len);
	draft.ctype = dd_string_make((const uint8_t*)d->content_type, d->content_type_len);
	draft.body = body;
	draft.err = err;

	dd_pack pack = dd_pack_alloc(d->alloc);
	const dd_block* blk = NULL;
	if (dd_pack_make(dl_pack_layout, &draft, PT_PAGE_DONE_MAGIC, PT_PAGE_DONE_VERSION, &pack, &blk) != DD_OK)
	{
		return NULL;
	}
	return blk;
}

static void dl_finish(pt_page_dl* d, dd_string err)
{
	dd_view_u8 body = dd_view_u8_make(d->body, d->body_len);
	if (d->response_lost)
	{
		body = dd_view_u8_make(NULL, 0);
		if (err.len == 0)
		{
			err = (dd_string)DD_STR("The page could not be held: out of memory.");
		}
	}
	const dd_block* blk = dl_make_done(d, body, err);
	if (blk != NULL)
	{
		if (pf_post_block(d->view, PT_POST_PAGE_DONE, d->view_gen, blk) != DD_OK)
		{
			park_page_outcome(blk, 0, d->alloc);
		}
	}
	else
	{
		/* The token alone still ends the load, which would otherwise wait for good. */
		const uint64_t token = d->token;
		if (pf_post(d->view, PT_POST_PAGE_FAILED, d->view_gen, dd_view_of(&token, sizeof token)) != DD_OK)
		{
			park_page_outcome(NULL, token, d->alloc);
		}
	}
	page_dl_free_buffers(d);
}

static void dl_complete(void* ctx)
{
	dl_finish((pt_page_dl*)ctx, dd_string_make(NULL, 0));
}

static void dl_error(void* ctx, dd_string message)
{
	dl_finish((pt_page_dl*)ctx, message);
}

/* The download of the page at url, for the current load_token: what its callbacks write to until it ends. */
static pt_page_dl* page_dl_begin(pt_app_state* a, dd_string url)
{
	pt_page_dl* d = &g_page_dl;
	memset(d, 0, sizeof *d);
	d->alloc = a->alloc;
	d->view = &a->page_view.view;
	d->view_gen = a->page_view.view.generation;
	d->token = a->load_token;
	d->asked = (char*)dd_alloc(a->alloc, url.len + 1);
	if (d->asked != NULL)
	{
		if (url.len != 0)
		{
			memcpy(d->asked, url.p, url.len);
		}
		d->asked[url.len] = 0;
		d->asked_len = url.len;
	}
	else
	{
		d->response_lost = true;
	}
	return d;
}

static struct
{
	pt_page_fetch_fn fetch;
	void* ctx;
} g_page_fetch;

void pt_set_page_fetch_for_test(pt_page_fetch_fn fetch, void* ctx)
{
	g_page_fetch.fetch = fetch;
	g_page_fetch.ctx = ctx;
}

static int32_t take_restore(pt_app_state* a)
{
	const int32_t y = a->pending_restore;
	a->pending_restore = -1;
	return y;
}

static void load_url(dd_string url)
{
	pt_app_state* a = &g_app;
	if (a->eval.active)
	{
		char msg[1024];
		(void)snprintf(msg, sizeof msg, "Navigation started: %.*s", (int)url.len, (const char*)url.p);
		pt_eval_log(dd_string_cstr(msg));
	}
	a->eval.page_loaded = false;
	a->eval.pending_resources = 0;
	stop_page_download(a);

	dd_string doc_url;
	dd_string frag;
	pt_split_fragment(url, &doc_url, &frag);
	if (dd_string_eq(doc_url, (dd_string)DD_STR("res://test.htm")) ||
	    dd_string_eq(doc_url, (dd_string)DD_STR("about:blank")))
	{
		set_current_url(a, url);
		const dd_string res_html = sys_resource_text((dd_string)DD_STR("test.htm"));
		pt_page_load_html(&a->page, doc_url, res_html, (dd_string)DD_STR("text/html"), frag, take_restore(a));
		a->eval.page_loaded = true;
		return;
	}

	if (!pt_is_web_url(doc_url))
	{
		const dd_arena_mark mark = dd_arena_save(&a->scratch);
		const dd_string candidates[2][2] = {
			{url, dd_string_make(NULL, 0)},
			{doc_url, frag},
		};
		/* A file URL's '#' is its fragment, and its path decodes once: only the URL without the fragment names the file. */
		for (size_t i = pt_is_file_url(url) ? 1 : 0; i < 2; ++i)
		{
			const dd_string cand = candidates[i][0];
			const dd_string anchor = candidates[i][1];
			if (cand.len == 0)
			{
				continue;
			}
			const dd_string local = pt_absolute_file_path(cand, &a->scratch);
			/* Without the network tier an agent session never reaches another machine through a file path. */
			if (a->agent_mode && !a->agent_options.allow.network &&
			    (pt_is_remote_file_path(cand) || pt_is_remote_file_path(local)))
			{
				show_error(url, (dd_string)DD_STR("The network is not allowed"),
				           (dd_string)DD_STR("This agent session opens local files and Potato's own pages: "
				                             "-mcp-allow:network lets it open files on other machines."));
				dd_arena_restore(&a->scratch, mark);
				return;
			}
			sys_file_info info;
			if (sys_path_info(local, &info, NULL) != DD_OK)
			{
				continue;
			}
			if (info.kind == SYS_KIND_DIRECTORY)
			{
				show_error(url, (dd_string)DD_STR("Cannot open a folder"), dd_string_make(NULL, 0));
				dd_arena_restore(&a->scratch, mark);
				return;
			}
			set_current_url(a, url);
			dd_string bytes = dd_string_make(NULL, 0);
			const dd_status read_status = pt_read_local_file(local, PT_MAX_DOCUMENT_BYTES, &a->scratch, &bytes);
			if (read_status != DD_OK)
			{
				show_error(url, (dd_string)DD_STR("The file could not be read"), dd_status_name(read_status));
				dd_arena_restore(&a->scratch, mark);
				return;
			}
			if (pt_is_text_file_path(local))
			{
				const dd_string html = pt_plain_text_page(bytes, dd_string_make(NULL, 0), &a->scratch);
				pt_page_load_html(&a->page, local, html, (dd_string)DD_STR("text/html; charset=utf-8"), anchor,
				                  take_restore(a));
			}
			else
			{
				pt_page_load_html(&a->page, local, bytes, (dd_string)DD_STR("text/html"), anchor, take_restore(a));
			}
			a->eval.page_loaded = true;
			dd_arena_restore(&a->scratch, mark);
			return;
		}
		dd_arena_restore(&a->scratch, mark);
	}

	if (pt_is_web_url(doc_url))
	{
		if (a->agent_mode && !a->agent_options.allow.network)
		{
			show_error(url, (dd_string)DD_STR("The network is not allowed"),
			           (dd_string)DD_STR(
						   "This agent session opens local files and Potato's own pages: -mcp-allow:network lets "
						   "it open web pages."));
			return;
		}
		if (a->http == NULL && g_page_fetch.fetch == NULL)
		{
			web_async_config cfg;
			memset(&cfg, 0, sizeof cfg);
			cfg.user_agent = (dd_string)DD_STR("potato/1.0");
			cfg.requests = 16;
			cfg.alloc = a->alloc;
			if (web_async_session_create(&cfg, a->alloc, &a->http, NULL) != DD_OK)
			{
				show_error(url, (dd_string)DD_STR("Failed to load"),
				           (dd_string)DD_STR(
							   "No HTTP session could be opened on this system, so web pages cannot be fetched. "
							   "Local files still open."));
				return;
			}
		}
		pt_page_dl* d = page_dl_begin(a, url);
		web_async_callbacks cb;
		memset(&cb, 0, sizeof cb);
		cb.ctx = d;
		cb.url = dl_url;
		cb.headers = dl_headers;
		cb.data = dl_data;
		cb.complete = dl_complete;
		cb.error = dl_error;
		/* Until the page view hears how the download ended: its sweep takes up an ending whose post was refused. */
		a->page_loading = true;
		pt_views_watch_resources();
		if (g_page_fetch.fetch != NULL)
		{
			g_page_fetch.fetch(g_page_fetch.ctx, doc_url, &cb);
			return;
		}
		web_request req;
		memset(&req, 0, sizeof req);
		req.max_response_bytes = PT_MAX_DOCUMENT_BYTES;
		if (web_async_get(a->http, doc_url, &req, &cb, &a->pending_http_id, NULL) != DD_OK)
		{
			dl_finish(d, (dd_string)DD_STR("The request could not be started."));
		}
		return;
	}

	if (pt_is_absolute_url(url))
	{
		show_error(url, (dd_string)DD_STR("Cannot open this address"),
		           (dd_string)DD_STR("Potato opens http, https and local files."));
	}
	else
	{
		show_error(url, (dd_string)DD_STR("File not found"), dd_string_make(NULL, 0));
	}
}

/* While a load is on its way the page shown is still the one before, whose position is not the new entry's. */
static void remember_scroll(pt_app_state* a)
{
	if (a->page.doc != NULL && a->history_pos < a->history_count &&
	    pt_same_document(dd_string_cstr(a->history[a->history_pos].url), dd_string_cstr(a->current_url)))
	{
		a->history[a->history_pos].scroll_y = a->page.scroll_y;
	}
}

static bool url_contains_hash(dd_string url)
{
	for (size_t i = 0; i < url.len; ++i)
	{
		if (url.p[i] == '#')
		{
			return true;
		}
	}
	return false;
}

static void show_url(dd_string url, bool traversal, int32_t scroll_y)
{
	pt_app_state* a = &g_app;
	show_address(url);
	const bool in_page = a->page.doc != NULL && !a->page_loading && (traversal || url_contains_hash(url)) &&
	                     pt_same_document(url, dd_string_cstr(a->current_url));
	if (in_page)
	{
		set_current_url(a, url);
		if (traversal && scroll_y >= 0)
		{
			pt_page_scroll_to_position(&a->page, scroll_y);
		}
		else
		{
			dd_string doc_u;
			dd_string frag;
			pt_split_fragment(url, &doc_u, &frag);
			pt_page_scroll_to_anchor(&a->page, frag);
		}
	}
	else
	{
		a->pending_restore = traversal ? scroll_y : -1;
		load_url(url);
	}
	pt_update_commands();
}

bool pt_navigate(dd_string url, bool relative_to_page)
{
	pt_app_state* a = &g_app;
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	/* A copy: the url may be a history entry's, which the history is about to move. */
	dd_string target = dd_arena_string(&a->scratch, url);
	if (relative_to_page && a->current_url[0] != 0)
	{
		const dd_string resolved = pt_resolve_url(dd_string_cstr(a->current_url), target, &a->scratch);
		if (resolved.len != 0)
		{
			target = resolved;
		}
	}
	if (target.len >= PT_URL_CAP)
	{
		pt_eval_log((dd_string)DD_STR("Navigation refused: its address is too long"));
		dd_arena_restore(&a->scratch, mark);
		return false;
	}
	remember_scroll(a);
	if (a->history_pos + 1 < a->history_count)
	{
		a->history_count = a->history_pos + 1;
	}
	if (a->history_count == 0 || !dd_string_eq(dd_string_cstr(a->history[a->history_count - 1].url), target))
	{
		if (a->history_count == PT_HISTORY_CAP)
		{
			memmove(&a->history[0], &a->history[1], (PT_HISTORY_CAP - 1) * sizeof a->history[0]);
			a->history_count = PT_HISTORY_CAP - 1;
		}
		pt_history_entry* e = &a->history[a->history_count];
		memset(e, 0, sizeof *e);
		(void)pt_url_copy(e->url, target);
		e->scroll_y = -1;
		a->history_pos = a->history_count;
		a->history_count++;
	}
	show_url(target, false, -1);
	dd_arena_restore(&a->scratch, mark);
	return true;
}

/* Records where the page asked for as asked has landed: the current address, and the history entry's while it still
   holds asked. The address bar follows a change, and landed must fit PT_URL_CAP, which the caller has checked. */
void pt_page_landed(dd_string asked, dd_string landed)
{
	pt_app_state* a = &g_app;
	set_current_url(a, landed);
	if (dd_string_eq(landed, asked))
	{
		return;
	}
	if (a->history_pos < a->history_count && dd_string_eq(dd_string_cstr(a->history[a->history_pos].url), asked))
	{
		(void)pt_url_copy(a->history[a->history_pos].url, landed);
	}
	show_address(landed);
}

void pt_navigate_typed(dd_string text)
{
	pt_app_state* a = &g_app;
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	const dd_string url = pt_typed_url(text, &a->scratch);
	if (url.len == 0)
	{
		if (a->history_count != 0)
		{
			show_address(dd_string_cstr(a->history[a->history_pos].url));
		}
		dd_arena_restore(&a->scratch, mark);
		return;
	}
	pt_navigate(url, false);
	dd_arena_restore(&a->scratch, mark);
}

void pt_reload(void)
{
	pt_app_state* a = &g_app;
	if (a->history_count == 0)
	{
		return;
	}
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	const dd_string url = dd_arena_string(&a->scratch, dd_string_cstr(a->history[a->history_pos].url));
	show_address(url);
	a->pending_restore = a->page.doc != NULL ? a->page.scroll_y : -1;
	load_url(url);
	dd_arena_restore(&a->scratch, mark);
}

/* Moves one entry back or forward in the history, which must have one. The address is copied before the position moves,
   and the entry's scroll position is restored once it loads. */
static void move_in_history(pt_app_state* a, bool forward)
{
	const dd_arena_mark mark = dd_arena_save(&a->scratch);
	const size_t to = forward ? a->history_pos + 1 : a->history_pos - 1;
	const dd_string url = dd_arena_string(&a->scratch, dd_string_cstr(a->history[to].url));
	const int32_t scroll_y = a->history[to].scroll_y;
	remember_scroll(a);
	a->history_pos = to;
	show_url(url, true, scroll_y);
	dd_arena_restore(&a->scratch, mark);
}

void pt_go_back(void)
{
	if (can_go_back(&g_app))
	{
		move_in_history(&g_app, false);
	}
}

void pt_go_forward(void)
{
	if (can_go_forward(&g_app))
	{
		move_in_history(&g_app, true);
	}
}

/* ---- Zoom, full screen, find, menus ------------------------------------------------------------------------- */

void pt_set_zoom(size_t level)
{
	pt_app_state* a = &g_app;
	a->zoom_index = level < PT_ZOOM_COUNT ? level : (PT_ZOOM_COUNT - 1);
	pt_page_set_zoom(&a->page, (double)pt_zoom_levels[a->zoom_index] / 100.0);
	pt_update_commands();
}

void pt_set_full_screen(bool full)
{
	pt_app_state* a = &g_app;
	if (a->full_screen == full)
	{
		return;
	}
	a->full_screen = full;
	ui_window* w = main_window_ui();
	if (w != NULL)
	{
		ui_window_show_slot(w, PT_SLOT_TITLE, !full);
	}
	if (pf_is_running() && pf_window_exists(PT_WINDOW_MAIN))
	{
		pf_window_info info;
		if (pf_window_get(PT_WINDOW_MAIN, &info) == DD_OK && info.fullscreen != full)
		{
			(void)pf_window_command(PT_WINDOW_MAIN, PF_CMD_FULLSCREEN);
		}
	}
	pt_update_commands();
}

void pt_open_find(void)
{
	pt_app_state* a = &g_app;
	ui_window* w = main_window_ui();
	if (w == NULL)
	{
		return;
	}
	if (!a->finding)
	{
		a->finding = true;
		ui_window_show_slot(w, PT_SLOT_FIND, true);
	}
	if (ui_focus(&a->find_view.view, PT_ID_FIND_EDIT))
	{
		ui_update(&a->find_view.view, PT_ID_FIND_EDIT);
		a->find_view.edit.line.anchor = 0;
		a->find_view.edit.line.caret = a->find_view.edit.line.len;
	}
	pt_page_find(&a->page, dd_string_cstr(a->find_view.find_buf));
}

void pt_close_find(void)
{
	pt_app_state* a = &g_app;
	if (!a->finding)
	{
		return;
	}
	a->finding = false;
	pt_page_find(&a->page, dd_string_make(NULL, 0));
	ui_window* w = main_window_ui();
	if (w != NULL)
	{
		ui_window_show_slot(w, PT_SLOT_FIND, false);
		ui_window_set_focus(w, &a->page_view.view);
	}
}

void pt_find_step(bool forward)
{
	if (!g_app.finding)
	{
		pt_open_find();
	}
	else
	{
		pt_page_find_step(&g_app.page, forward);
	}
}

void pt_open_main_menu(void)
{
	pt_app_state* a = &g_app;
	if (!a->full_screen && ui_view_shown(&a->title_view.view))
	{
		const ld_rectf b = a->title_view.menu_btn.control.bounds;
		(void)ui_menu_show(&a->title_view.view, PT_MENU_MAIN, PT_ID_MENU_BTN, 0, (ld_pointf){b.x, b.y + b.height});
	}
	else if (ui_view_shown(&a->page_view.view))
	{
		const ld_rectf b = a->page_view.view.bounds;
		(void)ui_menu_show(&a->page_view.view, PT_MENU_MAIN, 0, 0, (ld_pointf){b.width - 1.0f, 0.0f});
	}
}

static void choose_local_file(void)
{
	static const pf_file_filter filters[] = {
		{DD_STR("Web pages (*.htm, *.html)"), DD_STR("*.htm;*.html;*.xhtml")},
		{DD_STR("Text files (*.txt)"), DD_STR("*.txt")},
		{DD_STR("All files (*.*)"), DD_STR("*.*")},
	};
	if (!pf_is_running())
	{
		return;
	}
	pf_file_dialog dlg;
	memset(&dlg, 0, sizeof dlg);
	dlg.kind = (uint32_t)PF_DIALOG_OPEN;
	dlg.window = PT_WINDOW_MAIN;
	dlg.view = &g_app.page_view.view;
	dlg.token = PT_POST_OPEN_FILE;
	dlg.generation = g_app.page_view.view.generation;
	dlg.title = (dd_string)DD_STR("Open HTML file");
	dlg.filters.p = filters;
	dlg.filters.len = sizeof filters / sizeof filters[0];
	(void)pf_file_dialog_show(&dlg);
}

bool pt_run_command(uint32_t id, uint64_t item)
{
	pt_app_state* a = &g_app;
	if (id == 0 || id > PT_COMMAND_COUNT)
	{
		return false;
	}
	switch ((pt_command)id)
	{
	case PT_CMD_OPEN_FILE: choose_local_file(); return true;
	case PT_CMD_BACK: pt_go_back(); return true;
	case PT_CMD_FORWARD: pt_go_forward(); return true;
	case PT_CMD_REFRESH: pt_reload(); return true;
	case PT_CMD_HOME: pt_navigate((dd_string)DD_STR("res://test.htm"), false); return true;
	case PT_CMD_HISTORY_OPEN:
		if (item < a->history_count)
		{
			pt_navigate(dd_string_cstr(a->history[item].url), false);
		}
		return true;
	case PT_CMD_BOOKMARK_0:
	case PT_CMD_BOOKMARK_1:
	case PT_CMD_BOOKMARK_2:
	case PT_CMD_BOOKMARK_3:
	case PT_CMD_BOOKMARK_4:
	case PT_CMD_BOOKMARK_5:
	case PT_CMD_BOOKMARK_6:
	case PT_CMD_BOOKMARK_7: pt_navigate(pt_bookmarks[id - PT_CMD_BOOKMARK_0].url, false); return true;
	case PT_CMD_CUT:
	case PT_CMD_COPY:
	case PT_CMD_PASTE:
	{
		ui_window* w = main_window_ui();
		if (w != NULL)
		{
			const uint32_t ui_cmd = id == PT_CMD_CUT ? UI_CMD_CUT : (id == PT_CMD_COPY ? UI_CMD_COPY : UI_CMD_PASTE);
			(void)ui_command_run(w, ui_cmd, 0, UI_VIA_POINTER);
		}
		return true;
	}
	case PT_CMD_ZOOM_OUT: pt_set_zoom(a->zoom_index > 0 ? a->zoom_index - 1 : 0); return true;
	case PT_CMD_ZOOM_RESET: pt_set_zoom(PT_ZOOM_USUAL); return true;
	case PT_CMD_ZOOM_IN: pt_set_zoom(a->zoom_index + 1); return true;
	case PT_CMD_FULL_SCREEN: pt_set_full_screen(!a->full_screen); return true;
	case PT_CMD_FIND: pt_open_find(); return true;
	case PT_CMD_FIND_NEXT: pt_find_step(true); return true;
	case PT_CMD_FIND_PREV: pt_find_step(false); return true;
	case PT_CMD_FIND_CLOSE: pt_close_find(); return true;
	case PT_CMD_ABOUT: pt_navigate((dd_string)DD_STR("res://test.htm"), false); return true;
	case PT_CMD_THEME_SYSTEM:
	case PT_CMD_THEME_LIGHT:
	case PT_CMD_THEME_DARK:
	{
		const pt_appearance choice = id == PT_CMD_THEME_SYSTEM  ? PT_APPEARANCE_SYSTEM
		                             : id == PT_CMD_THEME_LIGHT ? PT_APPEARANCE_LIGHT
		                                                        : PT_APPEARANCE_DARK;
		set_appearance(choice);
		sys_settings* settings = pf_settings();
		if (settings != NULL && !sys_settings_set_u32(settings, appearance_section, appearance_key, (uint32_t)choice))
		{
			sys_log_write(pf_log(), SYS_LOG_MESSAGE, (dd_string)DD_STR("Potato appearance"),
			              (dd_string)DD_STR("Could not save the theme choice"));
		}
		return true;
	}
	case PT_CMD_EXIT:
		if (pf_is_running())
		{
			(void)pf_window_close(PT_WINDOW_MAIN);
		}
		return true;
	}
	return false;
}

bool pt_handle_key(uint16_t key, uint16_t mods)
{
	pt_app_state* a = &g_app;
	const uint16_t mod = (uint16_t)(mods & UI_MOD_MASK);
	const bool plain = mod == 0;
	const bool addr_foc = (a->title_view.address.control.live & UI_FOCUSED) != 0;
	const bool find_foc = (a->find_view.edit.control.live & UI_FOCUSED) != 0;

	if ((pf_capabilities() & PF_CAP_GLOBAL_MENU) == 0 && key == 'F' && mod == UI_MOD_ALT)
	{
		pt_open_main_menu();
		return true;
	}
	if ((key == 'L' && mod == UI_MOD_CTRL) || (key == 'D' && mod == UI_MOD_ALT) || (key == UI_KEY_F1 + 5 && plain))
	{
		pt_focus_address();
		return true;
	}
	if (a->finding && find_foc && key == UI_KEY_ENTER && (mod == 0 || mod == UI_MOD_SHIFT))
	{
		pt_find_step(mod == 0);
		return true;
	}
	if (a->finding && key == UI_KEY_ESCAPE && plain && !addr_foc)
	{
		pt_close_find();
		return true;
	}
	switch (key)
	{
	case PF_KEY_BROWSER_BACK: pt_go_back(); return true;
	case PF_KEY_BROWSER_FORWARD: pt_go_forward(); return true;
	case PF_KEY_BROWSER_REFRESH: pt_reload(); return true;
	case PF_KEY_BROWSER_HOME: pt_navigate((dd_string)DD_STR("res://test.htm"), false); return true;
	case PF_KEY_BROWSER_STOP:
	case PF_KEY_MEDIA_STOP: stop_page_download(a); return true;
	default: break;
	}
	if (addr_foc || find_foc)
	{
		return false;
	}
	return pt_page_key_down(&a->page, key, mods);
}

/* ---- Evaluation mode (--eval:) ------------------------------------------------------------------------------ */

void pt_eval_log(dd_string message)
{
	pt_app_state* a = &g_app;
	if (!a->eval.active)
	{
		return;
	}
	const uint64_t now = sys_monotonic_ns();
	a->eval.last_activity_ns = now;
	const uint64_t ms = (now - a->eval.started_ns) / UINT64_C(1000000);
	char line[1024];
	(void)snprintf(line, sizeof line, "[%6llu ms] %.*s\n", (unsigned long long)ms, (int)message.len,
	               message.p != NULL ? (const char*)message.p : "");
	print_cstr(line);
}

static void log_eval_state(const pt_app_state* a)
{
	char msg[2048];
	(void)snprintf(msg, sizeof msg, "State: url=%.256s address=%.256s title=%.256s scroll=%d back=%d forward=%d",
	               a->current_url, a->title_view.address_buf, a->page_title, a->page.scroll_y, can_go_back(a) ? 1 : 0,
	               can_go_forward(a) ? 1 : 0);
	pt_eval_log(dd_string_cstr(msg));
}

static void run_eval_step(pt_app_state* a, dd_string step)
{
	log_eval_state(a);
	{
		char msg[512];
		(void)snprintf(msg, sizeof msg, "Step: %.*s", (int)step.len, (const char*)step.p);
		pt_eval_log(dd_string_cstr(msg));
	}
	a->eval.last_activity_ns = sys_monotonic_ns();
	dd_string action = step;
	dd_string arg = dd_string_make(NULL, 0);
	for (size_t i = 0; i < step.len; ++i)
	{
		if (step.p[i] == ':')
		{
			action = dd_string_make(step.p, i);
			arg = dd_string_make(step.p + i + 1, step.len - (i + 1));
			break;
		}
	}
	if (dd_string_eq(action, (dd_string)DD_STR("click")))
	{
		if (!pt_page_click_link(&a->page, arg))
		{
			char msg[512];
			(void)snprintf(msg, sizeof msg, "No link reads: %.*s", (int)arg.len, (const char*)arg.p);
			pt_eval_log(dd_string_cstr(msg));
		}
	}
	else if (dd_string_eq(action, (dd_string)DD_STR("back")))
	{
		pt_go_back();
	}
	else if (dd_string_eq(action, (dd_string)DD_STR("forward")))
	{
		pt_go_forward();
	}
	else if (dd_string_eq(action, (dd_string)DD_STR("scroll")))
	{
		pt_page_scroll_by_reader(&a->page, safe_i32(arg, 0));
	}
	else if (dd_string_eq(action, (dd_string)DD_STR("open")))
	{
		pt_navigate_typed(arg);
	}
	else
	{
		char msg[512];
		(void)snprintf(msg, sizeof msg, "Unknown step: %.*s", (int)step.len, (const char*)step.p);
		pt_eval_log(dd_string_cstr(msg));
	}
}

static void capture_eval_window(pt_app_state* a)
{
	if (a->options.capture.png_path.len == 0 || !pf_window_exists(PT_WINDOW_MAIN))
	{
		return;
	}
	pf_window_info info;
	if (pf_window_get(PT_WINDOW_MAIN, &info) != DD_OK || info.size.width <= 0 || info.size.height <= 0)
	{
		return;
	}
	size_t stride = 0;
	size_t bytes = 0;
	if (!draw_surface_layout(DD_PIXEL_BGRA8, info.size.width, info.size.height, &stride, &bytes))
	{
		return;
	}
	uint8_t* pixels = (uint8_t*)dd_alloc(a->alloc, bytes);
	if (pixels == NULL)
	{
		return;
	}
	dd_image_slice target;
	bool written = false;
	if (draw_surface_make(dd_slice_u8_make(pixels, bytes), DD_PIXEL_BGRA8, info.size.width, info.size.height,
	                      &target) == DD_OK &&
	    pf_window_screenshot(PT_WINDOW_MAIN, target) == DD_OK)
	{
		written = pt_write_png_file(a->options.capture.png_path, dd_image_slice_view(target), a->alloc, &a->scratch);
	}
	dd_free(a->alloc, pixels, bytes);
	char msg[512];
	if (written)
	{
		(void)snprintf(msg, sizeof msg, "Window captured %dx%d to %.*s", info.size.width, info.size.height,
		               (int)a->options.capture.png_path.len, (const char*)a->options.capture.png_path.p);
	}
	else
	{
		(void)snprintf(msg, sizeof msg, "Window capture failed: %.*s", (int)a->options.capture.png_path.len,
		               (const char*)a->options.capture.png_path.p);
	}
	pt_eval_log(dd_string_cstr(msg));
}

void pt_eval_tick(void)
{
	pt_app_state* a = &g_app;
	if (!a->eval.active)
	{
		return;
	}
	const uint64_t now = sys_monotonic_ns();
	const uint64_t elapsed = now - a->eval.started_ns;
	const uint64_t quiet = now - a->eval.last_activity_ns;
	const bool settled = a->eval.page_loaded && a->eval.pending_resources == 0;
	const uint64_t cap = (UINT64_C(60) + UINT64_C(30) * a->options.eval_step_count) * UINT64_C(1000000000);
	if (settled && a->eval.step_index < a->options.eval_step_count && quiet >= UINT64_C(2000000000) && elapsed < cap)
	{
		run_eval_step(a, a->options.eval_steps[a->eval.step_index++]);
		return;
	}
	if ((settled && quiet >= UINT64_C(5000000000)) || elapsed >= cap)
	{
		char msg[256];
		(void)snprintf(msg, sizeof msg, "Evaluation complete: pending=%d, failed=%d, timed_out=%d",
		               a->eval.pending_resources, a->eval.failed_resources, elapsed >= cap ? 1 : 0);
		pt_eval_log(dd_string_cstr(msg));
		log_eval_state(a);
		capture_eval_window(a);
		(void)pf_window_close(PT_WINDOW_MAIN);
	}
}

/* ---- Self-test (--test / --test-offline) -------------------------------------------------------------------- */

int pt_run_self_test(bool network)
{
	static const dd_string urls[] = {
		DD_STR("http://example.com/"),
		DD_STR("https://example.com/"),
		DD_STR("https://www.google.com/"),
		DD_STR("https://en.wikipedia.org/wiki/Main_Page"),
	};
	int result = 0;
	print_cstr("Potato self-test: built-in start page check...\n");
	const dd_string test_htm = sys_resource_text((dd_string)DD_STR("test.htm"));
	if (test_htm.len == 0)
	{
		print_cstr("FAIL: embedded test.htm missing\n");
		return 10;
	}
	const dd_arena_mark mark = dd_arena_save(&g_app.scratch);
	const wv_layout_result lr = wv_layout_html_headless(test_htm, 1280, 800, false, 0, false, &g_app.scratch);
	dd_arena_restore(&g_app.scratch, mark);
	if (lr.height <= 0)
	{
		print_cstr("FAIL: test.htm laid out to zero height\n");
		return 10;
	}
	print_cstr("  PASS  embedded test.htm layout\n");

	if (!network)
	{
		print_cstr("Network checks skipped (offline self-test).\n");
		return 0;
	}

	for (size_t i = 0; i < sizeof urls / sizeof urls[0]; ++i)
	{
		char msg[512];
		(void)snprintf(msg, sizeof msg, "Potato self-test: fetching %.*s ...\n", (int)urls[i].len,
		               (const char*)urls[i].p);
		print_cstr(msg);
		web_request req;
		memset(&req, 0, sizeof req);
		req.timeout_ms = 30000;
		dd_pack pack = dd_pack_alloc(g_app.alloc);
		const web_response* resp = NULL;
		dd_error err;
		memset(&err, 0, sizeof err);
		const dd_status st = web_fetch(urls[i], &req, &g_app.scratch, &pack, &resp, &err);
		if (st != DD_OK || resp == NULL)
		{
			(void)snprintf(msg, sizeof msg, "FAIL: %s\n", err.text);
			print_cstr(msg);
			if (result == 0)
			{
				result = 4;
			}
			continue;
		}
		const dd_string ct = web_response_content_type(resp);
		const dd_view_u8 body = web_response_body(resp);
		(void)snprintf(msg, sizeof msg, "  HTTP status: %d, content-type: %.*s, body: %zu bytes\n", resp->status,
		               (int)ct.len, ct.p != NULL ? (const char*)ct.p : "", body.len);
		print_cstr(msg);
		if (resp->status < 200 || resp->status >= 400)
		{
			print_cstr("FAIL: unexpected HTTP status code\n");
			if (result == 0)
			{
				result = 5;
			}
		}
		else if (body.len == 0)
		{
			print_cstr("FAIL: empty response body\n");
			if (result == 0)
			{
				result = 6;
			}
		}
		else
		{
			print_cstr("  PASS\n");
		}
		if (pack.allocated)
		{
			dd_block_free(&resp->block, g_app.alloc);
		}
	}
	return result;
}

/* ---- App lifecycle ------------------------------------------------------------------------------------------ */

void pt_app_init(const dd_allocator* alloc)
{
	memset(&g_app, 0, sizeof g_app);
	g_app.alloc = alloc;
	g_app.zoom_index = PT_ZOOM_USUAL;
	g_app.pending_restore = -1;
	dd_arena_init_growable(&g_app.scratch, alloc, 64 * 1024);
	pt_tables_init();
	pt_page_init(&g_app.page, alloc);
	pt_host_init(alloc);
	pt_host_install();
}

void pt_app_fini(void)
{
	stop_page_download(&g_app);
	if (g_app.http != NULL)
	{
		web_async_session_destroy(g_app.http, g_app.alloc);
		g_app.http = NULL;
	}
	pt_page_fini(&g_app.page);
	pt_host_shutdown();
	dd_arena_free(&g_app.scratch);
}
