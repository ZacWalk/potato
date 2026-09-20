/* pt_text_macos.c - Fenced macOS text host wrapper for standalone headless layout and render modes. */

#include "pt.h"

#include "libdesktop/draw/text_coretext.h"

dd_status pt_text_host_create(const dd_allocator* alloc, draw_text_host* out)
{
	return draw_coretext_host_create(alloc, out);
}

void pt_text_host_destroy(draw_text_host* host, const dd_allocator* alloc)
{
	draw_coretext_host_destroy(host, alloc);
}
