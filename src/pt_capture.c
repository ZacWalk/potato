/* pt_capture.c - Headless layout (--layout:) and headless PNG capture (--render:). */

#include "pt.h"

#include "libdesktop/draw/atlas.h"
#include "libdesktop/draw/list.h"
#include "libdesktop/draw/raster.h"
#include "libdesktop/draw/surface.h"
#include "libdesktop/sys/console.h"
#include "libdesktop/sys/file.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/sys/thread.h"
#include "libdesktop/sys/time.h"
#include "libdesktop/web/client.h"

#include <stdio.h>
#include <string.h>

enum
{
	PT_MAX_CAPTURE_HEIGHT = 32000,
	PT_DEFAULT_VIEWPORT_HEIGHT = 896
};

static void write_stdout(dd_string text)
{
	(void)sys_stream_write(SYS_STREAM_OUT, dd_string_bytes(text), NULL);
}

static void print_buf(const char* s)
{
	write_stdout(dd_string_cstr(s));
}

static dd_string read_file_bytes(dd_string path, dd_arena* out)
{
	size_t size = 0;
	if (sys_file_read_all(path, dd_slice_u8_make(NULL, 0), &size, NULL) != DD_TOO_SMALL || size == 0)
	{
		return dd_string_make(NULL, 0);
	}
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, size + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	size_t got = 0;
	if (sys_file_read_all(path, dd_slice_u8_make(buf, size), &got, NULL) != DD_OK || got == 0)
	{
		return dd_string_make(NULL, 0);
	}
	buf[got] = 0;
	return dd_string_make(buf, got);
}

dd_string pt_preview_path(dd_string png_path, dd_arena* out)
{
	size_t sep = SIZE_MAX;
	size_t dot = SIZE_MAX;
	for (size_t i = 0; i < png_path.len; ++i)
	{
		if (png_path.p[i] == '/' || png_path.p[i] == '\\')
		{
			sep = i;
		}
		else if (png_path.p[i] == '.')
		{
			dot = i;
		}
	}
	const bool has_ext = dot != SIZE_MAX && (sep == SIZE_MAX || dot > sep);
	const size_t stem_len = has_ext ? dot : png_path.len;
	const dd_string suffix = DD_STR("-preview.png");
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, stem_len + suffix.len + 1, 1);
	if (buf == NULL)
	{
		return dd_string_make(NULL, 0);
	}
	if (stem_len != 0)
	{
		memcpy(buf, png_path.p, stem_len);
	}
	memcpy(buf + stem_len, suffix.p, suffix.len);
	buf[stem_len + suffix.len] = 0;
	return dd_string_make(buf, stem_len + suffix.len);
}

dd_status pt_encode_capture(dd_image_view picture, const dd_allocator* alloc, dd_arena* scratch,
                            const pf_bytes_block** out)
{
	*out = NULL;
	if (!draw_pixel_is_packed(picture.format))
	{
		return DD_INVALID_ARGUMENT;
	}
	picture.format = DD_PIXEL_BGRX8;
	dd_pack pack = dd_pack_alloc(alloc);
	return pf_image_encode_png(&picture, &pack, scratch, out);
}

bool pt_write_png_file(dd_string path, dd_image_view picture, const dd_allocator* alloc, dd_arena* scratch)
{
	const pf_bytes_block* encoded = NULL;
	if (pt_encode_capture(picture, alloc, scratch, &encoded) != DD_OK || encoded == NULL)
	{
		return false;
	}
	const dd_view_u8 bytes = pf_bytes_view(encoded);
	const dd_arena_mark mark = dd_arena_save(scratch);
	const dd_string full = pt_absolute_file_path(path, scratch);
	sys_open_mode mode;
	memset(&mode, 0, sizeof mode);
	mode.access = SYS_ACCESS_WRITE;
	mode.disposition = SYS_CREATE_ALWAYS;
	mode.share = SYS_SHARE_READ;
	sys_file f;
	memset(&f, 0, sizeof f);
	bool ok = false;
	if (sys_file_open(full, mode, &f, NULL) == DD_OK)
	{
		size_t written = 0;
		if (sys_file_write_at(&f, 0, bytes, &written, NULL) == DD_OK && written == bytes.len &&
		    sys_file_flush(&f, NULL) == DD_OK)
		{
			ok = true;
		}
		sys_file_close(&f);
	}
	dd_arena_restore(scratch, mark);
	dd_block_free(&encoded->header, alloc);
	return ok;
}

int pt_run_layout(dd_string path, int32_t width, int32_t height, int32_t repeats, bool verbose, int32_t dump_depth,
                  bool dump_json)
{
	char msg[1024];
	const dd_allocator* alloc = pt_app()->alloc;
	dd_arena arena;
	dd_arena_init_growable(&arena, alloc, 256 * 1024);

	const dd_string full = pt_absolute_file_path(path, &arena);
	const dd_string html = read_file_bytes(full, &arena);
	if (html.len == 0)
	{
		(void)snprintf(msg, sizeof msg, "Layout: cannot read %.*s\n", (int)path.len,
		               path.p != NULL ? (const char*)path.p : "");
		print_buf(msg);
		dd_arena_free(&arena);
		return 11;
	}

	const int32_t runs = repeats > 1 ? repeats : 1;
	wv_layout_result r;
	memset(&r, 0, sizeof r);
	const dd_arena_mark mark = dd_arena_save(&arena);
	for (int32_t i = 0; i < runs; ++i)
	{
		dd_arena_restore(&arena, mark);
		r = wv_layout_html_headless(html, width, height, dump_json ? false : verbose, dump_depth, dump_json, &arena);
		if (!dump_json)
		{
			(void)snprintf(msg, sizeof msg, "%.*s: %dx%d (parse+style %lld us, layout %lld us)\n", (int)path.len,
			               (const char*)path.p, r.width, r.height, (long long)r.parse_style_us, (long long)r.layout_us);
			print_buf(msg);
		}
	}

	if (dump_json)
	{
		write_stdout(r.layout_json);
		print_buf("\n");
		const int rc = r.height > 0 ? 0 : 12;
		dd_arena_free(&arena);
		return rc;
	}

	const wv_layout_stats* s = &r.stats;
	(void)snprintf(msg, sizeof msg,
	               "  nodes: %d elements, %d text, %d images, depth %d; right edge %d, %d hidden subtrees\n",
	               s->elements, s->text_nodes, s->images, s->max_depth, s->right_edge, s->hidden_subtrees);
	print_buf(msg);
	const int anomalies = s->overflow_x + s->negative_x + s->zero_area_text + s->unsized_image + s->negative_size;
	if (anomalies != 0)
	{
		(void)snprintf(msg, sizeof msg,
		               "  anomalies: %d overflow-x, %d negative-x, %d zero-height-text, %d unsized-image, "
		               "%d negative-size\n",
		               s->overflow_x, s->negative_x, s->zero_area_text, s->unsized_image, s->negative_size);
		print_buf(msg);
		for (size_t i = 0; i < r.anomalies.len; ++i)
		{
			print_buf("    ");
			write_stdout(r.anomalies.p[i]);
			print_buf("\n");
		}
	}
	else
	{
		print_buf("  anomalies: none\n");
	}
	for (size_t i = 0; i < r.box_dump.len; ++i)
	{
		write_stdout(r.box_dump.p[i]);
		print_buf("\n");
	}
	const int rc = r.height > 0 ? 0 : 12;
	dd_arena_free(&arena);
	return rc;
}

/* ---- Capture view callbacks --------------------------------------------------------------------------------- */

typedef struct pt_capture_view
{
	bool verbose;
	int32_t pending;
	int32_t failed;
	uint64_t last_activity_ns;
} pt_capture_view;

static void cap_touch(pt_capture_view* v)
{
	v->last_activity_ns = sys_monotonic_ns();
}

static void cap_layout(void* ctx)
{
	cap_touch((pt_capture_view*)ctx);
}

static void cap_diagnostic(void* ctx, dd_string message)
{
	const pt_capture_view* v = (const pt_capture_view*)ctx;
	if (v->verbose)
	{
		print_buf("  ");
		write_stdout(message);
		print_buf("\n");
	}
}

static void cap_started(void* ctx, dd_string kind, dd_string url)
{
	pt_capture_view* v = (pt_capture_view*)ctx;
	v->pending++;
	cap_touch(v);
	if (v->verbose)
	{
		print_buf("  ");
		write_stdout(kind);
		print_buf(" requested: ");
		write_stdout(url);
		print_buf("\n");
	}
}

static void cap_finished(void* ctx, dd_string kind, dd_string url, bool ok)
{
	pt_capture_view* v = (pt_capture_view*)ctx;
	if (v->pending > 0)
	{
		v->pending--;
	}
	if (!ok)
	{
		v->failed++;
	}
	cap_touch(v);
	if (v->verbose)
	{
		print_buf("  ");
		write_stdout(kind);
		print_buf(ok ? " loaded: " : " failed: ");
		write_stdout(url);
		print_buf("\n");
	}
}

int pt_run_capture(const pt_capture_options* options)
{
	char msg[1024];
	if (options->source.len == 0 || options->png_path.len == 0 || options->width < 1)
	{
		print_buf("Render: give --render:<file-or-url>, --png:<file> and a positive --width\n");
		return 11;
	}
	const dd_allocator* alloc = pt_app()->alloc;
	dd_arena arena;
	dd_arena_init_growable(&arena, alloc, 256 * 1024);

	if (pt_host_ensure_standalone_render() != DD_OK)
	{
		dd_arena_free(&arena);
		return 13;
	}

	const bool web = pt_is_web_url(options->source);
	dd_string url = dd_string_cstr("https://example.invalid/");
	dd_string bytes = dd_string_make(NULL, 0);
	dd_string content_type = dd_string_cstr("text/html");
	const web_response* resp = NULL;

	if (web)
	{
		(void)pt_host_open_network(dd_string_cstr("potato/1.0"));
		web_request req;
		memset(&req, 0, sizeof req);
		req.timeout_ms = 30000;
		dd_pack pack = dd_pack_alloc(alloc);
		dd_error err;
		memset(&err, 0, sizeof err);
		if (web_fetch(options->source, &req, &arena, &pack, &resp, &err) != DD_OK || resp == NULL ||
		    resp->status >= 400 || web_response_body(resp).len == 0)
		{
			const int32_t status = resp != NULL ? resp->status : 0;
			(void)snprintf(msg, sizeof msg, "Render: cannot fetch %.*s: HTTP %d %s\n", (int)options->source.len,
			               (const char*)options->source.p, status, err.text);
			print_buf(msg);
			if (resp != NULL && pack.allocated)
			{
				dd_block_free(&resp->block, alloc);
			}
			dd_arena_free(&arena);
			return 11;
		}
		const dd_string resp_url = web_response_url(resp);
		dd_string unused_frag;
		pt_split_fragment(resp_url.len != 0 ? resp_url : options->source, &url, &unused_frag);
		const dd_view_u8 body = web_response_body(resp);
		bytes = dd_string_make(body.p, body.len);
		content_type = web_response_content_type(resp);
		/* Plain text is shown as text, as the window shows it, never parsed as markup. */
		if (pt_is_plain_text(content_type))
		{
			bytes = pt_plain_text_page(bytes, content_type, &arena);
			content_type = dd_string_cstr("text/html; charset=utf-8");
		}
	}
	else
	{
		const dd_string full = pt_absolute_file_path(options->source, &arena);
		bytes = read_file_bytes(full, &arena);
		if (bytes.len == 0)
		{
			(void)snprintf(msg, sizeof msg, "Render: cannot read %.*s\n", (int)options->source.len,
			               (const char*)options->source.p);
			print_buf(msg);
			dd_arena_free(&arena);
			return 11;
		}
		/* The file is the base, as when the window opens it, so its relative stylesheets and images load. */
		url = full;
		if (pt_is_text_file_path(full))
		{
			bytes = pt_plain_text_page(bytes, dd_string_make(NULL, 0), &arena);
			content_type = dd_string_cstr("text/html; charset=utf-8");
		}
	}

	pt_capture_view cv;
	memset(&cv, 0, sizeof cv);
	cv.verbose = options->verbose;
	cv.last_activity_ns = sys_monotonic_ns();
	const uint64_t started_ns = cv.last_activity_ns;

	wv_view wv_cb;
	memset(&wv_cb, 0, sizeof wv_cb);
	wv_cb.ctx = &cv;
	wv_cb.layout = cap_layout;
	wv_cb.diagnostic = cap_diagnostic;
	wv_cb.resource_started = cap_started;
	wv_cb.resource_finished = cap_finished;

	wv_document* doc = wv_document_create(&wv_cb, url, bytes, content_type);
	if (doc == NULL)
	{
		if (resp != NULL)
		{
			dd_block_free(&resp->block, alloc);
		}
		dd_arena_free(&arena);
		return 12;
	}

	const int32_t vp_h = options->height > 0 ? options->height : PT_DEFAULT_VIEWPORT_HEIGHT;
	const wv_pos viewport = {0, 0, options->width, vp_h};
	wv_document_set_client(doc, viewport);
	(void)wv_document_render(doc, options->width);

	const uint64_t quiet_ns = web ? UINT64_C(1500000000) : 0;
	const uint64_t timeout_ns = UINT64_C(60000000000);
	for (;;)
	{
		pt_host_drain_headless();
		/* What lands can ask for more, a stylesheet's imports and images, which only a layout requests. */
		(void)wv_document_render(doc, options->width);
		const uint64_t now = sys_monotonic_ns();
		if (cv.pending == 0 && now - cv.last_activity_ns >= quiet_ns)
		{
			break;
		}
		if (now - started_ns >= timeout_ns)
		{
			(void)snprintf(msg, sizeof msg, "Render: still waiting for %d resources after 60 s\n", cv.pending);
			print_buf(msg);
			break;
		}
		sys_sleep_ms(50);
	}

	wv_document_set_client(doc, viewport);
	(void)wv_document_render(doc, options->width);
	if (wv_document_height(doc) <= 0)
	{
		(void)snprintf(msg, sizeof msg, "Render: %.*s lays out to nothing\n", (int)options->source.len,
		               (const char*)options->source.p);
		print_buf(msg);
		wv_document_destroy(doc);
		if (resp != NULL)
		{
			dd_block_free(&resp->block, alloc);
		}
		dd_arena_free(&arena);
		return 12;
	}

	const int32_t doc_h = wv_document_height(doc);
	const int32_t height = options->height > 0 ? options->height
	                                           : (doc_h < PT_MAX_CAPTURE_HEIGHT ? doc_h : PT_MAX_CAPTURE_HEIGHT);

	size_t stride = 0;
	size_t surface_bytes = 0;
	if (!draw_surface_layout(DD_PIXEL_BGRA8, options->width, height, &stride, &surface_bytes))
	{
		wv_document_destroy(doc);
		if (resp != NULL)
		{
			dd_block_free(&resp->block, alloc);
		}
		dd_arena_free(&arena);
		return 13;
	}
	uint8_t* pixels = (uint8_t*)dd_alloc(alloc, surface_bytes);
	if (pixels == NULL)
	{
		wv_document_destroy(doc);
		if (resp != NULL)
		{
			dd_block_free(&resp->block, alloc);
		}
		dd_arena_free(&arena);
		return 13;
	}
	dd_image_slice target;
	if (draw_surface_make(dd_slice_u8_make(pixels, surface_bytes), DD_PIXEL_BGRA8, options->width, height, &target) !=
	    DD_OK)
	{
		dd_free(alloc, pixels, surface_bytes);
		wv_document_destroy(doc);
		if (resp != NULL)
		{
			dd_block_free(&resp->block, alloc);
		}
		dd_arena_free(&arena);
		return 13;
	}

	draw_list list;
	memset(&list, 0, sizeof list);
	draw_recorder rec = draw_list_begin(&list, &arena);
	const ld_rect all = {0, 0, options->width, height};
	draw_list_clear(&rec, all, draw_color_rgba8(255, 255, 255, 255));
	pt_device dev;
	pt_device_init(&dev, &rec, (ld_point){0, 0}, 1.0);
	const wv_pos clip = {0, 0, options->width, height};
	wv_document_draw(doc, &dev.base, 0, 0, &clip);
	const dd_status list_st = draw_list_end(&rec);

	dd_status raster_st = DD_INVALID_ARGUMENT;
	if (list_st == DD_OK)
	{
		draw_atlas* atlas = pt_host_atlas();
		if (atlas != NULL)
		{
			draw_atlas_frame_begin(atlas);
		}
		draw_frame df;
		memset(&df, 0, sizeof df);
		df.target = target;
		df.damage = all;
		df.list = &list;
		df.textures = pt_host_textures();
		df.atlas = atlas;
		df.kernels = DRAW_KERNELS_BEST;
		raster_st = draw_raster(&df, &arena, NULL);
	}

	const dd_image_view view = dd_image_slice_view(target);
	if (raster_st != DD_OK || !pt_write_png_file(options->png_path, view, alloc, &arena))
	{
		(void)snprintf(msg, sizeof msg, "Render: cannot write %.*s\n", (int)options->png_path.len,
		               (const char*)options->png_path.p);
		print_buf(msg);
		dd_free(alloc, pixels, surface_bytes);
		wv_document_destroy(doc);
		if (resp != NULL)
		{
			dd_block_free(&resp->block, alloc);
		}
		dd_arena_free(&arena);
		return 13;
	}

	(void)snprintf(msg, sizeof msg, "%.*s: %dx%d, captured %dx%d to %.*s (%d resources failed)\n",
	               (int)options->source.len, (const char*)options->source.p, wv_document_width(doc),
	               wv_document_height(doc), options->width, height, (int)options->png_path.len,
	               (const char*)options->png_path.p, cv.failed);
	print_buf(msg);

	dd_view_string anomalies;
	memset(&anomalies, 0, sizeof anomalies);
	const wv_layout_stats stats = wv_document_analyse(doc, &anomalies, &arena);
	if (stats.overflow_x || stats.negative_x || stats.zero_area_text || stats.unsized_image || stats.negative_size)
	{
		(void)snprintf(msg, sizeof msg,
		               "  anomalies: %d overflow-x, %d negative-x, %d zero-height-text, %d unsized-image, "
		               "%d negative-size\n",
		               stats.overflow_x, stats.negative_x, stats.zero_area_text, stats.unsized_image,
		               stats.negative_size);
		print_buf(msg);
		if (options->verbose)
		{
			for (size_t i = 0; i < anomalies.len; ++i)
			{
				print_buf("    ");
				write_stdout(anomalies.p[i]);
				print_buf("\n");
			}
		}
	}

	if (options->preview_width > 0)
	{
		const int32_t pw = options->preview_width;
		const int32_t ph_raw = (int32_t)((int64_t)height * pw / options->width);
		const int32_t ph = ph_raw > 1 ? ph_raw : 1;
		size_t p_stride = 0;
		size_t p_bytes = 0;
		const dd_string ppath = pt_preview_path(options->png_path, &arena);
		bool p_ok = false;
		if (draw_surface_layout(DD_PIXEL_BGRA8, pw, ph, &p_stride, &p_bytes))
		{
			uint8_t* p_pix = (uint8_t*)dd_alloc(alloc, p_bytes);
			if (p_pix != NULL)
			{
				dd_image_slice p_dst;
				if (draw_surface_make(dd_slice_u8_make(p_pix, p_bytes), DD_PIXEL_BGRA8, pw, ph, &p_dst) == DD_OK)
				{
					const bool scaled = draw_surface_area_downscale(view, &arena, p_dst) == DD_OK ||
					                    draw_surface_bilinear_resize(view, &arena, p_dst) == DD_OK;
					if (scaled)
					{
						p_ok = pt_write_png_file(ppath, dd_image_slice_view(p_dst), alloc, &arena);
					}
				}
				dd_free(alloc, p_pix, p_bytes);
			}
		}
		if (!p_ok)
		{
			(void)snprintf(msg, sizeof msg, "Render: cannot write %.*s\n", (int)ppath.len,
			               ppath.p != NULL ? (const char*)ppath.p : "");
			print_buf(msg);
			dd_free(alloc, pixels, surface_bytes);
			wv_document_destroy(doc);
			if (resp != NULL)
			{
				dd_block_free(&resp->block, alloc);
			}
			dd_arena_free(&arena);
			return 13;
		}
		(void)snprintf(msg, sizeof msg, "  preview %dx%d to %.*s\n", pw, ph, (int)ppath.len, (const char*)ppath.p);
		print_buf(msg);
	}

	dd_free(alloc, pixels, surface_bytes);
	wv_document_destroy(doc);
	if (resp != NULL)
	{
		dd_block_free(&resp->block, alloc);
	}
	dd_arena_free(&arena);
	return 0;
}
