/* wv_real_text_win.c - fenced DirectWrite text engine wrapper for webvis fixture tests. */

#include "wv_real_text.h"

#include "libdesktop/draw/text_dwrite.h"

dd_status wv_real_text_engine_create(const dd_allocator* alloc, draw_text_host* out)
{
	return draw_dwrite_host_create(alloc, out);
}

void wv_real_text_engine_destroy(draw_text_host* host, const dd_allocator* alloc)
{
	draw_dwrite_host_destroy(host, alloc);
}
