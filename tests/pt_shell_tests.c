/* pt_shell_tests.c - Potato's browser shell tests on tests/dd_test.h. */

#include "dd_test.h"
#include "pt.h"

#include "libdesktop/draw/text.h"
#include "libdesktop/platform/image.h"
#include "libdesktop/platform/input.h"
#include "libdesktop/platform/system.h"
#include "libdesktop/sys/file.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/sys/resources.h"
#include "libdesktop/text/base64.h"
#include "libdesktop/text/json_write.h"
#include "libdesktop/text/strings.h"

#include <math.h>
#include <stdio.h>
#include <string.h>

/* ---- Minimal offscreen ui_window fixture for shell view tests ------------------------------------------------ */

typedef struct pt_test_ui
{
	dd_test* t;
	ui_host host;
	ui_window* w;
	dd_slice_u8 w_block;
	dd_arena scratch;
	dd_arena frame;
	double now;
	uint32_t popup_opens;
	uint32_t popup_closes;
	uint8_t clip[4096];
	size_t clip_len;
	bool clip_has;
} pt_test_ui;

static dd_status tui_font(void* ctx, uint32_t face, float scale, uint32_t zoom, draw_font* out)
{
	static const float sizes[UI_FACE_COUNT] = {16.0f, 12.0f, 20.0f, 32.0f, 16.0f, 16.0f, 12.0f, 28.0f, 24.0f, 20.0f};
	(void)ctx;
	draw_text_cache* cache = pt_host_text_cache();
	if (cache == NULL || face >= (uint32_t)UI_FACE_COUNT)
	{
		return DD_INVALID_ARGUMENT;
	}
	draw_font_desc desc;
	memset(&desc, 0, sizeof desc);
	desc.family = face == (uint32_t)UI_FACE_CODE ? (dd_string)DD_STR("monospace") : (dd_string)DD_STR("sans-serif");
	desc.size = sizes[face] * (scale > 0.0f ? scale : 1.0f) * (zoom != 0 ? (float)zoom / 100.0f : 1.0f);
	desc.weight = face == (uint32_t)UI_FACE_TITLE || face >= (uint32_t)UI_FACE_HEADING_1 ? 700 : 400;
	return draw_font_make(cache, &desc, out);
}

static double tui_now(void* ctx)
{
	return ((const pt_test_ui*)ctx)->now;
}

static void tui_invalidate(void* ctx, ui_window* w)
{
	(void)ctx;
	(void)w;
}

static void tui_wake(void* ctx, ui_window* w, double at)
{
	(void)ctx;
	(void)w;
	(void)at;
}

static dd_status tui_popup_open(void* ctx, ui_window* w, uint32_t popup, const ui_popup_desc* desc)
{
	(void)w;
	(void)popup;
	(void)desc;
	((pt_test_ui*)ctx)->popup_opens++;
	return DD_OK;
}

static void tui_popup_move(void* ctx, ui_window* w, uint32_t popup, ld_rect bounds)
{
	(void)ctx;
	(void)w;
	(void)popup;
	(void)bounds;
}

static void tui_popup_close(void* ctx, ui_window* w, uint32_t popup)
{
	(void)w;
	(void)popup;
	((pt_test_ui*)ctx)->popup_closes++;
}

static ld_rect tui_work_area(void* ctx, ui_window* w)
{
	(void)ctx;
	(void)w;
	return (ld_rect){-10000, -10000, 10000, 10000};
}

static dd_status tui_clipboard_set(void* ctx, dd_string text)
{
	pt_test_ui* u = (pt_test_ui*)ctx;
	const size_t n = text.len < sizeof u->clip ? text.len : sizeof u->clip;
	if (n != 0)
	{
		memcpy(u->clip, text.p, n);
	}
	u->clip_len = n;
	u->clip_has = true;
	return DD_OK;
}

static dd_status tui_clipboard_get(void* ctx, dd_slice_u8 out, size_t* len)
{
	const pt_test_ui* u = (const pt_test_ui*)ctx;
	if (!u->clip_has)
	{
		*len = 0;
		return DD_NOT_FOUND;
	}
	*len = u->clip_len;
	if (out.len < u->clip_len)
	{
		return DD_TOO_SMALL;
	}
	if (u->clip_len != 0)
	{
		memcpy(out.p, u->clip, u->clip_len);
	}
	return DD_OK;
}

static void tui_cursor(void* ctx, ui_window* w, uint32_t cursor)
{
	(void)ctx;
	(void)w;
	(void)cursor;
}

static void tui_ime(void* ctx, ui_window* w, uint32_t surface, ld_rect caret, bool on)
{
	(void)ctx;
	(void)w;
	(void)surface;
	(void)caret;
	(void)on;
}

static dd_status tui_format_time(void* ctx, int64_t seconds, uint32_t style, dd_slice_u8 out, size_t* len)
{
	(void)ctx;
	(void)seconds;
	(void)style;
	const dd_string s = (dd_string)DD_STR("2026-01-01");
	*len = s.len;
	if (out.len < s.len)
	{
		return DD_TOO_SMALL;
	}
	memcpy(out.p, s.p, s.len);
	return DD_OK;
}

static void tui_window_cmd(void* ctx, ui_window* w, uint32_t command)
{
	(void)ctx;
	(void)w;
	(void)command;
}

static uint32_t tui_window_state(void* ctx, ui_window* w)
{
	(void)ctx;
	(void)w;
	return UI_WINDOW_ACTIVE;
}

static bool tui_begin(pt_test_ui* u, dd_test* t, int32_t width, int32_t height)
{
	memset(u, 0, sizeof *u);
	u->t = t;
	pt_app_init(t->alloc);
	draw_text_cache* cache = pt_host_text_cache();
	if (cache == NULL)
	{
		return false;
	}
	u->host.ctx = u;
	u->host.text = cache;
	u->host.font = tui_font;
	u->host.now = tui_now;
	u->host.invalidate = tui_invalidate;
	u->host.wake = tui_wake;
	u->host.popup_open = tui_popup_open;
	u->host.popup_move = tui_popup_move;
	u->host.popup_close = tui_popup_close;
	u->host.work_area = tui_work_area;
	u->host.clipboard_set = tui_clipboard_set;
	u->host.clipboard_get = tui_clipboard_get;
	u->host.cursor = tui_cursor;
	u->host.ime = tui_ime;
	u->host.format_time = tui_format_time;
	u->host.window_command = tui_window_cmd;
	u->host.window_state = tui_window_state;

	dd_arena_init_growable(&u->scratch, t->alloc, 64 * 1024);
	dd_arena_init_growable(&u->frame, t->alloc, 64 * 1024);

	ui_window_config cfg;
	memset(&cfg, 0, sizeof cfg);
	cfg.host = &u->host;
	cfg.tables = pt_tables();
	cfg.fn = pt_window_callback;
	cfg.app = pt_app();
	cfg.scratch = &u->scratch;
	cfg.key = PT_WINDOW_MAIN;
	cfg.size = (ld_size){width, height};
	cfg.scale = 1.0f;

	const size_t wsz = ui_window_size(&cfg);
	uint8_t* block = (uint8_t*)dd_alloc(t->alloc, wsz);
	if (block == NULL)
	{
		return false;
	}
	u->w_block = dd_slice_u8_make(block, wsz);
	if (ui_window_init(u->w_block, &cfg, &u->w) != DD_OK)
	{
		return false;
	}
	return pt_views_attach(u->w) == DD_OK;
}

static ui_color tui_frame(pt_test_ui* u)
{
	const dd_arena_mark mark = dd_arena_save(&u->frame);
	ui_frame frame;
	memset(&frame, 0, sizeof frame);
	(void)ui_window_frame(u->w, &u->frame, &frame);
	dd_arena_restore(&u->frame, mark);
	return frame.ground;
}

static bool tui_key(pt_test_ui* u, uint16_t key, uint16_t mods)
{
	ui_input in;
	memset(&in, 0, sizeof in);
	in.kind = (uint16_t)UI_IN_KEY_DOWN;
	in.via = (uint16_t)UI_VIA_KEY;
	in.key = key;
	in.mods = mods;
	in.time = u->now;
	const bool took = ui_window_input(u->w, &in);
	in.kind = (uint16_t)UI_IN_KEY_UP;
	(void)ui_window_input(u->w, &in);
	return took;
}

static bool tui_type(pt_test_ui* u, const char* text)
{
	ui_input in;
	memset(&in, 0, sizeof in);
	in.kind = (uint16_t)UI_IN_TEXT;
	in.via = (uint16_t)UI_VIA_KEY;
	in.text = dd_string_cstr(text);
	in.time = u->now;
	return ui_window_input(u->w, &in);
}

static bool tui_click_control(pt_test_ui* u, const ui_view* view, uint32_t id)
{
	const ui_control* c = (const ui_control*)ui_state((ui_view*)(uintptr_t)view, id);
	if (c == NULL)
	{
		return false;
	}
	const ld_pointf pt = {
		view->bounds.x + c->bounds.x + c->bounds.width * 0.5f,
		view->bounds.y + c->bounds.y + c->bounds.height * 0.5f,
	};
	ui_input in;
	memset(&in, 0, sizeof in);
	in.via = (uint16_t)UI_VIA_POINTER;
	in.button = (uint16_t)UI_POINTER_LEFT;
	in.clicks = 1;
	in.at = pt;
	in.time = u->now;
	in.kind = (uint16_t)UI_IN_POINTER_MOVE;
	(void)ui_window_input(u->w, &in);
	in.kind = (uint16_t)UI_IN_POINTER_DOWN;
	const bool took = ui_window_input(u->w, &in);
	in.kind = (uint16_t)UI_IN_POINTER_UP;
	(void)ui_window_input(u->w, &in);
	return took;
}

static void tui_end(pt_test_ui* u)
{
	if (u->w != NULL)
	{
		ui_window_close(u->w);
		u->w = NULL;
	}
	if (u->w_block.p != NULL)
	{
		dd_free(u->t->alloc, u->w_block.p, u->w_block.len);
		u->w_block = dd_slice_u8_make(NULL, 0);
	}
	dd_arena_free(&u->frame);
	dd_arena_free(&u->scratch);
	pt_app_fini();
}

/* ---- Shell test cases --------------------------------------------------------------------------------------- */

static void test_has_scheme(dd_test* t)
{
	DD_EXPECT(t, pt_has_scheme((dd_string)DD_STR("https://example.com/")));
	DD_EXPECT(t, pt_has_scheme((dd_string)DD_STR("about:blank")));
	DD_EXPECT(t, pt_has_scheme((dd_string)DD_STR("res://test.htm")));
	DD_EXPECT(t, !pt_has_scheme((dd_string)DD_STR("c:\\pages\\a.html")));
	DD_EXPECT(t, !pt_has_scheme((dd_string)DD_STR("localhost:8080/a")));
	DD_EXPECT(t, !pt_has_scheme((dd_string)DD_STR("example.com")));
}

static void test_same_document(dd_test* t)
{
	DD_EXPECT(t, pt_same_document((dd_string)DD_STR("https://a.test/p#x"), (dd_string)DD_STR("https://a.test/p#y")));
	DD_EXPECT(t, !pt_same_document((dd_string)DD_STR("https://a.test/p"), (dd_string)DD_STR("https://a.test/q")));
	DD_EXPECT(t, !pt_same_document((dd_string)DD_STR("https://a.test/P"), (dd_string)DD_STR("https://a.test/p")));
	DD_EXPECT(t, pt_same_document((dd_string)DD_STR("C:\\Dir\\Page.html#a"), (dd_string)DD_STR("C:/Dir/Page.html")));
	DD_EXPECT(t, pt_same_document((dd_string)DD_STR("/Dir/Page.html"), (dd_string)DD_STR("/dir/page.html")) ==
	                 pt_case_insensitive_paths());
}

static void test_is_switch(dd_test* t)
{
	DD_EXPECT(t, pt_is_switch((dd_string)DD_STR("--test-offline")));
	DD_EXPECT(t, pt_is_switch((dd_string)DD_STR("-v")));
	DD_EXPECT(t, pt_is_switch((dd_string)DD_STR("/home/pages/a.html")) == pt_windows_path_semantics());
	DD_EXPECT(t, !pt_is_switch((dd_string)DD_STR("example.com")));
}

static void test_address_suggestions(dd_test* t)
{
	pt_history_entry hist[2];
	memset(hist, 0, sizeof hist);
	(void)snprintf(hist[0].url, sizeof hist[0].url, "https://example.com/a");
	(void)snprintf(hist[1].url, sizeof hist[1].url, "https://example.com/b");

	dd_string all[8];
	const size_t n_all = pt_suggest_urls(hist, 2, (dd_string)DD_STR(""), dd_slice_string_make(all, 8), NULL, NULL);
	DD_EXPECT_EQ_U64(t, 8, n_all);
	DD_EXPECT_STR(t, "https://example.com/b", all[0]);
	DD_EXPECT_STR(t, "https://www.google.com/", all[2]);

	dd_string typed[8];
	const size_t n_wiki = pt_suggest_urls(hist, 2, (dd_string)DD_STR("WIKI"), dd_slice_string_make(typed, 8), NULL,
	                                      NULL);
	DD_EXPECT_EQ_U64(t, 1, n_wiki);
	DD_EXPECT_STR(t, "https://en.wikipedia.org/wiki/Main_Page", typed[0]);

	size_t off[8];
	size_t len[8];
	const size_t n_ex = pt_suggest_urls(hist, 2, (dd_string)DD_STR("example.com/a"), dd_slice_string_make(typed, 8),
	                                    off, len);
	DD_EXPECT_EQ_U64(t, 1, n_ex);
	DD_EXPECT_EQ_U64(t, 8, off[0]);
	DD_EXPECT_EQ_U64(t, 13, len[0]);
	DD_EXPECT_STR(t, "https://example.com/a", typed[0]);
}

static void test_main_menu(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	tui_frame(&u);

	const ui_app_def* tables = pt_tables();
	const ui_menu* main_m = ui_app_menu(tables, PT_MENU_MAIN);
	const ui_menu* hist_m = ui_app_menu(tables, PT_MENU_HISTORY);
	const ui_menu* book_m = ui_app_menu(tables, PT_MENU_BOOKMARKS);
	if (!DD_EXPECT(t, main_m != NULL && hist_m != NULL && book_m != NULL))
	{
		tui_end(&u);
		return;
	}

	uint8_t kbuf[32];
	const ui_command* cmd_open = ui_app_command(tables, PT_CMD_OPEN_FILE);
	const ui_command* cmd_find = ui_app_command(tables, PT_CMD_FIND);
	const ui_command* cmd_back = ui_app_command(tables, PT_CMD_BACK);
	const ui_command* cmd_cut = ui_app_command(tables, PT_CMD_CUT);
	DD_EXPECT(t, cmd_open != NULL && cmd_open->icon != 0);
	DD_EXPECT(t, cmd_find != NULL && cmd_find->icon != 0);
	DD_EXPECT_STR(t, "ctrl+O", ui_command_keys_text(cmd_open, dd_slice_u8_make(kbuf, sizeof kbuf)));
	DD_EXPECT_STR(t, "ctrl+F", ui_command_keys_text(cmd_find, dd_slice_u8_make(kbuf, sizeof kbuf)));
	DD_EXPECT_STR(t, "alt+left", ui_command_keys_text(cmd_back, dd_slice_u8_make(kbuf, sizeof kbuf)));
	DD_EXPECT_STR(t, "ctrl+X", ui_command_keys_text(cmd_cut, dd_slice_u8_make(kbuf, sizeof kbuf)));
	DD_EXPECT_EQ_U64(t, PT_BOOKMARK_COUNT, book_m->entry_count);
	DD_EXPECT(t, (ui_app_command_state(tables, PT_CMD_BACK) & UI_COMMAND_DISABLED) != 0);
	DD_EXPECT(t, (ui_app_command_state(tables, PT_CMD_CUT) & UI_COMMAND_DISABLED) != 0);
	DD_EXPECT(t, (ui_app_command_state(tables, PT_CMD_COPY) & UI_COMMAND_DISABLED) != 0);
	DD_EXPECT(t, (ui_app_command_state(tables, PT_CMD_PASTE) & UI_COMMAND_DISABLED) != 0);

	(void)ui_command_run(u.w, PT_CMD_ABOUT, 0, UI_VIA_TEST);
	DD_EXPECT_EQ_U64(t, 1, pt_app()->history_count);
	DD_EXPECT_STR(t, "res://test.htm", dd_string_cstr(pt_app()->history[0].url));
	tui_frame(&u);
	DD_EXPECT_STR(t, "Potato", dd_string_cstr(pt_app()->history[0].title));

	const ui_control* addr_c = &pt_app()->title_view.address.control;
	const ui_control* menu_c = &pt_app()->title_view.menu_btn.control;
	const ui_control* cap_c = &pt_app()->title_view.minimise.control;
	DD_EXPECT(t, menu_c->bounds.width > 0.0f && menu_c->bounds.x > addr_c->bounds.x + addr_c->bounds.width);
	if ((pf_capabilities() & PF_CAP_DRAWN_CAPTION) != 0)
	{
		DD_EXPECT(t, menu_c->bounds.x + menu_c->bounds.width < cap_c->bounds.x);
	}

	DD_EXPECT(t, tui_click_control(&u, &pt_app()->title_view.view, PT_ID_MENU_BTN));
	DD_EXPECT(t, u.popup_opens >= 1);
	(void)tui_key(&u, UI_KEY_ESCAPE, 0);

	if ((pf_capabilities() & PF_CAP_GLOBAL_MENU) == 0)
	{
		const uint32_t before = u.popup_opens;
		DD_EXPECT(t, tui_key(&u, 'F', UI_MOD_ALT));
		DD_EXPECT(t, u.popup_opens > before);
	}

	DD_EXPECT(t, tui_click_control(&u, &pt_app()->title_view.view, PT_ID_ADDRESS));
	DD_EXPECT(t, (pt_app()->title_view.address.control.live & UI_FOCUSED) != 0);
	if ((pf_capabilities() & PF_CAP_GLOBAL_MENU) == 0)
	{
		const uint32_t before = u.popup_opens;
		DD_EXPECT(t, tui_key(&u, 'F', UI_MOD_ALT));
		DD_EXPECT(t, u.popup_opens > before);
	}
	tui_end(&u);
}

static void test_page_zoom(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_page_load_html(&pt_app()->page, (dd_string)DD_STR("about:zoom"), (dd_string)DD_STR("<p>Zoom</p>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	const int32_t usual = pt_app()->page.last_layout_width;

	DD_EXPECT(t, tui_key(&u, UI_KEY_EQUALS, UI_MOD_CTRL));
	DD_EXPECT_EQ_I64(t, 110, (int64_t)llround(pt_app()->page.zoom * 100.0));
	DD_EXPECT(t, tui_key(&u, UI_KEY_EQUALS, UI_MOD_CTRL | UI_MOD_SHIFT));
	DD_EXPECT_EQ_I64(t, 125, (int64_t)llround(pt_app()->page.zoom * 100.0));
	DD_EXPECT(t, tui_key(&u, UI_KEY_MINUS, UI_MOD_CTRL));
	DD_EXPECT(t, tui_key(&u, UI_KEY_SUBTRACT, UI_MOD_CTRL));
	DD_EXPECT_EQ_I64(t, 100, (int64_t)llround(pt_app()->page.zoom * 100.0));

	for (int32_t i = 0; i < 5; ++i)
	{
		(void)ui_command_run(u.w, PT_CMD_ZOOM_IN, 0, UI_VIA_TEST);
	}
	DD_EXPECT_EQ_I64(t, 200, pt_zoom_levels[pt_app()->zoom_index]);
	tui_frame(&u);
	const int32_t diff = pt_app()->page.last_layout_width * 2 - usual;
	DD_EXPECT(t, diff >= -16 && diff <= 16);

	DD_EXPECT(t, tui_key(&u, '0', UI_MOD_CTRL));
	DD_EXPECT_EQ_I64(t, 100, (int64_t)llround(pt_app()->page.zoom * 100.0));

	(void)ui_command_run(u.w, PT_CMD_ZOOM_IN, 0, UI_VIA_TEST);
	(void)ui_command_run(u.w, PT_CMD_ZOOM_RESET, 0, UI_VIA_TEST);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)llround(pt_app()->page.zoom * 100.0));

	for (int32_t i = 0; i < 20; ++i)
	{
		(void)tui_key(&u, UI_KEY_EQUALS, UI_MOD_CTRL);
	}
	DD_EXPECT_EQ_I64(t, 500, pt_zoom_levels[pt_app()->zoom_index]);
	DD_EXPECT(t, (ui_app_command_state(pt_tables(), PT_CMD_ZOOM_IN) & UI_COMMAND_DISABLED) != 0);
	tui_end(&u);
}

static void test_find_in_page(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_page_load_html(&pt_app()->page, (dd_string)DD_STR("about:find"),
	                  (dd_string)DD_STR("<h1>Potato</h1><p>A potato is a starchy tuber.</p>"
	                                    "<p>Potatoes are eaten across the world.</p>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	tui_frame(&u);

	DD_EXPECT(t, tui_key(&u, 'F', UI_MOD_CTRL));
	tui_frame(&u);
	DD_EXPECT(t, pt_app()->finding && (pt_app()->find_view.edit.control.live & UI_FOCUSED) != 0);
	DD_EXPECT(t, tui_type(&u, "potato"));
	DD_EXPECT_EQ_U64(t, 3, pt_app()->page.matches.count);
	DD_EXPECT_STR(t, "1/3", dd_string_cstr(pt_app()->find_view.count_buf));

	const pt_find_view* find = &pt_app()->find_view;
	const float full_width = find->edit.control.bounds.width;
	ui_window_resize(u.w, (ld_size){400, 600}, 1.0f);
	tui_frame(&u);
	DD_EXPECT(t, find->edit.control.bounds.width < full_width && (find->count.control.live & UI_SHOWN) != 0);
	ui_window_resize(u.w, (ld_size){320, 600}, 1.0f);
	tui_frame(&u);
	DD_EXPECT(t, (find->total.control.live & UI_SHOWN) != 0 && (find->count.control.live & UI_SHOWN) == 0);
	DD_EXPECT_STR(t, "3", dd_string_cstr(find->total_buf));
	DD_EXPECT(t, find->edit.control.bounds.width >= 150.0f);
	DD_EXPECT(t, find->prev.control.bounds.x > find->total.control.bounds.x + find->total.control.bounds.width);
	DD_EXPECT(t, find->next.control.bounds.x > find->prev.control.bounds.x + find->prev.control.bounds.width);
	DD_EXPECT(t, find->close.control.bounds.x > find->next.control.bounds.x + find->next.control.bounds.width);
	DD_EXPECT(t, find->close.control.bounds.x + find->close.control.bounds.width <= 320.0f);
	ui_window_resize(u.w, (ld_size){1280, 800}, 1.0f);
	tui_frame(&u);
	DD_EXPECT(t, find->edit.control.bounds.width == full_width && (find->count.control.live & UI_SHOWN) != 0);
	DD_EXPECT(t, (find->edit.control.live & UI_FOCUSED) != 0 && (find->total.control.live & UI_SHOWN) == 0);
	DD_EXPECT_STR(t, "potato", dd_string_cstr(find->find_buf));

	const wv_matches* m = &pt_app()->page.matches;
	DD_EXPECT(t,
	          m->boxes[m->first[0]].y < m->boxes[m->first[1]].y && m->boxes[m->first[1]].y < m->boxes[m->first[2]].y);

	DD_EXPECT(t, tui_key(&u, UI_KEY_F1 + 2, 0));
	DD_EXPECT_STR(t, "2/3", dd_string_cstr(pt_app()->find_view.count_buf));
	DD_EXPECT(t, tui_key(&u, UI_KEY_ENTER, 0));
	DD_EXPECT_STR(t, "3/3", dd_string_cstr(pt_app()->find_view.count_buf));
	(void)tui_key(&u, UI_KEY_ENTER, 0);
	DD_EXPECT_STR(t, "1/3", dd_string_cstr(pt_app()->find_view.count_buf));
	DD_EXPECT(t, tui_key(&u, UI_KEY_F1 + 2, UI_MOD_SHIFT));
	DD_EXPECT_STR(t, "3/3", dd_string_cstr(pt_app()->find_view.count_buf));

	DD_EXPECT(t, tui_type(&u, " is"));
	DD_EXPECT_EQ_U64(t, 1, pt_app()->page.matches.count);
	DD_EXPECT(t, pt_app()->page.matches.first[1] - pt_app()->page.matches.first[0] >= 2);
	DD_EXPECT(t, tui_type(&u, "x"));
	DD_EXPECT_STR(t, "0/0", dd_string_cstr(pt_app()->find_view.count_buf));

	DD_EXPECT(t, tui_key(&u, UI_KEY_ESCAPE, 0));
	tui_frame(&u);
	DD_EXPECT(t, !pt_app()->finding && pt_app()->page.matches.count == 0);

	pt_page_load_html(&pt_app()->page, (dd_string)DD_STR("about:hidden"),
	                  (dd_string)DD_STR("<p>A potato.</p><div style=\"position:absolute;width:1px;"
	                                    "height:1px;overflow:hidden\">potato, for a screen reader</div>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	(void)tui_key(&u, 'F', UI_MOD_CTRL);
	tui_frame(&u);
	(void)tui_type(&u, "potato");
	DD_EXPECT_STR(t, "1/1", dd_string_cstr(pt_app()->find_view.count_buf));
	tui_end(&u);
}

static void test_full_screen(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	tui_frame(&u);
	DD_EXPECT(t, tui_key(&u, UI_KEY_F1 + 10, 0));
	DD_EXPECT(t, pt_app()->full_screen && !ui_window_slot_shown(u.w, PT_SLOT_TITLE));
	(void)ui_command_run(u.w, PT_CMD_FULL_SCREEN, 0, UI_VIA_TEST);
	DD_EXPECT(t, !pt_app()->full_screen && ui_window_slot_shown(u.w, PT_SLOT_TITLE));
	tui_end(&u);
}

static void test_responsive_title_bar(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 760, 600)))
	{
		tui_end(&u);
		return;
	}
	const pt_title_view* title = &pt_app()->title_view;
	tui_frame(&u);
	const float normal_width = title->address.control.bounds.width;

	ui_window_resize(u.w, (ld_size){1600, 800}, 1.0f);
	tui_frame(&u);
	const ld_rectf wide = title->address.control.bounds;
	const ld_rectf back = title->back.control.bounds;
	const ld_rectf forward = title->forward.control.bounds;
	const ld_rectf home = title->home.control.bounds;
	const ld_rectf menu = title->menu_btn.control.bounds;
	const float left_gap = wide.x - (home.x + home.width);
	const float right_gap = menu.x - (wide.x + wide.width);
	DD_EXPECT(t, forward.x - (back.x + back.width) >= 8.0f);
	DD_EXPECT(t, wide.width > normal_width && wide.width <= 760.0f);
	DD_EXPECT(t, left_gap > 0.0f && left_gap <= 12.0f && fabsf(right_gap - left_gap) <= 1.0f);
	DD_EXPECT(t, back.x - (title->app_icon.control.bounds.x + title->app_icon.control.bounds.width) >= 100.0f);
	DD_EXPECT(t, ui_window_hit(u.w, (ld_point){(int32_t)(back.x - 24), (int32_t)(back.y + 4)}) == UI_HIT_CAPTION);
	DD_EXPECT(t, (title->menu_btn.control.flags & UI_BUTTON_ICON_ONLY) != 0);

	ui_window_resize(u.w, (ld_size){1920, 800}, 1.0f);
	tui_frame(&u);
	DD_EXPECT(t, title->address.control.bounds.width == wide.width);
	const float address_x = title->address.control.bounds.x;
	pt_page_load_html(&pt_app()->page, (dd_string)DD_STR("about:titled"),
	                  (dd_string)DD_STR("<title>A page with a longer title</title><p>Text</p>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	DD_EXPECT_STR(t, "A page with a longer title", dd_string_cstr(pt_app()->page_title));
	DD_EXPECT(t, title->address.control.bounds.x == address_x && title->address.control.bounds.width == wide.width);

	ui_window_resize(u.w, (ld_size){480, 400}, 1.0f);
	tui_frame(&u);
	const ld_rectf narrow = title->address.control.bounds;
	DD_EXPECT(t, (title->forward.control.live & UI_SHOWN) == 0);
	DD_EXPECT(t, narrow.width >= 180.0f && narrow.width < normal_width);
	DD_EXPECT(t, narrow.x + narrow.width < title->menu_btn.control.bounds.x);
	DD_EXPECT(t, tui_click_control(&u, &pt_app()->title_view.view, PT_ID_ADDRESS));
	DD_EXPECT(t, tui_key(&u, 'A', UI_MOD_CTRL));
	DD_EXPECT(t, tui_type(&u, "unfinished"));
	const int32_t caption = (pf_capabilities() & PF_CAP_DRAWN_CAPTION) != 0 ? 140 : 0;
	const int32_t widths[] = {540, 539, 500, 499, 460, 459, 540};
	for (size_t i = 0; i < sizeof widths / sizeof widths[0]; ++i)
	{
		ui_window_resize(u.w, (ld_size){widths[i] + caption, 800}, 1.0f);
		tui_frame(&u);
		DD_EXPECT(t, ((title->home.control.live & UI_SHOWN) != 0) == (widths[i] >= 540));
		DD_EXPECT(t, ((title->forward.control.live & UI_SHOWN) != 0) == (widths[i] >= 500));
		DD_EXPECT(t, ((title->refresh.control.live & UI_SHOWN) != 0) == (widths[i] >= 460));
		DD_EXPECT(t, title->address.control.bounds.width >= 280.0f && (title->address.control.live & UI_FOCUSED) != 0);
		DD_EXPECT_STR(t, "unfinished", dd_string_cstr(title->address_buf));
		DD_EXPECT(t, ui_window_hit(u.w, (ld_point){(int32_t)title->back.control.bounds.x - 6, 24}) == UI_HIT_CAPTION);
	}
	ui_window_resize(u.w, (ld_size){459 + caption, 800}, 1.0f);
	tui_frame(&u);
	DD_EXPECT(t, tui_click_control(&u, &title->view, PT_ID_MENU_BTN));
	tui_frame(&u);
	dd_pack pack = dd_pack_alloc(t->alloc);
	const ui_snapshot* snapshot = NULL;
	if (DD_EXPECT_OK(t, ui_window_snapshot(u.w, &pack, &snapshot)))
	{
		const ui_snapshot_node_list nodes = ui_snapshot_nodes(snapshot);
		bool has_home = false;
		bool has_forward = false;
		bool has_refresh = false;
		for (size_t i = 0; i < nodes.len; ++i)
		{
			const ui_snapshot_node* node = &nodes.p[i];
			if (node->surface != 0)
			{
				has_home |= node->command == PT_CMD_HOME;
				has_forward |= node->command == PT_CMD_FORWARD && (node->state & UI_STATE_DISABLED) != 0;
				has_refresh |= node->command == PT_CMD_REFRESH;
			}
		}
		DD_EXPECT(t, has_home && has_forward && has_refresh);
		dd_block_free(&snapshot->block, t->alloc);
	}
	tui_end(&u);
}

static void test_appearance_commands(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 760, 600)))
	{
		tui_end(&u);
		return;
	}
	const ui_app_def* tables = pt_tables();
	tui_frame(&u);
	DD_EXPECT(t,
	          tables->theme == NULL && (ui_app_command_state(tables, PT_CMD_THEME_SYSTEM) & UI_COMMAND_CHECKED) != 0);

	DD_EXPECT_OK(t, ui_command_run(u.w, PT_CMD_THEME_DARK, 0, UI_VIA_TEST));
	const ui_color dark_ground = tui_frame(&u);
	DD_EXPECT(t, (ui_app_command_state(tables, PT_CMD_THEME_DARK) & UI_COMMAND_CHECKED) != 0);
	DD_EXPECT(t, (ui_app_command_state(tables, PT_CMD_THEME_SYSTEM) & UI_COMMAND_CHECKED) == 0);

	DD_EXPECT_OK(t, ui_command_run(u.w, PT_CMD_THEME_LIGHT, 0, UI_VIA_TEST));
	DD_EXPECT(t, tui_frame(&u) != dark_ground);
	DD_EXPECT(t, (ui_app_command_state(tables, PT_CMD_THEME_LIGHT) & UI_COMMAND_CHECKED) != 0);
	DD_EXPECT(t, (ui_app_command_state(tables, PT_CMD_THEME_DARK) & UI_COMMAND_CHECKED) == 0);

	DD_EXPECT_OK(t, ui_command_run(u.w, PT_CMD_THEME_SYSTEM, 0, UI_VIA_TEST));
	DD_EXPECT(t,
	          tables->theme == NULL && (ui_app_command_state(tables, PT_CMD_THEME_SYSTEM) & UI_COMMAND_CHECKED) != 0);
	tui_end(&u);
}

static void test_chrome_keys_history_reload_home(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 560, 400)))
	{
		tui_end(&u);
		return;
	}
	(void)ui_command_run(u.w, PT_CMD_ABOUT, 0, UI_VIA_TEST);
	tui_frame(&u);
	DD_EXPECT(t, (ui_app_command_state(pt_tables(), PT_CMD_BACK) & UI_COMMAND_DISABLED) != 0);

	const char* missing = pt_windows_path_semantics() ? "C:\\nowhere\\page.html" : "/nowhere/page.html";
	DD_EXPECT(t, tui_click_control(&u, &pt_app()->title_view.view, PT_ID_ADDRESS));
	(void)ui_set_text(&pt_app()->title_view.view, PT_ID_ADDRESS, dd_string_cstr(""));
	(void)tui_type(&u, missing);
	DD_EXPECT(t, tui_key(&u, UI_KEY_ENTER, 0));
	DD_EXPECT_STR(t, missing, dd_string_cstr(pt_app()->title_view.address_buf));
	DD_EXPECT(t, (ui_app_command_state(pt_tables(), PT_CMD_BACK) & UI_COMMAND_DISABLED) == 0);

	DD_EXPECT(t, tui_key(&u, UI_KEY_LEFT, UI_MOD_ALT));
	DD_EXPECT_STR(t, "res://test.htm", dd_string_cstr(pt_app()->title_view.address_buf));
	DD_EXPECT(t, tui_key(&u, UI_KEY_RIGHT, UI_MOD_ALT));
	DD_EXPECT_STR(t, missing, dd_string_cstr(pt_app()->title_view.address_buf));
	DD_EXPECT(t, tui_key(&u, UI_KEY_F1 + 4, 0) && tui_key(&u, 'R', UI_MOD_CTRL));
	DD_EXPECT_STR(t, missing, dd_string_cstr(pt_app()->title_view.address_buf));
	DD_EXPECT(t, tui_key(&u, PF_KEY_BROWSER_HOME, 0));
	DD_EXPECT_STR(t, "res://test.htm", dd_string_cstr(pt_app()->title_view.address_buf));

	DD_EXPECT(t, tui_click_control(&u, &pt_app()->title_view.view, PT_ID_ADDRESS));
	(void)ui_set_text(&pt_app()->title_view.view, PT_ID_ADDRESS, dd_string_cstr(""));
	(void)tui_type(&u, "nowhere");
	DD_EXPECT(t, tui_key(&u, UI_KEY_DOWN, 0));
	DD_EXPECT(t, tui_key(&u, UI_KEY_TAB, 0));
	DD_EXPECT_STR(t, missing, dd_string_cstr(pt_app()->title_view.address_buf));
	tui_end(&u);
}

static void test_agent_view_state(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	(void)ui_command_run(u.w, PT_CMD_ABOUT, 0, UI_VIA_TEST);
	tui_frame(&u);

	uint8_t jbuf[4096];
	uint8_t tbuf[1024];
	txt_json_writer jw;
	txt_json_writer_init(&jw, dd_slice_u8_make(jbuf, sizeof jbuf));
	txt_json_writer_object(&jw);
	const dd_string said = pt_agent_write_view(&jw, dd_slice_u8_make(tbuf, sizeof tbuf), 20);
	txt_json_writer_end_object(&jw);
	dd_string json = dd_string_make(NULL, 0);
	DD_EXPECT_OK(t, txt_json_writer_finish(&jw, &json));
	DD_EXPECT(t, pt_find_ignoring_case(json, (dd_string)DD_STR("\"url\":\"res://test.htm\",\"title\":\"Potato\"")) !=
	                 SIZE_MAX);
	DD_EXPECT(t, pt_find_ignoring_case(json, (dd_string)DD_STR("\"zoom\":100")) != SIZE_MAX);
	DD_EXPECT_STR(t, "Potato at res://test.htm", said);

	(void)tui_key(&u, 'F', UI_MOD_CTRL);
	(void)tui_type(&u, "potato");
	txt_json_writer_init(&jw, dd_slice_u8_make(jbuf, sizeof jbuf));
	txt_json_writer_object(&jw);
	const dd_string structured_only = pt_agent_write_view(&jw, dd_slice_u8_make(NULL, 0), 20);
	DD_EXPECT_EQ_U64(t, 0, structured_only.len);
	txt_json_writer_end_object(&jw);
	DD_EXPECT_OK(t, txt_json_writer_finish(&jw, &json));
	DD_EXPECT(t, pt_find_ignoring_case(json, (dd_string)DD_STR("\"finding\":true,\"find\":\"potato\"")) != SIZE_MAX);
	tui_end(&u);
}

static void test_agent_commands_match_menu(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	tui_frame(&u);
	static const char* const expected_names[] = {
		"open_file", "history_back", "history_forward", "bookmarks_wikipedia", "cut",  "copy",         "paste",
		"zoom_out",  "reset_zoom",   "zoom_in",         "full_screen",         "find", "about_potato", "exit",
	};
	for (size_t i = 0; i < sizeof expected_names / sizeof expected_names[0]; ++i)
	{
		DD_EXPECT(t, pt_command_named(expected_names[i]) != NULL);
	}
	(void)tui_key(&u, UI_KEY_EQUALS, UI_MOD_CTRL);
	(void)tui_key(&u, UI_KEY_F1 + 10, 0);
	(void)ui_command_run(u.w, PT_CMD_ZOOM_RESET, 0, UI_VIA_TEST);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)llround(pt_app()->page.zoom * 100.0));
	(void)ui_command_run(u.w, PT_CMD_FULL_SCREEN, 0, UI_VIA_TEST);
	DD_EXPECT(t, !pt_app()->full_screen);

	DD_EXPECT_EQ_U64(t, UI_AGENT_TIER_WRITE, pt_command_named("copy")->tier);
	DD_EXPECT_EQ_U64(t, UI_AGENT_TIER_NETWORK, pt_command_named("bookmarks_wikipedia")->tier);
	DD_EXPECT_EQ_U64(t, UI_AGENT_TIER_REFUSED, pt_command_named("exit")->tier);
	DD_EXPECT_EQ_U64(t, UI_AGENT_TIER_READ, pt_command_named("find")->tier);
	tui_end(&u);
}

static void test_embedded_app_icon(dd_test* t)
{
	const dd_view_u8 bytes = sys_resource_bytes((dd_string)DD_STR("app-icon.bmp"));
	DD_EXPECT(t, bytes.len > 0);
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 64 * 1024);
	dd_pack pack = dd_pack_alloc(t->alloc);
	const pf_image_block* img = NULL;
	DD_EXPECT_OK(t, pf_image_app_icon(&pack, &arena, &img));
	if (img != NULL)
	{
		DD_EXPECT(t, pf_image_success(img));
		DD_EXPECT_EQ_U64(t, 128, img->width);
		DD_EXPECT_EQ_U64(t, 128, img->height);
		dd_block_free(&img->header, t->alloc);
	}
	dd_arena_free(&arena);
}

static void test_percent_decode(dd_test* t)
{
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 1024);
	DD_EXPECT_STR(t, "caf\xC3\xA9", pt_percent_decode((dd_string)DD_STR("caf%C3%A9"), &arena));
	DD_EXPECT_STR(t, "%zz and %4", pt_percent_decode((dd_string)DD_STR("%zz and %4"), &arena));
	dd_arena_free(&arena);
}

static void test_device_balances_clips_at_the_recording_limit(dd_test* t)
{
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 64 * 1024);
	draw_list list = {0};
	draw_recorder rec = draw_list_begin(&list, &arena);
	pt_device dev;
	pt_device_init(&dev, &rec, (ld_point){0, 0}, 1.0);

	for (int i = 0; i <= DRAW_CLIP_DEPTH; ++i)
	{
		dev.base.push_clip(dev.base.ctx, (wv_pos){i, i, 100, 100});
	}
	for (int i = 0; i <= DRAW_CLIP_DEPTH; ++i)
	{
		dev.base.pop_clip(dev.base.ctx);
	}
	if (DD_EXPECT_EQ_U64(t, 0, rec.clip_depth))
	{
		DD_EXPECT_STATUS(t, DD_LIMIT, draw_list_end(&rec));
	}
	dd_arena_free(&arena);
}

static void test_png_capture(dd_test* t)
{
	enum
	{
		W = 301,
		H = 67
	};
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 64 * 1024);
	size_t stride = 0;
	size_t bytes = 0;
	DD_EXPECT(t, draw_surface_layout(DD_PIXEL_BGRA8, W, H, &stride, &bytes));
	uint8_t* pixels = (uint8_t*)dd_alloc(t->alloc, bytes);
	if (!DD_EXPECT(t, pixels != NULL))
	{
		dd_arena_free(&arena);
		return;
	}
	dd_image_slice slice;
	DD_EXPECT_OK(t, draw_surface_make(dd_slice_u8_make(pixels, bytes), DD_PIXEL_BGRA8, W, H, &slice));
	for (int32_t y = 0; y < H; ++y)
	{
		uint8_t* row = pixels + (size_t)y * stride;
		for (int32_t x = 0; x < W; ++x)
		{
			const bool ink = (x % 37) < 5 || ((x * y) % 11) == 0;
			row[x * 4 + 0] = ink ? (uint8_t)(x * 7 + y) : 255u;
			row[x * 4 + 1] = ink ? (uint8_t)(y * 3) : 255u;
			row[x * 4 + 2] = ink ? (uint8_t)(x ^ y) : 255u;
			row[x * 4 + 3] = ink ? 255u : 0u;
		}
	}
	const pf_bytes_block* png = NULL;
	DD_EXPECT_OK(t, pt_encode_capture(dd_image_slice_view(slice), t->alloc, &arena, &png));
	if (png != NULL)
	{
		const dd_view_u8 png_bytes = pf_bytes_view(png);
		DD_EXPECT(t, png_bytes.len > 8 && png_bytes.len < (size_t)W * H * 3);
		dd_pack pack = dd_pack_alloc(t->alloc);
		const pf_image_block* decoded = NULL;
		DD_EXPECT_OK(t, pf_image_load_memory(png_bytes, NULL, &pack, &arena, &decoded));
		if (decoded != NULL)
		{
			const dd_image_view dv = pf_image_view(decoded);
			DD_EXPECT(t, pf_image_success(decoded) && dv.width == W && dv.height == H);
			for (int32_t y = 0; y < H; ++y)
			{
				const uint8_t* exp_row = pixels + (size_t)y * stride;
				const uint8_t* act_row = dv.pixels + (size_t)y * (size_t)dv.stride;
				for (int32_t x = 0; x < W; ++x)
				{
					DD_EXPECT(t, memcmp(exp_row + x * 4, act_row + x * 4, 3) == 0 && act_row[x * 4 + 3] == 255u);
				}
			}
			dd_block_free(&decoded->header, t->alloc);
		}
		dd_block_free(&png->header, t->alloc);
	}
	DD_EXPECT_STR(t, "tmp/wiki-preview.png", pt_preview_path((dd_string)DD_STR("tmp/wiki.png"), &arena));
	DD_EXPECT_STR(t, "tmp.d\\wiki-preview.png", pt_preview_path((dd_string)DD_STR("tmp.d\\wiki"), &arena));
	dd_free(t->alloc, pixels, bytes);
	dd_arena_free(&arena);
}

static void test_css_font_families(dd_test* t)
{
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 4096);
	DD_EXPECT_STR(t, "Linux Libertine,Georgia,Times,Times New Roman,Source Serif Pro,serif",
	              pt_platform_font_families((dd_string)DD_STR("Linux Libertine,Georgia,Times,Source Serif Pro,serif"),
	                                        &arena));
	DD_EXPECT_STR(t, "Courier,Courier New,monospace",
	              pt_platform_font_families((dd_string)DD_STR(" Courier , monospace "), &arena));
	DD_EXPECT_STR(t, "monospace", pt_platform_font_families((dd_string)DD_STR("ui-monospace"), &arena));
	DD_EXPECT_STR(t, "No Such Font,serif", pt_platform_font_families((dd_string)DD_STR("No Such Font"), &arena));
	DD_EXPECT_STR(t, "serif", pt_platform_font_families((dd_string)DD_STR(""), &arena));
	dd_arena_free(&arena);
}

static dd_string resolve_family(draw_text_cache* cache, dd_string list, uint8_t* buf, size_t cap)
{
	size_t len = 0;
	if (draw_font_family_resolve(cache, list, dd_slice_u8_make(buf, cap), &len) != DD_OK)
	{
		return dd_string_make(NULL, 0);
	}
	return dd_string_make(buf, len);
}

static void test_font_list_first_installed(dd_test* t)
{
	pt_app_init(t->alloc);
	draw_text_cache* cache = pt_host_text_cache();
	if (!DD_EXPECT(t, cache != NULL))
	{
		pt_app_fini();
		return;
	}
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 4096);
	uint8_t b1[256];
	uint8_t b2[256];
	const dd_string heading = resolve_family(cache,
	                                         pt_platform_font_families((dd_string)DD_STR(
																		   "Linux Libertine,Georgia,Times,serif"),
	                                                                   &arena),
	                                         b1, sizeof b1);
	bool installed = false;
	DD_EXPECT_OK(t, draw_font_family_installed(cache, heading, &installed));
	DD_EXPECT(t, installed);

	bool has_georgia = false;
	(void)draw_font_family_installed(cache, (dd_string)DD_STR("Georgia"), &has_georgia);
	if (has_georgia)
	{
		const dd_string geo = resolve_family(cache, (dd_string)DD_STR("Georgia"), b2, sizeof b2);
		DD_EXPECT(t, dd_string_eq(geo, heading));
	}
	const dd_string sans = resolve_family(cache, (dd_string)DD_STR("sans-serif"), b1, sizeof b1);
	const dd_string fb_sans = resolve_family(cache,
	                                         pt_platform_font_families((dd_string)DD_STR("No Such Web Font,sans-serif"),
	                                                                   &arena),
	                                         b2, sizeof b2);
	DD_EXPECT(t, dd_string_eq(sans, fb_sans));

	const dd_string ser = resolve_family(cache, (dd_string)DD_STR("serif"), b1, sizeof b1);
	const dd_string fb_ser = resolve_family(cache,
	                                        pt_platform_font_families((dd_string)DD_STR("No Such Web Font"), &arena),
	                                        b2, sizeof b2);
	DD_EXPECT(t, dd_string_eq(ser, fb_ser));

	bool has_courier = false;
	bool has_courier_new = false;
	(void)draw_font_family_installed(cache, (dd_string)DD_STR("Courier"), &has_courier);
	(void)draw_font_family_installed(cache, (dd_string)DD_STR("Courier New"), &has_courier_new);
	if (!has_courier && has_courier_new)
	{
		const dd_string cnew = resolve_family(cache,
		                                      pt_platform_font_families((dd_string)DD_STR("Courier,monospace"), &arena),
		                                      b1, sizeof b1);
		DD_EXPECT_STR(t, "Courier New", cnew);
	}
	dd_arena_free(&arena);
	pt_app_fini();
}

static void test_redirected_url(dd_test* t)
{
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 4096);
	DD_EXPECT_STR(t, "https://a.test/new",
	              pt_redirected_url((dd_string)DD_STR("https://a.test/old"), (dd_string)DD_STR("https://a.test/new"),
	                                &arena));
	DD_EXPECT_STR(t, "https://a.test/new#part",
	              pt_redirected_url((dd_string)DD_STR("https://a.test/old#part"),
	                                (dd_string)DD_STR("https://a.test/new"), &arena));
	DD_EXPECT_STR(t, "https://a.test/new#there",
	              pt_redirected_url((dd_string)DD_STR("https://a.test/old#part"),
	                                (dd_string)DD_STR("https://a.test/new#there"), &arena));
	DD_EXPECT_STR(t, "https://a.test/p#part",
	              pt_redirected_url((dd_string)DD_STR("https://a.test/p#part"), (dd_string)DD_STR("https://a.test/p"),
	                                &arena));
	DD_EXPECT_STR(t, "https://a.test/p",
	              pt_redirected_url((dd_string)DD_STR("https://a.test/p"), (dd_string)DD_STR(""), &arena));
	dd_arena_free(&arena);
}

static void test_data_image_offline(dd_test* t)
{
	pt_app_init(t->alloc);
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 64 * 1024);
	uint8_t pix[3 * 2 * 4];
	memset(pix, 0x80, sizeof pix);
	const dd_image_view img = {
		.pixels = pix,
		.stride = 3 * 4,
		.width = 3,
		.height = 2,
		.format = DD_PIXEL_BGRX8,
		.orientation = DD_ORIENTATION_TOP_LEFT,
		.matrix = DD_YUV_BT601,
		.siting = DD_CHROMA_CENTRE,
	};
	dd_pack pack = dd_pack_alloc(t->alloc);
	const pf_bytes_block* png = NULL;
	DD_EXPECT_OK(t, pf_image_encode_png(&img, &pack, &arena, &png));
	if (png != NULL)
	{
		const dd_view_u8 pb = pf_bytes_view(png);
		const size_t b64_sz = txt_base64_encoded_size(pb.len);
		uint8_t* url = (uint8_t*)dd_arena_alloc_uninit(&arena, 22 + b64_sz + 1, 1);
		size_t written = 0;
		memcpy(url, "data:image/png;base64,", 22);
		DD_EXPECT_OK(t, txt_base64_encode(pb, dd_slice_u8_make(url + 22, b64_sz + 1), &written));
		url[22 + written] = 0;
		const pt_data_result r1 = pt_read_data_url(WV_RESOURCE_IMAGE, dd_string_make(url, 22 + written), &arena);
		DD_EXPECT(t, r1.ok && r1.image != NULL && r1.dimensions.width == 3 && r1.dimensions.height == 2);
		pt_release_image(r1.image);
		dd_block_free(&png->header, t->alloc);
	}
	const pt_data_result r2 = pt_read_data_url(
		WV_RESOURCE_IMAGE,
		(dd_string)DD_STR("data:image/svg+xml,%3Csvg xmlns='http://www.w3.org/2000/svg' width='40' height='20'/%3E"),
		&arena);
	DD_EXPECT(t, r2.ok && r2.image != NULL && r2.dimensions.width == 40 && r2.dimensions.height == 20);
	pt_release_image(r2.image);

	/* Sizes no int holds, infinite or derived through a degenerate viewBox, are clamped, never cast first. */
	static const char* const huge_svgs[] = {
		"data:image/svg+xml,%3Csvg width='1e300' height='5e9'/%3E",
		"data:image/svg+xml,%3Csvg width='1e999' height='1e999'/%3E",
		"data:image/svg+xml,%3Csvg height='1e300' viewBox='0 0 1e300 1e-300'/%3E",
		"data:image/svg+xml,%3Csvg viewBox='0 0 1e999 1e999'/%3E",
	};
	for (size_t i = 0; i < sizeof huge_svgs / sizeof huge_svgs[0]; ++i)
	{
		const pt_data_result r = pt_read_data_url(WV_RESOURCE_IMAGE, dd_string_cstr(huge_svgs[i]), &arena);
		DD_EXPECT(t, r.ok && r.image != NULL);
		DD_EXPECT(t, r.dimensions.width >= 1 && r.dimensions.width <= 2048);
		DD_EXPECT(t, r.dimensions.height >= 1 && r.dimensions.height <= 2048);
		pt_release_image(r.image);
	}
	const pt_data_result r_big = pt_read_data_url(WV_RESOURCE_IMAGE,
	                                              (dd_string)DD_STR(
													  "data:image/svg+xml,%3Csvg width='1e300' height='5e9'/%3E"),
	                                              &arena);
	DD_EXPECT(t, r_big.ok && r_big.dimensions.width == 2048 && r_big.dimensions.height == 2048);
	pt_release_image(r_big.image);

	const pt_data_result r3 = pt_read_data_url(WV_RESOURCE_IMAGE, (dd_string)DD_STR("data:image/png;base64,a"), &arena);
	DD_EXPECT(t, !r3.ok);
	pt_release_image(r3.image);
	dd_arena_free(&arena);
	pt_app_fini();
}

static void test_cmdline_paths_preserve_backslashes(dd_test* t)
{
	uint8_t storage[2048];
	dd_string tokens[16];
	const size_t n1 = pt_command_line_tokens(
		(dd_string)DD_STR("\"--layout:C:\\code\\apps\\potato\\src\\potato\\res\\test.htm\" \"C:\\My Pages\\a.html\""),
		dd_slice_u8_make(storage, sizeof storage), dd_slice_string_make(tokens, 16));
	DD_EXPECT_EQ_U64(t, 2, n1);
	DD_EXPECT_STR(t, "--layout:C:\\code\\apps\\potato\\src\\potato\\res\\test.htm", tokens[0]);
	DD_EXPECT_STR(t, "C:\\My Pages\\a.html", tokens[1]);

	const size_t n2 = pt_command_line_tokens((dd_string)DD_STR(
												 "-mcp -mcp-allow:network,capture https://example.com/a,b"),
	                                         dd_slice_u8_make(storage, sizeof storage),
	                                         dd_slice_string_make(tokens, 16));
	DD_EXPECT_EQ_U64(t, 3, n2);
	DD_EXPECT_STR(t, "-mcp-allow:network,capture", tokens[1]);
	DD_EXPECT_STR(t, "https://example.com/a,b", tokens[2]);
}

static void test_text_measurement_counts_spaces(dd_test* t)
{
	pt_app_init(t->alloc);
	const wv_host* h = wv_current_host();
	wv_font_desc desc;
	memset(&desc, 0, sizeof desc);
	desc.face = "Arial";
	desc.size = 16;
	const wv_font font = h->create_font(h->ctx, &desc, NULL);
	DD_EXPECT(t, font != 0);
	DD_EXPECT(t, h->text_width(h->ctx, font, (dd_string)DD_STR(" ")) > 0);
	DD_EXPECT(t, h->text_width(h->ctx, font, (dd_string)DD_STR("\xC2\xA0")) > 0);
	h->destroy_font(h->ctx, font);
	pt_app_fini();
}

static void test_remote_file_paths(dd_test* t)
{
	DD_EXPECT(t, pt_is_remote_file_path((dd_string)DD_STR("file://server/share/a.html")));
	DD_EXPECT(t, !pt_is_remote_file_path((dd_string)DD_STR("file://localhost/tmp/a.html")));
	DD_EXPECT(t, !pt_is_remote_file_path((dd_string)DD_STR("file:///tmp/a.html")));
	DD_EXPECT(t, !pt_is_remote_file_path((dd_string)DD_STR("a.html")));
	const bool windows = pt_windows_path_semantics();
	DD_EXPECT(t, pt_is_remote_file_path((dd_string)DD_STR("\\\\server\\share\\a.html")) == windows);
	DD_EXPECT(t, pt_is_remote_file_path((dd_string)DD_STR("//server/share/a.html")) == windows);
	DD_EXPECT(t, pt_is_remote_file_path((dd_string)DD_STR("\\\\?\\UNC\\server\\share\\a.html")) == windows);
	DD_EXPECT(t, pt_is_remote_file_path((dd_string)DD_STR("\\??\\UNC\\server\\share\\a.html")) == windows);
	DD_EXPECT(t, pt_is_remote_file_path((dd_string)DD_STR("file:////server/share/a.html")) == windows);
	DD_EXPECT(t, pt_is_remote_file_path((dd_string)DD_STR("file:///%5C%5Cserver/share/a.html")) == windows);
	DD_EXPECT(t, !pt_is_remote_file_path((dd_string)DD_STR("C:\\pages\\a.html")));
	DD_EXPECT(t, !pt_is_remote_file_path((dd_string)DD_STR("\\\\?\\C:\\pages\\a.html")));
	DD_EXPECT(t, !pt_is_remote_file_path((dd_string)DD_STR("file:///C:/pages/a.html")));
}

static void test_plain_text_not_parsed(dd_test* t)
{
	DD_EXPECT(t, pt_is_plain_text((dd_string)DD_STR("text/plain; charset=utf-8")));
	DD_EXPECT(t, pt_is_plain_text((dd_string)DD_STR(" Text/Plain ")));
	DD_EXPECT(t, !pt_is_plain_text((dd_string)DD_STR("text/html")));
	DD_EXPECT(t, !pt_is_plain_text((dd_string)DD_STR("")));
	DD_EXPECT(t, pt_is_plain_text((dd_string)DD_STR("text/plain\t;charset=utf-8")));
	DD_EXPECT(t, pt_is_plain_text((dd_string)DD_STR("\ttext/plain")));
	DD_EXPECT(t, pt_is_plain_text((dd_string)DD_STR("\r\n text/plain\t")));
	DD_EXPECT(t, pt_is_text_file_path((dd_string)DD_STR("notes.TXT")));
	DD_EXPECT(t, !pt_is_text_file_path((dd_string)DD_STR("notes.html")));

	pt_app_init(t->alloc);
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 4096);
	const dd_string page = pt_plain_text_page((dd_string)DD_STR("a <b>c</b>\n\xE9"),
	                                          (dd_string)DD_STR("text/plain; charset=iso-8859-1"), &arena);
	DD_EXPECT(t, pt_find_ignoring_case(page, (dd_string)DD_STR("a &lt;b&gt;c&lt;/b&gt;\n\xC3\xA9")) != SIZE_MAX);
	dd_arena_free(&arena);
	pt_app_fini();
}

static void test_scratch_file_refcount(dd_test* t)
{
	pt_scratch_file* scratch = pt_scratch_file_create(t->alloc, (dd_string)DD_STR("pts"));
	if (!DD_EXPECT(t, scratch != NULL))
	{
		return;
	}
	pt_scratch_file_write(scratch, dd_view_of("body", 4));
	pt_scratch_file_close(scratch);
	char path_copy[PT_URL_CAP];
	const dd_string p = pt_scratch_file_path(scratch);
	memcpy(path_copy, p.p, p.len);
	path_copy[p.len] = 0;

	pt_scratch_file_retain(scratch);
	pt_scratch_file_release(scratch);
	sys_file_info info;
	DD_EXPECT_OK(t, sys_path_info(dd_string_make((const uint8_t*)path_copy, p.len), &info, NULL));
	pt_scratch_file_release(scratch);
	DD_EXPECT_STATUS(t, DD_NOT_FOUND, sys_path_info(dd_string_make((const uint8_t*)path_copy, p.len), &info, NULL));
}

static void test_scratch_file_discard(dd_test* t)
{
	pt_scratch_file* scratch = pt_scratch_file_create(t->alloc, (dd_string)DD_STR("pts"));
	if (!DD_EXPECT(t, scratch != NULL))
	{
		return;
	}
	char path_copy[PT_URL_CAP];
	const dd_string p = pt_scratch_file_path(scratch);
	memcpy(path_copy, p.p, p.len);
	path_copy[p.len] = 0;
	const dd_string pstr = dd_string_make((const uint8_t*)path_copy, p.len);

	pt_scratch_file_discard(scratch);
	sys_file_info info;
	DD_EXPECT_STATUS(t, DD_NOT_FOUND, sys_path_info(pstr, &info, NULL));
	pt_scratch_file_write(scratch, dd_view_of("late", 4));
	DD_EXPECT_STATUS(t, DD_NOT_FOUND, sys_path_info(pstr, &info, NULL));

	sys_open_mode mode;
	memset(&mode, 0, sizeof mode);
	mode.access = SYS_ACCESS_WRITE;
	mode.disposition = SYS_CREATE_ALWAYS;
	mode.share = SYS_SHARE_ALL;
	sys_file f;
	memset(&f, 0, sizeof f);
	DD_EXPECT_OK(t, sys_file_open(pstr, mode, &f, NULL));
	sys_file_close(&f);

	pt_scratch_file_release(scratch);
	const bool survived = sys_path_info(pstr, &info, NULL) == DD_OK;
	(void)sys_path_delete(pstr, NULL);
	DD_EXPECT(t, survived);
}

static void test_link_click_navigates_after_the_event(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_page_load_html(&pt_app()->page, (dd_string)DD_STR("about:links"),
	                  (dd_string)DD_STR("<p><a href=\"about:blank\">Leave</a></p>"), (dd_string)DD_STR("text/html"),
	                  dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	DD_EXPECT(t, pt_page_click_link(&pt_app()->page, (dd_string)DD_STR("Leave")));
	DD_EXPECT_STR(t, "about:blank", dd_string_cstr(pt_app()->current_url));
	DD_EXPECT(t, pt_app()->page.doc != NULL);
	tui_frame(&u);
	tui_end(&u);
}

/* What a document's resource callbacks hear. */
typedef struct pt_resource_count
{
	int32_t started;
	int32_t loaded;
	int32_t failed;
} pt_resource_count;

static void count_started(void* ctx, dd_string kind, dd_string url)
{
	(void)kind;
	(void)url;
	((pt_resource_count*)ctx)->started++;
}

static void count_finished(void* ctx, dd_string kind, dd_string url, bool ok)
{
	(void)kind;
	(void)url;
	pt_resource_count* count = (pt_resource_count*)ctx;
	if (ok)
	{
		count->loaded++;
	}
	else
	{
		count->failed++;
	}
}

/* A document whose first layout has made its resource requests. */
static wv_document* counted_document(pt_resource_count* count, const char* url, dd_string html)
{
	wv_view view;
	memset(&view, 0, sizeof view);
	view.ctx = count;
	view.resource_started = count_started;
	view.resource_finished = count_finished;
	wv_document* doc = wv_document_create(&view, dd_string_cstr(url), html, (dd_string)DD_STR("text/html"));
	if (doc != NULL)
	{
		(void)wv_document_render(doc, 800);
	}
	return doc;
}

static void test_resources_skip_a_replaced_document(dd_test* t)
{
	pt_app_init(t->alloc);
	pt_resource_count first;
	pt_resource_count second;
	memset(&first, 0, sizeof first);
	memset(&second, 0, sizeof second);
	/* No network is open, so the first stylesheet fails at once; the second loads from its data: URL. Neither answer
	   may reach the document once it is replaced, nor its successor, which may have its address. */
	wv_document* doc = counted_document(&first, "about:first",
	                                    (dd_string)DD_STR(
											"<link rel=\"stylesheet\" href=\"https://example.invalid/a.css\">"
											"<link rel=\"stylesheet\" href=\"data:text/css,p{}\">"));
	DD_EXPECT_EQ_I64(t, 2, first.started);
	wv_document_destroy(doc);
	doc = counted_document(&second, "about:second",
	                       (dd_string)DD_STR("<link rel=\"stylesheet\" href=\"data:text/css,p{}\">"));
	pt_host_drain_headless();
	DD_EXPECT_EQ_I64(t, 0, first.loaded + first.failed);
	DD_EXPECT_EQ_I64(t, 1, second.started);
	DD_EXPECT_EQ_I64(t, 1, second.loaded);
	DD_EXPECT_EQ_I64(t, 0, second.failed);
	wv_document_destroy(doc);
	pt_app_fini();
}

static void test_every_resource_request_is_answered(dd_test* t)
{
	/* More requests than the host has slots for: those past them wait for room, neither failed nor lost. */
	static const char link[] = "<link rel=\"stylesheet\" href=\"data:text/css,p{}\">";
	const size_t link_len = sizeof link - 1;
	const size_t links = 600;
	pt_app_init(t->alloc);
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 64 * 1024);
	uint8_t* html = (uint8_t*)dd_arena_alloc_uninit(&arena, links * link_len, 1);
	if (DD_EXPECT(t, html != NULL))
	{
		for (size_t i = 0; i < links; ++i)
		{
			memcpy(html + i * link_len, link, link_len);
		}
		pt_resource_count count;
		memset(&count, 0, sizeof count);
		wv_document* doc = counted_document(&count, "about:many", dd_string_make(html, links * link_len));
		pt_host_drain_headless();
		DD_EXPECT_EQ_I64(t, (int64_t)links, count.started);
		DD_EXPECT_EQ_I64(t, (int64_t)links, count.loaded);
		DD_EXPECT(t, !pt_host_deliver_resources());
		wv_document_destroy(doc);
	}
	dd_arena_free(&arena);
	pt_app_fini();
}

enum
{
	PT_TEST_FIRST_DEFERRED = 512,
	PT_TEST_REFUSED_RESOURCE = PT_TEST_FIRST_DEFERRED + 64,
	PT_TEST_RESOURCE_BURST = 600,
};

typedef struct pt_fifo_refusal
{
	dd_test* t;
	size_t started;
	size_t finished;
	size_t next_deferred;
	uint8_t settled[PT_TEST_RESOURCE_BURST];
	bool armed;
	bool refused;
} pt_fifo_refusal;

static const char fifo_url_prefix[] = "data:text/css,p{}/*";

static void* fifo_alloc(void* ctx, size_t size)
{
	pt_fifo_refusal* f = ctx;
	/* With document allocations separate, the host asks for the URL copy, then the FIFO at its growth boundary. */
	if (f->armed && size > sizeof fifo_url_prefix + sizeof "000*/")
	{
		f->armed = false;
		f->refused = true;
		return NULL;
	}
	return dd_alloc(f->t->alloc, size);
}

static void fifo_free(void* ctx, void* p, size_t size)
{
	const pt_fifo_refusal* f = ctx;
	dd_free(f->t->alloc, p, size);
}

static void fifo_started(void* ctx, dd_string kind, dd_string url)
{
	(void)kind;
	(void)url;
	pt_fifo_refusal* f = ctx;
	f->armed = f->started++ == PT_TEST_REFUSED_RESOURCE;
}

static void fifo_finished(void* ctx, dd_string kind, dd_string url, bool ok)
{
	(void)kind;
	pt_fifo_refusal* f = ctx;
	const size_t prefix_len = sizeof fifo_url_prefix - 1;
	if (!DD_EXPECT(f->t, url.len == prefix_len + 5 && memcmp(url.p, fifo_url_prefix, prefix_len) == 0))
	{
		return;
	}
	size_t index = 0;
	for (size_t i = 0; i < 3; ++i)
	{
		const uint8_t digit = url.p[prefix_len + i];
		if (!DD_EXPECT(f->t, digit >= '0' && digit <= '9'))
		{
			return;
		}
		index = index * 10 + (size_t)(digit - '0');
	}
	if (!DD_EXPECT(f->t, index < PT_TEST_RESOURCE_BURST))
	{
		return;
	}
	DD_EXPECT(f->t, f->settled[index]++ == 0);
	DD_EXPECT(f->t, ok == (index != PT_TEST_REFUSED_RESOURCE));
	if (ok && index >= PT_TEST_FIRST_DEFERRED)
	{
		if (f->next_deferred == PT_TEST_REFUSED_RESOURCE)
		{
			f->next_deferred++;
		}
		DD_EXPECT_EQ_U64(f->t, f->next_deferred++, index);
	}
	f->finished++;
}

static void check_fifo_growth_refusal(dd_test* t, bool cancel)
{
	static const char link[] = "<link rel='stylesheet' href='data:text/css,p{}/*000*/'>";
	const size_t len = sizeof link - 1;
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 64 * 1024);
	uint8_t* html = dd_arena_alloc_uninit(&arena, PT_TEST_RESOURCE_BURST * len, 1);
	if (!DD_EXPECT(t, html != NULL))
	{
		dd_arena_free(&arena);
		return;
	}
	for (size_t i = 0; i < PT_TEST_RESOURCE_BURST; ++i)
	{
		uint8_t* item = html + i * len;
		memcpy(item, link, len);
		uint8_t* digits = item + len - (sizeof "000*/'>" - 1);
		digits[0] = (uint8_t)('0' + i / 100);
		digits[1] = (uint8_t)('0' + i / 10 % 10);
		digits[2] = (uint8_t)('0' + i % 10);
	}
	pt_fifo_refusal f = {.t = t, .next_deferred = PT_TEST_FIRST_DEFERRED};
	const dd_allocator alloc = {fifo_alloc, fifo_free, &f};
	pt_app_init(&alloc);
	const wv_host* original = wv_current_host();
	wv_host host = *original;
	host.alloc = t->alloc;
	wv_set_host(&host);
	const wv_view view = {.ctx = &f, .resource_started = fifo_started, .resource_finished = fifo_finished};
	wv_document* doc = wv_document_create(&view, (dd_string)DD_STR("about:fifo"),
	                                      dd_string_make(html, PT_TEST_RESOURCE_BURST * len),
	                                      (dd_string)DD_STR("text/html"));
	if (DD_EXPECT(t, doc != NULL))
	{
		(void)wv_document_render(doc, 800);
		DD_EXPECT(t, f.refused);
		DD_EXPECT_EQ_U64(t, PT_TEST_RESOURCE_BURST, f.started);
		DD_EXPECT_EQ_U64(t, 1, f.finished);
		DD_EXPECT_EQ_U64(t, 1, f.settled[PT_TEST_REFUSED_RESOURCE]);
		if (!cancel)
		{
			pt_host_drain_headless();
			DD_EXPECT_EQ_U64(t, PT_TEST_RESOURCE_BURST, f.finished);
			DD_EXPECT_EQ_U64(t, PT_TEST_RESOURCE_BURST, f.next_deferred);
			DD_EXPECT(t, !pt_host_deliver_resources());
		}
		wv_document_destroy(doc);
		if (cancel)
		{
			pt_resource_count next = {0};
			doc = counted_document(&next, "about:next",
			                       (dd_string)DD_STR("<link rel='stylesheet' href='data:text/css,p{}'>"));
			DD_EXPECT(t, doc != NULL);
			pt_host_drain_headless();
			DD_EXPECT_EQ_U64(t, 1, f.finished);
			DD_EXPECT_EQ_I64(t, 1, next.started);
			DD_EXPECT_EQ_I64(t, 1, next.loaded);
			DD_EXPECT_EQ_I64(t, 0, next.failed);
			DD_EXPECT(t, !pt_host_deliver_resources());
			wv_document_destroy(doc);
		}
	}
	wv_set_host(original);
	pt_app_fini();
	dd_arena_free(&arena);
}

static void test_refused_fifo_growth_settles_once(dd_test* t)
{
	check_fifo_growth_refusal(t, false);
}

static void test_refused_fifo_growth_then_cancel(dd_test* t)
{
	check_fifo_growth_refusal(t, true);
}

static void test_a_replaced_page_leaves_no_resources_pending(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_app_state* a = pt_app();
	pt_page_load_html(&a->page, (dd_string)DD_STR("about:styled"),
	                  (dd_string)DD_STR("<link rel=\"stylesheet\" href=\"data:text/css,p{}\"><p>Styled</p>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	DD_EXPECT_EQ_I64(t, 1, a->eval.pending_resources);
	/* The stylesheet goes unanswered with its page: the agent's wait for the next page must not count it. */
	pt_page_load_html(&a->page, (dd_string)DD_STR("about:plain"), (dd_string)DD_STR("<p>Plain</p>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	pt_host_drain_headless();
	DD_EXPECT_EQ_I64(t, 0, a->eval.pending_resources);
	tui_end(&u);
}

static void test_a_new_page_starts_with_no_failed_resources(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_app_state* a = pt_app();
	/* No network is open, so the stylesheet fails at once: a failure of that page, not of the one after it. */
	pt_page_load_html(&a->page, (dd_string)DD_STR("about:broken"),
	                  (dd_string)DD_STR(
						  "<link rel=\"stylesheet\" href=\"https://example.invalid/a.css\"><p>Broken</p>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	pt_host_drain_headless();
	DD_EXPECT_EQ_I64(t, 1, a->eval.failed_resources);
	pt_page_load_html(&a->page, (dd_string)DD_STR("about:plain"), (dd_string)DD_STR("<p>Plain</p>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	pt_host_drain_headless();
	DD_EXPECT_EQ_I64(t, 0, a->eval.failed_resources);
	tui_end(&u);
}

static void test_a_page_that_cannot_be_handed_over_ends_its_load(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	tui_frame(&u);
	pt_app_state* a = pt_app();
	/* A download under way, with no request behind it: what it sends when its page could not be posted whole is the
	   token alone, which ends the load as a page that failed. */
	a->load_token += 2;
	a->page_loading = true;
	const uint64_t stale = a->load_token - 1;
	ui_window_post(u.w, &a->page_view.view, PT_POST_PAGE_FAILED, dd_view_of(&stale, sizeof stale),
	               a->page_view.view.generation);
	DD_EXPECT(t, a->page_loading);
	const uint64_t token = a->load_token;
	ui_window_post(u.w, &a->page_view.view, PT_POST_PAGE_FAILED, dd_view_of(&token, sizeof token),
	               a->page_view.view.generation);
	DD_EXPECT(t, !a->page_loading);
	DD_EXPECT(t, a->page.doc != NULL && a->eval.page_loaded);
	tui_end(&u);
}

/* A page served without a network: the download hears its callbacks, in their order, before the fetch returns. */
typedef struct pt_fake_page
{
	int32_t status;
	dd_string content_type;
	dd_view_u8 body;
} pt_fake_page;

static void fake_fetch(void* ctx, dd_string url, const web_async_callbacks* callbacks)
{
	const pt_fake_page* page = (const pt_fake_page*)ctx;
	callbacks->url(callbacks->ctx, url);
	callbacks->headers(callbacks->ctx, page->status, page->content_type, page->body.len, dd_string_make(NULL, 0));
	callbacks->data(callbacks->ctx, page->body);
	callbacks->complete(callbacks->ctx);
}

static void record_fetch(void* ctx, dd_string url, const web_async_callbacks* callbacks)
{
	bool* called = (bool*)ctx;
	*called = dd_string_eq(url, (dd_string)DD_STR("https://example.test/page")) && callbacks->complete != NULL &&
	          callbacks->error != NULL;
}

static void test_stopped_navigation_drops_its_queued_outcome(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_navigate((dd_string)DD_STR("res://test.htm"), false);
	tui_frame(&u);
	pt_app_state* a = pt_app();
	bool requested = false;
	pt_set_page_fetch_for_test(record_fetch, &requested);
	pt_navigate((dd_string)DD_STR("https://example.test/page"), false);
	pt_set_page_fetch_for_test(NULL, NULL);
	DD_EXPECT(t, requested && a->page_loading);
	const uint64_t token = a->load_token;
	DD_EXPECT(t, pt_handle_key(PF_KEY_MEDIA_STOP, 0));
	DD_EXPECT(t, !a->page_loading);

	/* A failure posted before Stop must not replace the page that was left on screen. */
	ui_window_post(u.w, &a->page_view.view, PT_POST_PAGE_FAILED, dd_view_of(&token, sizeof token),
	               a->page_view.view.generation);
	DD_EXPECT(t, a->page.doc != NULL);
	if (a->page.doc != NULL)
	{
		DD_EXPECT_STR(t, "res://test.htm", wv_document_url(a->page.doc));
	}
	tui_end(&u);
}

/* Whether the page shown has text among what it shows. */
static bool page_shows(dd_test* t, dd_string text)
{
	pt_app_state* a = pt_app();
	if (a->page.doc == NULL)
	{
		return false;
	}
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 16 * 1024);
	const pt_visible_text shown = pt_collect_visible_text(wv_document_root(a->page.doc), &arena);
	const bool found = pt_find_ignoring_case(shown.text, text) != SIZE_MAX;
	dd_arena_free(&arena);
	return found;
}

/* The page view's resource sweep, once. */
static void tui_sweep(pt_test_ui* u)
{
	u->now += 1.0;
	ui_window_tick(u->w, u->now);
}

static void test_a_page_keeps_its_whole_content_type(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	tui_frame(&u);
	pt_app_state* a = pt_app();
	/* The charset comes after a long parameter: a type cut short loses it, and the page reads as windows-1252. */
	static const char head[] = "text/html; profile=\"";
	static const char tail[] = "\"; charset=utf-16le";
	char type[sizeof head - 1 + 300 + sizeof tail];
	memcpy(type, head, sizeof head - 1);
	memset(type + sizeof head - 1, 'x', 300);
	memcpy(type + sizeof head - 1 + 300, tail, sizeof tail);
	static const uint16_t units[] = {'<', 'p', '>', 0x041F, 0x0440, 0x0438, 0x0432, 0x0435, 0x0442, '<', '/', 'p', '>'};
	uint8_t body[sizeof units];
	for (size_t i = 0; i < sizeof units / sizeof units[0]; ++i)
	{
		body[2 * i] = (uint8_t)(units[i] & 0xFF);
		body[2 * i + 1] = (uint8_t)(units[i] >> 8);
	}
	pt_fake_page page = {200, dd_string_make((const uint8_t*)type, sizeof type - 1),
	                     dd_view_u8_make(body, sizeof body)};
	pt_set_page_fetch_for_test(fake_fetch, &page);
	pt_navigate((dd_string)DD_STR("https://example.test/page"), false);
	pt_set_page_fetch_for_test(NULL, NULL);
	/* No run is going, so the platform refused the page's post: the page view's sweep takes it up. */
	DD_EXPECT(t, a->page_loading);
	tui_sweep(&u);
	DD_EXPECT(t, !a->page_loading);
	DD_EXPECT(t, a->eval.page_loaded);
	tui_frame(&u);
	DD_EXPECT(t, page_shows(t, (dd_string)DD_STR("\xD0\x9F\xD1\x80\xD0\xB8\xD0\xB2\xD0\xB5\xD1\x82")));
	tui_end(&u);
}

/* An allocator with no memory to give. */
static void* refuse_alloc(void* ctx, size_t size)
{
	(void)ctx;
	(void)size;
	return NULL;
}

static void refuse_free(void* ctx, void* p, size_t size)
{
	(void)ctx;
	(void)p;
	(void)size;
}

static const dd_allocator refusing = {refuse_alloc, refuse_free, NULL};

typedef struct pt_redirect_refusal
{
	const dd_allocator* alloc;
	bool url_refused;
} pt_redirect_refusal;

static const char refusal_redirect[] = "https://example.test/redirected/index.html";

static void* redirect_refusal_alloc(void* ctx, size_t size)
{
	pt_redirect_refusal* gate = ctx;
	if (size == sizeof refusal_redirect)
	{
		gate->url_refused = true;
		return NULL;
	}
	return dd_alloc(gate->alloc, size);
}

static void redirect_refusal_free(void* ctx, void* p, size_t size)
{
	const pt_redirect_refusal* gate = ctx;
	dd_free(gate->alloc, p, size);
}

static void fetch_redirected_page(void* ctx, dd_string url, const web_async_callbacks* callbacks)
{
	(void)ctx;
	(void)url;
	const dd_string html = (dd_string)DD_STR("<p>Redirected content</p>");
	callbacks->url(callbacks->ctx, dd_string_cstr(refusal_redirect));
	callbacks->headers(callbacks->ctx, 200, (dd_string)DD_STR("text/html"), html.len, (dd_string){0});
	callbacks->data(callbacks->ctx, dd_view_u8_make(html.p, html.len));
	callbacks->complete(callbacks->ctx);
}

static void test_a_page_that_loses_its_redirect_address_fails(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	tui_frame(&u);
	pt_app_state* a = pt_app();
	pt_redirect_refusal gate = {a->alloc, false};
	const dd_allocator alloc = {redirect_refusal_alloc, redirect_refusal_free, &gate};
	a->alloc = &alloc;
	pt_set_page_fetch_for_test(fetch_redirected_page, NULL);
	pt_navigate((dd_string)DD_STR("https://example.test/start"), false);
	pt_set_page_fetch_for_test(NULL, NULL);
	a->alloc = gate.alloc;
	DD_EXPECT(t, gate.url_refused && a->page_loading);
	tui_sweep(&u);
	DD_EXPECT(t, !a->page_loading && a->eval.page_loaded);
	tui_frame(&u);
	DD_EXPECT(t, page_shows(t, (dd_string)DD_STR("out of memory")));
	DD_EXPECT(t, !page_shows(t, (dd_string)DD_STR("Redirected content")));
	tui_end(&u);
}

static void test_a_page_with_no_memory_to_hand_over_ends_its_load(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	tui_frame(&u);
	pt_app_state* a = pt_app();
	static const char html[] = "<p>Served</p>";
	pt_fake_page page = {200, (dd_string)DD_STR("text/html"), dd_view_u8_make((const uint8_t*)html, sizeof html - 1)};
	/* The download can hold nothing, nor pack its ending: it sends the token alone, and the platform refuses that too
	   while no run is going. */
	const dd_allocator* alloc = a->alloc;
	a->alloc = &refusing;
	pt_set_page_fetch_for_test(fake_fetch, &page);
	pt_navigate((dd_string)DD_STR("https://example.test/page"), false);
	pt_set_page_fetch_for_test(NULL, NULL);
	a->alloc = alloc;
	DD_EXPECT(t, a->page_loading);
	tui_sweep(&u);
	DD_EXPECT(t, !a->page_loading);
	DD_EXPECT(t, a->eval.page_loaded);
	tui_frame(&u);
	DD_EXPECT(t, page_shows(t, (dd_string)DD_STR("could not be handed over")));
	tui_end(&u);
}

static void test_page_lays_out_again_when_only_its_height_changes(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_page_load_html(&pt_app()->page, (dd_string)DD_STR("about:heights"),
	                  (dd_string)DD_STR("<style>div{height:10px}@media (max-height:500px){div{height:2000px}}</style>"
	                                    "<div>Tall in a short window</div>"),
	                  (dd_string)DD_STR("text/html"), dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	DD_EXPECT(t, pt_app()->page.content_height < 500);
	ui_window_resize(u.w, (ld_size){1280, 400}, 1.0f);
	tui_frame(&u);
	DD_EXPECT(t, pt_app()->page.content_height >= 2000);
	tui_end(&u);
}

static void test_scrollbar_gutter_is_scaled_once(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	const pt_page_state* p = &pt_app()->page;
	pt_page_load_html(&pt_app()->page, (dd_string)DD_STR("about:long"),
	                  (dd_string)DD_STR("<div style=\"height:5000px\">Long</div>"), (dd_string)DD_STR("text/html"),
	                  dd_string_make(NULL, 0), -1);
	tui_frame(&u);
	const int32_t gutter = p->last_viewport_w - p->last_layout_width;
	DD_EXPECT(t, gutter > 0);
	/* Twice the pixels to a DIP: the scrollbar is as many DIPs wide, so the page keeps the same gutter for it. */
	ui_window_resize(u.w, (ld_size){2000, 1600}, 2.0f);
	tui_frame(&u);
	DD_EXPECT_EQ_I64(t, gutter, p->last_viewport_w - p->last_layout_width);
	tui_end(&u);
}

/* A folder of the test's own in the temp folder, which it removes with the files it made there. */
typedef struct pt_test_folder
{
	char path[PT_URL_CAP];
	size_t len;
} pt_test_folder;

static bool test_folder_make(pt_test_folder* f)
{
	uint8_t temp_dir[PT_URL_CAP];
	dd_string dir;
	uint8_t rnd[8];
	if (sys_folder_path(SYS_FOLDER_TEMP, dd_slice_u8_make(temp_dir, sizeof temp_dir), &dir, NULL) != DD_OK ||
	    dir.len == 0 || sys_random_bytes(dd_slice_u8_make(rnd, sizeof rnd), NULL) != DD_OK)
	{
		return false;
	}
	const bool has_sep = dir.p[dir.len - 1] == '/' || dir.p[dir.len - 1] == '\\';
	const int n = snprintf(f->path, sizeof f->path, "%.*s%spotato-test-%02x%02x%02x%02x%02x%02x%02x%02x", (int)dir.len,
	                       (const char*)dir.p, has_sep ? "" : (pt_windows_path_semantics() ? "\\" : "/"), rnd[0],
	                       rnd[1], rnd[2], rnd[3], rnd[4], rnd[5], rnd[6], rnd[7]);
	if (n <= 0 || (size_t)n >= sizeof f->path)
	{
		return false;
	}
	f->len = (size_t)n;
	return sys_dir_create(dd_string_make((const uint8_t*)f->path, f->len), NULL) == DD_OK;
}

/* The path of name in the folder, in buf; empty when it does not fit. */
static dd_string test_folder_file(const pt_test_folder* f, const char* name, char* buf, size_t cap)
{
	const int n = snprintf(buf, cap, "%.*s%s%s", (int)f->len, f->path, pt_windows_path_semantics() ? "\\" : "/", name);
	return n > 0 && (size_t)n < cap ? dd_string_make((const uint8_t*)buf, (size_t)n) : dd_string_make(NULL, 0);
}

static bool test_folder_write(const pt_test_folder* f, const char* name, const char* text)
{
	char buf[PT_URL_CAP];
	const dd_string path = test_folder_file(f, name, buf, sizeof buf);
	sys_open_mode mode;
	memset(&mode, 0, sizeof mode);
	mode.access = SYS_ACCESS_WRITE;
	mode.disposition = SYS_CREATE_ALWAYS;
	mode.share = SYS_SHARE_READ;
	sys_file file;
	memset(&file, 0, sizeof file);
	if (path.len == 0 || sys_file_open(path, mode, &file, NULL) != DD_OK)
	{
		return false;
	}
	const dd_view_u8 bytes = dd_view_of(text, strlen(text));
	size_t written = 0;
	const bool ok = sys_file_write_at(&file, 0, bytes, &written, NULL) == DD_OK && written == bytes.len;
	sys_file_close(&file);
	return ok;
}

static void test_folder_remove(const pt_test_folder* f, const char* const* names, size_t count)
{
	for (size_t i = 0; i < count; ++i)
	{
		char buf[PT_URL_CAP];
		const dd_string path = test_folder_file(f, names[i], buf, sizeof buf);
		if (path.len != 0)
		{
			(void)sys_path_delete(path, NULL);
		}
	}
	(void)sys_dir_remove(dd_string_make((const uint8_t*)f->path, f->len), NULL);
}

static void test_a_rendered_file_loads_its_stylesheet_and_what_that_names(dd_test* t)
{
	static const char* const names[] = {"page.html", "a.css", "red.png", "out.png"};
	pt_app_init(t->alloc);
	pt_test_folder folder;
	if (!DD_EXPECT(t, test_folder_make(&folder)))
	{
		pt_app_fini();
		return;
	}
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 64 * 1024);
	uint8_t red[16 * 16 * 4];
	for (size_t i = 0; i < sizeof red; i += 4)
	{
		red[i + 0] = 0;
		red[i + 1] = 0;
		red[i + 2] = 255;
		red[i + 3] = 255;
	}
	const dd_image_view red_view = {
		.pixels = red,
		.stride = 16 * 4,
		.width = 16,
		.height = 16,
		.format = DD_PIXEL_BGRA8,
		.orientation = DD_ORIENTATION_TOP_LEFT,
		.matrix = DD_YUV_BT601,
		.siting = DD_CHROMA_CENTRE,
	};
	char* source_path = dd_arena_alloc_uninit(&arena, PT_URL_CAP, 1);
	char* out_path = dd_arena_alloc_uninit(&arena, PT_URL_CAP, 1);
	/* The stylesheet's address is relative to the file, and its picture is asked for only by a layout after it
	   lands. */
	const bool made = source_path != NULL && out_path != NULL &&
	                  pt_write_png_file(test_folder_file(&folder, "red.png", source_path, PT_URL_CAP), red_view,
	                                    t->alloc, &arena) &&
	                  test_folder_write(&folder, "a.css",
	                                    ".box { width: 16px; height: 16px; background-image: url(red.png) }") &&
	                  test_folder_write(&folder, "page.html",
	                                    "<!DOCTYPE html><html><head><link rel=\"stylesheet\" href=\"a.css\"></head>"
	                                    "<body style=\"margin: 8px\"><div class=\"box\"></div></body></html>");
	if (DD_EXPECT(t, made))
	{
		pt_capture_options options;
		memset(&options, 0, sizeof options);
		options.source = test_folder_file(&folder, "page.html", source_path, PT_URL_CAP);
		options.png_path = test_folder_file(&folder, "out.png", out_path, PT_URL_CAP);
		options.width = 64;
		options.height = 64;
		DD_EXPECT_EQ_I64(t, 0, pt_run_capture(&options));

		dd_pack pack = dd_pack_alloc(t->alloc);
		const pf_image_block* shot = NULL;
		DD_EXPECT_OK(t, pf_image_load_file(options.png_path, NULL, &pack, &arena, &shot));
		if (shot != NULL)
		{
			const dd_image_view v = pf_image_view(shot);
			if (DD_EXPECT(t, pf_image_success(shot) && v.width == 64 && v.height == 64))
			{
				/* The box is at 8, 8 and as big as the picture. */
				const uint8_t* inside = v.pixels + 16 * v.stride + 16 * 4;
				const uint8_t* outside = v.pixels + 56 * v.stride + 56 * 4;
				DD_EXPECT(t, inside[0] == 0 && inside[1] == 0 && inside[2] == 255);
				DD_EXPECT(t, outside[0] == 255 && outside[1] == 255 && outside[2] == 255);
			}
			dd_block_free(&shot->header, t->alloc);
		}
	}
	test_folder_remove(&folder, names, sizeof names / sizeof names[0]);
	dd_arena_free(&arena);
	pt_app_fini();
}

/* One drawing shown at more sizes than are kept when idle is there at every one: none goes before it is drawn. */
static void test_a_picture_shown_at_many_sizes_is_drawn_at_each(dd_test* t)
{
	enum
	{
		SIZES = 12,
		ROW = 16
	};
	static const char* const names[] = {"page.html", "a.svg", "out.png"};
	pt_app_init(t->alloc);
	pt_test_folder folder;
	if (!DD_EXPECT(t, test_folder_make(&folder)))
	{
		pt_app_fini();
		return;
	}
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 64 * 1024);
	char html[2048];
	size_t len = (size_t)snprintf(html, sizeof html, "<!DOCTYPE html><body>");
	for (int i = 0; i < SIZES; ++i)
	{
		len += (size_t)snprintf(html + len, sizeof html - len,
		                        "<img src=a.svg style='position:absolute;left:0;top:%dpx;width:%dpx;height:%dpx'>",
		                        i * ROW, i + 4, i + 4);
	}
	char* source_path = dd_arena_alloc_uninit(&arena, PT_URL_CAP, 1);
	char* out_path = dd_arena_alloc_uninit(&arena, PT_URL_CAP, 1);
	if (DD_EXPECT(t, source_path != NULL && out_path != NULL && test_folder_write(&folder, "page.html", html) &&
	                     test_folder_write(&folder, "a.svg",
	                                       "<svg xmlns='http://www.w3.org/2000/svg' viewBox='0 0 4 4'>"
	                                       "<rect width='4' height='4' fill='#f00'/></svg>")))
	{
		pt_capture_options options;
		memset(&options, 0, sizeof options);
		options.source = test_folder_file(&folder, "page.html", source_path, PT_URL_CAP);
		options.png_path = test_folder_file(&folder, "out.png", out_path, PT_URL_CAP);
		options.width = 64;
		options.height = SIZES * ROW;
		DD_EXPECT_EQ_I64(t, 0, pt_run_capture(&options));

		dd_pack pack = dd_pack_alloc(t->alloc);
		const pf_image_block* shot = NULL;
		DD_EXPECT_OK(t, pf_image_load_file(options.png_path, NULL, &pack, &arena, &shot));
		if (shot != NULL)
		{
			const dd_image_view v = pf_image_view(shot);
			if (DD_EXPECT(t, pf_image_success(shot) && v.width == 64 && v.height == SIZES * ROW))
			{
				for (int i = 0; i < SIZES; ++i)
				{
					const uint8_t* px = v.pixels + (ptrdiff_t)(i * ROW + 2) * v.stride + 2 * 4;
					DD_EXPECT(t, px[0] == 0 && px[1] == 0 && px[2] == 255);
				}
			}
			dd_block_free(&shot->header, t->alloc);
		}
	}
	test_folder_remove(&folder, names, sizeof names / sizeof names[0]);
	dd_arena_free(&arena);
	pt_app_fini();
}

/* The decode strand's thread allocates from the test's tally too, so its counts are locked. */
static sys_mutex decode_tally_lock;

static void lock_tally(void* ctx)
{
	sys_mutex_lock_exclusive((sys_mutex*)ctx);
}

static void unlock_tally(void* ctx)
{
	sys_mutex_unlock_exclusive((sys_mutex*)ctx);
}

/* Holds the decode strand in its first decode until the test lets it go. */
typedef struct pt_decode_gate
{
	sys_event began;
	sys_event release;
} pt_decode_gate;

static void hold_decode(void* ctx)
{
	pt_decode_gate* gate = (pt_decode_gate*)ctx;
	sys_event_set(&gate->began);
	(void)sys_event_wait(&gate->release, 10000);
}

static void test_a_decode_for_a_replaced_document_reaches_nothing(dd_test* t)
{
	static const char* const names[] = {"a.css", "b.css", "b.svg"};
	pt_app_init(t->alloc);
	t->tally.lock = lock_tally;
	t->tally.unlock = unlock_tally;
	t->tally.lock_ctx = &decode_tally_lock;
	pt_decode_gate gate;
	memset(&gate, 0, sizeof gate);
	pt_test_folder folder;
	const bool gated = DD_EXPECT_OK(t, sys_event_init(&gate.began, true, false, NULL)) &&
	                   DD_EXPECT_OK(t, sys_event_init(&gate.release, true, false, NULL));
	const bool made = gated && DD_EXPECT(t, test_folder_make(&folder));
	const bool written = made && DD_EXPECT(t, test_folder_write(&folder, "a.css", "p { display: none }") &&
	                                              test_folder_write(&folder, "b.css", ".gone { display: none }") &&
	                                              test_folder_write(&folder, "b.svg",
	                                                                "<svg xmlns=\"http://www.w3.org/2000/svg\" "
	                                                                "width=\"4\" height=\"4\"></svg>"));
	if (written && DD_EXPECT(t, pt_host_start_decoder()))
	{
		pt_set_decode_hook_for_test(hold_decode, &gate);
		char a_path[PT_URL_CAP];
		char b_path[PT_URL_CAP];
		(void)test_folder_file(&folder, "a.htm", a_path, sizeof a_path);
		(void)test_folder_file(&folder, "b.htm", b_path, sizeof b_path);
		pt_resource_count first;
		pt_resource_count second;
		memset(&first, 0, sizeof first);
		memset(&second, 0, sizeof second);
		/* The strand is held decoding the first page's stylesheet while that page is replaced by one whose requests take
		   the same slots: what the strand made for the first must reach neither. */
		wv_document* doc = counted_document(&first, a_path,
		                                    (dd_string)DD_STR("<link rel=\"stylesheet\" href=\"a.css\"><p>shown</p>"));
		DD_EXPECT_EQ_I64(t, 1, first.started);
		DD_EXPECT_OK(t, sys_event_wait(&gate.began, 10000));
		wv_document_destroy(doc);
		doc = counted_document(&second, b_path,
		                       (dd_string)DD_STR(
								   "<link rel=\"stylesheet\" href=\"b.css\"><p class=\"gone\">hidden-by-b</p>"
								   "<p>kept</p><img src=\"b.svg\">"));
		DD_EXPECT_EQ_I64(t, 2, second.started);
		sys_event_set(&gate.release);
		const uint64_t give_up = sys_monotonic_ns() + UINT64_C(10000000000);
		while (second.loaded + second.failed < 2 && sys_monotonic_ns() < give_up)
		{
			(void)pt_host_deliver_resources();
			sys_sleep_ms(1);
		}
		DD_EXPECT_EQ_I64(t, 0, first.loaded + first.failed);
		DD_EXPECT_EQ_I64(t, 2, second.loaded);
		DD_EXPECT_EQ_I64(t, 0, second.failed);
		(void)wv_document_render(doc, 800);
		dd_arena arena;
		dd_arena_init_growable(&arena, t->alloc, 16 * 1024);
		const pt_visible_text shown = pt_collect_visible_text(wv_document_root(doc), &arena);
		DD_EXPECT(t, pt_find_ignoring_case(shown.text, (dd_string)DD_STR("kept")) != SIZE_MAX);
		DD_EXPECT(t, pt_find_ignoring_case(shown.text, (dd_string)DD_STR("hidden-by-b")) == SIZE_MAX);
		dd_arena_free(&arena);
		wv_document_destroy(doc);
	}
	if (made)
	{
		test_folder_remove(&folder, names, sizeof names / sizeof names[0]);
	}
	if (gated)
	{
		sys_event_set(&gate.release);
	}
	pt_app_fini();
	pt_set_decode_hook_for_test(NULL, NULL);
	sys_event_destroy(&gate.began);
	sys_event_destroy(&gate.release);
	t->tally.lock = NULL;
	t->tally.unlock = NULL;
	t->tally.lock_ctx = NULL;
}

static void test_long_address_is_refused_at_entry(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_navigate((dd_string)DD_STR("res://test.htm"), false);
	tui_frame(&u);
	pt_app_state* a = pt_app();
	const size_t before = a->history_count;
	char long_url[PT_URL_CAP];
	memcpy(long_url, "https://example.test/", 21);
	memset(long_url + 21, 'a', PT_URL_CAP - 21);
	DD_EXPECT(t, !pt_navigate(dd_string_make((const uint8_t*)long_url, PT_URL_CAP), false));
	DD_EXPECT_EQ_U64(t, before, a->history_count);
	DD_EXPECT_STR(t, "res://test.htm", dd_string_cstr(a->current_url));
	DD_EXPECT(t, !a->page_loading && a->page.doc != NULL);
	tui_end(&u);
}

/* A history entry's address is copied before the history moves: a target that is the forward entry, which the
   navigation drops and then reuses, and the oldest entry at the cap, which is shifted out while it is the target. */
static void test_history_navigation_copies_its_target(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_app_state* a = pt_app();
	char url[PT_URL_CAP];
	for (size_t i = 0; i < PT_HISTORY_CAP; ++i)
	{
		(void)snprintf(url, sizeof url, "about:h%zu", i);
		(void)pt_navigate(dd_string_cstr(url), false);
	}
	DD_EXPECT_EQ_U64(t, PT_HISTORY_CAP, a->history_count);
	pt_go_back();
	(void)pt_navigate(dd_string_cstr(a->history[a->history_count - 1].url), false);
	DD_EXPECT_EQ_U64(t, PT_HISTORY_CAP, a->history_count);
	DD_EXPECT_EQ_U64(t, PT_HISTORY_CAP - 1, a->history_pos);
	DD_EXPECT_STR(t, "about:h255", dd_string_cstr(a->history[a->history_pos].url));
	DD_EXPECT_STR(t, "about:h254", dd_string_cstr(a->history[a->history_pos - 1].url));

	(void)pt_navigate(dd_string_cstr(a->history[0].url), false);
	DD_EXPECT_EQ_U64(t, PT_HISTORY_CAP, a->history_count);
	DD_EXPECT_STR(t, "about:h0", dd_string_cstr(a->history[a->history_pos].url));
	DD_EXPECT_STR(t, "about:h255", dd_string_cstr(a->history[a->history_pos - 1].url));
	tui_end(&u);
}

static void fetch_fails(void* ctx, dd_string url, const web_async_callbacks* callbacks)
{
	(void)ctx;
	(void)url;
	callbacks->error(callbacks->ctx, (dd_string)DD_STR("Connection refused"));
}

/* A load that fails still makes its address the current one, so Back and Forward go to the pages on either side. */
static void test_back_after_a_failed_load_loads_the_page_before(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_app_state* a = pt_app();
	pt_navigate((dd_string)DD_STR("res://test.htm"), false);
	tui_frame(&u);
	pt_set_page_fetch_for_test(fetch_fails, NULL);
	pt_navigate((dd_string)DD_STR("https://example.test/fail"), false);
	pt_set_page_fetch_for_test(NULL, NULL);
	DD_EXPECT(t, a->page_loading);
	tui_sweep(&u);
	DD_EXPECT(t, !a->page_loading);
	DD_EXPECT_STR(t, "https://example.test/fail", dd_string_cstr(a->current_url));
	DD_EXPECT(t, page_shows(t, (dd_string)DD_STR("Connection refused")));

	pt_go_back();
	DD_EXPECT_STR(t, "res://test.htm", dd_string_cstr(a->current_url));
	DD_EXPECT(t,
	          a->page.doc != NULL && dd_string_eq(wv_document_url(a->page.doc), (dd_string)DD_STR("res://test.htm")));

	pt_set_page_fetch_for_test(fetch_fails, NULL);
	pt_go_forward();
	pt_set_page_fetch_for_test(NULL, NULL);
	tui_sweep(&u);
	DD_EXPECT_STR(t, "https://example.test/fail", dd_string_cstr(a->current_url));
	tui_end(&u);
}

static char g_long_landed[PT_URL_CAP + 64];

static void fetch_redirect_to(void* ctx, dd_string url, const web_async_callbacks* callbacks)
{
	(void)url;
	const pt_fake_page* page = (const pt_fake_page*)ctx;
	callbacks->url(callbacks->ctx, dd_string_cstr(g_long_landed));
	callbacks->headers(callbacks->ctx, page->status, page->content_type, page->body.len, dd_string_make(NULL, 0));
	callbacks->data(callbacks->ctx, page->body);
	callbacks->complete(callbacks->ctx);
}

/* A redirect is one canonical address, kept whole: one past the limit fails the load as its address asked for, and one
   within it is what the page and its history entry hold. */
static void test_redirects_keep_one_whole_address(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_app_state* a = pt_app();
	pt_navigate((dd_string)DD_STR("res://test.htm"), false);
	tui_frame(&u);

	memcpy(g_long_landed, "https://example.test/", 21);
	memset(g_long_landed + 21, 'b', sizeof g_long_landed - 22);
	g_long_landed[sizeof g_long_landed - 1] = 0;
	pt_fake_page page = {200, (dd_string)DD_STR("text/html"), dd_view_u8_make((const uint8_t*)"<p>Moved</p>", 12)};
	pt_set_page_fetch_for_test(fetch_redirect_to, &page);
	pt_navigate((dd_string)DD_STR("https://example.test/start"), false);
	pt_set_page_fetch_for_test(NULL, NULL);
	tui_sweep(&u);
	DD_EXPECT(t, !a->page_loading);
	DD_EXPECT_STR(t, "https://example.test/start", dd_string_cstr(a->current_url));
	DD_EXPECT_STR(t, "https://example.test/start", dd_string_cstr(a->history[a->history_pos].url));
	DD_EXPECT(t, page_shows(t, (dd_string)DD_STR("too long")));
	DD_EXPECT(t, !page_shows(t, (dd_string)DD_STR("Moved")));

	(void)snprintf(g_long_landed, sizeof g_long_landed, "%s", "https://example.test/moved");
	pt_set_page_fetch_for_test(fetch_redirect_to, &page);
	pt_navigate((dd_string)DD_STR("https://example.test/old"), false);
	pt_set_page_fetch_for_test(NULL, NULL);
	tui_sweep(&u);
	DD_EXPECT_STR(t, "https://example.test/moved", dd_string_cstr(a->current_url));
	DD_EXPECT_STR(t, "https://example.test/moved", dd_string_cstr(a->history[a->history_pos].url));
	DD_EXPECT(t, page_shows(t, (dd_string)DD_STR("Moved")));
	tui_end(&u);
}

/* The file URL of an already percent-encoded name in the folder: the folder's path with forward slashes. */
static dd_string test_folder_url(const pt_test_folder* f, const char* encoded, char* buf, size_t cap)
{
	const int n = snprintf(buf, cap, "file://%s%.*s/%s", pt_windows_path_semantics() ? "/" : "", (int)f->len, f->path,
	                       encoded);
	if (n <= 0 || (size_t)n >= cap)
	{
		return dd_string_make(NULL, 0);
	}
	for (char* c = buf; c < buf + n; ++c)
	{
		if (*c == '\\')
		{
			*c = '/';
		}
	}
	return dd_string_make((const uint8_t*)buf, (size_t)n);
}

/* A local file's '#' is a name's, not a fragment, when it is written %23; the fragment is what follows a literal '#'.
   The page's stylesheet names its file the same way, and loads. */
static void test_encoded_hash_file_and_stylesheet_load(dd_test* t)
{
	static const char* const names[] = {"a#b.html", "a#b.css"};
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_test_folder folder;
	if (!DD_EXPECT(t, test_folder_make(&folder)))
	{
		tui_end(&u);
		return;
	}
	const bool written = test_folder_write(&folder, "a#b.css", "p { color: red }") &&
	                     test_folder_write(&folder, "a#b.html",
	                                       "<html><head><link rel=\"stylesheet\" href=\"a%23b.css\"></head>"
	                                       "<body><p id=\"sec\">Encoded</p></body></html>");
	static char url[PT_URL_CAP];
	static char page_url[PT_URL_CAP + 8];
	const dd_string file = test_folder_url(&folder, "a%23b.html", url, sizeof url);
	if (DD_EXPECT(t, written && file.len != 0))
	{
		(void)snprintf(page_url, sizeof page_url, "%.*s#sec", (int)file.len, (const char*)file.p);
		pt_app_state* a = pt_app();
		pt_navigate(dd_string_cstr(page_url), false);
		tui_frame(&u);
		/* The page asks for its stylesheet, which is found under its name with a '#' in it, and nothing fails. */
		DD_EXPECT_EQ_I64(t, 1, a->eval.pending_resources);
		pt_host_drain_headless();
		DD_EXPECT_EQ_I64(t, 0, a->eval.pending_resources);
		DD_EXPECT_EQ_I64(t, 0, a->eval.failed_resources);
		DD_EXPECT_STR(t, "sec", dd_string_cstr(a->page.anchor));
		DD_EXPECT(t, page_shows(t, (dd_string)DD_STR("Encoded")));
		DD_EXPECT_STR(t, page_url, dd_string_cstr(a->current_url));
	}
	test_folder_remove(&folder, names, sizeof names / sizeof names[0]);
	tui_end(&u);
}

/* A web page reads no local file: a stylesheet it names by a file URL fails, and what the page shows is unstyled. */
static void test_web_page_reads_no_local_stylesheet(dd_test* t)
{
	static const char* const names[] = {"secret.css"};
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_test_folder folder;
	if (!DD_EXPECT(t, test_folder_make(&folder)))
	{
		tui_end(&u);
		return;
	}
	static char css_url[PT_URL_CAP];
	const dd_string css = test_folder_url(&folder, "secret.css", css_url, sizeof css_url);
	static char html[PT_URL_CAP + 128];
	if (DD_EXPECT(t, test_folder_write(&folder, "secret.css", "p { display: none }") && css.len != 0))
	{
		const int n = snprintf(html, sizeof html, "<link rel=\"stylesheet\" href=\"%s\"><p>Visible</p>", css_url);
		pt_fake_page page = {200, (dd_string)DD_STR("text/html"), dd_view_u8_make((const uint8_t*)html, (size_t)n)};
		pt_app_state* a = pt_app();
		pt_set_page_fetch_for_test(fake_fetch, &page);
		pt_navigate((dd_string)DD_STR("https://example.test/page"), false);
		pt_set_page_fetch_for_test(NULL, NULL);
		tui_sweep(&u);
		tui_frame(&u);
		DD_EXPECT_EQ_I64(t, 1, a->eval.pending_resources);
		pt_host_drain_headless();
		DD_EXPECT_EQ_I64(t, 1, a->eval.failed_resources);
		DD_EXPECT(t, page_shows(t, (dd_string)DD_STR("Visible")));
	}
	test_folder_remove(&folder, names, sizeof names / sizeof names[0]);
	tui_end(&u);
}

/* Local paths resolve once: a %23 is a '#' in the name, a %2523 is a literal "%23", and a reference's path decodes
   against its base's folder. A local address that holds a '#' is written as a file URL, so its delimiters stay its
   own. */
static void test_local_urls_decode_once(dd_test* t)
{
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 4096);
	const bool windows = pt_windows_path_semantics();
	const dd_string base = windows ? (dd_string)DD_STR("C:\\d\\page.html") : (dd_string)DD_STR("/d/page.html");
	DD_EXPECT_STR(t, windows ? "C:\\d\\x%23y.html" : "/d/x%23y.html",
	              pt_resolve_url((dd_string)DD_STR(""),
	                             dd_string_cstr(windows ? "file:///C:/d/x%2523y.html" : "file:///d/x%2523y.html"),
	                             &arena));
	DD_EXPECT_STR(t, windows ? "file:///C:/d/a%23b.html#frag" : "file:///d/a%23b.html#frag",
	              pt_resolve_url((dd_string)DD_STR(""),
	                             dd_string_cstr(windows ? "file:///C:/d/a%23b.html#frag" : "file:///d/a%23b.html#frag"),
	                             &arena));
	DD_EXPECT_STR(t, windows ? "file:///C:/d/a%23b.png" : "file:///d/a%23b.png",
	              pt_resolve_url(base, (dd_string)DD_STR("a%23b.png"), &arena));
	DD_EXPECT_STR(t, windows ? "C:\\d\\x y.png" : "/d/x y.png",
	              pt_resolve_url(base, (dd_string)DD_STR("x%20y.png"), &arena));
	dd_arena_free(&arena);
}

/* A link's address is what its scheme says, whatever follows the colon, and a typed one may be a host and its port. */
static void test_schemes_and_ports(dd_test* t)
{
	DD_EXPECT(t, !pt_has_scheme((dd_string)DD_STR("localhost:8080?q=1")));
	DD_EXPECT(t, !pt_has_scheme((dd_string)DD_STR("localhost:8080#top")));
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 4096);
	const dd_string base = DD_STR("https://a.test/d/p.html");
	DD_EXPECT_STR(t, "tel:5551234", pt_resolve_url(base, (dd_string)DD_STR("tel:5551234"), &arena));
	DD_EXPECT_STR(t, "https://a.test/d/x", pt_resolve_url(base, (dd_string)DD_STR(" \n\tx\r\n "), &arena));
	DD_EXPECT_STR(t, "https://a.test/w//b.test/c",
	              pt_resolve_url(base, (dd_string)DD_STR("/w/./x/..//b.test/c"), &arena));
	DD_EXPECT_STR(t, "https://a.test/w/", pt_resolve_url(base, (dd_string)DD_STR("/w//x/../.."), &arena));
	dd_arena_free(&arena);
}

/* Text run together on the page is one word, and the pieces a page sets apart are not. */
static void test_visible_text_spacing(dd_test* t)
{
	static const struct
	{
		const char* html;
		const char* text;
	} cases[] = {
		{"<p>po<b>ta</b>to, <i>H</i><sub>2</sub>O (<a href='x'>one</a>, two).</p>", "potato, H2O (one, two)."},
		{"<p>\xE6\x97\xA5\xE6\x9C\xAC</p>", "\xE6\x97\xA5\xE6\x9C\xAC"},
		{"<table><tr><td>1</td><td>2</td></tr></table>", "1 2"},
		{"<nav style='display:flex'><a href='h'>Home</a><a href='a'>About</a></nav>", "Home About"},
	};
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	tui_frame(&u);
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
	{
		pt_fake_page page = {200, (dd_string)DD_STR("text/html; charset=utf-8"),
		                     dd_view_of(cases[i].html, strlen(cases[i].html))};
		pt_set_page_fetch_for_test(fake_fetch, &page);
		(void)pt_navigate((dd_string)DD_STR("https://example.test/text"), false);
		pt_set_page_fetch_for_test(NULL, NULL);
		tui_sweep(&u);
		tui_frame(&u);
		if (!DD_EXPECT(t, pt_app()->page.doc != NULL))
		{
			continue;
		}
		dd_arena arena;
		dd_arena_init_growable(&arena, t->alloc, 16 * 1024);
		const pt_visible_text shown = pt_collect_visible_text(wv_document_root(pt_app()->page.doc), &arena);
		DD_EXPECT_STR(t, cases[i].text, txt_str_trim(shown.text));
		dd_arena_free(&arena);
	}
	tui_end(&u);
}

/* Leaving while a page is still loading keeps the scroll of the page shown out of the entry that is loading. */
static void test_loading_page_takes_no_scroll(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	pt_navigate((dd_string)DD_STR("res://test.htm"), false);
	tui_frame(&u);
	pt_app_state* a = pt_app();
	a->page.scroll_y = 37;
	bool requested = false;
	pt_set_page_fetch_for_test(record_fetch, &requested);
	(void)pt_navigate((dd_string)DD_STR("https://example.test/page"), false);
	const size_t loading = a->history_pos;
	const int32_t before = a->history[loading].scroll_y;
	DD_EXPECT(t, a->page_loading && before != 37);
	DD_EXPECT_EQ_I64(t, 37, a->history[loading - 1].scroll_y);
	(void)pt_navigate((dd_string)DD_STR("https://example.test/page2"), false);
	pt_set_page_fetch_for_test(NULL, NULL);
	DD_EXPECT_EQ_I64(t, before, a->history[loading].scroll_y);
	tui_end(&u);
}

/* A title too long to hold is cut between characters. */
static void test_long_title_is_cut_between_characters(dd_test* t)
{
	pt_test_ui u;
	if (!DD_EXPECT(t, tui_begin(&u, t, 1280, 800)))
	{
		tui_end(&u);
		return;
	}
	char title[PT_TITLE_CAP + 8];
	for (size_t i = 0; i + 1 < sizeof title; i += 2)
	{
		title[i] = '\xC3';
		title[i + 1] = '\xA9';
	}
	pt_show_title(dd_string_make((const uint8_t*)title, sizeof title));
	DD_EXPECT_EQ_U64(t, (PT_TITLE_CAP - 1) & ~(size_t)1, strlen(pt_app()->page_title));
	tui_end(&u);
}

/* The pixel at x, y of an SVG drawn 20 by 20, as 0xAARRGGBB. */
static uint32_t svg_pixel(dd_test* t, const char* svg, int32_t x, int32_t y)
{
	static uint32_t pixels[20 * 20];
	memset(pixels, 0, sizeof pixels);
	(void)pt_svg_draw(dd_string_cstr(svg), t->alloc, (uint8_t*)pixels, 20 * sizeof pixels[0], 20, 20);
	return pixels[y * 20 + x];
}

static void test_svg_drawing(dd_test* t)
{
	static const struct
	{
		const char* svg;
		int32_t x, y;
		uint32_t want;
	} cases[] = {
		{"<svg viewBox='0 0 10 10'><rect width='10' height='5' fill='#f0f'/></svg>", 10, 5, 0xFFFF00FFu},
		{"<svg viewBox='0 0 10 10'><rect width='10' height='5' fill='#f0f'/></svg>", 10, 15, 0},
		{"<svg viewBox='0 0 10 10'><path d='M0 0h10v10H0zM2 2v6h6V2z'/></svg>", 10, 10, 0},
		{"<svg viewBox='0 0 10 10'><path d='M0 0h10v10H0zM2 2h6v6H2z'/></svg>", 10, 10, 0xFF000000u},
		{"<svg viewBox='0 0 10 10'><path fill-rule='evenodd' d='M0 0h10v10H0zM2 2h6v6H2z'/></svg>", 10, 10, 0},
		{"<svg viewBox='0 0 10 10' color='#123456'><circle cx='5' cy='5' r='4' fill='currentColor'/></svg>", 10, 10,
	     0xFF123456u},
		{"<svg viewBox='0 0 10 10' fill='none' stroke='red' stroke-width='4'><path d='M0 5h10'/></svg>", 10, 10,
	     0xFFFF0000u},
		{"<svg viewBox='0 0 10 10'><style>.a{fill:#00f}</style><g transform='translate(5 5)'>"
	     "<path class='a' d='M0 0h5v5h-5z'/></g></svg>",
	     15, 15, 0xFF0000FFu},
		{"<svg viewBox='0 0 10 10'><defs><g id='a'><rect width='4' height='4' fill='lime'/></g></defs>"
	     "<use href='#a' x='5' y='5'/></svg>",
	     14, 14, 0xFF00FF00u},
		{"<svg viewBox='0 0 10 10'><defs><rect width='10' height='10'/></defs></svg>", 10, 10, 0},
	};
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
	{
		DD_EXPECT_EQ_U64(t, cases[i].want, svg_pixel(t, cases[i].svg, cases[i].x, cases[i].y));
	}
	/* A drawing that multiplies itself stops at its budget. */
	(void)svg_pixel(t,
	                "<svg><g id='a'><use href='#b'/><use href='#b'/><use href='#b'/></g>"
	                "<g id='b'><use href='#a'/><use href='#a'/><use href='#a'/></g></svg>",
	                0, 0);
	DD_EXPECT_EQ_U64(t, 0, svg_pixel(t, "<svg viewBox='0 0 1e-30 1e300'><path d='M1e30 1e999A1 1 0 1", 0, 0));
}

/* Long selectors against many shapes stop at the budget too: the rectangle after them is not reached. */
static void test_svg_stylesheet_is_charged(dd_test* t)
{
	enum
	{
		RULES = 128,
		SELECTOR = 4096
	};
	static const int shapes[] = {1, 2000};
	const size_t size = 256 + RULES * (SELECTOR + 8) + (size_t)shapes[1] * 4;
	char* svg = (char*)dd_alloc(t->alloc, size);
	if (!DD_EXPECT(t, svg != NULL))
	{
		return;
	}
	size_t len = (size_t)snprintf(svg, size, "<svg viewBox='0 0 10 10'><style>");
	for (int i = 0; i < RULES; ++i)
	{
		for (int k = 0; k < SELECTOR / 2; ++k)
		{
			svg[len++] = 'q';
			svg[len++] = ',';
		}
		svg[len++] = 'q';
		svg[len++] = '{';
		svg[len++] = '}';
	}
	len += (size_t)snprintf(svg + len, size - len, "</style>");
	for (size_t k = 0; k < sizeof shapes / sizeof shapes[0]; ++k)
	{
		size_t end = len;
		for (int i = 0; i < shapes[k]; ++i)
		{
			memcpy(svg + end, "<g/>", 4);
			end += 4;
		}
		(void)snprintf(svg + end, size - end, "<rect width='10' height='10'/></svg>");
		DD_EXPECT_EQ_U64(t, k == 0 ? 0xFF000000u : 0, svg_pixel(t, svg, 10, 10));
	}
	dd_free(t->alloc, svg, size);
}

static const dd_test_case pt_shell_cases[] = {
	{"has_scheme", test_has_scheme},
	{"svg_drawing", test_svg_drawing},
	{"svg_stylesheet_is_charged", test_svg_stylesheet_is_charged},
	{"same_document", test_same_document},
	{"is_switch", test_is_switch},
	{"address_suggestions", test_address_suggestions},
	{"main_menu", test_main_menu},
	{"page_zoom", test_page_zoom},
	{"find_in_page", test_find_in_page},
	{"full_screen", test_full_screen},
	{"responsive_title_bar", test_responsive_title_bar},
	{"appearance_commands", test_appearance_commands},
	{"chrome_keys_history_reload_home", test_chrome_keys_history_reload_home},
	{"agent_view_state", test_agent_view_state},
	{"agent_commands_match_menu", test_agent_commands_match_menu},
	{"embedded_app_icon", test_embedded_app_icon},
	{"percent_decode", test_percent_decode},
	{"device_balances_clips_at_the_recording_limit", test_device_balances_clips_at_the_recording_limit},
	{"png_capture", test_png_capture},
	{"css_font_families", test_css_font_families},
	{"font_list_first_installed", test_font_list_first_installed},
	{"redirected_url", test_redirected_url},
	{"data_image_offline", test_data_image_offline},
	{"cmdline_paths_preserve_backslashes", test_cmdline_paths_preserve_backslashes},
	{"text_measurement_counts_spaces", test_text_measurement_counts_spaces},
	{"plain_text_not_parsed", test_plain_text_not_parsed},
	{"remote_file_paths", test_remote_file_paths},
	{"scratch_file_refcount", test_scratch_file_refcount},
	{"scratch_file_discard", test_scratch_file_discard},
	{"stopped_navigation_drops_its_queued_outcome", test_stopped_navigation_drops_its_queued_outcome},
	{"link_click_navigates_after_the_event", test_link_click_navigates_after_the_event},
	{"resources_skip_a_replaced_document", test_resources_skip_a_replaced_document},
	{"every_resource_request_is_answered", test_every_resource_request_is_answered},
	{"refused_fifo_growth_settles_once", test_refused_fifo_growth_settles_once},
	{"refused_fifo_growth_then_cancel", test_refused_fifo_growth_then_cancel},
	{"a_replaced_page_leaves_no_resources_pending", test_a_replaced_page_leaves_no_resources_pending},
	{"a_new_page_starts_with_no_failed_resources", test_a_new_page_starts_with_no_failed_resources},
	{"a_page_that_cannot_be_handed_over_ends_its_load", test_a_page_that_cannot_be_handed_over_ends_its_load},
	{"a_page_keeps_its_whole_content_type", test_a_page_keeps_its_whole_content_type},
	{"a_page_that_loses_its_redirect_address_fails", test_a_page_that_loses_its_redirect_address_fails},
	{"a_page_with_no_memory_to_hand_over_ends_its_load", test_a_page_with_no_memory_to_hand_over_ends_its_load},
	{"page_lays_out_again_when_only_its_height_changes", test_page_lays_out_again_when_only_its_height_changes},
	{"scrollbar_gutter_is_scaled_once", test_scrollbar_gutter_is_scaled_once},
	{"a_rendered_file_loads_its_stylesheet_and_what_that_names",
     test_a_rendered_file_loads_its_stylesheet_and_what_that_names},
	{"a_picture_shown_at_many_sizes_is_drawn_at_each", test_a_picture_shown_at_many_sizes_is_drawn_at_each},
	{"a_decode_for_a_replaced_document_reaches_nothing", test_a_decode_for_a_replaced_document_reaches_nothing},
	{"long_address_is_refused_at_entry", test_long_address_is_refused_at_entry},
	{"history_navigation_copies_its_target", test_history_navigation_copies_its_target},
	{"back_after_a_failed_load_loads_the_page_before", test_back_after_a_failed_load_loads_the_page_before},
	{"redirects_keep_one_whole_address", test_redirects_keep_one_whole_address},
	{"encoded_hash_file_and_stylesheet_load", test_encoded_hash_file_and_stylesheet_load},
	{"web_page_reads_no_local_stylesheet", test_web_page_reads_no_local_stylesheet},
	{"local_urls_decode_once", test_local_urls_decode_once},
	{"schemes_and_ports", test_schemes_and_ports},
	{"visible_text_spacing", test_visible_text_spacing},
	{"loading_page_takes_no_scroll", test_loading_page_takes_no_scroll},
	{"long_title_is_cut_between_characters", test_long_title_is_cut_between_characters},
};

const dd_test_suite pt_shell_suite = {
	"shell",
	pt_shell_cases,
	sizeof pt_shell_cases / sizeof pt_shell_cases[0],
};
