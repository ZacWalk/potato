/* webvis_tests_main.c - runner for webvis unit and layout test suites. */

#include "wv_test_helpers.h"

int main(int argc, char** argv)
{
	static const dd_test_suite* const suites[] = {
		&wv_core_suite,
		&wv_style_suite,
		&wv_scanner_suite,
		&wv_layout_suite,
	};
	return dd_test_main(argc, argv, suites, sizeof suites / sizeof suites[0]);
}

/* The crash handlers, which need the system's headers. */
#define DD_TEST_MAIN 1
#include "dd_test.h"
