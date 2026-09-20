/* wv_core_tests.c - unit tests for webvis core vocabulary, formatting, CSS lengths and smoke check. */

#include "wv_test_helpers.h"

static void core_string_comparison(dd_test* t)
{
	DD_EXPECT(t, wv_icmp("WiDtH", "width") == 0);
	DD_EXPECT(t, wv_icmp("a", "ab") < 0);
	DD_EXPECT(t, wv_icmp("ab", "a") > 0);
	DD_EXPECT(t, wv_icmp(NULL, NULL) == 0);
	DD_EXPECT(t, wv_icmp(NULL, "a") > 0);
	DD_EXPECT(t, wv_icmp("a", NULL) < 0);
	DD_EXPECT(t, wv_nicmp("WIDTHx", "widthy", 5) == 0);
	DD_EXPECT(t, wv_nicmp("a", "B", 1) < 0);
	DD_EXPECT(t, wv_nicmp(NULL, NULL, 0) == 0);
	DD_EXPECT(t, wv_icmp("\x80", "\xff") < 0);
	DD_EXPECT(t, wv_ieq_n("", 0, ""));
	DD_EXPECT(t, wv_ieq_n("aBc", 2, "AB"));
	DD_EXPECT(t, wv_nicmp("a", "AB", 2) < 0);
	DD_EXPECT(t, wv_nicmp("AB", "ab", 2) == 0);
}

static void core_printf_formatting(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	DD_EXPECT_STR(t, "value:42", wv_s(wv_printf(&a, "%s:%d", "value", 42)));
	DD_EXPECT_STR(t, "", wv_s(wv_printf(&a, "%s", "")));

	char* long_text = (char*)dd_arena_alloc_uninit(&a, 4097, 1);
	if (DD_EXPECT(t, long_text != NULL))
	{
		memset(long_text, 'x', 4096);
		long_text[4096] = '\0';
		const char* formatted = wv_printf(&a, "%s", long_text);
		DD_EXPECT_STR(t, long_text, wv_s(formatted));
	}

	dd_arena_free(&a);
}

static void core_value_index_lookup(dd_test* t)
{
	DD_EXPECT_EQ_I64(t, 8, (int64_t)wv_value_index("TABLE-COLUMN", WV_STYLE_DISPLAY_STRINGS, -1));
	DD_EXPECT_EQ_I64(t, -1, (int64_t)wv_value_index("missing", "first;last", -1));
	DD_EXPECT_EQ_I64(t, 1, (int64_t)wv_value_index("last", "first;last", -1));
}

static void core_find_value_index(dd_test* t)
{
	int index = wv_value_index("table-column", WV_STYLE_DISPLAY_STRINGS, WV_DISPLAY_INLINE);
	DD_EXPECT_EQ_I64(t, 8, (int64_t)index);
}

static void core_css_length_em(dd_test* t)
{
	wv_length sz;
	memset(&sz, 0, sizeof sz);
	wv_length_from_string(&sz, "2em", WV_FONT_SIZE_STRINGS, -1);

	DD_EXPECT_EQ_I64(t, 2, (int64_t)wv_length_val(&sz));
	DD_EXPECT_EQ_I64(t, (int64_t)WV_CSS_UNITS_EM, (int64_t)sz.units);
}

static void core_smoke(dd_test* t)
{
	dd_string css = wv_master_stylesheet();
	DD_EXPECT(t, css.len > 0 && css.p[css.len] == '\0');
}

static const dd_test_case core_cases[] = {
	{"string_comparison", core_string_comparison},   {"printf_formatting", core_printf_formatting},
	{"value_index_lookup", core_value_index_lookup}, {"find_value_index", core_find_value_index},
	{"css_length_em", core_css_length_em},           {"smoke", core_smoke},
};

const dd_test_suite wv_core_suite = {"core", core_cases, sizeof core_cases / sizeof core_cases[0]};
