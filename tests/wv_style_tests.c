/* wv_style_tests.c - unit tests for webvis CSS property table. */

#include "wv_test_helpers.h"

static void style_property_id_table(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	wv_strs names = wv_split_c(&a, wv_prop_strings, ';');
	DD_EXPECT_EQ_U64(t, (uint64_t)WV_PROP_COUNT, (uint64_t)names.len);

	for (uint32_t i = 0; i < names.len; i++)
	{
		DD_EXPECT_EQ_I64(t, (int64_t)i, (int64_t)wv_prop_from_name(names.p[i]));
	}

	DD_EXPECT_EQ_I64(t, (int64_t)WV_PROP_UNKNOWN, (int64_t)wv_prop_from_name("box-shadow"));

	dd_arena_free(&a);
}

static const dd_test_case style_cases[] = {
	{"property_id_table", style_property_id_table},
};

const dd_test_suite wv_style_suite = {"style", style_cases, sizeof style_cases / sizeof style_cases[0]};
