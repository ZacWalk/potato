/* wv_real_text_macos.c - fenced CoreText engine wrapper for webvis fixture tests. */

#include "wv_real_text.h"

#include "libdesktop/draw/text_coretext.h"

dd_status wv_real_text_engine_create(const dd_allocator* alloc, draw_text_host* out)
{
	return draw_coretext_host_create(alloc, out);
}

void wv_real_text_engine_destroy(draw_text_host* host, const dd_allocator* alloc)
{
	draw_coretext_host_destroy(host, alloc);
}
