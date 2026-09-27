/* wv_scanner_tests.c - unit tests for HTML scanning and charset detection. */

#include "wv_test_helpers.h"

static const char* dump_tokens(dd_arena* a, dd_string html)
{
	wv_scanner sc;
	wv_scanner_init(&sc, (const char*)html.p, html.len, a);
	wv_sb out;
	wv_sb_init(&out, a);

	for (;;)
	{
		wv_token tok = wv_scanner_next(&sc);
		if (tok == WV_TT_EOF)
		{
			break;
		}
		if (out.len > 0)
		{
			wv_sb_addc(&out, ' ');
		}
		switch (tok)
		{
		case WV_TT_EOF: break;
		case WV_TT_TAG_START:
			wv_sb_addc(&out, '<');
			wv_sb_adds(&out, wv_scanner_tag(&sc));
			break;
		case WV_TT_TAG_END:
			wv_sb_adds(&out, "</");
			wv_sb_adds(&out, wv_scanner_tag(&sc));
			break;
		case WV_TT_TAG_END_EMPTY: wv_sb_adds(&out, "/>"); break;
		case WV_TT_ATTR:
			wv_sb_adds(&out, wv_scanner_attr(&sc));
			wv_sb_addc(&out, '=');
			wv_sb_add(&out, sc.value, sc.value_len);
			break;
		case WV_TT_WORD:
			wv_sb_adds(&out, "w:");
			wv_sb_add(&out, sc.value, sc.value_len);
			break;
		case WV_TT_SPACE: wv_sb_addc(&out, '_'); break;
		case WV_TT_DATA:
			wv_sb_adds(&out, "d:");
			wv_sb_add(&out, sc.value, sc.value_len);
			break;
		case WV_TT_COMMENT_START: wv_sb_adds(&out, "<!--"); break;
		case WV_TT_COMMENT_END: wv_sb_adds(&out, "-->"); break;
		case WV_TT_CDATA_START: wv_sb_adds(&out, "<!["); break;
		case WV_TT_CDATA_END: wv_sb_adds(&out, "]]"); break;
		case WV_TT_DOCTYPE_START: wv_sb_adds(&out, "<!doctype"); break;
		case WV_TT_DOCTYPE_END: wv_sb_adds(&out, "doctype>"); break;
		case WV_TT_PI_START: wv_sb_adds(&out, "<?"); break;
		case WV_TT_PI_END: wv_sb_adds(&out, "?>"); break;
		case WV_TT_ENTITY_START:
		case WV_TT_ENTITY_END: wv_sb_addc(&out, '?'); break;
		}
	}

	return wv_sb_str(&out);
}

static void scanner_tags_and_attributes(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("<A HREF=\"/x?a=1&amp;b=2\" DISABLED>hi</A>"));
	DD_EXPECT_STR(t, "<a href=/x?a=1&b=2 disabled= w:hi </a", wv_s(dumped));

	dd_arena_free(&a);
}

static void scanner_unquoted_and_empty_attributes(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("<img src=a.png alt=\"\" />t"));
	DD_EXPECT_STR(t, "<img src=a.png alt= /> w:t", wv_s(dumped));

	dd_arena_free(&a);
}

static void scanner_entity_decoding(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("&amp;&lt;&gt; &#65; &#x1F600; &notanentity"));
	DD_EXPECT_STR(t, "w:& w:< w:> _ w:A _ w:\xF0\x9F\x98\x80 _ w:&notanentity", wv_s(dumped));

	dd_arena_free(&a);
}

/* HTML's names are matched exactly, &lsaquo; and &rsaquo; are U+2039 and U+203A, and &apos; is an apostrophe. A numeric
   reference to a C1 control names its Windows-1252 character; zero, a surrogate and a value past U+10FFFF are
   U+FFFD. */
static void scanner_named_and_numeric_references(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("&lsaquo; &rsaquo; &apos; &#150; &#0; &#xD800; &#x110000; "
	                                                       "&#x80; &COPY; &Copy; &not; &raquo;"));
	DD_EXPECT_STR(t,
	              "w:\xE2\x80\xB9 _ w:\xE2\x80\xBA _ w:' _ w:\xE2\x80\x93 _ w:\xEF\xBF\xBD _ w:\xEF\xBF\xBD _ "
	              "w:\xEF\xBF\xBD _ w:\xE2\x82\xAC _ w:\xC2\xA9 _ w:&Copy; _ w:\xC2\xAC _ w:\xC2\xBB",
	              wv_s(dumped));

	dd_arena_free(&a);
}

static void scanner_raw_text_elements(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("<style>a{content:\"<b>&amp;\"}</style> <p>x</p>"));
	DD_EXPECT_STR(t, "<style d:a{content:\"<b>&amp;\"} </style _ <p w:x </p", wv_s(dumped));

	dd_arena_free(&a);
}

static void scanner_comments_and_doctype(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("<!DOCTYPE html> <!-- c --> x"));
	DD_EXPECT_STR(t, "<!doctype d: html doctype> _ <!-- d: c  --> _ w:x", wv_s(dumped));

	dd_arena_free(&a);
}

static void scanner_bare_less_than_is_text(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	DD_EXPECT_STR(t, "w:a _ w:< _ w:b", wv_s(dump_tokens(&a, (dd_string)DD_STR("a < b"))));
	DD_EXPECT_STR(t, "w:a w:< w:3", wv_s(dump_tokens(&a, (dd_string)DD_STR("a<3"))));
	DD_EXPECT_STR(t, "w:a <b w:c", wv_s(dump_tokens(&a, (dd_string)DD_STR("a<b>c"))));

	dd_arena_free(&a);
}

static void scanner_raw_text_end_needs_delimiter(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("<script>a</scriptx>b</script>"));
	DD_EXPECT_STR(t, "<script d:a</scriptx>b </script", wv_s(dumped));

	dd_arena_free(&a);
}

static void scanner_cjk_word_splitting(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("\xE6\x97\xA5\xE6\x9C\xAC"
	                                                       "ab"));
	DD_EXPECT_STR(t, "w:\xE6\x97\xA5 w:\xE6\x9C\xAC w:ab", wv_s(dumped));

	dd_arena_free(&a);
}

static void scanner_malformed_markup_terminates(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	DD_EXPECT_STR(t, "<div class=x", wv_s(dump_tokens(&a, (dd_string)DD_STR("<div class=x"))));
	DD_EXPECT_STR(t, "<!-- d: never closed -->", wv_s(dump_tokens(&a, (dd_string)DD_STR("<!-- never closed"))));
	DD_EXPECT_STR(t, "<style d:oops </style", wv_s(dump_tokens(&a, (dd_string)DD_STR("<style>oops"))));

	dd_arena_free(&a);
}

static void scanner_charset_detection(dd_test* t)
{
	wv_test_host th;
	wv_test_host_init(&th, t->alloc);
	const wv_host* prev = wv_current_host();
	wv_set_host(&th.host);

	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	dd_string win1252 = wv_decode_to_utf8((dd_string)DD_STR("<meta charset=\"windows-1252\"><p>\x93hi\x94"),
	                                      (dd_string)DD_STR(""), &a);
	DD_EXPECT_STR(t, "<meta charset=windows-1252 <p w:\xE2\x80\x9Chi\xE2\x80\x9D", wv_s(dump_tokens(&a, win1252)));

	dd_string bom = wv_decode_to_utf8((dd_string)DD_STR("\xEF\xBB\xBF"
	                                                    "a"),
	                                  (dd_string)DD_STR(""), &a);
	DD_EXPECT_STR(t, "a", bom);

	dd_string latin1 = wv_decode_to_utf8((dd_string)DD_STR("\xA9"), (dd_string)DD_STR("text/html; charset=iso-8859-1"),
	                                     &a);
	DD_EXPECT_STR(t, "\xC2\xA9", latin1);

	dd_arena_free(&a);
	wv_set_host(prev);
}

/* A reference without its semicolon, before '=' or a letter or digit, is the text of an address and not a character. */
static void scanner_bare_references_in_attributes(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a,
	                                 (dd_string)DD_STR("<a href=\"/x?a=1&copy=2&lt3&amp;b\" alt='&copy;'>&copy=</a>"));
	DD_EXPECT_STR(t, "<a href=/x?a=1&copy=2&lt3&b alt=\xC2\xA9 w:\xC2\xA9= </a", wv_s(dumped));

	dd_arena_free(&a);
}

/* A title and a textarea hold text alone: references are decoded and tags are not. */
static void scanner_escapable_text_elements(dd_test* t)
{
	dd_arena a;
	dd_arena_init_growable(&a, t->alloc, 0);

	const char* dumped = dump_tokens(&a, (dd_string)DD_STR("<title>a&amp;<b></title><textarea></p></textarea>z"));
	DD_EXPECT_STR(t, "<title w:a w:&<b> </title <textarea w:</p> </textarea w:z", wv_s(dumped));

	dd_arena_free(&a);
}

static const dd_test_case scanner_cases[] = {
	{"tags_and_attributes", scanner_tags_and_attributes},
	{"unquoted_and_empty_attributes", scanner_unquoted_and_empty_attributes},
	{"entity_decoding", scanner_entity_decoding},
	{"named_and_numeric_references", scanner_named_and_numeric_references},
	{"raw_text_elements", scanner_raw_text_elements},
	{"comments_and_doctype", scanner_comments_and_doctype},
	{"cjk_word_splitting", scanner_cjk_word_splitting},
	{"bare_less_than_is_text", scanner_bare_less_than_is_text},
	{"raw_text_end_needs_delimiter", scanner_raw_text_end_needs_delimiter},
	{"malformed_markup_terminates", scanner_malformed_markup_terminates},
	{"charset_detection", scanner_charset_detection},
	{"bare_references_in_attributes", scanner_bare_references_in_attributes},
	{"escapable_text_elements", scanner_escapable_text_elements},
};

const dd_test_suite wv_scanner_suite = {"scanner", scanner_cases, sizeof scanner_cases / sizeof scanner_cases[0]};
