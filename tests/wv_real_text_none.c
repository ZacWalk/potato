/* wv_real_text_none.c - stub when webvis_tests builds without libdesktop. */

#include "wv_test_helpers.h"

bool wv_test_real_host_init(wv_test_host* th, const dd_allocator* alloc)
{
	wv_test_host_init(th, alloc);
	return false;
}

void wv_test_real_host_fini(wv_test_host* th)
{
	(void)th;
}
