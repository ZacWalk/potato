/* wv_layout_tests.c - layout, cascade and paint unit and fixture tests for webvis. */

#include "wv_test_helpers.h"

/* ---- Helpers ------------------------------------------------------------------------------------------------ */

static bool probe_data_box(const wv_box* b, int parent_x, int parent_y, const char* key, wv_pos* found)
{
	int x = parent_x + wv_box_left(b);
	int y = parent_y + wv_box_top(b);
	if (wv_eq(wv_box_attr(b, "data-probe", wv_empty), key))
	{
		found->x = x;
		found->y = y;
		found->width = wv_box_width(b);
		found->height = wv_box_height(b);
		return true;
	}
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		if (probe_data_box(b->children.p[i], x, y, key, found))
		{
			return true;
		}
	}
	return false;
}

static wv_pos data_probe_box(wv_document* doc, const char* key)
{
	wv_pos found = {0, 0, 0, 0};
	wv_box* root = wv_document_layout_root(doc);
	if (root != NULL)
	{
		probe_data_box(root, 0, 0, key, &found);
	}
	return found;
}

static bool measures_as_recorded(void)
{
	static const char html[] =
		"<html><body>"
		"<span id=serif style='display:inline-block'>Hamburgefonstiv 0123456789</span>"
		"<span id=sans style='display:inline-block;font-family:sans-serif'>Hamburgefonstiv 0123456789</span>"
		"<span id=mono style='display:inline-block;font-family:monospace'>Hamburgefonstiv 0123456789</span>"
		"<span id=bold style='display:inline-block;font-family:sans-serif;font-weight:bold'>"
		"Hamburgefonstiv 0123456789</span>"
		"<span id=other style='display:inline-block;font-family:no-such-family'>Hamburgefonstiv 0123456789</span>"
		"</body></html>";
	typedef struct recorded_box
	{
		const char* id;
		int width;
		int height;
	} recorded_box;
	static const recorded_box recorded[5] = {
		{"serif", 196, 18}, {"sans", 215, 18}, {"mono", 229, 19}, {"bold", 226, 18}, {"other", 196, 18},
	};
	for (size_t i = 0; i < 5; i++)
	{
		wv_pos box = wv_test_box_of(html, recorded[i].id, 1902);
		if (box.width != recorded[i].width || box.height != recorded[i].height)
		{
			return false;
		}
	}
	return true;
}

static void check_fixture_layout(dd_test* t, const char* name, int expect_w, int expect_h)
{
	if (t->data_dir == NULL)
	{
		dd_test_skip(t, "no --data directory");
		return;
	}
	dd_view_u8 fx = dd_test_fixture(t, name);
	if (fx.len == 0)
	{
		return;
	}
	wv_test_host th;
	if (!wv_test_real_host_init(&th, t->alloc))
	{
		dd_test_skip(t, "no real text engine in this build");
		return;
	}
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	if (!measures_as_recorded())
	{
		wv_set_host(prev);
		wv_test_real_host_fini(&th);
		dd_test_skip(t, "this host's fonts measure otherwise than those it was recorded in");
		return;
	}
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	wv_layout_result r = wv_layout_html_headless(dd_string_make(fx.p, fx.len), 1902, 896, false, 0, false, &a);
	DD_EXPECT_EQ_I64(t, expect_w, (int64_t)r.width);
	DD_EXPECT_EQ_I64(t, expect_h, (int64_t)r.height);
	dd_arena_free(&a);
	wv_set_host(prev);
	wv_test_real_host_fini(&th);
}

static void should_paint_html(dd_test* t, const char* html, wv_test_recorder* rec)
{
	wv_test_recorder_init(rec);
	wv_document* doc = wv_test_create_and_render(html, 400, 300);
	if (!DD_EXPECT(t, doc != NULL))
	{
		return;
	}
	wv_pos client = {0, 0, 400, 300};
	wv_document_draw(doc, &rec->device, 0, 0, &client);
	wv_document_destroy(doc);
}

/* ---- Fixture tests ------------------------------------------------------------------------------------------ */

static void layout_repeated_render_is_stable(dd_test* t)
{
	if (t->data_dir == NULL)
	{
		dd_test_skip(t, "no --data directory");
		return;
	}
	dd_view_u8 fx = dd_test_fixture(t, "site-elements.html");
	if (fx.len == 0)
	{
		return;
	}
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_view view;
	memset(&view, 0, sizeof view);
	wv_document* doc = wv_document_create(&view, (dd_string)DD_STR("https://example.invalid/"),
	                                      dd_string_make(fx.p, fx.len), (dd_string)DD_STR("text/html"));
	if (DD_EXPECT(t, doc != NULL))
	{
		static const char* const keys[6] = {
			"page", "search-section", "news-section", "gallery-section", "article-section", "footer",
		};
		wv_pos client = {0, 0, 1888, 871};
		wv_document_set_client(doc, client);
		wv_document_render(doc, 1902);
		wv_document_render(doc, 1888);
		int first_height = wv_document_height(doc);
		wv_pos first_sections[6];
		for (size_t i = 0; i < 6; i++)
		{
			first_sections[i] = data_probe_box(doc, keys[i]);
		}
		wv_document_render(doc, 1902);
		wv_document_render(doc, 1888);
		wv_pos second_sections[6];
		for (size_t i = 0; i < 6; i++)
		{
			second_sections[i] = data_probe_box(doc, keys[i]);
		}
		DD_EXPECT_EQ_I64(t, first_sections[0].height, (int64_t)second_sections[0].height);
		for (size_t i = 1; i < 6; i++)
		{
			DD_EXPECT_EQ_I64(t, first_sections[i].y, (int64_t)second_sections[i].y);
		}
		DD_EXPECT_EQ_I64(t, first_height, (int64_t)wv_document_height(doc));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* The pages of captured sites have drawn form controls since, sized as they are drawn, which made these three taller
   by 11, 18 and 14 pixels. */
static void layout_wikipedia_main_page(dd_test* t)
{
	check_fixture_layout(t, "wikipedia-main-page.html", 1902, 13947);
}

static void layout_wikipedia_web_browser(dd_test* t)
{
	check_fixture_layout(t, "wikipedia-web-browser.html", 1902, 14378);
}

static void layout_wikipedia_comparison_table(dd_test* t)
{
	check_fixture_layout(t, "wikipedia-comparison-of-web-browsers.html", 1902, 33147);
}

/* Its story grids take their gaps, spans and content's widths as written, which made it 506 pixels taller; Edge, without
   scripts, has it taller still. */
static void layout_bbc_news(dd_test* t)
{
	check_fixture_layout(t, "bbc-news.html", 1902, 5161);
}

/* The header's logo is a flex box of height: 100% in an auto-height row, so the percentage is auto: it takes its
   content's height, 50 pixels with its padding, where it collapsed before. The page is 8 pixels taller for it, and 31 shorter
   since flex items took their automatic minimum widths and wrapped less. */
static void layout_wikipedia_potato_styled(dd_test* t)
{
	check_fixture_layout(t, "wikipedia-potato.html", 1902, 21274);
}

static void layout_wikipedia_alan_turing_styled(dd_test* t)
{
	check_fixture_layout(t, "wikipedia-alan-turing.html", 1902, 34957);
}

/* ---- Behavioural cascade, layout and paint tests ------------------------------------------------------------ */

static void style_class_selector_first_layout(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>.w{width:300px;height:40px}</style></head>"
	                            "<body><div id='t' class='w'>x</div></body></html>",
	                            "t", 1000);
	DD_EXPECT_EQ_I64(t, 300, (int64_t)box.width);
	DD_EXPECT_EQ_I64(t, 40, (int64_t)box.height);
	wv_set_host(prev);
}

static void style_id_selector_first_layout(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>#t{width:250px;height:40px}</style></head>"
	                            "<body><div id='t'>x</div></body></html>",
	                            "t", 1000);
	DD_EXPECT_EQ_I64(t, 250, (int64_t)box.width);
	DD_EXPECT_EQ_I64(t, 40, (int64_t)box.height);
	wv_set_host(prev);
}

static void style_calc_max_width_constrains(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box =
		wv_test_box_of("<html><head><style>#h{width:1000px}#t{width:100%;max-width:calc(100% - 32px)}</style></head>"
	                   "<body><div id='h'><div id='t'>x</div></div></body></html>",
	                   "t", 1000);
	DD_EXPECT_EQ_I64(t, 968, (int64_t)box.width);
	wv_set_host(prev);
}

static void style_calc_max_width_above_available(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box =
		wv_test_box_of("<html><head><style>#h{width:1000px}#t{width:100%;max-width:calc(1280px - 32px)}</style></head>"
	                   "<body><div id='h'><div id='t'>x</div></div></body></html>",
	                   "t", 1000);
	DD_EXPECT_EQ_I64(t, 1000, (int64_t)box.width);
	wv_set_host(prev);
}

static void style_grid_items_blockified(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>#h{width:600px;display:grid}#t{display:initial}</style></head>"
	                            "<body><div id='h'><div id='t'>x</div></div></body></html>",
	                            "t", 1000);
	DD_EXPECT_EQ_I64(t, 600, (int64_t)box.width);
	wv_set_host(prev);
}

static void layout_grid_named_areas(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><body style='margin:0'><div style='display:grid;width:1000px;column-gap:20px;"
							   "grid-template:min-content 1fr min-content / 200px minmax(0,1fr);"
							   "grid-template-areas:\"notice notice\" \"start content\" \"footer footer\"'>"
							   "<div id='n' style='grid-area:notice;height:10px'></div>"
							   "<div id='c' style='grid-area:content;height:50px'></div>"
							   "<div id='s' style='grid-area:start'><div style='height:30px'></div></div>"
							   "<div id='f' style='grid-area:footer;height:20px'></div></div></body></html>";
	wv_pos notice = wv_test_box_of(html, "n", 1000);
	wv_pos start = wv_test_box_of(html, "s", 1000);
	wv_pos content = wv_test_box_of(html, "c", 1000);
	wv_pos footer = wv_test_box_of(html, "f", 1000);
	DD_EXPECT_EQ_I64(t, 1000, (int64_t)notice.width);
	DD_EXPECT_EQ_I64(t, 200, (int64_t)start.width);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)start.y);
	DD_EXPECT_EQ_I64(t, 50, (int64_t)start.height);
	DD_EXPECT_EQ_I64(t, 220, (int64_t)content.x);
	DD_EXPECT_EQ_I64(t, 780, (int64_t)content.width);
	DD_EXPECT_EQ_I64(t, 60, (int64_t)footer.y);
	DD_EXPECT_EQ_I64(t, 1000, (int64_t)footer.width);
	wv_set_host(prev);
}

static void layout_grid_auto_places_fr_min_content(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] =
		"<html><body style='margin:0;font-family:monospace'><div style='display:grid;width:600px;"
		"grid-template-columns:1fr 2fr'><div id='a'>a</div><div id='b'>b</div><div id='c'>c</div></div>"
		"<div style='display:grid;width:600px;grid-template-columns:minmax(0,1fr) min-content'>"
		"<div id='d'>d</div><div id='e'>wide words</div></div></body></html>";
	wv_pos a = wv_test_box_of(html, "a", 1000);
	wv_pos b = wv_test_box_of(html, "b", 1000);
	wv_pos c = wv_test_box_of(html, "c", 1000);
	DD_EXPECT_EQ_I64(t, 200, (int64_t)a.width);
	DD_EXPECT_EQ_I64(t, 400, (int64_t)b.width);
	DD_EXPECT(t, c.x == 0 && c.y > a.y);

	wv_pos e = wv_test_box_of(html, "e", 1000);
	wv_pos word = wv_test_box_of("<html><body style='margin:0;font-family:monospace'>"
	                             "<span id='w' style='display:inline-block'>words</span></body></html>",
	                             "w", 1000);
	DD_EXPECT_EQ_I64(t, word.width, (int64_t)e.width);
	DD_EXPECT_EQ_I64(t, 600 - word.width, (int64_t)wv_test_box_of(html, "d", 1000).width);
	wv_set_host(prev);
}

static void layout_flex_auto_basis_intrinsic_width(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of(
		"<html><head><style>#h{display:flex;width:600px}#t{font-size:20px;line-height:30px}</style></head>"
		"<body><div id='h'><div id='t'>brand words</div></div></body></html>",
		"t", 1000);
	DD_EXPECT(t, box.width > 0);
	DD_EXPECT_EQ_I64(t, 30, (int64_t)box.height);
	wv_set_host(prev);
}

static void layout_nested_flex_intrinsic_width(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box =
		wv_test_box_of("<html><head><style>#h,#t{display:flex}#h{width:600px}</style></head>"
	                   "<body><div id='h'><div id='t'><span>one</span><span>two</span></div></div></body></html>",
	                   "t", 1000);
	DD_EXPECT(t, box.width > 0);
	wv_set_host(prev);
}

static void layout_flex_ignores_formatting_whitespace(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos compact = wv_test_box_of("<html><head><style>#h{display:flex;gap:16px;width:600px}</style></head>"
	                                "<body><div id='h'><div>one</div><div id='t'>two</div></div></body></html>",
	                                "t", 1000);
	wv_pos formatted =
		wv_test_box_of("<html><head><style>#h{display:flex;gap:16px;width:600px}</style></head>"
	                   "<body><div id='h'>\n  <div>one</div>\n  <div id='t'>two</div>\n</div></body></html>",
	                   "t", 1000);
	DD_EXPECT_EQ_I64(t, compact.x, (int64_t)formatted.x);
	wv_set_host(prev);
}

static void layout_table_cells_outside_table(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] =
		"<html><body><div style='width:600px'><div id='a' style='display:table-cell;width:100px;height:10px'>"
		"</div>\n<div id='b' style='display:table-cell;width:50px;height:10px'></div></div></body></html>";
	wv_pos a = wv_test_box_of(html, "a", 1000);
	wv_pos b = wv_test_box_of(html, "b", 1000);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)a.width);
	DD_EXPECT_EQ_I64(t, a.y, (int64_t)b.y);
	DD_EXPECT_EQ_I64(t, a.x + 100, (int64_t)b.x);
	wv_set_host(prev);
}

static void layout_caption_outside_table(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char top_html[] =
		"<html><body><table id='t' style='border:5px solid;border-spacing:0;margin-left:30px'>"
		"<caption id='c' style='caption-side:top'>Title</caption>"
		"<tr><td id='d' style='width:200px;padding:0'>x</td></tr></table></body></html>";
	static const char bottom_html[] =
		"<html><body><table id='t' style='border:5px solid;border-spacing:0;margin-left:30px'>"
		"<caption id='c' style='caption-side:bottom'>Title</caption>"
		"<tr><td id='d' style='width:200px;padding:0'>x</td></tr></table></body></html>";
	wv_pos table = wv_test_box_of(top_html, "t", 1000);
	wv_pos caption = wv_test_box_of(top_html, "c", 1000);
	wv_pos cell = wv_test_box_of(top_html, "d", 1000);
	DD_EXPECT_EQ_I64(t, 210, (int64_t)caption.width);
	DD_EXPECT_EQ_I64(t, table.x + 30, (int64_t)caption.x);
	DD_EXPECT_EQ_I64(t, caption.y + caption.height + 5, (int64_t)cell.y);

	wv_pos below = wv_test_box_of(bottom_html, "c", 1000);
	wv_pos bottom_cell = wv_test_box_of(bottom_html, "d", 1000);
	DD_EXPECT_EQ_I64(t, bottom_cell.y + 5 + bottom_cell.height, (int64_t)below.y);
	wv_set_host(prev);
}

static void run_hover_change(dd_test* t, const char* base, const char* change, int* out_laid, int* out_reused,
                             int* out_pad)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	wv_sb html;
	wv_sb_init(&html, &a);
	wv_sb_adds(&html, "<html><head><style>.card{display:inline-block;width:120px}#t{");
	wv_sb_adds(&html, base);
	wv_sb_adds(&html, "}#t:hover{");
	wv_sb_adds(&html, change);
	wv_sb_adds(&html, "}</style></head><body><div id='t'>Hover here</div>");
	for (int i = 0; i < 30; i++)
	{
		wv_sb_adds(&html, "<div class='card'>Some words in a card that wrap</div>");
	}
	wv_sb_adds(&html, "</body></html>");

	wv_document* doc = wv_test_create_and_render(wv_sb_str(&html), 800, 600);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* el = wv_test_element_with_id(wv_document_root(doc), "t");
		wv_pos at = wv_box_get_placement(wv_element_box(el));
		wv_boxes redraw = {NULL, 0, 0, &a};
		DD_EXPECT(t, wv_document_mouse_over(doc, at.x + 2, at.y + 2, at.x + 2, at.y + 2, &redraw));
		wv_document_render(doc, 800);
		wv_document_layout_counts(doc, out_laid, out_reused);
		*out_pad = wv_element_box(el)->padding.left;
		wv_document_destroy(doc);
	}
	dd_arena_free(&a);
}

static void layout_restyle_lays_out_changed_only(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	int laid = 0;
	int reused = 0;
	int pad = 0;
	run_hover_change(t, "", "padding-left:30px", &laid, &reused, &pad);
	DD_EXPECT_EQ_I64(t, 30, (int64_t)pad);
	DD_EXPECT(t, laid <= 3);
	DD_EXPECT_EQ_I64(t, 30, (int64_t)reused);

	int color_laid = 0;
	int color_reused = 0;
	int color_pad = 0;
	run_hover_change(t, "", "color:#f00", &color_laid, &color_reused, &color_pad);
	DD_EXPECT_EQ_I64(t, 0, (int64_t)color_laid);

	/* Bare text in a flex container is in a box of its own, which takes the new colour without being made again. */
	run_hover_change(t, "display:flex", "color:#f00", &color_laid, &color_reused, &color_pad);
	DD_EXPECT_EQ_I64(t, 0, (int64_t)color_laid);
	wv_set_host(prev);
}

static void layout_margin_collapsed_through_box(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_document* doc = wv_test_create_and_render(
		"<html><body><div style='width:400px'><p id='a' style='margin:0 0 20px;height:10px'></p><section>"
		"<h2 id='h' style='margin:12px 0 0;height:10px'></h2></section></div></body></html>",
		400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* root = wv_document_root(doc);
		int top_a = wv_box_get_placement(wv_element_box(wv_test_element_with_id(root, "a"))).y;
		int top_h = wv_box_get_placement(wv_element_box(wv_test_element_with_id(root, "h"))).y;
		DD_EXPECT_EQ_I64(t, top_a + 10 + 20, (int64_t)top_h);

		wv_pos c500 = {0, 0, 500, 300};
		wv_document_set_client(doc, c500);
		wv_document_render(doc, 500);
		wv_pos c400 = {0, 0, 400, 300};
		wv_document_set_client(doc, c400);
		wv_document_render(doc, 400);

		top_a = wv_box_get_placement(wv_element_box(wv_test_element_with_id(root, "a"))).y;
		top_h = wv_box_get_placement(wv_element_box(wv_test_element_with_id(root, "h"))).y;
		DD_EXPECT_EQ_I64(t, top_a + 10 + 20, (int64_t)top_h);
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void layout_caption_keeps_floats(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] =
		"<html><body><div style='width:600px'><table style='float:right;border-spacing:0'><caption id='c' "
		"style='caption-side:bottom;padding:0'><span id='f' style='float:right;width:15px;height:11px'>"
		"</span><span id='w' style='display:inline-block;width:40px;height:10px'></span></caption><tr><td "
		"style='width:150px;height:100px;padding:0'>x</td></tr></table></div></body></html>";
	wv_pos caption = wv_test_box_of(html, "c", 1000);
	DD_EXPECT_EQ_I64(t, caption.y, (int64_t)wv_test_box_of(html, "f", 1000).y);
	DD_EXPECT(t, wv_test_box_of(html, "w", 1000).y < caption.y + 11);
	wv_set_host(prev);
}

static void layout_display_contents_children(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] =
		"<html><body><div style='display:flex'><div id='c' style='display:contents;width:500px'>"
		"<span id='a' style='width:50px;height:10px'></span><span id='b' style='width:30px;height:10px'>"
		"</span></div></div></body></html>";
	wv_pos a = wv_test_box_of(html, "a", 1000);
	wv_pos b = wv_test_box_of(html, "b", 1000);
	DD_EXPECT_EQ_I64(t, 50, (int64_t)a.width);
	DD_EXPECT_EQ_I64(t, a.y, (int64_t)b.y);
	DD_EXPECT_EQ_I64(t, a.x + 50, (int64_t)b.x);
	DD_EXPECT_EQ_I64(t, 0, (int64_t)wv_test_box_of(html, "c", 1000).width);
	wv_set_host(prev);
}

static void layout_flex_shrink_auto_min(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box =
		wv_test_box_of("<html><head><style>#h{display:flex;width:200px}#a{width:100%;min-width:0}"
	                   "#t{padding:0 20px}</style></head>"
	                   "<body><div id='h'><div id='a'>input</div><button id='t'>Search</button></div></body></html>",
	                   "t", 1000);
	DD_EXPECT(t, box.width > 40);
	wv_set_host(prev);
}

static void layout_flex_cross_size_padding_once(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>#h{display:flex}"
	                            "#t{line-height:18px;padding:8px 18px;border:1px solid}</style></head>"
	                            "<body><div id='h'><button id='t'>Search</button></div></body></html>",
	                            "t", 1000);
	DD_EXPECT_EQ_I64(t, 36, (int64_t)box.height);
	wv_set_host(prev);
}

static void style_font_inherit_line_height(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>#h{font-size:16px;line-height:24px}"
	                            "#t{display:inline-block;font:inherit;padding:8px;border:1px solid}</style></head>"
	                            "<body><div id='h'><button id='t'>Search</button></div></body></html>",
	                            "t", 1000);
	DD_EXPECT_EQ_I64(t, 42, (int64_t)box.height);
	wv_set_host(prev);
}

static void layout_padded_input_flex_line_height(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of(
		"<html><head><style>#h{display:flex;font-size:16px;line-height:24px}#h>*{font:inherit;border:1px solid}"
		"#i{padding:10px 16px}#b{padding:8px 18px}</style></head>"
		"<body><div id='h'><input id='i'><button id='b'>Search</button></div></body></html>",
		"i", 1000);
	DD_EXPECT_EQ_I64(t, 46, (int64_t)box.height);
	wv_set_host(prev);
}

static void layout_flex_item_content_width_edges_once(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>#h{display:flex}"
	                            "#b{font-size:16px;line-height:24px;padding:8px 13px;border:1px solid}</style></head>"
	                            "<body><div id='h'><button id='b'>Potato Search</button></div></body></html>",
	                            "b", 1000);
	DD_EXPECT_EQ_I64(t, 42, (int64_t)box.height);
	wv_set_host(prev);
}

static void layout_percentage_flex_basis_wrapping(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><head><style>#h{display:flex;flex-wrap:wrap;width:300px;gap:18px}"
							   "#a{flex:1 1 58%}#b{flex:1 1 42%}</style></head>"
							   "<body><div id='h'><div id='a'>A</div><div id='b'>B</div></div></body></html>";
	wv_pos first = wv_test_box_of(html, "a", 1000);
	wv_pos second = wv_test_box_of(html, "b", 1000);
	DD_EXPECT(t, second.y > first.y);
	wv_set_host(prev);
}

static void layout_flex_item_contains_child_margins(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>#h{display:flex}#c{height:20px;margin:0 0 18px}</style></head>"
	                            "<body><div id='h'><div id='i'><div id='c'></div></div></div></body></html>",
	                            "i", 1000);
	DD_EXPECT_EQ_I64(t, 38, (int64_t)box.height);
	wv_set_host(prev);
}

static void layout_bordered_sibling_margins_collapse(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><head><style>#a{height:20px;border-bottom:1px solid;margin-bottom:10px}"
							   "#b{height:20px;margin-top:16px}</style></head>"
							   "<body><div id='a'>A</div><div id='b'>B</div></body></html>";
	wv_pos first = wv_test_box_of(html, "a", 1000);
	wv_pos second = wv_test_box_of(html, "b", 1000);
	DD_EXPECT_EQ_I64(t, 37, (int64_t)(second.y + 16 - first.y));
	wv_set_host(prev);
}

static void layout_image_css_size_without_bitmap(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>#h{width:800px}#t{width:50%;height:60px}</style></head>"
	                            "<body><div id='h'><img id='t' src='never.png'></div></body></html>",
	                            "t", 1000);
	DD_EXPECT_EQ_I64(t, 400, (int64_t)box.width);
	DD_EXPECT_EQ_I64(t, 60, (int64_t)box.height);
	wv_set_host(prev);
}

static void layout_floated_thumbnail_picture_width(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] =
		"<html><head><style>figure{margin:0}"
		"figure[typeof~='mw:File/Thumb']{display:table;line-height:0;margin:0 0 0 20px;float:right}"
		"figure[typeof~='mw:File/Thumb'] > figcaption{display:table-caption;line-height:1.4em}"
		"img{height:auto;max-width:100%}</style></head><body><div style='width:800px'>"
		"<figure id='f' typeof='mw:File/Thumb'><a href='x'><img id='i' src='never.jpg' width='250' "
		"height='368'></a><figcaption>A caption long enough to be wider than its picture if it were laid "
		"out on one line</figcaption></figure><p id='p'>Text beside the thumbnail.</p></div></body></html>";
	wv_pos figure = wv_test_box_of(html, "f", 1000);
	wv_pos picture = wv_test_box_of(html, "i", 1000);
	DD_EXPECT_EQ_I64(t, 250, (int64_t)picture.width);
	DD_EXPECT_EQ_I64(t, 368, (int64_t)picture.height);
	DD_EXPECT_EQ_I64(t, 270, (int64_t)figure.width);
	DD_EXPECT_EQ_I64(t, 800 + 8 - 270, (int64_t)figure.x);
	DD_EXPECT(t, wv_test_box_of(html, "p", 1000).y < picture.y + picture.height);
	wv_set_host(prev);
}

static void layout_video_poster_frame_size(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><body><video id='v' poster='never.jpg' width='250' height='159'>"
	                            "<source src='never.webm' type='video/webm'></video></body></html>",
	                            "v", 1000);
	DD_EXPECT_EQ_I64(t, 250, (int64_t)box.width);
	DD_EXPECT_EQ_I64(t, 159, (int64_t)box.height);
	wv_set_host(prev);
}

static void layout_border_none_has_no_width(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><body><div style='width:300px'><hr id='h' style='border:none'>"
							   "<div id='d' style='border-width:5px;border-style:hidden'></div></div></body></html>";
	DD_EXPECT_EQ_I64(t, 300, (int64_t)wv_test_box_of(html, "h", 1000).width);
	DD_EXPECT_EQ_I64(t, 300, (int64_t)wv_test_box_of(html, "d", 1000).width);
	wv_set_host(prev);
}

static void layout_flow_root_keeps_clear_of_floats(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><body><div style='width:600px'>"
							   "<div style='float:right;width:200px;height:100px'></div>"
							   "<div id='h' style='display:flow-root;border-bottom:1px solid'>Heading</div>"
							   "<p id='p' style='margin:0'>After</p></div></body></html>";
	wv_pos heading = wv_test_box_of(html, "h", 1000);
	DD_EXPECT_EQ_I64(t, 400, (int64_t)heading.width);
	DD_EXPECT(t, wv_test_box_of(html, "p", 1000).y >= heading.y + heading.height);
	wv_set_host(prev);
}

static void layout_overwide_percentage_columns_fit(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	wv_sb html;
	wv_sb_init(&html, &a);
	wv_sb_adds(&html, "<html><body><div style='width:1000px'><table id='t' style='border-spacing:0'><tr>"
	                  "<th id='g' style='width:1%'>Web browsers</th>"
	                  "<td id='l' style='width:100%;padding:0'><ul>");
	for (int i = 0; i < 40; i++)
	{
		wv_sb_addf(&html, "<li>Browser%d</li>", i);
	}
	wv_sb_adds(&html, "</ul></td></tr></table></div></body></html>");

	const char* src = wv_sb_str(&html);
	wv_pos table = wv_test_box_of(src, "t", 1000);
	DD_EXPECT(t, table.width <= 1000);
	DD_EXPECT(t, wv_test_box_of(src, "g", 1000).width > 10);

	dd_arena_free(&a);
	wv_set_host(prev);
}

static void style_attribute_selectors(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><head><style>div{width:10px;height:10px}"
							   "[data-a='x y']{width:20px}[data-b~=two]{width:30px}[lang|=en]{width:40px}"
							   "[data-c=\"q\" i]{width:50px}</style></head><body>"
							   "<div id='a' data-a='x y'></div><div id='b' data-b='one two three'></div>"
							   "<div id='c' lang='en-GB'></div><div id='d' data-c='Q'></div>"
							   "<div id='e' data-b='twofold'></div></body></html>";
	DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_of(html, "a", 1000).width);
	DD_EXPECT_EQ_I64(t, 30, (int64_t)wv_test_box_of(html, "b", 1000).width);
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(html, "c", 1000).width);
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "d", 1000).width);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(html, "e", 1000).width);
	wv_set_host(prev);
}

static void style_shorthand_keeps_calc_intact(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos padded =
		wv_test_box_of("<html><head><style>#t{width:100px;height:20px;padding:calc(20px + 10px) 0}</style></head>"
	                   "<body><div id='t'></div></body></html>",
	                   "t", 1000);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)padded.width);
	DD_EXPECT_EQ_I64(t, 80, (int64_t)padded.height);

	wv_pos margined =
		wv_test_box_of("<html><head><style>#t{width:100px;height:20px;margin:calc(5px + 5px) 0}</style></head>"
	                   "<body><div id='t'></div></body></html>",
	                   "t", 1000);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)margined.width);
	DD_EXPECT_EQ_I64(t, 40, (int64_t)margined.height);
	wv_set_host(prev);
}

static void style_data_url_keeps_declaration_intact(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos box = wv_test_box_of("<html><head><style>#t{background:url(data:image/gif;base64,AA==) no-repeat;"
	                            "width:100px;height:20px}</style></head>"
	                            "<body><div id='t'></div></body></html>",
	                            "t", 1000);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)box.width);
	DD_EXPECT_EQ_I64(t, 20, (int64_t)box.height);
	wv_set_host(prev);
}

static void style_nth_child_an_plus_b(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><head><style>li{height:10px}li:nth-child(2n+1){height:40px}</style></head>"
							   "<body><ul><li id='a'></li><li id='b'></li><li id='c'></li></ul></body></html>";
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(html, "a", 1000).height);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(html, "b", 1000).height);
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(html, "c", 1000).height);

	static const char negative[] = "<html><head><style>li{height:10px}li:nth-child(-n+2){height:40px}</style></head>"
								   "<body><ul><li id='a'></li><li id='b'></li><li id='c'></li></ul></body></html>";
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(negative, "a", 1000).height);
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(negative, "b", 1000).height);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(negative, "c", 1000).height);
	wv_set_host(prev);
}

static void style_compound_media_query_both_terms(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><head><style>#t{width:100px;height:20px}"
							   "@media screen and (min-width:5000px){#t{height:400px}}</style></head>"
							   "<body><div id='t'></div></body></html>";
	DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_of(html, "t", 1000).height);
	wv_set_host(prev);
}

static void style_media_queries_layout_viewport(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><head><style>div{width:10px;height:10px}"
							   "@media screen and (min-width:640px){#wide{width:50px}}"
							   "@media screen and (max-width:calc(1120px - 1px)){#narrow{width:50px}}"
							   "</style></head><body><div id='wide'></div><div id='narrow'></div></body></html>";
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "wide", 1280).width);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(html, "narrow", 1280).width);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(html, "wide", 600).width);
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "narrow", 600).width);
	wv_set_host(prev);
}

static bool media_matches(dd_arena* a, const char* query, int width)
{
	dd_arena_mark mark = dd_arena_save(a);
	const char* html = wv_printf(a,
	                             "<html><head><style>#t{width:10px;height:10px}@media %s{#t{width:50px}}</style></head>"
	                             "<body><div id='t'></div></body></html>",
	                             query);
	bool matched = wv_test_box_of(html, "t", width).width == 50;
	dd_arena_restore(a, mark);
	return matched;
}

static void style_media_query_syntax(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	DD_EXPECT(t, media_matches(&a, "(width >= 640px)", 800));
	DD_EXPECT(t, !media_matches(&a, "(width < 640px)", 800));
	DD_EXPECT(t, media_matches(&a, "(400px <= width <= 900px)", 800));
	DD_EXPECT(t, media_matches(&a, "(min-width:640px)and (hover:hover)and (pointer:fine)", 800));
	DD_EXPECT(t, media_matches(&a, "not all and (min-width: 2000px)", 800));
	DD_EXPECT(t, media_matches(&a, "(min-width: 2000px), (max-width: 900px)", 800));
	DD_EXPECT(t, media_matches(&a, "((min-width: 2000px) or (orientation: portrait))", 800));
	DD_EXPECT(t, !media_matches(&a, "(prefers-color-scheme: dark)", 800));
	DD_EXPECT(t, !media_matches(&a, "print", 800));
	DD_EXPECT(t, !media_matches(&a, "screen and (no-such-feature: 1)", 800));
	DD_EXPECT(t, !media_matches(&a, "(min-width: 40em)", 600));
	DD_EXPECT(t, media_matches(&a, "(min-width: 30em)", 600));

	dd_arena_free(&a);
	wv_set_host(prev);
}

/* CSS drops a query it cannot read to "not all": a length in an unknown unit, without one, or in a calc() that does
   not read whole must not match as 0px would. The rest of a list still matches. */
static void style_invalid_media_query_applies_nowhere(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	DD_EXPECT(t, !media_matches(&a, "(min-width: 0foo)", 800));
	DD_EXPECT(t, !media_matches(&a, "(max-width: 99999zz)", 800));
	DD_EXPECT(t, !media_matches(&a, "(0foo < width)", 800));
	DD_EXPECT(t, !media_matches(&a, "(max-width: 900)", 800));
	DD_EXPECT(t, !media_matches(&a, "(min-width: calc(x))", 800));
	DD_EXPECT(t, !media_matches(&a, "(min-width: calc(50% + 1px))", 800));
	DD_EXPECT(t, media_matches(&a, "(min-width: 0)", 800));
	DD_EXPECT(t, media_matches(&a, "(min-width: calc(10em - 1px))", 800));
	DD_EXPECT(t, media_matches(&a, "(min-width: 0foo), (max-width: 900px)", 800));

	static const char html[] =
		"<html><head><style>#t{width:10px;height:10px}</style><style media='(min-width: 0foo)'>#t{width:50px}</style>"
		"</head><body><div id='t'></div></body></html>";
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(html, "t", 800).width);

	dd_arena_free(&a);
	wv_set_host(prev);
}

static void style_nested_media_rules(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><head><style>#t{width:10px;height:10px}"
							   "@media (min-width:500px){@media (max-width:700px){#t{width:50px}}}"
							   "</style></head><body><div id='t'></div></body></html>";
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "t", 600).width);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(html, "t", 800).width);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(html, "t", 400).width);
	wv_set_host(prev);
}

static void style_supports_applies_known(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><head><style>div{width:10px;height:10px}"
							   "@supports (mask-image:none){#mask{width:50px}}"
							   "@supports not ((-webkit-mask-image:none) or (mask-image:none)){#fallback{width:50px}}"
							   "@supports (display:flex) and (float:left){#known{width:50px}}"
							   "@supports not selector(:focus-visible){#selector{width:50px}}"
							   "</style></head><body><div id='mask'></div><div id='fallback'></div>"
							   "<div id='known'></div><div id='selector'></div></body></html>";
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "mask", 1000).width);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_of(html, "fallback", 1000).width);
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "known", 1000).width);
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "selector", 1000).width);
	wv_set_host(prev);
}

static void style_absolute_and_viewport_units(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><body><div id='pt' style='width:12pt;height:1in'></div>"
							   "<div id='vw' style='width:10vw;height:10vh'></div></body></html>";
	wv_pos pt = wv_test_box_of(html, "pt", 1000);
	DD_EXPECT_EQ_I64(t, 16, (int64_t)pt.width);
	DD_EXPECT_EQ_I64(t, 96, (int64_t)pt.height);
	wv_pos vw = wv_test_box_of(html, "vw", 1000);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)vw.width);
	DD_EXPECT_EQ_I64(t, 90, (int64_t)vw.height);
	wv_set_host(prev);
}

static void style_calc_nests_and_resolves_em(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] =
		"<html><body><div style='width:1000px'><div id='half' style='width:calc((100% - 20px) / 2)'></div>"
		"<div id='em' style='font-size:20px;width:calc(2em + 10px)'></div>"
		"<div id='size' style='font-size:calc(0.5em + 4px)'><span id='text' style='display:inline-block'>"
		"MMMM</span></div></div></body></html>";
	DD_EXPECT_EQ_I64(t, 490, (int64_t)wv_test_box_of(html, "half", 1000).width);
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "em", 1000).width);
	wv_pos small_box = wv_test_box_of(html, "text", 1000);
	wv_pos reference = wv_test_box_of("<html><body><div style='font-size:12px'><span id='text' "
	                                  "style='display:inline-block'>MMMM</span></div></body></html>",
	                                  "text", 1000);
	DD_EXPECT_EQ_I64(t, reference.width, (int64_t)small_box.width);
	wv_set_host(prev);
}

static void style_stylesheets_cascade_document_order(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_view view;
	memset(&view, 0, sizeof view);
	wv_document* doc = wv_document_create(&view, (dd_string)DD_STR("https://example.invalid/"),
	                                      (dd_string)DD_STR("<html><body><div id='t' class='a'></div></body></html>"),
	                                      (dd_string)DD_STR("text/html"));
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_doc_add_stylesheet(doc, ".a{width:20px;height:5px}", "", "", 3);
		wv_doc_add_stylesheet(doc, ".a{width:10px;height:5px}", "", "", 2);
		wv_pos client = {0, 0, 1000, 896};
		wv_document_set_client(doc, client);
		wv_document_render(doc, 1000);
		DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_width(wv_test_element_with_id(wv_document_root(doc), "t")));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* Records the stylesheets a document asks for; the test answers them. */
typedef struct import_host
{
	wv_test_host th;
	uint32_t requests[8];
	char urls[8][48];
	uint32_t count;
} import_host;

static bool import_load_resource(void* ctx, wv_document* doc, uint32_t request, wv_resource_kind kind, dd_string url)
{
	(void)doc;
	(void)kind;
	import_host* ih = (import_host*)ctx;
	if (ih->count >= 8)
	{
		return false;
	}
	const size_t n = url.len < sizeof ih->urls[0] ? url.len : sizeof ih->urls[0] - 1;
	memcpy(ih->urls[ih->count], url.p, n);
	ih->urls[ih->count][n] = 0;
	ih->requests[ih->count++] = request;
	return true;
}

typedef struct admission_case
{
	dd_test* t;
	uint8_t events[6];
	size_t count;
	uint32_t admitted;
} admission_case;

static void admission_event(admission_case* a, uint8_t event)
{
	if (DD_EXPECT(a->t, a->count < sizeof a->events))
	{
		a->events[a->count++] = event;
	}
}

static void admission_started(void* ctx, dd_string kind, dd_string url)
{
	(void)kind;
	(void)url;
	admission_event(ctx, 's');
}

static bool admission_load(void* ctx, wv_document* doc, uint32_t request, wv_resource_kind kind, dd_string url)
{
	(void)doc;
	(void)kind;
	admission_case* a = ctx;
	if (dd_string_eq(url, (dd_string)DD_STR("https://example.invalid/refuse.css")))
	{
		admission_event(a, 'r');
		return false;
	}
	DD_EXPECT_STR(a->t, "https://example.invalid/accept.css", url);
	a->admitted = request;
	admission_event(a, 'a');
	return true;
}

static void admission_finished(void* ctx, dd_string kind, dd_string url, bool ok)
{
	admission_case* a = ctx;
	DD_EXPECT_STR(a->t, "stylesheet", kind);
	DD_EXPECT_STR(a->t, ok ? "https://example.invalid/accept.css" : "https://example.invalid/refuse.css", url);
	admission_event(a, ok ? 'o' : 'f');
}

static void style_resource_admission(dd_test* t)
{
	admission_case a = {.t = t};
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	th.host.ctx = &a;
	th.host.load_resource = admission_load;
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	const wv_view view = {.ctx = &a, .resource_started = admission_started, .resource_finished = admission_finished};
	const dd_string html = DD_STR("<link rel='stylesheet' href='refuse.css'><link rel='stylesheet' href='accept.css'>");
	wv_document* doc = wv_document_create(&view, (dd_string)DD_STR("https://example.invalid/"), html,
	                                      (dd_string)DD_STR("text/html"));
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_document_render(doc, 400);
		/* Start, refuse, fail; then start, accept, and wait for the later answer. */
		DD_EXPECT_STR(t, "srfsa", dd_string_make(a.events, a.count));
		if (DD_EXPECT_EQ_U64(t, 2, doc->requests.len) && DD_EXPECT_EQ_U64(t, 1, a.admitted))
		{
			DD_EXPECT(t, doc->requests.p[0].answered && !doc->requests.p[1].answered);
			wv_document_resource_arrived(doc, a.admitted, true, dd_string_make(NULL, 0), (dd_string)DD_STR("p{}"),
			                             NULL);
			wv_document_render(doc, 400);
			DD_EXPECT_STR(t, "srfsao", dd_string_make(a.events, a.count));
			DD_EXPECT(t, doc->requests.p[0].answered && doc->requests.p[1].answered);
		}
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void style_import_ranks_before_importer(dd_test* t)
{
	import_host ih;
	memset(&ih, 0, sizeof ih);
	wv_test_host_init(&ih.th, t->alloc);
	ih.th.host.ctx = &ih;
	ih.th.host.load_resource = import_load_resource;
	const wv_host* prev = wv_current_host();
	wv_set_host(&ih.th.host);

	wv_document* doc = wv_test_create_and_render(
		"<html><head><link rel='stylesheet' href='a.css'></head><body><div id='t' class='a'></div></body></html>", 1000,
		896);
	if (DD_EXPECT(t, doc != NULL) && DD_EXPECT_EQ_U64(t, 1, ih.count))
	{
		/* a.css imports b.css, c.css for print only, and itself; its own width outranks the one it imports. Each
		   statement ends at its ';' rather than swallowing the rules after it. */
		wv_document_resource_arrived(doc, ih.requests[0], true, dd_string_make(NULL, 0),
		                             (dd_string)DD_STR("@charset \"utf-8\";\n@import 'b.css';\n@import url(\"c.css\") "
		                                               "print;\n@import url(a.css);\n.a{width:20px}"),
		                             NULL);
		if (DD_EXPECT_EQ_U64(t, 3, ih.count))
		{
			DD_EXPECT(t, strcmp(ih.urls[1], "https://example.invalid/b.css") == 0);
			DD_EXPECT(t, strcmp(ih.urls[2], "https://example.invalid/c.css") == 0);
			wv_document_resource_arrived(doc, ih.requests[1], true, dd_string_make(NULL, 0),
			                             (dd_string)DD_STR(".a{width:10px;height:7px}"), NULL);
			wv_document_resource_arrived(doc, ih.requests[2], true, dd_string_make(NULL, 0),
			                             (dd_string)DD_STR(".a{height:50px}"), NULL);
		}
		wv_document_render(doc, 1000);
		const wv_element* el = wv_test_element_with_id(wv_document_root(doc), "t");
		DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_width(el));
		const wv_box* box = el != NULL ? wv_element_box(el) : NULL;
		DD_EXPECT_EQ_I64(t, 7, box != NULL ? (int64_t)wv_box_height(box) : -1);
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* A stylesheet answered from where a redirect led resolves its own URLs against there, not where it was asked for. */
static void style_redirected_sheet_resolves_against_landed_url(dd_test* t)
{
	import_host ih;
	memset(&ih, 0, sizeof ih);
	wv_test_host_init(&ih.th, t->alloc);
	ih.th.host.ctx = &ih;
	ih.th.host.load_resource = import_load_resource;
	const wv_host* prev = wv_current_host();
	wv_set_host(&ih.th.host);

	wv_document* doc = wv_test_create_and_render(
		"<html><head><link rel='stylesheet' href='a.css'></head><body><div id='t' class='a'></div></body></html>", 1000,
		896);
	if (DD_EXPECT(t, doc != NULL) && DD_EXPECT_EQ_U64(t, 1, ih.count))
	{
		wv_document_resource_arrived(doc, ih.requests[0], true, (dd_string)DD_STR("https://cdn.invalid/css/a.css"),
		                             (dd_string)DD_STR("@import 'b.css';\n.a{width:5px;height:5px;"
		                                               "background-image:url(img/p.png)}"),
		                             NULL);
		if (DD_EXPECT_EQ_U64(t, 2, ih.count))
		{
			DD_EXPECT(t, strcmp(ih.urls[1], "https://cdn.invalid/css/b.css") == 0);
		}
		wv_document_render(doc, 1000);
		bool image_asked = false;
		for (uint32_t i = 2; i < ih.count; i++)
		{
			image_asked = image_asked || strcmp(ih.urls[i], "https://cdn.invalid/css/img/p.png") == 0;
		}
		DD_EXPECT(t, image_asked);
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* The document a.css is linked from, with a.css asked for; NULL when it was not. */
static wv_document* import_document(dd_test* t, import_host* ih)
{
	memset(ih, 0, sizeof *ih);
	wv_test_host_init(&ih->th, t->alloc);
	ih->th.host.ctx = ih;
	ih->th.host.load_resource = import_load_resource;
	wv_set_host(&ih->th.host);
	wv_document* doc = wv_test_create_and_render(
		"<html><head><link rel='stylesheet' href='a.css'></head><body><div id='t' class='a'></div></body></html>", 1000,
		896);
	if (DD_EXPECT(t, doc != NULL) && !DD_EXPECT_EQ_U64(t, 1, ih->count))
	{
		wv_document_destroy(doc);
		doc = NULL;
	}
	return doc;
}

typedef struct sheet_completion
{
	uint32_t count;
	bool ok;
} sheet_completion;

static void sheet_finished(void* ctx, dd_string kind, dd_string url, bool ok)
{
	(void)kind;
	(void)url;
	sheet_completion* f = ctx;
	f->count++;
	f->ok = ok;
}

static void style_refused_stylesheet_copy_fails(dd_test* t)
{
	const wv_host* prev = wv_current_host();
	import_host ih;
	wv_document* doc = import_document(t, &ih);
	if (doc != NULL)
	{
		sheet_completion completion = {0};
		doc->view.ctx = &completion;
		doc->view.resource_finished = sheet_finished;
		const dd_arena arena = doc->arena;
		dd_arena_init(&doc->arena, dd_slice_u8_make(NULL, 0));

		wv_document_resource_arrived(doc, ih.requests[0], true, dd_string_make(NULL, 0),
		                             (dd_string)DD_STR(".a{width:10px}"), NULL);
		DD_EXPECT_EQ_U64(t, 1, completion.count);
		DD_EXPECT(t, !completion.ok);

		doc->arena = arena;
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* A url's address runs to its own ')': a quoted one keeps a ')' it holds, and what follows is an @import's media. */
static void style_url_reads_to_its_own_close(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	DD_EXPECT_STR(t, "a).png", dd_string_cstr(wv_css_parse_url(&a, "url(\"a).png\")")));
	DD_EXPECT_STR(t, "b\").png", dd_string_cstr(wv_css_parse_url(&a, "url('b\").png')")));
	DD_EXPECT_STR(t, "c.png", dd_string_cstr(wv_css_parse_url(&a, "url( c.png )")));
	DD_EXPECT_STR(t, "d.png", dd_string_cstr(wv_css_parse_url(&a, "url( \"d.png\" )")));
	DD_EXPECT_STR(t, "", dd_string_cstr(wv_css_parse_url(&a, "url(\"e).png")));
	dd_arena_free(&a);

	const wv_host* prev = wv_current_host();
	import_host ih;
	wv_document* doc = import_document(t, &ih);
	if (doc)
	{
		wv_document_resource_arrived(doc, ih.requests[0], true, dd_string_make(NULL, 0),
		                             (dd_string)DD_STR("@import url(\"b).css\") print;\n.a{width:20px;height:5px}"),
		                             NULL);
		if (DD_EXPECT_EQ_U64(t, 2, ih.count))
		{
			DD_EXPECT_STR(t, "https://example.invalid/b).css", dd_string_cstr(ih.urls[1]));
			wv_document_resource_arrived(doc, ih.requests[1], true, dd_string_make(NULL, 0),
			                             (dd_string)DD_STR(".a{width:30px}"), NULL);
		}
		wv_document_render(doc, 1000);
		DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_width(wv_test_element_with_id(wv_document_root(doc), "t")));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* CSS ignores an @import that follows any rule but @charset, another @import or an @layer statement. */
static void style_late_import_is_ignored(dd_test* t)
{
	const wv_host* prev = wv_current_host();
	import_host ih;
	wv_document* doc = import_document(t, &ih);
	if (doc)
	{
		wv_document_resource_arrived(doc, ih.requests[0], true, dd_string_make(NULL, 0),
		                             (dd_string)DD_STR(
										 "@charset \"utf-8\";\n@layer base;\n@import 'b.css';\n"
										 ".a{width:20px}\n@import 'c.css';\n@media all{@import 'd.css';}"),
		                             NULL);
		if (DD_EXPECT_EQ_U64(t, 2, ih.count))
		{
			DD_EXPECT_STR(t, "https://example.invalid/b.css", dd_string_cstr(ih.urls[1]));
		}

		import_host other;
		wv_document* doc2 = import_document(t, &other);
		if (doc2)
		{
			wv_document_resource_arrived(doc2, other.requests[0], true, dd_string_make(NULL, 0),
			                             (dd_string)DD_STR("@font-face{font-family:x}\n@import 'b.css';"), NULL);
			DD_EXPECT_EQ_U64(t, 1, other.count);
			wv_document_destroy(doc2);
		}
		wv_set_host(&ih.th.host);
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void layout_element_restyled_inline_no_box(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_document* doc =
		wv_test_create_and_render("<html><head><style>@media (min-width:900px){h2{display:inline}}</style></head><body>"
	                              "<div id='d'><h2 id='h'>Heading</h2></div></body></html>",
	                              800, 896);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* root = wv_document_root(doc);
		DD_EXPECT(t, wv_test_box_width(wv_test_element_with_id(root, "h")) > 500);
		wv_pos c950 = {0, 0, 950, 896};
		wv_document_set_client(doc, c950);
		wv_document_render(doc, 950);
		DD_EXPECT_EQ_I64(t, 0, (int64_t)wv_test_box_width(wv_test_element_with_id(root, "h")));
		DD_EXPECT_EQ_I64(t, 950, (int64_t)wv_document_width(doc));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void style_selector_naming_before_styles_box(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] =
		"<html><head><style>.c:not(.made) th:before{float:right}</style></head><body>"
		"<table class='c' style='width:300px'><tr><th id='t'>Group</th><td id='u'>List</td></tr></table>"
		"</body></html>";
	wv_pos cell_t = wv_test_box_of(html, "t", 1000);
	wv_pos cell_u = wv_test_box_of(html, "u", 1000);
	DD_EXPECT(t, cell_t.width > 0);
	DD_EXPECT(t, cell_u.x > cell_t.x);
	wv_set_host(prev);
}

static void style_generated_content(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_document* doc = wv_test_create_and_render("<html><head><style>#a::before{content:\"[\\201C\" attr(title) '\\a0'}"
	                                             "#b::before{float:left;width:10px;height:10px}</style></head>"
	                                             "<body><p id='a' title='x'>y</p><p id='b'>z</p></body></html>",
	                                             1000, 896);
	if (DD_EXPECT(t, doc != NULL))
	{
		dd_arena a;
		dd_arena_init_growable(&a, t->alloc, 0);
		wv_element* root = wv_document_root(doc);
		wv_element* el_a = wv_test_element_with_id(root, "a");
		if (DD_EXPECT(t, el_a != NULL && wv_element_child_count(el_a) > 0))
		{
			wv_element* before = wv_element_child(el_a, 0);
			DD_EXPECT_STR(t, "::before", wv_element_tag(before));
			DD_EXPECT_STR(t, "[\xE2\x80\x9Cx\xC2\xA0", wv_element_all_text(before, &a));
		}
		wv_element* el_b = wv_test_element_with_id(root, "b");
		if (DD_EXPECT(t, el_b != NULL && wv_element_child_count(el_b) > 0))
		{
			wv_element* first = wv_element_child(el_b, 0);
			DD_EXPECT(t, !dd_string_eq(wv_element_tag(first), (dd_string)DD_STR("::before")));
		}
		dd_arena_free(&a);
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void layout_inline_box_padding_last_word_only(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><body><p><a href='#' style='padding-right:40px'><i>"
							   "<span id='a' style='display:inline-block'>one</span> "
							   "<span id='b' style='display:inline-block'>two</span>"
							   "</i></a></p></body></html>";
	wv_pos a = wv_test_box_of(html, "a", 1000);
	wv_pos b = wv_test_box_of(html, "b", 1000);
	DD_EXPECT(t, b.x - wv_pos_right(a) < 20);
	wv_set_host(prev);
}

static int narrowest_cell_width(dd_arena* a, const char* cell)
{
	dd_arena_mark mark = dd_arena_save(a);
	const char* html = wv_printf(a,
	                             "<html><body><table style='width:1px'><tr><td id='c'>%s</td></tr></table>"
	                             "</body></html>",
	                             cell);
	int w = wv_test_box_of(html, "c", 1000).width;
	dd_arena_restore(a, mark);
	return w;
}

static void layout_line_breaks_space_or_ideograph(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	DD_EXPECT(t, narrowest_cell_width(&a, "<span>bbbb</span>.") > narrowest_cell_width(&a, "<span>bbbb</span> ."));
	DD_EXPECT(t, narrowest_cell_width(&a, "<span style='white-space:nowrap'>4 June</span>") >
	                 narrowest_cell_width(&a, "4 June"));
	DD_EXPECT_EQ_I64(t, narrowest_cell_width(&a, "\xE6\x97\xA5"),
	                 (int64_t)narrowest_cell_width(&a, "\xE6\x97\xA5\xE6\x97\xA5\xE6\x97\xA5"));

	dd_arena_free(&a);
	wv_set_host(prev);
}

static void style_siblings_styled_alike_share_style(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_document* doc = wv_test_create_and_render(
		"<html><head><style>li{color:#f00;margin:2px}.x{color:#00f}</style></head><body><ul>"
		"<li id='a'>1</li><li id='b'>2</li><li id='c' class='x'>3</li><li id='d' style='margin:1px'>4</li>"
		"</ul></body></html>",
		800, 896);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* root = wv_document_root(doc);
		wv_element* a = wv_test_element_with_id(root, "a");
		wv_element* b = wv_test_element_with_id(root, "b");
		wv_element* c = wv_test_element_with_id(root, "c");
		wv_element* d = wv_test_element_with_id(root, "d");
		DD_EXPECT(t, a->css == b->css);
		DD_EXPECT(t, b->css != c->css);
		DD_EXPECT(t, c->css != d->css);
		DD_EXPECT_EQ_I64(t, 255, (int64_t)c->css->inherited.color.blue);
		DD_EXPECT_EQ_I64(t, 1, (int64_t)wv_length_calc_percent(&d->css->margins.left, 0));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void style_restyle_forgets_stopped_rules(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_document* doc = wv_test_create_and_render(
		"<html><head><style>#t{width:10px;height:10px}@media (min-width:900px){#t{width:50px}}</style>"
		"</head><body><div id='t'></div></body></html>",
		1000, 896);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* target = wv_test_element_with_id(wv_document_root(doc), "t");
		DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_width(target));
		wv_pos c800 = {0, 0, 800, 896};
		wv_document_set_client(doc, c800);
		wv_document_render(doc, 800);
		DD_EXPECT_EQ_I64(t, 10, (int64_t)wv_test_box_width(target));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void style_is_and_where_match_compound(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] =
		"<html><head><style>.a{width:10px}div:where(.a){width:50px}:is(.x,.a){height:7px}"
		"p:where(.b, .c){width:20px;height:3px;margin:0}</style></head><body><div id='t' class='a'></div>"
		"<p id='p' class='c'></p></body></html>";
	wv_pos box = wv_test_box_of(html, "t", 1000);
	DD_EXPECT_EQ_I64(t, 7, (int64_t)box.height);
	DD_EXPECT_EQ_I64(t, 10, (int64_t)box.width);
	DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_of(html, "p", 1000).width);
	wv_set_host(prev);
}

static void style_spaced_combinators_same_as_tight(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char spaced[] = "<html><head><style>p{margin:0;height:5px}div > p{height:40px}</style></head>"
								 "<body><div><p id='t'></p></div><p id='u'></p></body></html>";
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(spaced, "t", 1000).height);
	DD_EXPECT_EQ_I64(t, 5, (int64_t)wv_test_box_of(spaced, "u", 1000).height);

	static const char sibling[] = "<html><head><style>p{margin:0;height:5px}#a + p{height:40px}</style></head>"
								  "<body><p id='a'></p><p id='b'></p><p id='c'></p></body></html>";
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(sibling, "b", 1000).height);
	DD_EXPECT_EQ_I64(t, 5, (int64_t)wv_test_box_of(sibling, "c", 1000).height);
	wv_set_host(prev);
}

static void style_author_rules_outrank_ua(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_pos with_ul_ul = wv_test_box_of(
		"<html><head><style>body{margin:0}ul{margin:20px 0;padding:0}li{display:block}"
		"ul ul{margin:20px 0}</style></head><body><ul id='outer'><li>a<ul><li>b</li></ul></li></ul></body></html>",
		"outer", 1000);
	wv_pos without_ul_ul =
		wv_test_box_of("<html><head><style>body{margin:0}ul{margin:20px 0;padding:0}li{display:block}"
	                   "</style></head><body><ul id='outer'><li>a<ul><li>b</li></ul></li></ul></body></html>",
	                   "outer", 1000);
	DD_EXPECT_EQ_I64(t, with_ul_ul.height, (int64_t)without_ul_ul.height);

	wv_document* doc =
		wv_test_create_and_render("<html><head><style>a{color:#123456;text-decoration:none}</style></head>"
	                              "<body><a id='t' href='page.html'>link</a></body></html>",
	                              1000, 896);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* el = wv_test_element_with_id(wv_document_root(doc), "t");
		if (DD_EXPECT(t, el != NULL))
		{
			DD_EXPECT_EQ_I64(t, 0x12, (int64_t)el->css->inherited.color.red);
			DD_EXPECT_EQ_I64(t, 0x34, (int64_t)el->css->inherited.color.green);
			DD_EXPECT_EQ_I64(t, 0x56, (int64_t)el->css->inherited.color.blue);
			DD_EXPECT_STR(t, "none", wv_s(el->css->inherited.text_decoration));
		}
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static int font_scaled_width(dd_arena* a, const char* parent_sz, const char* own_sz)
{
	dd_arena_mark mark = dd_arena_save(a);
	const char* html =
		wv_printf(a,
	              "<html><body><div style='font-size:%s'><span id='t' style='display:inline-block;font-size:%s'>"
	              "MMMMMMMMMM</span></div></body></html>",
	              parent_sz, own_sz);
	int w = wv_test_box_of(html, "t", 1000).width;
	dd_arena_restore(a, mark);
	return w;
}

static void style_smaller_larger_scale_parent_font(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	DD_EXPECT_EQ_I64(t, font_scaled_width(&a, "30px", "25px"), (int64_t)font_scaled_width(&a, "30px", "smaller"));
	DD_EXPECT_EQ_I64(t, font_scaled_width(&a, "10px", "12px"), (int64_t)font_scaled_width(&a, "10px", "larger"));

	dd_arena_free(&a);
	wv_set_host(prev);
}

static void expect_cell_bg(dd_test* t, dd_arena* a, const char* style, const char* bgcolor, uint8_t red, uint8_t green,
                           uint8_t blue)
{
	dd_arena_mark mark = dd_arena_save(a);
	const char* html =
		wv_printf(a,
	              "<html><head><style>%s</style></head><body><table><tr><td id='t' bgcolor='%s'>x</td></tr></table>"
	              "</body></html>",
	              style, bgcolor);
	wv_document* doc = wv_test_create_and_render(html, 1000, 896);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* el = wv_test_element_with_id(wv_document_root(doc), "t");
		const wv_background* bg = el != NULL && el->layout != NULL ? wv_box_get_background(el->layout, true) : NULL;
		DD_EXPECT(t, bg != NULL);
		if (bg != NULL)
		{
			DD_EXPECT_EQ_I64(t, red, (int64_t)bg->color.red);
			DD_EXPECT_EQ_I64(t, green, (int64_t)bg->color.green);
			DD_EXPECT_EQ_I64(t, blue, (int64_t)bg->color.blue);
		}
		wv_document_destroy(doc);
	}
	dd_arena_restore(a, mark);
}

static void style_bgcolor_attribute_sets_background(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	expect_cell_bg(t, &a, "", "#ff6600", 0xff, 0x66, 0x00);
	expect_cell_bg(t, &a, "", "f6f6ef", 0xf6, 0xf6, 0xef);
	expect_cell_bg(t, &a, "#t{background-color:#000080}", "#ff6600", 0x00, 0x00, 0x80);

	dd_arena_free(&a);
	wv_set_host(prev);
}

typedef struct stand_in_image
{
	bool stand_in;
} stand_in_image;

typedef struct stand_in_arrival
{
	uint32_t request;
	bool is_svg;
} stand_in_arrival;

typedef struct stand_in_host
{
	wv_host host;
	const dd_allocator* alloc;
	stand_in_arrival arrivals[8];
	uint32_t arrival_count;
} stand_in_host;

static bool stand_in_load_resource(void* ctx, wv_document* doc, uint32_t request, wv_resource_kind kind, dd_string url)
{
	(void)doc;
	(void)kind;
	stand_in_host* sh = (stand_in_host*)ctx;
	if (sh->arrival_count >= 8)
	{
		return false;
	}
	const bool is_svg = url.len >= 4 && memcmp(url.p + url.len - 4, ".svg", 4) == 0;
	sh->arrivals[sh->arrival_count].request = request;
	sh->arrivals[sh->arrival_count].is_svg = is_svg;
	sh->arrival_count++;
	return true;
}

static wv_size stand_in_image_size(void* ctx, const wv_image* image)
{
	(void)ctx;
	(void)image;
	wv_size sz = {20, 20};
	return sz;
}

static bool stand_in_image_flag(void* ctx, const wv_image* image)
{
	(void)ctx;
	return ((const stand_in_image*)image)->stand_in;
}

static void stand_in_release_image(void* ctx, wv_image* image)
{
	stand_in_host* sh = (stand_in_host*)ctx;
	dd_free(sh->alloc, image, sizeof(stand_in_image));
}

static void stand_in_host_init(stand_in_host* sh, const dd_allocator* alloc)
{
	memset(sh, 0, sizeof *sh);
	sh->alloc = alloc;
	sh->host.ctx = sh;
	sh->host.alloc = alloc;
	sh->host.create_font = wv_test_create_font;
	sh->host.destroy_font = wv_test_destroy_font;
	sh->host.text_width = wv_test_text_width;
	sh->host.load_resource = stand_in_load_resource;
	sh->host.image_size = stand_in_image_size;
	sh->host.image_stand_in = stand_in_image_flag;
	sh->host.release_image = stand_in_release_image;
	sh->host.screen_size = wv_test_screen_size;
	sh->host.screen_dpi = wv_test_screen_dpi;
	sh->host.resolve_url = wv_test_resolve_url;
	sh->host.transcode_to_utf8 = wv_test_transcode_to_utf8;
}

static int count_images_between(const wv_test_recorder* rec, int top, int bottom)
{
	int count = 0;
	for (uint32_t i = 0; i < rec->image_count; i++)
	{
		if (rec->images[i].y >= top && rec->images[i].y < bottom)
		{
			count++;
		}
	}
	return count;
}

static void paint_stand_in_picture_no_background(dd_test* t)
{
	stand_in_host sh;
	stand_in_host_init(&sh, t->alloc);

	const wv_host* prev = wv_current_host();
	wv_set_host(&sh.host);

	wv_document* doc = wv_test_create_and_render(
		"<html><body style='margin:0'><div style='height:20px;background-image:url(icon.svg)'></div>"
		"<div style='height:20px;background-image:url(icon.png)'></div><img src='frame.svg'></body></html>",
		400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		DD_EXPECT_EQ_U64(t, 3, (uint64_t)sh.arrival_count);
		for (uint32_t i = 0; i < sh.arrival_count; i++)
		{
			stand_in_image* img = (stand_in_image*)dd_alloc(t->alloc, sizeof *img);
			if (DD_EXPECT(t, img != NULL))
			{
				img->stand_in = sh.arrivals[i].is_svg;
				wv_document_resource_arrived(doc, sh.arrivals[i].request, true, dd_string_make(NULL, 0),
				                             dd_string_make(NULL, 0), (wv_image*)img);
			}
		}
		wv_document_render(doc, 400);

		wv_test_recorder rec;
		wv_test_recorder_init(&rec);
		wv_pos client = {0, 0, 400, 300};
		wv_document_draw(doc, &rec.device, 0, 0, &client);

		DD_EXPECT_EQ_I64(t, 0, (int64_t)count_images_between(&rec, 0, 20));
		DD_EXPECT(t, count_images_between(&rec, 20, 40) > 0);
		DD_EXPECT_EQ_I64(t, 1, (int64_t)count_images_between(&rec, 40, 300));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* A page drawn at 400 by 300 into rec, its pictures, all 20 by 20, arrived or refused. */
static void draw_with_pictures(dd_test* t, const char* html, bool arrive, wv_test_recorder* rec)
{
	stand_in_host sh;
	stand_in_host_init(&sh, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&sh.host);
	wv_test_recorder_init(rec);

	wv_document* doc = wv_test_create_and_render(html, 400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		for (uint32_t i = 0; i < sh.arrival_count; i++)
		{
			stand_in_image* img = arrive ? (stand_in_image*)dd_alloc(t->alloc, sizeof *img) : NULL;
			if (img)
			{
				img->stand_in = false;
			}
			wv_document_resource_arrived(doc, sh.arrivals[i].request, img != NULL, dd_string_make(NULL, 0),
			                             dd_string_make(NULL, 0), (wv_image*)img);
		}
		wv_document_render(doc, 400);
		const wv_pos client = {0, 0, 400, 300};
		wv_document_draw(doc, &rec->device, 0, 0, &client);
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void paint_mask_is_filled_with_the_background(dd_test* t)
{
	static const char html[] = "<html><head><style>body{margin:0}.icon{width:20px;height:20px;"
							   "background-color:#ff0000;mask-image:url(menu.svg)}</style></head>"
							   "<body><div class='icon'></div></body></html>";
	wv_test_recorder rec;
	draw_with_pictures(t, html, false, &rec);
	DD_EXPECT_EQ_U64(t, 0, (uint64_t)rec.tinted_count);
	DD_EXPECT_EQ_U64(t, 0, (uint64_t)rec.fill_count);

	draw_with_pictures(t, html, true, &rec);
	DD_EXPECT_EQ_U64(t, 0, (uint64_t)rec.fill_count);
	if (DD_EXPECT_EQ_U64(t, 1, (uint64_t)rec.tinted_count))
	{
		DD_EXPECT_EQ_I64(t, 20, (int64_t)rec.tinted[0].width);
		DD_EXPECT_EQ_U64(t, 0xff, (uint64_t)rec.tints[0].red);
		DD_EXPECT_EQ_U64(t, 0, (uint64_t)rec.tints[0].green);
	}
}

static void paint_object_fit_keeps_the_shape(dd_test* t)
{
	wv_test_recorder rec;
	draw_with_pictures(
		t,
		"<html><body style='margin:0'><img src='a.png' style='display:block;width:60px;height:40px;"
		"object-fit:contain'><img src='b.png' style='display:block;width:60px;height:40px'></body></html>",
		true, &rec);
	if (DD_EXPECT_EQ_U64(t, 2, (uint64_t)rec.image_count))
	{
		DD_EXPECT_EQ_I64(t, 10, (int64_t)rec.images[0].x);
		DD_EXPECT_EQ_I64(t, 40, (int64_t)rec.images[0].width);
		DD_EXPECT_EQ_I64(t, 40, (int64_t)rec.images[0].height);
		DD_EXPECT_EQ_I64(t, 60, (int64_t)rec.images[1].width);
	}
}

static void paint_gradient_runs_between_its_stops(dd_test* t)
{
	wv_test_recorder rec;
	draw_with_pictures(t,
	                   "<html><body style='margin:0'><div style='width:20px;height:100px;"
	                   "background-image:linear-gradient(to bottom,#ff0000 0,#0000ff 50px)'></div></body></html>",
	                   true, &rec);
	if (DD_EXPECT(t, rec.fill_count > 8))
	{
		const wv_color first = rec.fill_colors[0];
		const wv_color last = rec.fill_colors[rec.fill_count - 1];
		DD_EXPECT(t, first.red > 0xe0 && first.blue < 0x20);
		DD_EXPECT(t, last.red == 0 && last.blue == 0xff);
		int area = 0;
		for (uint32_t i = 0; i < rec.fill_count; i++)
		{
			area += rec.fills[i].width * rec.fills[i].height;
			DD_EXPECT(t, rec.fills[i].y < 50 || rec.fill_colors[i].blue == 0xff);
		}
		DD_EXPECT_EQ_I64(t, 2000, (int64_t)area);
	}
}

static void paint_rounded_corners_are_cut(dd_test* t)
{
	wv_test_recorder rec;
	draw_with_pictures(t,
	                   "<html><body style='margin:0'><div style='width:100px;height:60px;border-radius:20px;"
	                   "background-color:#00ff00'></div></body></html>",
	                   true, &rec);
	int widest = 0;
	int narrowest = 1000;
	int area = 0;
	for (uint32_t i = 0; i < rec.fill_count; i++)
	{
		if (rec.fill_colors[i].alpha == 0xff)
		{
			widest = wv_max(widest, rec.fills[i].width);
			area += rec.fills[i].width * rec.fills[i].height;
			if (rec.fills[i].y == 0)
			{
				narrowest = wv_min(narrowest, rec.fills[i].width);
			}
		}
	}
	DD_EXPECT_EQ_I64(t, 100, (int64_t)widest);
	DD_EXPECT(t, narrowest < 80);
	/* A square of 40 less the circle in it is 343 pixels. */
	DD_EXPECT(t, area > 6000 - 343 - 120 && area < 6000 - 200);
}

static void paint_form_controls_show_their_text(dd_test* t)
{
	wv_test_recorder rec;
	draw_with_pictures(t,
	                   "<html><body><input value='typed'><input placeholder='hint'><input type='submit' value='Go'>"
	                   "<input type='hidden' value='secret'><input type='password' value='pw'>"
	                   "<input value='unseen' style='opacity:0'></body></html>",
	                   true, &rec);
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "typed", NULL));
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "hint", NULL));
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "Go", NULL));
	DD_EXPECT(t, !wv_test_rec_find_text(&rec, "secret", NULL));
	DD_EXPECT(t, !wv_test_rec_find_text(&rec, "pw", NULL));
	DD_EXPECT(t, !wv_test_rec_find_text(&rec, "unseen", NULL));
}

typedef struct placed_case
{
	const char* name;
	const char* html;
	wv_pos want; /* -1 for what is not checked */
} placed_case;

/* Where the element whose id is t is placed, on a page 300 pixels wide without margins. */
static void expect_placed(dd_test* t, const placed_case* cases, size_t count)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	for (size_t i = 0; i < count; i++)
	{
		char html[1024];
		(void)snprintf(html, sizeof html,
		               "<!doctype html><html><head><style>body{margin:0}td{padding:0}</style></head>"
		               "<body>%s</body></html>",
		               cases[i].html);
		const wv_pos got = wv_test_box_of(html, "t", 300);
		const wv_pos want = cases[i].want;
		const bool ok = (want.x < 0 || want.x == got.x) && (want.y < 0 || want.y == got.y) &&
		                (want.width < 0 || want.width == got.width) && (want.height < 0 || want.height == got.height);
		if (!DD_EXPECT(t, ok))
		{
			printf("  %s: at %d,%d %dx%d\n", cases[i].name, got.x, got.y, got.width, got.height);
		}
	}
	wv_set_host(prev);
}

static void style_values_and_shorthands(dd_test* t)
{
	static const placed_case cases[] = {
		{"clamp", "<div id=t style='width:clamp(50px,50%,80px);height:1px'></div>", {0, 0, 80, 1}},
		{"min and max", "<div id=t style='width:max(10px,min(40px,50%));height:1px'></div>", {0, 0, 40, 1}},
		{"shorthand from a variable",
	     "<div style='--p:1px 2px 3px 4px;padding:var(--p)'><div id=t style='height:5px'></div></div>",
	     {4, 1, 294, 5}},
		{"inset and logical sizes",
	     "<div id=t style='position:absolute;inset:10px auto auto 20px;inline-size:30px;block-size:40px'></div>",
	     {20, 10, 30, 40}},
		{"margin-inline",
	     "<div style='margin-inline:auto;width:100px'><div id=t style='height:1px'></div></div>",
	     {100, 0, 100, 1}},
		{"padding-inline",
	     "<div style='padding-inline:7px 9px'><div id=t style='height:1px'></div></div>",
	     {7, 0, 284, 1}},
		{"left and right give a width",
	     "<div id=t style='position:absolute;left:10px;right:20px;top:0;height:1px'></div>",
	     {10, 0, 270, 1}},
	};
	expect_placed(t, cases, sizeof cases / sizeof cases[0]);
}

static void layout_flex_alignment(dd_test* t)
{
	static const placed_case cases[] = {
		{"auto margin",
	     "<div style='display:flex'><div id=t style='margin-left:auto;width:50px;height:1px'></div></div>",
	     {250, 0, 50, 1}},
		{"row-reverse",
	     "<div style='display:flex;flex-direction:row-reverse'><div id=t style='width:50px;height:1px'></div>"
	     "<div style='width:60px'></div></div>",
	     {250, 0, 50, 1}},
		{"order",
	     "<div style='display:flex'><div id=t style='order:2;width:50px;height:1px'></div>"
	     "<div style='width:60px'></div></div>",
	     {60, 0, 50, 1}},
		{"column-gap",
	     "<div style='display:flex;column-gap:10px'><div style='width:60px'></div>"
	     "<div id=t style='width:50px;height:1px'></div></div>",
	     {70, 0, 50, 1}},
		{"align-items",
	     "<div style='display:flex;height:100px;align-items:center'><div id=t style='width:50px;height:20px'></div></div>",
	     {0, 40, 50, 20}},
		{"align-content",
	     "<div style='display:flex;flex-wrap:wrap;height:100px;align-content:flex-end'>"
	     "<div style='width:200px;height:20px'></div><div id=t style='width:200px;height:20px'></div></div>",
	     {0, 80, 200, 20}},
		{"column in a min-height",
	     "<div style='display:flex;flex-direction:column;min-height:100px;justify-content:flex-end'>"
	     "<div id=t style='height:20px'></div></div>",
	     {0, 80, 300, 20}},
		{"percentage of a stretched item",
	     "<div style='display:flex;height:100px'><div style='width:50px'><div id=t style='height:100%'></div></div></div>",
	     {0, 0, 50, 100}},
	};
	expect_placed(t, cases, sizeof cases / sizeof cases[0]);
}

static void layout_grid_tracks_and_alignment(dd_test* t)
{
#define CELL "<div style='height:10px'></div>"
	static const placed_case cases[] = {
		{"auto-fill",
	     "<div style='display:grid;grid-template-columns:repeat(auto-fill,90px)'>" CELL CELL CELL
	     "<div id=t style='height:10px'></div></div>",
	     {0, 10, 90, 10}},
		{"auto-fit",
	     "<div style='display:grid;grid-template-columns:repeat(auto-fit,minmax(90px,1fr))'>" CELL
	     "<div id=t style='height:10px'></div></div>",
	     {150, 0, 150, 10}},
		{"align-content and justify-content",
	     "<div style='display:grid;height:100px;grid-template-columns:50px;place-content:center end'>"
	     "<div id=t style='height:20px'></div></div>",
	     {250, 40, 50, 20}},
		{"justify-items",
	     "<div style='display:grid;justify-items:center'><div id=t style='width:100px;height:1px'></div></div>",
	     {100, 0, 100, 1}},
		{"order",
	     "<div style='display:grid'><div id=t style='order:1;height:10px'></div>" CELL "</div>",
	     {0, 10, 300, 10}},
		{"as wide as its content",
	     "<div id=t style='float:left;display:grid;grid-template-columns:repeat(2,max-content)'>"
	     "<div style='width:30px;height:5px'></div><div style='width:40px'></div></div>",
	     {0, 0, 70, 5}},
		{"a row that is full gets another column",
	     "<div style='display:grid;grid-template-columns:50px;grid-auto-columns:60px'><div style='grid-row:1'></div>"
	     "<div id=t style='grid-row:1;height:10px'></div></div>",
	     {50, 0, 60, 10}},
	};
#undef CELL
	expect_placed(t, cases, sizeof cases / sizeof cases[0]);
}

static void layout_tables_and_replaced_boxes(dd_test* t)
{
	static const placed_case cases[] = {
		{"center aligns a table",
	     "<center><table style='border-spacing:0;width:100px'><tr><td id=t>x</table></center>",
	     {100, 0, 100, 18}},
		{"center leaves its table's text alone",
	     "<center><table style='border-spacing:0;width:100px'><tr><td><svg id=t width=40 height=20></svg></table></center>",
	     {100, -1, 40, 20}},
		{"percentage columns of an auto table",
	     "<table id=t style='border-spacing:0'><tr><td style='width:50%'><div style='width:40px;height:5px'></div>"
	     "<td><div style='width:30px'></div></table>",
	     {0, 0, 80, 5}},
		{"beside a cell two rows and two columns large",
	     "<table style='border-spacing:0'><tr><td rowspan=2 colspan=2>x<td>y<tr><td id=t>z</table>",
	     {9, 18, 9, 18}},
		{"inline-block's min-width",
	     "<span id=t style='display:inline-block;min-width:100px'>x</span>",
	     {0, -1, 100, 18}},
		{"inline svg", "<svg id=t width=40 height=20></svg>", {0, -1, 40, 20}},
	};
	expect_placed(t, cases, sizeof cases / sizeof cases[0]);
}

/* What the standard makes of markup that is not where a table allows it. */
static void layout_misplaced_table_content(dd_test* t)
{
	static const placed_case cases[] = {
		{"an element goes before the table",
	     "<table><tr><td>x<tr><div id=t style='height:10px'></div></table>",
	     {0, 0, 300, 10}},
		{"the table comes after it",
	     "<table id=t><tr><td>x<tr><div style='height:10px'></div></table>",
	     {0, 10, 13, 22}},
		{"text goes before the table", "<table id=t>word<tr><td>x</table>", {0, 18, 13, 22}},
		{"a cell with no row", "<table style='border-spacing:0'><td id=t>x</table>", {0, 0, 9, 18}},
		{"a form between rows",
	     "<table style='border-spacing:0'><form><tr><td>x</form><td id=t>x</table>",
	     {9, 0, 9, 18}},
		{"a table in a table",
	     "<table style='border-spacing:0'><tr><td>x</tr><table id=t style='border-spacing:0'><tr><td>x</table>",
	     {0, 18, 9, 18}},
		{"a div that ends itself does not", "<div id='t'/><p style='margin:0;height:20px'></p>", {0, 0, 300, 20}},
	};
	expect_placed(t, cases, sizeof cases / sizeof cases[0]);
}

static void layout_fragment_finds_by_id_or_name(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_document* doc = wv_test_create_and_render(
		"<html><body style='margin:0'><div style='height:300px'></div>"
		"<h2 id='sec' style='margin:10px 0;border-top:2px solid'>Section</h2>"
		"<p><a name='old'>old style</a></p><div style='display:none'><p id='hidden'>x</p></div>"
		"</body></html>",
		1000, 896);
	if (DD_EXPECT(t, doc != NULL))
	{
		DD_EXPECT_EQ_I64(t, 310, (int64_t)wv_document_anchor_top(doc, (dd_string)DD_STR("sec")));
		DD_EXPECT(t, wv_document_anchor_top(doc, (dd_string)DD_STR("old")) > 310);
		DD_EXPECT_EQ_I64(t, -1, (int64_t)wv_document_anchor_top(doc, (dd_string)DD_STR("hidden")));
		DD_EXPECT_EQ_I64(t, -1, (int64_t)wv_document_anchor_top(doc, (dd_string)DD_STR("missing")));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void paint_list_bullet_keeps_layout_size(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_test_recorder rec;
	should_paint_html(t, "<html><body><ul style='font-size:18px'><li>item</li></ul></body></html>", &rec);
	DD_EXPECT_EQ_U64(t, 1, (uint64_t)rec.disc_count);
	if (rec.disc_count > 0)
	{
		DD_EXPECT_EQ_I64(t, 6, (int64_t)rec.discs[0].width);
		DD_EXPECT_EQ_I64(t, 6, (int64_t)rec.discs[0].height);
	}
	wv_set_host(prev);
}

static void paint_ordered_list_numbers_items(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_test_recorder rec;
	should_paint_html(t,
	                  "<html><body><ol start='3'><li>a</li><li value='10'>b</li><li>c</li></ol>"
	                  "<ol style='list-style-type:upper-roman'><li>d</li><li>e</li></ol>"
	                  "<ol style='list-style-type:lower-alpha' reversed><li>f</li><li>g</li></ol></body></html>",
	                  &rec);
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "3. ", NULL));
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "10. ", NULL));
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "11. ", NULL));
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "I. ", NULL));
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "II. ", NULL));
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "b. ", NULL));
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "a. ", NULL));
	wv_set_host(prev);
}

static void paint_display_list_replays_at_scroll(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_document* doc = wv_test_create_and_render(
		"<html><body style='margin:0'><p style='margin:0;position:fixed;top:0'>fixed</p>"
		"<div style='height:100px'></div><p style='margin:0'>flowing</p><div style='height:900px'></div>"
		"<p style='margin:0'>below</p></body></html>",
		400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_pos client = {0, 0, 400, 300};
		wv_test_recorder rec;
		wv_pos top_flowing = {0};
		wv_pos scr_flowing = {0};
		wv_pos top_fixed = {0};
		wv_pos scr_fixed = {0};

		wv_test_recorder_init(&rec);
		wv_document_draw(doc, &rec.device, 0, 0, &client);
		DD_EXPECT(t, wv_test_rec_find_text(&rec, "flowing", &top_flowing));
		DD_EXPECT(t, wv_test_rec_find_text(&rec, "fixed", &top_fixed));
		DD_EXPECT(t, !wv_test_rec_find_text(&rec, "below", NULL));

		wv_test_recorder_init(&rec);
		wv_document_draw(doc, &rec.device, 0, -40, &client);
		DD_EXPECT(t, wv_test_rec_find_text(&rec, "flowing", &scr_flowing));
		DD_EXPECT(t, wv_test_rec_find_text(&rec, "fixed", &scr_fixed));

		wv_test_recorder_init(&rec);
		wv_document_draw(doc, &rec.device, 0, -900, &client);
		DD_EXPECT(t, wv_test_rec_find_text(&rec, "below", NULL));

		DD_EXPECT_EQ_I64(t, 100, (int64_t)top_flowing.y);
		DD_EXPECT_EQ_I64(t, 60, (int64_t)scr_flowing.y);
		DD_EXPECT_EQ_I64(t, top_fixed.y, (int64_t)scr_fixed.y);
		DD_EXPECT(t, doc->display_list.items.len > 0);
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* A box is clipped by every box that clips it, and by none it is only written in; what is seen of it is what is hit. */
static void paint_clips_nest_and_positioned_boxes_escape(dd_test* t)
{
#define CLIP "<div style='overflow:hidden;width:50px;height:50px'>"
#define OUTSIDE "left:100px;top:0;width:20px;height:20px'></div>"
	static const placed_case cases[] = {
		{"nested",
	     "<div style='overflow:hidden;width:50px;height:30px'><div style='overflow:hidden;width:200px;height:200px'>"
	     "<div id=t style='width:200px;height:200px'></div></div></div>",
	     {0, 0, 50, 30}},
		{"apart",
	     CLIP "<div style='margin-left:100px;overflow:hidden;width:50px;height:50px'>"
	          "<div id=t style='width:20px;height:20px'></div></div></div>",
	     {0, 0, 0, 0}},
		{"absolute, held outside the clip",
	     CLIP "<div id=t style='position:absolute;" OUTSIDE "</div>",
	     {100, 0, 20, 20}},
		{"absolute, held by the clip",
	     "<div style='position:relative;overflow:hidden;width:50px;height:50px'>"
	     "<div id=t style='position:absolute;" OUTSIDE "</div>",
	     {0, 0, 0, 0}},
		{"absolute, held inside the clip",
	     CLIP "<div style='position:relative'><div id=t style='position:absolute;" OUTSIDE "</div></div>",
	     {0, 0, 0, 0}},
		{"absolute, one clip escaped",
	     "<div style='position:relative;overflow:hidden;width:110px;height:50px'>" CLIP
	     "<div id=t style='position:absolute;" OUTSIDE "</div></div>",
	     {100, 0, 10, 20}},
		{"relative", CLIP "<div id=t style='position:relative;" OUTSIDE "</div>", {0, 0, 0, 0}},
		{"fixed, in all of them",
	     "<div style='position:relative;overflow:hidden;width:50px;height:50px'>" CLIP
	     "<div style='position:relative'><div id=t style='position:fixed;" OUTSIDE "</div></div></div>",
	     {100, 0, 20, 20}},
		{"the body's overflow is the window's",
	     "<style>body{overflow:hidden;height:10px}</style><div id=t style='margin:20px 0 0 100px;width:20px;"
	     "height:20px'></div>",
	     {100, 0, 20, 20}},
	};
#undef OUTSIDE
#undef CLIP
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; i++)
	{
		char html[1024];
		(void)snprintf(html, sizeof html,
		               "<!doctype html><html><head><style>body{margin:0}#t{background:#010203}</style></head>"
		               "<body>%s</body></html>",
		               cases[i].html);
		wv_document* doc = wv_test_create_and_render(html, 300, 300);
		if (!DD_EXPECT(t, doc != NULL))
		{
			continue;
		}
		wv_test_recorder rec;
		wv_test_recorder_init(&rec);
		const wv_pos client = {0, 0, 300, 300};
		wv_document_draw(doc, &rec.device, 0, 0, &client);
		DD_EXPECT_EQ_U64(t, 0, rec.clip_count);
		wv_pos seen = {0};
		for (uint32_t k = 0; k < rec.fill_count && k < 32; k++)
		{
			if (rec.fill_colors[k].red == 1 && rec.fill_colors[k].blue == 3)
			{
				seen = rec.fill_seen[k];
			}
		}
		const wv_pos want = cases[i].want;
		const wv_box* at = wv_box_get_element_by_point(doc->layout_root, want.width ? want.x + 5 : 105, seen.y + 5,
		                                               want.width ? want.x + 5 : 105, seen.y + 5);
		const bool hit = at && at->element == wv_test_element_with_id(wv_document_root(doc), "t");
		if (!DD_EXPECT(t, seen.x == want.x && seen.width == want.width && seen.height == want.height) ||
		    !DD_EXPECT(t, hit == (want.width > 0)))
		{
			printf("  %s: %d,%d %dx%d, hit %d\n", cases[i].name, seen.x, seen.y, seen.width, seen.height, hit);
		}
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void paint_stops_when_a_clip_cannot_be_kept(dd_test* t)
{
	dd_arena arena;
	dd_arena_init_growable(&arena, t->alloc, 0);
	wv_display_list list = {.arena = &arena};
	const wv_pos client = {0, 0, 100, 100};
	wv_list_set_clip(&list, client, true, true);
	wv_list_draw_text(&list, "clipped", 7, 0, (wv_color){0}, client);
	wv_list_del_clip(&list);

	dd_arena scratch;
	dd_arena_init(&scratch, dd_slice_u8_make(NULL, 0));
	wv_test_recorder rec;
	wv_test_recorder_init(&rec);
	wv_renderer r = {.dc = &rec.device, .client_pos = client, .arena = &scratch};
	wv_list_replay(&list, &r, 0, 0, &client);
	DD_EXPECT(t, scratch.failed);
	DD_EXPECT_EQ_U64(t, 0, rec.text_count);
	dd_arena_free(&arena);
}

static void paint_retries_an_incomplete_display_list(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_document* doc = wv_test_create_and_render("<html><body><p>text</p></body></html>", 400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		const dd_arena paint = doc->paint;
		dd_arena_init(&doc->paint, dd_slice_u8_make(NULL, 0));

		const wv_pos client = {0, 0, 400, 300};
		wv_test_recorder rec;
		wv_test_recorder_init(&rec);
		wv_document_draw(doc, &rec.device, 0, 0, &client);
		DD_EXPECT_EQ_U64(t, 0, rec.text_count);

		doc->paint = paint;
		wv_document_draw(doc, &rec.device, 0, 0, &client);
		DD_EXPECT(t, wv_test_rec_find_text(&rec, "text", NULL));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void layout_line_keeps_glued_words_when_copy_is_refused(dd_test* t)
{
	wv_computed block_style = *wv_computed_initial();
	block_style.display = WV_DISPLAY_BLOCK;
	wv_box parent = {.css = &block_style};
	wv_box word = {.parent = &parent, .type = WV_EL_TEXT, .pos = {0, 0, 12, 10}, .css = &block_style};
	wv_box* items[] = {&word};
	wv_line_box line = {.width = 12, .items = {.p = items, .len = 1, .cap = 1}};
	word.box = &line;
	wv_box_vec tail = {0};
	dd_arena scratch;
	dd_arena_init(&scratch, dd_slice_u8_make(NULL, 0));

	DD_EXPECT(t, !wv_line_take_tail(&line, 1, &tail, &scratch));
	DD_EXPECT_EQ_U64(t, 1, line.items.len);
	DD_EXPECT_EQ_I64(t, 12, line.width);
	DD_EXPECT(t, word.box == &line);
}

static void layout_bare_less_than_is_text(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	wv_document* doc = wv_test_create_and_render("<html><body><p id='t'>a < b && c > d</p></body></html>", 800, 600);
	if (DD_EXPECT(t, doc != NULL))
	{
		const wv_element* p = wv_test_element_with_id(wv_document_root(doc), "t");
		DD_EXPECT_STR(t, "a < b && c > d", wv_s(wv_el_get_text(p, &a)));
		wv_document_destroy(doc);
	}
	dd_arena_free(&a);
	wv_set_host(prev);
}

static void layout_content_after_html_end_is_kept(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	wv_document* doc = wv_test_create_and_render("<html><body><p>one</p></body></html><p id='t'>after</p>", 800, 600);
	if (DD_EXPECT(t, doc != NULL))
	{
		DD_EXPECT_STR(t, "oneafter", wv_s(wv_el_get_text(wv_document_root(doc), &a)));
		wv_document_destroy(doc);
	}
	dd_arena_free(&a);
	wv_set_host(prev);
}

static void layout_script_end_tag_needs_delimiter(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	wv_document* doc = wv_test_create_and_render(
		"<html><body><script>var s=\"</scriptx>\";</script><p>ok</p></body></html>", 800, 600);
	if (DD_EXPECT(t, doc != NULL))
	{
		DD_EXPECT_STR(t, "ok", wv_s(wv_el_get_text(wv_document_root(doc), &a)));
		wv_document_destroy(doc);
	}
	dd_arena_free(&a);
	wv_set_host(prev);
}

static void layout_table_span_is_clamped(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	wv_document* doc = wv_test_create_and_render(
		"<html><body><table id='t'><tr><td colspan='99999999999'>c</td><td>d</td></tr></table></body></html>", 800,
		600);
	if (DD_EXPECT(t, doc != NULL))
	{
		const wv_element* table = wv_test_element_with_id(wv_document_root(doc), "t");
		DD_EXPECT_STR(t, "cd", wv_s(wv_el_get_text(table, &a)));
		const wv_table_grid* grid = wv_element_box(table)->grid;
		if (DD_EXPECT(t, grid != NULL))
		{
			DD_EXPECT(t, grid->cols_count >= 2 && grid->cols_count <= 1001);
		}
		wv_document_destroy(doc);
	}
	dd_arena_free(&a);
	wv_set_host(prev);
}

static void layout_hover_reenters_after_leave(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);
	wv_document* doc = wv_test_create_and_render(
		"<html><head><style>#t:hover{padding-left:30px}</style></head><body><div id='t'>Hover</div></body></html>", 800,
		600);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* el = wv_test_element_with_id(wv_document_root(doc), "t");
		wv_pos at = wv_box_get_placement(wv_element_box(el));
		wv_boxes redraw = {NULL, 0, 0, &a};
		DD_EXPECT(t, wv_document_mouse_over(doc, at.x + 2, at.y + 2, at.x + 2, at.y + 2, &redraw));
		DD_EXPECT(t, wv_document_mouse_leave(doc, &redraw));
		DD_EXPECT(t, wv_document_mouse_over(doc, at.x + 2, at.y + 2, at.x + 2, at.y + 2, &redraw));
		wv_document_render(doc, 800);
		DD_EXPECT_EQ_I64(t, 30, (int64_t)wv_element_box(el)->padding.left);
		wv_document_destroy(doc);
	}
	dd_arena_free(&a);
	wv_set_host(prev);
}

typedef struct refusal_log
{
	const char* expected;
	size_t count;
} refusal_log;

static void refusal_diagnostic(void* ctx, dd_string message)
{
	refusal_log* log = (refusal_log*)ctx;
	if (dd_string_eq(message, dd_string_cstr(log->expected)))
	{
		log->count++;
	}
}

/* Lays html out with the document's scratch arena refusing every allocation, as an exhausted run does, and returns
   how many times the layout said it was incomplete. */
static size_t layout_with_refused_scratch(dd_test* t, const char* html, const char* expected)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	refusal_log log = {expected, 0};
	wv_view view;
	memset(&view, 0, sizeof view);
	view.ctx = &log;
	view.diagnostic = refusal_diagnostic;
	wv_document* doc = wv_document_create(&view, (dd_string)DD_STR("https://example.invalid/"), dd_string_cstr(html),
	                                      (dd_string)DD_STR("text/html"));
	if (DD_EXPECT(t, doc != NULL))
	{
		const wv_pos client = {0, 0, 800, 600};
		wv_document_set_client(doc, client);
		const dd_arena scratch = doc->scratch;
		dd_arena_init(&doc->scratch, dd_slice_u8_make(NULL, 0));
		wv_document_render(doc, 800);
		doc->scratch = scratch;
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
	return log.count;
}

static void layout_refused_flex_items_are_reported(dd_test* t)
{
	static const char html[] = "<html><body><div style='display:flex'><div>a</div><div>b</div></div></body></html>";
	DD_EXPECT_EQ_U64(t, 1, layout_with_refused_scratch(t, html, "Flex layout is incomplete: out of memory."));
}

static void layout_refused_grid_tracks_are_reported(dd_test* t)
{
	static const char html[] =
		"<html><body><div style='display:grid;grid-template-columns:50px 50px;grid-template-areas:\"a b\"'>"
		"<div>a</div><div>b</div></div></body></html>";
	DD_EXPECT_EQ_U64(t, 1, layout_with_refused_scratch(t, html, "Grid layout is incomplete: out of memory."));
}

/* ---- Extreme values ----------------------------------------------------------------------------------------- */

static int text_draw_index(const wv_test_recorder* rec, const char* text)
{
	for (uint32_t i = 0; i < rec->text_count; i++)
	{
		if (strcmp(rec->texts[i].text, text) == 0)
		{
			return (int)i;
		}
	}
	return -1;
}

static void paint_extreme_z_index_keeps_order(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_test_recorder rec;
	should_paint_html(t,
	                  "<html><body><div style='position:relative;z-index:2147483647'>top</div>"
	                  "<div style='position:relative;z-index:2147483646'>under</div>"
	                  "<div style='position:relative;z-index:99999999999'>huge</div>"
	                  "<div style='position:relative;z-index:-99999999999'>bottom</div>"
	                  "<div style='position:relative;z-index:1'>low</div></body></html>",
	                  &rec);
	const int top = text_draw_index(&rec, "top");
	const int under = text_draw_index(&rec, "under");
	const int huge = text_draw_index(&rec, "huge");
	const int bottom = text_draw_index(&rec, "bottom");
	const int low = text_draw_index(&rec, "low");
	if (DD_EXPECT(t, top >= 0 && under >= 0 && huge >= 0 && bottom >= 0 && low >= 0))
	{
		DD_EXPECT(t, bottom < low);
		DD_EXPECT(t, low < under);
		DD_EXPECT(t, under < top);
		/* A z-index past INT_MAX is INT_MAX: tied with top, so painted after it in document order. */
		DD_EXPECT(t, top < huge);
	}
	wv_set_host(prev);
}

static void paint_ordered_list_saturates_at_int_max(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	wv_test_recorder rec;
	should_paint_html(t,
	                  "<html><body><ol start='2147483647'><li>a</li><li>b</li><li>c</li></ol>"
	                  "<ol start='99999999999'><li>d</li></ol>"
	                  "<ol><li value='2147483647'>e</li><li>f</li></ol>"
	                  "<ol reversed start='-2147483648'><li>g</li><li>h</li></ol></body></html>",
	                  &rec);
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "2147483647. ", NULL));
	wv_set_host(prev);
}

static void layout_huge_lengths_stay_finite(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	/* 38 digits: far past any int, and past a float's range when multiplied. */
	static const char* const ids[] = {"a", "b", "c", "d", "e", "f"};
	static const char html[] =
		"<html><body><div id='a' style='width:99999999999999999999999999999999999999px;height:99999999999999999999999999999999999999px'></div>"
		"<div id='b' style='width:99999999999999999999999999999999999999px;padding-left:99999999999999999999999999999999999999px'></div>"
		"<div id='c' style='width:calc(99999999999999999999999999999999999999px * 99999999999999999999999999999999999999);height:5px'></div>"
		"<div id='d' style='width:99999999999999999999999999999999999999%;line-height:99999999999999999999999999999999999999;font-size:99999999999999999999999999999999999999px'>x</div>"
		"<div id='e' style='margin-left:-99999999999999999999999999999999999999px;height:5px'></div>"
		"<div id='f' style='width:calc(100% - 99999999999999999999999999999999999999px);height:5px'></div></body></html>";
	for (size_t i = 0; i < sizeof ids / sizeof ids[0]; i++)
	{
		const wv_pos box = wv_test_box_of(html, ids[i], 400);
		DD_EXPECT(t, box.width >= 0 && box.width <= WV_MAX_PX * 4);
		DD_EXPECT(t, box.height >= 0);
	}
	wv_set_host(prev);
}

static void layout_huge_flex_shrink_stays_finite(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char html[] = "<html><body style='margin:0'><div style='display:flex;width:100px'>"
							   "<div id='a' style='flex-shrink:1e38;width:200px;min-width:0'></div>"
							   "<div id='b' style='flex-shrink:3e38;width:200px;min-width:0'></div>"
							   "<div id='c' style='flex-grow:3e38;flex-shrink:-1;width:10px;min-width:0'></div>"
							   "</div></body></html>";
	const wv_pos a = wv_test_box_of(html, "a", 400);
	const wv_pos b = wv_test_box_of(html, "b", 400);
	const wv_pos c = wv_test_box_of(html, "c", 400);
	DD_EXPECT(t, a.width >= 0 && a.width <= 200);
	DD_EXPECT(t, b.width >= 0 && b.width <= 200);
	DD_EXPECT(t, c.width >= 0 && c.width <= 400);
	wv_set_host(prev);
}

static int element_depth(wv_element* el)
{
	int depth = 0;
	while (el != NULL && wv_element_child_count(el) != 0)
	{
		el = wv_element_child(el, wv_element_child_count(el) - 1);
		depth++;
	}
	return depth;
}

/* A legal page nested far deeper than any style, layout or paint walk could recurse is capped as it is parsed. */
static void layout_deep_nesting_is_capped(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	static const char* const opens[] = {"<div>",
	                                    "<span>",
	                                    "<ul><li>",
	                                    "<div style='display:flex'>",
	                                    "<b><i>",
	                                    "<table><tr><td>",
	                                    "<span><div>",
	                                    "<div style='float:left'>",
	                                    "<div style='position:relative'>"};
	/* Thousands of levels: dozens of times what a thread's stack would hold without the cap. */
	const size_t target = (size_t)64 * 1024;
	for (size_t k = 0; k < sizeof opens / sizeof opens[0]; k++)
	{
		const size_t open_len = strlen(opens[k]);
		const size_t count = target / open_len;
		char* html = (char*)dd_alloc(t->alloc, count * open_len + 2);
		if (!DD_EXPECT(t, html != NULL))
		{
			break;
		}
		for (size_t i = 0; i < count; i++)
		{
			memcpy(html + i * open_len, opens[k], open_len);
		}
		html[count * open_len] = 'x';
		html[count * open_len + 1] = 0;
		wv_document* doc = wv_test_create_and_render(html, 400, 300);
		if (DD_EXPECT(t, doc != NULL))
		{
			wv_test_recorder rec;
			wv_test_recorder_init(&rec);
			wv_pos client = {0, 0, 400, 300};
			wv_document_draw(doc, &rec.device, 0, 0, &client);
			DD_EXPECT(t, element_depth(wv_document_root(doc)) <= WV_MAX_TREE_DEPTH + 1);
			wv_document_destroy(doc);
		}
		dd_free(t->alloc, html, count * open_len + 2);
	}
	wv_set_host(prev);
}

static void paint_background_tiles_at_requested_size_inside_clip(dd_test* t)
{
	dd_arena scratch;
	dd_arena_init_growable(&scratch, t->alloc, 0);
	wv_test_recorder rec;
	wv_test_recorder_init(&rec);
	wv_renderer r = {.dc = &rec.device, .client_pos = {0, 0, 400, 300}, .arena = &scratch};

	/* The device never looks at the image: any pointer stands for one whose own size is not 10 by 10. */
	static const int stand_in = 0;
	wv_background_paint bg;
	memset(&bg, 0, sizeof bg);
	bg.image = (const wv_image*)(const void*)&stand_in;
	bg.repeat = WV_BACKGROUND_REPEAT_REPEAT;
	bg.border_box = (wv_pos){0, 0, 50, 40};
	bg.clip_box = (wv_pos){0, 0, 30, 20};
	bg.image_size = (wv_size){10, 10};
	bg.position_x = 5;
	bg.position_y = 5;
	wv_renderer_draw_background(&r, &bg);
	/* Columns at -5, 5, 15, 25 and rows at -5, 5, 15 cover the clip box, and nothing of the border box past it. */
	DD_EXPECT_EQ_U64(t, 12, rec.image_count);
	for (uint32_t i = 0; i < rec.image_count; i++)
	{
		DD_EXPECT_EQ_I64(t, 10, (int64_t)rec.images[i].width);
		DD_EXPECT_EQ_I64(t, 10, (int64_t)rec.images[i].height);
		DD_EXPECT(t, rec.images[i].x < 30 && rec.images[i].y < 20);
		DD_EXPECT(t, rec.images[i].x + 10 > 0 && rec.images[i].y + 10 > 0);
	}

	wv_test_recorder_init(&rec);
	r.dc = &rec.device;
	const wv_pos visible = {0, 0, 12, 12};
	r.visible = &visible;
	wv_renderer_draw_background(&r, &bg);
	DD_EXPECT_EQ_U64(t, 4, rec.image_count);

	wv_test_recorder_init(&rec);
	r.dc = &rec.device;
	r.visible = NULL;
	bg.repeat = WV_BACKGROUND_REPEAT_NO_REPEAT;
	bg.image_size = (wv_size){7, 3};
	wv_renderer_draw_background(&r, &bg);
	if (DD_EXPECT_EQ_U64(t, 1, rec.image_count))
	{
		DD_EXPECT_EQ_I64(t, 5, (int64_t)rec.images[0].x);
		DD_EXPECT_EQ_I64(t, 7, (int64_t)rec.images[0].width);
		DD_EXPECT_EQ_I64(t, 3, (int64_t)rec.images[0].height);
	}

	wv_test_recorder_init(&rec);
	r.dc = &rec.device;
	bg.repeat = WV_BACKGROUND_REPEAT_REPEAT_X;
	bg.image_size = (wv_size){1, 1};
	bg.clip_box = (wv_pos){0, 0, 1000000, 1000000};
	wv_renderer_draw_background(&r, &bg);
	DD_EXPECT_EQ_U64(t, 32, rec.image_count);
	dd_arena_free(&scratch);
}

/* A column flex container stacks its items in its height, and an auto-height one sums them, padding included. */
static void layout_column_flex_stacks_in_its_height(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	static const char html[] =
		"<html><body style='margin:0'>"
		"<div id='col' style='display:flex;flex-direction:column;height:300px'>"
		"<div id='a' style='height:50px'>A</div><div id='b' style='height:50px'>B</div><div id='c'>C</div></div>"
		"<div id='auto' style='display:flex;flex-direction:column'>"
		"<div id='d' style='height:40px'>D</div><div id='e' style='height:40px;padding:10px'>E</div></div>"
		"</body></html>";
	DD_EXPECT_EQ_I64(t, 50, (int64_t)wv_test_box_of(html, "b", 400).y);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)wv_test_box_of(html, "c", 400).y);
	DD_EXPECT_EQ_I64(t, 300, (int64_t)wv_test_box_of(html, "col", 400).height);
	DD_EXPECT_EQ_I64(t, 340, (int64_t)wv_test_box_of(html, "e", 400).y);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)wv_test_box_of(html, "auto", 400).height);
	wv_set_host(prev);
}

/* A column too short for its items shrinks none below its content or its min-height, whatever height it asks for; an
   item that clips, that is empty or that says min-height:0 still shrinks. */
static void layout_column_flex_keeps_minimum_heights(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	static const char html[] = "<html><body style='margin:0'>"
							   "<div style='display:flex;flex-direction:column;height:100px'>"
							   "<div id='a'><div style='height:80px'></div></div>"
							   "<div id='b' style='overflow:hidden'><div style='height:80px'></div></div></div>"
							   "<div style='display:flex;flex-direction:column;height:100px'>"
							   "<div id='c' style='height:80px;min-height:70px;padding:5px'></div>"
							   "<div id='d' style='height:80px'></div></div>"
							   "<div style='display:flex;flex-direction:column;height:60px'>"
							   "<div id='e' style='flex-basis:50px'><div style='height:40px'></div></div>"
							   "<div id='f' style='height:50px'></div></div>"
							   "<div style='display:flex;flex-direction:column;height:60px'>"
							   "<div id='g' style='min-height:0'><div style='height:80px'></div></div></div>"
							   "<div style='display:flex;flex-direction:column;height:60px'>"
							   "<div id='h' style='height:80px;padding:5px'><div style='height:30px'></div></div>"
							   "<div id='i' style='height:80px'><div style='height:90px'></div></div></div>"
							   "<div style='display:flex;flex-direction:column;height:20px'>"
							   "<div id='j' style='height:80px;display:flex'><div><div style='height:30px'></div></div>"
							   "</div></div>"
							   "<div style='display:flex;width:400px'>"
							   "<div id='k' style='width:200px;padding:0 100px'></div>"
							   "<div id='l' style='width:200px'></div></div>"
							   "</body></html>";
	DD_EXPECT_EQ_I64(t, 80, (int64_t)wv_test_box_of(html, "a", 400).height);
	DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_of(html, "b", 400).height);
	DD_EXPECT_EQ_I64(t, 80, (int64_t)wv_test_box_of(html, "c", 400).height);
	DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_of(html, "d", 400).height);
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(html, "e", 400).height);
	DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_of(html, "f", 400).height);
	DD_EXPECT_EQ_I64(t, 60, (int64_t)wv_test_box_of(html, "g", 400).height);
	DD_EXPECT_EQ_I64(t, 40, (int64_t)wv_test_box_of(html, "h", 400).height);
	DD_EXPECT_EQ_I64(t, 80, (int64_t)wv_test_box_of(html, "i", 400).height);
	DD_EXPECT_EQ_I64(t, 30, (int64_t)wv_test_box_of(html, "j", 400).height);
	/* The edges take no part in the shrinking: both contents lose as much. */
	DD_EXPECT_EQ_I64(t, 300, (int64_t)wv_test_box_of(html, "k", 400).width);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)wv_test_box_of(html, "l", 400).width);
	wv_set_host(prev);
}

/* Text straight after a void element of the head begins the body, as other text does. */
static void layout_text_after_a_void_head_element_is_body_text(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	wv_test_recorder rec;
	should_paint_html(t, "<html><head><meta name='x'>seen</html>", &rec);
	DD_EXPECT(t, wv_test_rec_find_text(&rec, "seen", NULL));
	wv_set_host(prev);
}

/* box-sizing: border-box counts the edges in a height and a percentage size; a content-box height does not. */
static void layout_border_box_sizes_include_edges(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	static const char html[] =
		"<html><body style='margin:0'>"
		"<div id='bb' style='height:100px;padding:10px;border:5px solid;box-sizing:border-box'></div>"
		"<div id='cb' style='height:100px;padding:10px;border:5px solid'></div>"
		"<div id='rel' style='position:relative;width:400px;height:200px'>"
		"<div id='pw' style='position:absolute;left:0;top:0;width:50%;padding:10px;border:5px solid;"
		"box-sizing:border-box'>x</div>"
		"<div id='ph' style='position:absolute;left:0;top:100px;width:100px;height:50%;padding:10px;"
		"box-sizing:border-box'></div></div></body></html>";
	DD_EXPECT_EQ_I64(t, 100, (int64_t)wv_test_box_of(html, "bb", 400).height);
	DD_EXPECT_EQ_I64(t, 130, (int64_t)wv_test_box_of(html, "cb", 400).height);
	DD_EXPECT_EQ_I64(t, 200, (int64_t)wv_test_box_of(html, "pw", 400).width);
	DD_EXPECT_EQ_I64(t, 100, (int64_t)wv_test_box_of(html, "ph", 400).height);
	wv_set_host(prev);
}

/* A percentage max-height of a box in a containing block whose height is not definite constrains nothing, and one
   against a definite height is taken of it. */
static void layout_percent_max_height_needs_a_definite_parent(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	static const char html[] =
		"<html><body style='margin:0'>"
		"<div id='m' style='max-height:50%'><div style='height:100px'></div></div>"
		"<div id='fp' style='height:100px'><div id='dp' style='max-height:20%;height:200px'></div></div>"
		"</body></html>";
	DD_EXPECT_EQ_I64(t, 100, (int64_t)wv_test_box_of(html, "m", 400).height);
	DD_EXPECT_EQ_I64(t, 20, (int64_t)wv_test_box_of(html, "dp", 400).height);
	wv_set_host(prev);
}

/* A start tag for a block-level element closes an open p in button scope, whatever inline elements lie in it. */
static void layout_paragraph_closes_across_inline_elements(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	wv_document* doc = wv_test_create_and_render(
		"<html><body><p id='p1'><span id='s'>a<p id='p2'>b</p></span><div id='d'>x</div></body></html>", 400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* root = wv_document_root(doc);
		wv_element* p1 = wv_test_element_with_id(root, "p1");
		wv_element* p2 = wv_test_element_with_id(root, "p2");
		DD_EXPECT(t, p1 != NULL && p2 != NULL && wv_element_parent(p2) == wv_element_parent(p1));
		DD_EXPECT_STR(t, "body", wv_element_tag(wv_element_parent(p2)));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* A second body start tag adds its attributes to the one body, and does not nest a body inside it. */
static void layout_second_body_merges_into_the_first(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	wv_document* doc = wv_test_create_and_render(
		"<html><body><div id='d1'>1</div><body class='c' id='b2'><div id='d2'>2</div></body></html>", 400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* root = wv_document_root(doc);
		wv_element* body = wv_test_element_with_id(root, "b2");
		DD_EXPECT(t, body != NULL && wv_element_parent(body) == root);
		if (body != NULL)
		{
			DD_EXPECT_STR(t, "c", wv_element_attr(body, "class"));
			DD_EXPECT(t, wv_element_parent(wv_test_element_with_id(root, "d2")) == body);
		}
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* Content that is not head content ends an open head, so the content is in a body; a head after the body is ignored. */
static void layout_head_ends_at_content(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	wv_document* doc =
		wv_test_create_and_render("<html><title>t</title><div id='d0'>a</div><head id='h2'><p id='p3'>z</p>", 400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		wv_element* root = wv_document_root(doc);
		wv_element* d0 = wv_test_element_with_id(root, "d0");
		DD_EXPECT(t, d0 != NULL && wv_element_parent(d0) != NULL);
		if (d0 != NULL)
		{
			DD_EXPECT_STR(t, "body", wv_element_tag(wv_element_parent(d0)));
		}
		DD_EXPECT(t, wv_test_element_with_id(root, "h2") == NULL);
		wv_element* p3 = wv_test_element_with_id(root, "p3");
		DD_EXPECT(t, p3 != NULL && d0 != NULL && wv_element_parent(p3) == wv_element_parent(d0));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* The markup that leaves its end tags out: each child's parent is the element with this id. */
static void layout_omitted_end_tags(dd_test* t)
{
	static const struct
	{
		const char* html;
		const char* child;
		const char* parent;
	} cases[] = {
		{"<table><tr id=r><td id=a><b>1<td id=c>2</table>", "c", "r"},
		{"<table id=t><tbody id=b><tr><td><i>1<tr id=c><td>2</table>", "c", "b"},
		{"<table id=t><thead><tr><th>1<tbody id=c><tr><td>2</table>", "c", "t"},
		{"<ul id=u><li><b>1<li id=c>2</ul>", "c", "u"},
		{"<dl id=d><dt><b>1<dd id=c>2</dl>", "c", "d"},
		/* An inner list or table is its own scope. */
		{"<ul><li id=o>1<ul><li>2</ul><p id=c>3</ul>", "c", "o"},
		{"<table><tr><td id=o><table><tr><td>1</table><p id=c>2</table>", "c", "o"},
		/* An end tag with nothing of its own open in the cell does not end the cell. */
		{"<div><table><tr><td id=o>1</div><p id=c>2</table></div>", "c", "o"},
	};
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
	{
		wv_document* doc = wv_test_create_and_render(cases[i].html, 400, 300);
		if (!DD_EXPECT(t, doc != NULL))
		{
			continue;
		}
		wv_element* c = wv_test_element_with_id(wv_document_root(doc), cases[i].child);
		if (DD_EXPECT(t, c != NULL))
		{
			DD_EXPECT_STR(t, cases[i].parent, wv_element_attr(wv_element_parent(c), "id"));
		}
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

static void layout_first_of_repeated_attributes_wins(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	wv_document* doc = wv_test_create_and_render("<p id='x' class='a' class='b'>1</p>", 400, 300);
	if (DD_EXPECT(t, doc != NULL))
	{
		DD_EXPECT_STR(t, "a", wv_element_attr(wv_test_element_with_id(wv_document_root(doc), "x"), "class"));
		wv_document_destroy(doc);
	}
	wv_set_host(prev);
}

/* ":root" is the html element and nothing inside it, and it has no place among siblings. */
static void style_root_is_the_document_element(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	DD_EXPECT_EQ_I64(
		t, 70,
		wv_test_box_of("<html><head><style>body{margin:0}#x{width:40px}:root #x{width:70px}"
	                   ":root:first-child #x{width:90px}</style></head><body><p id='x'>1</p></body></html>",
	                   "x", 600)
			.width);
	DD_EXPECT_EQ_I64(t, 40,
	                 wv_test_box_of("<html><head><style>body{margin:0}#x{width:40px}body:root #x{width:70px}"
	                                "</style></head><body><p id='x'>1</p></body></html>",
	                                "x", 600)
	                     .width);
	wv_set_host(prev);
}

static void style_nth_child_extremes(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	DD_EXPECT_EQ_I64(t, 40,
	                 wv_test_box_of("<style>#x{width:40px}#x:nth-child(-1n-2147483648){width:50px}"
	                                "#x:nth-child(-2147483648n-2147483648){width:60px}</style><p id='x'>1</p>",
	                                "x", 600)
	                     .width);
	wv_set_host(prev);
}

/* A brace, a quote or a comment's start inside a string or an unquoted url() is part of it. */
static void style_braces_in_strings_and_urls(dd_test* t)
{
	static const char* const sheets[] = {
		"#y::before{content:'}'}#x{width:70px}",
		"#y::before{content:'\\'}'}#x{width:70px}",
		"#y{background:url(a}b.png)}#x{width:70px}",
		"#y{background:url(//e.test/*/a.png)}#x{width:70px}",
		"@media all{#y::before{content:'}'}#x{width:70px}}",
		/* A url that the sheet ends in: nothing past its end is read. */
		"#x{width:70px}@media all{#y{background:url(",
		"#x{width:70px}/**/#y{background:url( ",
	};
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	for (size_t i = 0; i < sizeof sheets / sizeof sheets[0]; ++i)
	{
		char html[256];
		(void)snprintf(html, sizeof html, "<style>%s</style><p id='x'>1</p>", sheets[i]);
		DD_EXPECT_EQ_I64(t, 70, wv_test_box_of(html, "x", 600).width);
	}
	wv_set_host(prev);
}

/* Rules, conditions and selectors nested past their limits are dropped, and the rules after them still apply. */
static void style_deep_nesting_is_refused(dd_test* t)
{
	static const struct
	{
		const char* before;
		const char* open;
		const char* middle;
		const char* close;
		const char* after;
	} cases[] = {
		{"", "@media all{", "#x{width:50px}", "}", ""},
		{"@media ", "(", "all", ")", "{#x{width:50px}}"},
		{"@supports ", "(", "color:red", ")", "{#x{width:50px}}"},
		{"", ":not(", "#x", ")", "{color:red}"},
		{"", "p ", "#x", "", "{width:50px}"},
	};
	enum
	{
		depth = 20000
	};
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
	{
		dd_arena a;
		dd_arena_init_growable(&a, t->alloc, 0);
		wv_sb html;
		wv_sb_init(&html, &a);
		wv_sb_adds(&html, "<style>#x{width:40px;margin:0}");
		wv_sb_adds(&html, cases[i].before);
		for (int d = 0; d < depth; ++d)
		{
			wv_sb_adds(&html, cases[i].open);
		}
		wv_sb_adds(&html, cases[i].middle);
		for (int d = 0; d < depth; ++d)
		{
			wv_sb_adds(&html, cases[i].close);
		}
		wv_sb_adds(&html, cases[i].after);
		wv_sb_adds(&html, "#x{height:30px}</style><p id='x'>1</p>");
		const wv_pos x = wv_test_box_of(wv_sb_str(&html), "x", 600);
		DD_EXPECT_EQ_I64(t, 40, x.width);
		DD_EXPECT_EQ_I64(t, 30, x.height);
		dd_arena_free(&a);
	}
	wv_set_host(prev);
}

/* A grid has at most 1000 tracks a side, wherever its lines, spans and repeats would put them, and the gaps between
   them add up to a length. */
static void layout_huge_grids_are_bounded(dd_test* t)
{
	static const char* const grids[] = {
		"<div style='display:grid;grid-gap:16777216px'><p style='grid-row:2147483647'>1</p><p>2</p></div>",
		"<div style='display:grid'><p style='grid-column:-2147483648/2147483647'>1</p></div>",
		"<div style='display:grid;grid-template-columns:repeat(100000,1px)'><p>1</p></div>",
		"<div style='display:grid;grid-template-columns:repeat(1000,repeat(1000,repeat(1000,1px)))'><p>1</p></div>",
		"<div style='display:grid;gap:16777216px'><p style='grid-row:span 1000;grid-column:span 1000'>1</p></div>",
		"<table style='border-spacing:16777216px'><tr><td colspan=1000>1<tr><td>2<tr><td rowspan=1000>3</table>",
	};
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	for (size_t i = 0; i < sizeof grids / sizeof grids[0]; ++i)
	{
		wv_document* doc = wv_test_create_and_render(grids[i], 800, 600);
		if (DD_EXPECT(t, doc != NULL))
		{
			const int h = wv_document_height(doc);
			DD_EXPECT(t, h >= 0 && h <= 2 * WV_MAX_PX);
			wv_document_destroy(doc);
		}
	}
	wv_set_host(prev);
}

/* Rows that each span 1000 columns ask for far more cells than they are written with. */
static void layout_spans_make_a_bounded_table(dd_test* t)
{
	enum
	{
		ROWS = 3000
	};
	static const char row[] = "<tr><td colspan=1000>x";
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	const size_t size = 16 + ROWS * (sizeof row - 1);
	char* html = (char*)dd_alloc(t->alloc, size);
	if (DD_EXPECT(t, html != NULL))
	{
		size_t len = (size_t)snprintf(html, size, "<table>");
		for (int i = 0; i < ROWS; i++)
		{
			memcpy(html + len, row, sizeof row);
			len += sizeof row - 1;
		}
		wv_document* doc = wv_test_create_and_render(html, 800, 600);
		if (DD_EXPECT(t, doc != NULL))
		{
			DD_EXPECT(t, doc->empty_cells <= 1000000);
			DD_EXPECT(t, wv_document_height(doc) >= ROWS * 18);
			wv_document_destroy(doc);
		}
		dd_free(t->alloc, html, size);
	}
	wv_set_host(prev);
}

/* Bare text in a flex or grid container is an item: one a run, however many its words, with its height counted. */
static void layout_text_in_flex_and_grid_is_an_item(dd_test* t)
{
	static const struct
	{
		const char* content;
		int lines;
	} cases[] = {
		{"one two", 1},
		{" one two <p style='margin:0'>three</p> ", 2},
		{" one <i style='display:none'>-</i> two ", 1},
		{" <p style='margin:0'>one</p> \n <p style='margin:0'>two</p> ", 2},
	};
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);
	const int line = wv_test_box_of("<div id='x'>one</div>", "x", 600).height;
	DD_EXPECT(t, line > 0);
	for (size_t i = 0; i < sizeof cases / sizeof cases[0]; ++i)
	{
		char html[256];
		(void)snprintf(html, sizeof html, "<div id='x' style='display:grid'>%s</div>", cases[i].content);
		DD_EXPECT_EQ_I64(t, (int64_t)cases[i].lines * line, wv_test_box_of(html, "x", 600).height);
		(void)snprintf(html, sizeof html, "<div id='x' style='display:flex'>%s</div>", cases[i].content);
		DD_EXPECT_EQ_I64(t, line, wv_test_box_of(html, "x", 600).height);
		(void)snprintf(html, sizeof html, "<div id='x' style='display:flex;flex-direction:column'>%s</div>",
		               cases[i].content);
		DD_EXPECT_EQ_I64(t, (int64_t)cases[i].lines * line, wv_test_box_of(html, "x", 600).height);
	}
	/* The gap falls between items, not between the words of one. */
	const int words = wv_test_box_of("<div id='x' style='float:left'>one two</div>", "x", 600).width;
	const char* gap =
		"<body style='margin:0'><div style='display:flex;gap:50px'>one two<p id='x' style='margin:0'>three</p></div>";
	DD_EXPECT_EQ_I64(t, (int64_t)words + 50, wv_test_box_of(gap, "x", 600).x);
	wv_set_host(prev);
}

static const dd_test_case layout_cases[] = {
	{"extreme_z_index_keeps_order", paint_extreme_z_index_keeps_order},
	{"ordered_list_saturates_at_int_max", paint_ordered_list_saturates_at_int_max},
	{"huge_lengths_stay_finite", layout_huge_lengths_stay_finite},
	{"huge_flex_shrink_stays_finite", layout_huge_flex_shrink_stays_finite},
	{"deep_nesting_is_capped", layout_deep_nesting_is_capped},
	{"background_tiles_at_requested_size_inside_clip", paint_background_tiles_at_requested_size_inside_clip},
	{"repeated_render_is_stable", layout_repeated_render_is_stable},
	{"wikipedia_main_page", layout_wikipedia_main_page},
	{"wikipedia_web_browser", layout_wikipedia_web_browser},
	{"wikipedia_comparison_table", layout_wikipedia_comparison_table},
	{"bbc_news", layout_bbc_news},
	{"wikipedia_potato_styled", layout_wikipedia_potato_styled},
	{"wikipedia_alan_turing_styled", layout_wikipedia_alan_turing_styled},
	{"class_selector_first_layout", style_class_selector_first_layout},
	{"id_selector_first_layout", style_id_selector_first_layout},
	{"calc_max_width_constrains", style_calc_max_width_constrains},
	{"calc_max_width_above_available", style_calc_max_width_above_available},
	{"grid_items_blockified", style_grid_items_blockified},
	{"grid_named_areas", layout_grid_named_areas},
	{"grid_auto_places_fr_min_content", layout_grid_auto_places_fr_min_content},
	{"flex_auto_basis_intrinsic_width", layout_flex_auto_basis_intrinsic_width},
	{"nested_flex_intrinsic_width", layout_nested_flex_intrinsic_width},
	{"flex_ignores_formatting_whitespace", layout_flex_ignores_formatting_whitespace},
	{"table_cells_outside_table", layout_table_cells_outside_table},
	{"caption_outside_table", layout_caption_outside_table},
	{"restyle_lays_out_changed_only", layout_restyle_lays_out_changed_only},
	{"margin_collapsed_through_box", layout_margin_collapsed_through_box},
	{"caption_keeps_floats", layout_caption_keeps_floats},
	{"display_contents_children", layout_display_contents_children},
	{"flex_shrink_auto_min", layout_flex_shrink_auto_min},
	{"flex_cross_size_padding_once", layout_flex_cross_size_padding_once},
	{"font_inherit_line_height", style_font_inherit_line_height},
	{"padded_input_flex_line_height", layout_padded_input_flex_line_height},
	{"flex_item_content_width_edges_once", layout_flex_item_content_width_edges_once},
	{"percentage_flex_basis_wrapping", layout_percentage_flex_basis_wrapping},
	{"flex_item_contains_child_margins", layout_flex_item_contains_child_margins},
	{"bordered_sibling_margins_collapse", layout_bordered_sibling_margins_collapse},
	{"image_css_size_without_bitmap", layout_image_css_size_without_bitmap},
	{"floated_thumbnail_picture_width", layout_floated_thumbnail_picture_width},
	{"video_poster_frame_size", layout_video_poster_frame_size},
	{"border_none_has_no_width", layout_border_none_has_no_width},
	{"flow_root_keeps_clear_of_floats", layout_flow_root_keeps_clear_of_floats},
	{"overwide_percentage_columns_fit", layout_overwide_percentage_columns_fit},
	{"attribute_selectors", style_attribute_selectors},
	{"shorthand_keeps_calc_intact", style_shorthand_keeps_calc_intact},
	{"data_url_keeps_declaration_intact", style_data_url_keeps_declaration_intact},
	{"nth_child_an_plus_b", style_nth_child_an_plus_b},
	{"compound_media_query_both_terms", style_compound_media_query_both_terms},
	{"media_queries_layout_viewport", style_media_queries_layout_viewport},
	{"media_query_syntax", style_media_query_syntax},
	{"invalid_media_query_applies_nowhere", style_invalid_media_query_applies_nowhere},
	{"nested_media_rules", style_nested_media_rules},
	{"supports_applies_known", style_supports_applies_known},
	{"absolute_and_viewport_units", style_absolute_and_viewport_units},
	{"calc_nests_and_resolves_em", style_calc_nests_and_resolves_em},
	{"stylesheets_cascade_document_order", style_stylesheets_cascade_document_order},
	{"import_ranks_before_importer", style_import_ranks_before_importer},
	{"redirected_sheet_resolves_against_landed_url", style_redirected_sheet_resolves_against_landed_url},
	{"resource_admission", style_resource_admission},
	{"refused_stylesheet_copy_fails", style_refused_stylesheet_copy_fails},
	{"url_reads_to_its_own_close", style_url_reads_to_its_own_close},
	{"late_import_is_ignored", style_late_import_is_ignored},
	{"element_restyled_inline_no_box", layout_element_restyled_inline_no_box},
	{"selector_naming_before_styles_box", style_selector_naming_before_styles_box},
	{"generated_content", style_generated_content},
	{"inline_box_padding_last_word_only", layout_inline_box_padding_last_word_only},
	{"line_breaks_space_or_ideograph", layout_line_breaks_space_or_ideograph},
	{"siblings_styled_alike_share_style", style_siblings_styled_alike_share_style},
	{"restyle_forgets_stopped_rules", style_restyle_forgets_stopped_rules},
	{"is_and_where_match_compound", style_is_and_where_match_compound},
	{"spaced_combinators_same_as_tight", style_spaced_combinators_same_as_tight},
	{"author_rules_outrank_ua", style_author_rules_outrank_ua},
	{"smaller_larger_scale_parent_font", style_smaller_larger_scale_parent_font},
	{"bgcolor_attribute_sets_background", style_bgcolor_attribute_sets_background},
	{"mask_is_filled_with_the_background", paint_mask_is_filled_with_the_background},
	{"object_fit_keeps_the_shape", paint_object_fit_keeps_the_shape},
	{"gradient_runs_between_its_stops", paint_gradient_runs_between_its_stops},
	{"rounded_corners_are_cut", paint_rounded_corners_are_cut},
	{"form_controls_show_their_text", paint_form_controls_show_their_text},
	{"values_and_shorthands", style_values_and_shorthands},
	{"flex_alignment", layout_flex_alignment},
	{"grid_tracks_and_alignment", layout_grid_tracks_and_alignment},
	{"tables_and_replaced_boxes", layout_tables_and_replaced_boxes},
	{"misplaced_table_content", layout_misplaced_table_content},
	{"stand_in_picture_paints_no_background", paint_stand_in_picture_no_background},
	{"fragment_finds_by_id_or_name", layout_fragment_finds_by_id_or_name},
	{"list_bullet_keeps_layout_size", paint_list_bullet_keeps_layout_size},
	{"ordered_list_numbers_items", paint_ordered_list_numbers_items},
	{"display_list_replays_at_scroll", paint_display_list_replays_at_scroll},
	{"paint_clips_nest_and_positioned_boxes_escape", paint_clips_nest_and_positioned_boxes_escape},
	{"paint_stops_when_a_clip_cannot_be_kept", paint_stops_when_a_clip_cannot_be_kept},
	{"paint_retries_an_incomplete_display_list", paint_retries_an_incomplete_display_list},
	{"line_keeps_glued_words_when_copy_is_refused", layout_line_keeps_glued_words_when_copy_is_refused},
	{"bare_less_than_is_text", layout_bare_less_than_is_text},
	{"content_after_html_end_is_kept", layout_content_after_html_end_is_kept},
	{"script_end_tag_needs_delimiter", layout_script_end_tag_needs_delimiter},
	{"table_span_is_clamped", layout_table_span_is_clamped},
	{"hover_reenters_after_leave", layout_hover_reenters_after_leave},
	{"refused_flex_items_are_reported", layout_refused_flex_items_are_reported},
	{"refused_grid_tracks_are_reported", layout_refused_grid_tracks_are_reported},
	{"column_flex_stacks_in_its_height", layout_column_flex_stacks_in_its_height},
	{"column_flex_keeps_minimum_heights", layout_column_flex_keeps_minimum_heights},
	{"text_after_a_void_head_element_is_body_text", layout_text_after_a_void_head_element_is_body_text},
	{"border_box_sizes_include_edges", layout_border_box_sizes_include_edges},
	{"percent_max_height_needs_a_definite_parent", layout_percent_max_height_needs_a_definite_parent},
	{"paragraph_closes_across_inline_elements", layout_paragraph_closes_across_inline_elements},
	{"second_body_merges_into_the_first", layout_second_body_merges_into_the_first},
	{"head_ends_at_content", layout_head_ends_at_content},
	{"omitted_end_tags", layout_omitted_end_tags},
	{"first_of_repeated_attributes_wins", layout_first_of_repeated_attributes_wins},
	{"root_is_the_document_element", style_root_is_the_document_element},
	{"nth_child_extremes", style_nth_child_extremes},
	{"braces_in_strings_and_urls", style_braces_in_strings_and_urls},
	{"deep_nesting_is_refused", style_deep_nesting_is_refused},
	{"spans_make_a_bounded_table", layout_spans_make_a_bounded_table},
	{"huge_grids_are_bounded", layout_huge_grids_are_bounded},
	{"text_in_flex_and_grid_is_an_item", layout_text_in_flex_and_grid_is_an_item},
};

const dd_test_suite wv_layout_suite = {"layout", layout_cases, sizeof layout_cases / sizeof layout_cases[0]};
