/* wv_real_text.h - real platform text engine seam for webvis recorded-size fixture tests. */

#ifndef WV_REAL_TEXT_H
#define WV_REAL_TEXT_H

#include "wv_test_helpers.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct draw_text_host draw_text_host;

dd_status wv_real_text_engine_create(const dd_allocator* alloc, draw_text_host* out);
void wv_real_text_engine_destroy(draw_text_host* host, const dd_allocator* alloc);

#ifdef __cplusplus
}
#endif

#endif
