/* potato_tests_main.c - C17 test runner for Potato's shell test suite. */

#include "dd_test.h"

extern const dd_test_suite pt_shell_suite;

int main(int argc, char** argv)
{
	static const dd_test_suite* const suites[] = {
		&pt_shell_suite,
	};
	return dd_test_main(argc, argv, suites, sizeof suites / sizeof suites[0]);
}

/* The crash handlers, which need the system's headers. */
#define DD_TEST_MAIN 1
#include "dd_test.h"
