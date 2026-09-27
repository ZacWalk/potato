/* pt_host.c - webvis host, drawing device, font cache, image/SVG decoder, data: URLs and async HTTP resources. */

#include "pt.h"

#include "libdesktop/sys/atomic.h"
#include "libdesktop/sys/encoding.h"
#include "libdesktop/sys/file.h"
#include "libdesktop/sys/path.h"
#include "libdesktop/sys/sync.h"
#include "libdesktop/sys/thread.h"

#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum
{
	PT_MAX_FONTS = 1024,
	PT_MAX_FONT_ZOOMS = 16,
	PT_WORD_CACHE_LIMIT = 200000,
	PT_WORD_CACHE_BYTES = 16 * 1024 * 1024,
	PT_WORD_CACHE_LONGEST = 1024, /* Longer runs are measured each time. */
	PT_MAX_IN_FLIGHT = 512,
	/* The most fetches the session makes at once; the rest of the jobs wait for room. */
	PT_SESSION_REQUESTS = 64,
	/* The most resources one pass answers: a page of many is answered over several passes. */
	PT_DELIVER_BATCH = 16,
	/* A response larger than this fails rather than fill the scratch file. */
	PT_MAX_RESOURCE_BYTES = 64 * 1024 * 1024
};

/* ---- Scratch file ------------------------------------------------------------------------------------------- */

struct pt_scratch_file
{
	const dd_allocator* alloc;
	sys_mutex mutex;
	uint32_t refs;
	sys_file file;
	uint64_t written;
	bool deleted;
	/* A write failed: the file is not the whole body, and later writes are dropped. */
	bool failed;
	char path[PT_URL_CAP];
	size_t path_len;
};

static uint8_t hex_digit(uint32_t v)
{
	return (uint8_t)(v < 10 ? '0' + v : 'a' + (v - 10));
}

pt_scratch_file* pt_scratch_file_create(const dd_allocator* alloc, dd_string prefix)
{
	uint8_t temp_dir[PT_URL_CAP];
	dd_string dir;
	if (alloc == NULL ||
	    sys_folder_path(SYS_FOLDER_TEMP, dd_slice_u8_make(temp_dir, sizeof temp_dir), &dir, NULL) != DD_OK ||
	    dir.len == 0)
	{
		return NULL;
	}
	pt_scratch_file* f = (pt_scratch_file*)dd_alloc(alloc, sizeof *f);
	if (f == NULL)
	{
		return NULL;
	}
	memset(f, 0, sizeof *f);
	f->alloc = alloc;
	f->refs = 1;
	const char sep = pt_windows_path_semantics() ? '\\' : '/';
	const bool has_sep = dir.p[dir.len - 1] == '/' || dir.p[dir.len - 1] == '\\';
	for (uint32_t attempt = 0; attempt < 16; ++attempt)
	{
		uint8_t rnd[8];
		char hex[17];
		if (sys_random_bytes(dd_slice_u8_make(rnd, sizeof rnd), NULL) != DD_OK)
		{
			break;
		}
		for (size_t i = 0; i < sizeof rnd; ++i)
		{
			hex[i * 2] = (char)hex_digit((uint32_t)(rnd[i] >> 4));
			hex[i * 2 + 1] = (char)hex_digit((uint32_t)(rnd[i] & 0x0Fu));
		}
		hex[16] = 0;
		const int n = snprintf(f->path, sizeof f->path, "%.*s%s%.*s-%s.tmp", (int)dir.len, (const char*)dir.p,
		                       has_sep ? "" : (sep == '\\' ? "\\" : "/"), (int)(prefix.len > 16 ? 16 : prefix.len),
		                       prefix.p != NULL ? (const char*)prefix.p : "pot", hex);
		if (n <= 0 || (size_t)n >= sizeof f->path)
		{
			break;
		}
		f->path_len = (size_t)n;
		sys_open_mode mode;
		memset(&mode, 0, sizeof mode);
		mode.access = SYS_ACCESS_READ | SYS_ACCESS_WRITE;
		mode.disposition = SYS_CREATE_NEW;
		mode.share = SYS_SHARE_ALL;
		if (sys_file_open(dd_string_make((const uint8_t*)f->path, f->path_len), mode, &f->file, NULL) == DD_OK)
		{
			return f;
		}
	}
	dd_free(alloc, f, sizeof *f);
	return NULL;
}

void pt_scratch_file_retain(pt_scratch_file* f)
{
	if (f != NULL)
	{
		(void)sys_atomic_add_u32(&f->refs, 1);
	}
}

void pt_scratch_file_release(pt_scratch_file* f)
{
	if (f == NULL)
	{
		return;
	}
	if (sys_atomic_add_u32(&f->refs, UINT32_MAX) == 1)
	{
		pt_scratch_file_discard(f);
		dd_free(f->alloc, f, sizeof *f);
	}
}

void pt_scratch_file_write(pt_scratch_file* f, dd_view_u8 data)
{
	if (f == NULL || data.len == 0)
	{
		return;
	}
	sys_mutex_lock_exclusive(&f->mutex);
	if (f->file.native != 0 && !f->deleted && !f->failed)
	{
		size_t done = 0;
		if (sys_file_write_at(&f->file, f->written, data, &done, NULL) == DD_OK)
		{
			f->written += done;
		}
		else
		{
			f->failed = true;
		}
	}
	sys_mutex_unlock_exclusive(&f->mutex);
}

bool pt_scratch_file_close(pt_scratch_file* f)
{
	if (f == NULL)
	{
		return false;
	}
	sys_mutex_lock_exclusive(&f->mutex);
	sys_file_close(&f->file);
	const bool whole = !f->failed && !f->deleted;
	sys_mutex_unlock_exclusive(&f->mutex);
	return whole;
}

void pt_scratch_file_discard(pt_scratch_file* f)
{
	if (f == NULL)
	{
		return;
	}
	sys_mutex_lock_exclusive(&f->mutex);
	sys_file_close(&f->file);
	if (!f->deleted)
	{
		f->deleted = true;
		if (f->path_len != 0)
		{
			(void)sys_path_delete(dd_string_make((const uint8_t*)f->path, f->path_len), NULL);
		}
	}
	sys_mutex_unlock_exclusive(&f->mutex);
}

dd_string pt_scratch_file_path(const pt_scratch_file* f)
{
	if (f == NULL || f->path_len == 0)
	{
		return dd_string_make(NULL, 0);
	}
	return dd_string_make((const uint8_t*)f->path, f->path_len);
}

/* ---- Image representation ----------------------------------------------------------------------------------- */

enum
{
	PT_IMAGE_VARIANTS = 32,
	/* What an image keeps once a page has stopped drawing it at those sizes and tints. */
	PT_IDLE_VARIANTS = 8,
	PT_VARIANT_MAX_SIDE = 2048,
	PT_VARIANT_MAX_AREA = 8 * PT_VARIANT_MAX_SIDE * PT_VARIANT_MAX_SIDE
};

/* An image as it was drawn at one size and tint: a drawing's shapes, or a picture's alpha in a colour. */
typedef struct pt_image_variant
{
	int32_t width;
	int32_t height;
	bool tinted;
	wv_color tint;
	uint64_t used; /* The recording that last drew it. */
	draw_texture_ref tex;
} pt_image_variant;

struct wv_image
{
	const dd_allocator* alloc;
	const pf_image_block* block;
	/* The placeholder's pixels, for a drawing whose shapes cannot be drawn. */
	uint8_t* pixels;
	size_t pixel_bytes;
	/* The source of a drawing, which is drawn at the size it is shown. */
	uint8_t* svg;
	size_t svg_len;
	wv_size size;
	dd_image_view view; /* Empty for a drawing. */
	draw_texture_ref tex;
	draw_textures* tex_table;
	pt_image_variant variants[PT_IMAGE_VARIANTS];
	int32_t variant_count;
	bool stand_in;
};

/* ---- Font table and word-width cache ------------------------------------------------------------------------ */

typedef struct pt_font_zoom
{
	int32_t hundredths;
	draw_font face;
} pt_font_zoom;

typedef struct pt_font_entry
{
	draw_font face;
	char family[256];
	float size;
	int32_t weight;
	bool italic;
	bool underline;
	bool strikeout;
	pt_font_zoom zooms[PT_MAX_FONT_ZOOMS];
	uint32_t zoom_count;
} pt_font_entry;

typedef struct pt_word_slot
{
	uint64_t hash;
	wv_font font;
	const draw_text_cache* cache;
	uint32_t len;
	int32_t width;
	char* text;
} pt_word_slot;

/* ---- Async resource tracking -------------------------------------------------------------------------------- */

/* How a ready job is answered. */
typedef enum pt_res_mode
{
	PT_RES_FAIL,  /* As failed: nothing can load it. */
	PT_RES_LOCAL, /* From the local file its url names. */
	PT_RES_DATA,  /* From the data: URL its url holds. */
	PT_RES_HTTP   /* From the scratch file its response was written into. */
} pt_res_mode;

typedef enum pt_job_state
{
	PT_JOB_FREE,
	PT_JOB_WAITING,  /* An HTTP job the session has no room for yet: a sweep starts it. */
	PT_JOB_FETCHING, /* An HTTP job whose response the session's callbacks are writing. */
	PT_JOB_DECODING, /* Handed to the decode strand, which reads and decodes what it names. */
	PT_JOB_READY     /* Waiting for the UI thread to answer its document. */
} pt_job_state;

/* One resource a document asked for. Only the UI thread takes a slot, starts it, answers it and retires it; it alone
   writes doc, request, kind and mode, and they stay put while the slot is taken. The session's callbacks touch only a
   fetching job: its state, ok, http_status, landed and a reference to its scratch file. The decode strand touches only a
   decoding job: it moves out the url of a local file or a data: URL and the reference to a response's scratch file,
   and gives back state, ok, decoded, text and image. A ticket names a job - its slot and the generation the slot was
   taken with - so a callback, decode or post that outlives its job, answered or cancelled with its document, finds
   nothing. */
typedef struct pt_res_job
{
	pt_job_state state;
	uint32_t generation;
	bool ok;
	uint32_t http_status;
	uint64_t http_id;
	pt_scratch_file* scratch; /* The job's reference; a callback writing to it holds one of its own. */
	wv_document* doc;
	uint32_t request;
	wv_resource_kind kind;
	pt_res_mode mode;
	char* url; /* The job's copy: a local path, a data: URL or the URL fetched. */
	size_t url_len;
	char* landed; /* Owned: where a fetch's redirects led, or NULL. */
	size_t landed_len;
	bool decoded; /* The decode strand answered it: text and image are what it made. */
	char* text;   /* Owned, text_len + 1 bytes: a decoded stylesheet. */
	size_t text_len;
	wv_image* image; /* Owned: a decoded image, with no texture until the UI thread answers the job. */
} pt_res_job;

/* A request made while every slot was taken: it waits, holding what take_job would have been given, for a slot to come
   free. */
typedef struct pt_res_deferred
{
	wv_document* doc;
	uint32_t request;
	wv_resource_kind kind;
	pt_res_mode mode;
	char* url; /* Owned, as a job's is. */
	size_t url_len;
} pt_res_deferred;

/* A ticket rides in a post's payload and in the callbacks' context pointer. */
_Static_assert(sizeof(uint64_t) <= PF_POST_PAYLOAD, "a resource ticket fits a post");
_Static_assert(sizeof(uintptr_t) >= sizeof(uint64_t), "a resource ticket fits a context pointer");

typedef struct pt_host_state
{
	const dd_allocator* alloc;
	dd_arena scratch;

	/* Standalone text / render resources when pf_run is not active. */
	bool text_host_open;
	draw_text_host text_host;
	draw_text_cache* standalone_cache;
	draw_atlas* standalone_atlas;
	draw_textures* standalone_textures;

	/* Font and word-width caches (UI thread only). */
	pt_font_entry fonts[PT_MAX_FONTS];
	uint32_t font_count;

	pt_word_slot* word_slots;
	size_t word_cap;
	size_t word_count;
	size_t word_bytes;
	dd_arena word_arena;

	/* Raised as each recording begins: a recording's textures stay until it has been drawn. */
	uint64_t recording;

	/* Async resource fetching. jobs_lock guards what pt_res_job shares: the UI thread takes, starts, answers and
	   retires jobs while the session's callbacks, on its worker and WinHTTP threads, write the fetching ones and the
	   decode strand the decoding ones. The jobs are shared rather than moved because a response arrives in pieces over
	   time on threads that cannot own it, and a document's cancel must reach its jobs wherever they are. The lock is
	   held only to read or change slots: never across file I/O, a post, decoding, a callback or an allocation. */
	web_async_session* session;
	bool network_open;
	sys_mutex jobs_lock;
	pt_res_job jobs[PT_MAX_IN_FLIGHT];

	/* Requests made while every slot was taken, oldest from deferred_head: the UI thread's alone. */
	pt_res_deferred* deferred;
	size_t deferred_head;
	size_t deferred_count;
	size_t deferred_cap;

	/* The decode strand: one thread of a scheduler of its own reads local files and decodes stylesheets and images,
	   one job at a time, so the UI thread does neither. decode_scratch is the strand's alone. Started and stopped on
	   the UI thread, and once stopped not started again until pt_host_shutdown. Its queue refuses every post before it
	   starts and after it stops. */
	sys_tasks* decode_tasks;
	bool decode_stopped;
	sys_queue decode_queue;
	sys_queue* decode_queue_ptr;
	sys_strand decode_strand;
	sys_task decode_items[PT_MAX_IN_FLIGHT];
	dd_arena decode_scratch;
	void (*decode_hook)(void* ctx); /* Tests only: runs on the strand before each decode. */
	void* decode_hook_ctx;
} pt_host_state;

static pt_host_state g_host;

/* ---- Font family resolution --------------------------------------------------------------------------------- */

static bool ascii_ieq(dd_string a, dd_string b)
{
	if (a.len != b.len)
	{
		return false;
	}
	for (size_t i = 0; i < a.len; ++i)
	{
		const uint8_t ca = (uint8_t)(a.p[i] >= 'A' && a.p[i] <= 'Z' ? a.p[i] + 32 : a.p[i]);
		const uint8_t cb = (uint8_t)(b.p[i] >= 'A' && b.p[i] <= 'Z' ? b.p[i] + 32 : b.p[i]);
		if (ca != cb)
		{
			return false;
		}
	}
	return true;
}

typedef struct pt_str_pair
{
	dd_string key;
	dd_string val;
} pt_str_pair;

static void append_family(dd_arena* out, char** buf, size_t* len, size_t* cap, dd_string family, bool* has_generic)
{
	static const dd_string generics[] = {
		DD_STR("serif"),   DD_STR("sans-serif"), DD_STR("monospace"), DD_STR("cursive"),
		DD_STR("fantasy"), DD_STR("system-ui"),  DD_STR("emoji"),     DD_STR("math"),
	};
	const size_t need = (*len != 0 ? 1u : 0u) + family.len + 1u;
	if (*len + need > *cap)
	{
		size_t new_cap = (*cap == 0 ? 256u : *cap * 2u);
		while (new_cap < *len + need)
		{
			new_cap *= 2u;
		}
		char* next = (char*)dd_arena_alloc_uninit(out, new_cap, 1);
		if (next == NULL)
		{
			return;
		}
		if (*len != 0)
		{
			memcpy(next, *buf, *len);
		}
		*buf = next;
		*cap = new_cap;
	}
	if (*len != 0)
	{
		(*buf)[(*len)++] = ',';
	}
	if (family.len != 0)
	{
		memcpy(*buf + *len, family.p, family.len);
		*len += family.len;
	}
	(*buf)[*len] = 0;
	for (size_t i = 0; i < sizeof generics / sizeof generics[0]; ++i)
	{
		if (ascii_ieq(family, generics[i]))
		{
			*has_generic = true;
			break;
		}
	}
}

dd_string pt_platform_font_families(dd_string css_families, dd_arena* out)
{
	static const pt_str_pair alternates[] = {
		{DD_STR("arial"), DD_STR("Helvetica")},       {DD_STR("helvetica"), DD_STR("Arial")},
		{DD_STR("courier"), DD_STR("Courier New")},   {DD_STR("courier new"), DD_STR("Courier")},
		{DD_STR("times"), DD_STR("Times New Roman")}, {DD_STR("times new roman"), DD_STR("Times")},
	};
	static const pt_str_pair css_generics[] = {
		{DD_STR("ui-serif"), DD_STR("serif")},
		{DD_STR("ui-sans-serif"), DD_STR("sans-serif")},
		{DD_STR("ui-monospace"), DD_STR("monospace")},
		{DD_STR("ui-rounded"), DD_STR("sans-serif")},
	};

	char* buf = NULL;
	size_t len = 0;
	size_t cap = 0;
	bool has_generic = false;
	size_t start = 0;

	while (start <= css_families.len)
	{
		size_t comma = css_families.len;
		for (size_t i = start; i < css_families.len; ++i)
		{
			if (css_families.p[i] == ',')
			{
				comma = i;
				break;
			}
		}
		size_t f_start = start;
		size_t f_end = comma;
		while (f_start < f_end && isspace(css_families.p[f_start]))
		{
			f_start++;
		}
		while (f_end > f_start && isspace(css_families.p[f_end - 1]))
		{
			f_end--;
		}
		const dd_string family = dd_string_make(css_families.p + f_start, f_end - f_start);
		if (family.len != 0)
		{
			bool matched_generic = false;
			for (size_t i = 0; i < sizeof css_generics / sizeof css_generics[0]; ++i)
			{
				if (ascii_ieq(family, css_generics[i].key))
				{
					append_family(out, &buf, &len, &cap, css_generics[i].val, &has_generic);
					matched_generic = true;
					break;
				}
			}
			if (!matched_generic)
			{
				append_family(out, &buf, &len, &cap, family, &has_generic);
				for (size_t i = 0; i < sizeof alternates / sizeof alternates[0]; ++i)
				{
					if (ascii_ieq(family, alternates[i].key))
					{
						append_family(out, &buf, &len, &cap, alternates[i].val, &has_generic);
					}
				}
			}
		}
		if (comma >= css_families.len)
		{
			break;
		}
		start = comma + 1;
	}

	if (!has_generic)
	{
		append_family(out, &buf, &len, &cap, dd_string_cstr("serif"), &has_generic);
	}
	if (buf == NULL)
	{
		return dd_string_cstr("serif");
	}
	return dd_string_make((const uint8_t*)buf, len);
}

/* ---- Standalone text/atlas/textures management -------------------------------------------------------------- */

dd_status pt_host_ensure_standalone_text(void)
{
	if (g_host.standalone_cache != NULL)
	{
		return DD_OK;
	}
	if (!g_host.text_host_open)
	{
		const dd_status st = pt_text_host_create(g_host.alloc, &g_host.text_host);
		if (st != DD_OK)
		{
			return st;
		}
		g_host.text_host_open = true;
	}
	draw_text_cache_config cfg;
	memset(&cfg, 0, sizeof cfg);
	cfg.fonts = 512;
	cfg.entries = 4096;
	cfg.arena_bytes = (size_t)4 * 1024 * 1024;
	cfg.scratch_glyphs = 16384;
	cfg.scratch_lines = 2048;
	return draw_text_cache_create(&g_host.text_host, &cfg, g_host.alloc, &g_host.standalone_cache);
}

dd_status pt_host_ensure_standalone_render(void)
{
	const dd_status st = pt_host_ensure_standalone_text();
	if (st != DD_OK)
	{
		return st;
	}
	if (g_host.standalone_atlas == NULL)
	{
		draw_atlas_config acfg;
		memset(&acfg, 0, sizeof acfg);
		acfg.initial_side = 512;
		acfg.max_side = 2048;
		acfg.colour_max_side = 0;
		acfg.max_glyph_side = 256;
		acfg.entries = 8192;
		const dd_status ast = draw_atlas_create(&g_host.text_host, &acfg, g_host.alloc, &g_host.standalone_atlas);
		if (ast != DD_OK)
		{
			return ast;
		}
	}
	if (g_host.standalone_textures == NULL)
	{
		draw_textures_config tcfg;
		memset(&tcfg, 0, sizeof tcfg);
		tcfg.slots = 4096;
		tcfg.alloc = g_host.alloc;
		const dd_status tst = draw_textures_create(&tcfg, g_host.alloc, &g_host.standalone_textures);
		if (tst != DD_OK)
		{
			return tst;
		}
	}
	return DD_OK;
}

void pt_host_release_standalone(void)
{
	if (g_host.standalone_textures != NULL)
	{
		draw_textures_destroy(g_host.standalone_textures, g_host.alloc);
		g_host.standalone_textures = NULL;
	}
	if (g_host.standalone_atlas != NULL)
	{
		draw_atlas_destroy(g_host.standalone_atlas, g_host.alloc);
		g_host.standalone_atlas = NULL;
	}
	if (g_host.standalone_cache != NULL)
	{
		draw_text_cache_destroy(g_host.standalone_cache, g_host.alloc);
		g_host.standalone_cache = NULL;
	}
	if (g_host.text_host_open)
	{
		pt_text_host_destroy(&g_host.text_host, g_host.alloc);
		g_host.text_host_open = false;
	}
}

draw_text_cache* pt_host_text_cache(void)
{
	if (pf_is_running())
	{
		return pf_text_cache();
	}
	if (g_host.standalone_cache == NULL)
	{
		(void)pt_host_ensure_standalone_text();
	}
	return g_host.standalone_cache;
}

draw_textures* pt_host_textures(void)
{
	draw_textures* pf_tex = pf_textures();
	if (pf_tex != NULL)
	{
		return pf_tex;
	}
	if (g_host.standalone_textures == NULL)
	{
		(void)pt_host_ensure_standalone_render();
	}
	return g_host.standalone_textures;
}

draw_atlas* pt_host_atlas(void)
{
	return g_host.standalone_atlas;
}

/* ---- wv_host font and measurement --------------------------------------------------------------------------- */

static void font_metrics_of(draw_text_cache* cache, draw_font face, wv_font_metrics* metrics)
{
	if (metrics != NULL)
	{
		draw_font_info info;
		memset(&info, 0, sizeof info);
		(void)draw_font_metrics(cache, face, &info);
		metrics->height = info.height;
		metrics->ascent = info.ascent;
		metrics->descent = info.descent;
		metrics->x_height = info.x_height;
		metrics->draw_spaces = true;
	}
}

static wv_font host_create_font(void* ctx, const wv_font_desc* desc, wv_font_metrics* metrics)
{
	(void)ctx;
	draw_text_cache* cache = pt_host_text_cache();
	if (cache == NULL || desc == NULL)
	{
		return 0;
	}
	const dd_arena_mark mark = dd_arena_save(&g_host.scratch);
	const dd_string raw = desc->face != NULL ? dd_string_cstr(desc->face) : dd_string_make(NULL, 0);
	const dd_string list = pt_platform_font_families(raw, &g_host.scratch);
	uint8_t resolved_buf[256];
	size_t resolved_len = 0;
	dd_string family = dd_string_cstr("serif");
	if (draw_font_family_resolve(cache, list, dd_slice_u8_make(resolved_buf, sizeof resolved_buf), &resolved_len) ==
	        DD_OK &&
	    resolved_len > 0 && resolved_len < sizeof resolved_buf)
	{
		resolved_buf[resolved_len] = 0;
		family = dd_string_make(resolved_buf, resolved_len);
	}
	const float size = (float)(desc->size > 0 ? desc->size : 1);
	const int32_t weight = desc->weight > 0 ? desc->weight : 400;

	/* Reuse an existing identical entry in the table. */
	for (uint32_t i = 0; i < g_host.font_count; ++i)
	{
		const pt_font_entry* e = &g_host.fonts[i];
		if (e->size == size && e->weight == weight && e->italic == desc->italic && e->underline == desc->underline &&
		    e->strikeout == desc->strikeout && dd_string_eq(dd_string_cstr(e->family), family))
		{
			font_metrics_of(cache, e->face, metrics);
			dd_arena_restore(&g_host.scratch, mark);
			return (wv_font)(i + 1);
		}
	}

	/* With every entry in use, a further font shows in the one nearest in size, then weight, rather than not at all. */
	if (g_host.font_count == PT_MAX_FONTS)
	{
		uint32_t nearest = 0;
		float least = FLT_MAX;
		for (uint32_t i = 0; i < g_host.font_count; ++i)
		{
			const pt_font_entry* e = &g_host.fonts[i];
			const float apart = fabsf(e->size - size) * 1000.0f + fabsf((float)(e->weight - weight));
			if (apart < least)
			{
				least = apart;
				nearest = i;
			}
		}
		font_metrics_of(cache, g_host.fonts[nearest].face, metrics);
		dd_arena_restore(&g_host.scratch, mark);
		return (wv_font)(nearest + 1);
	}

	draw_font_desc dfd;
	memset(&dfd, 0, sizeof dfd);
	dfd.family = family;
	dfd.size = size;
	dfd.weight = weight;
	dfd.italic = desc->italic;
	dfd.exact_size = true;
	draw_font face = 0;
	if (draw_font_make(cache, &dfd, &face) != DD_OK || face == 0)
	{
		dd_arena_restore(&g_host.scratch, mark);
		return 0;
	}
	font_metrics_of(cache, face, metrics);
	pt_font_entry* e = &g_host.fonts[g_host.font_count++];
	memset(e, 0, sizeof *e);
	e->face = face;
	const size_t copy = family.len < sizeof e->family - 1 ? family.len : sizeof e->family - 1;
	memcpy(e->family, family.p, copy);
	e->family[copy] = 0;
	e->size = size;
	e->weight = weight;
	e->italic = desc->italic;
	e->underline = desc->underline;
	e->strikeout = desc->strikeout;
	dd_arena_restore(&g_host.scratch, mark);
	return (wv_font)g_host.font_count;
}

static void host_destroy_font(void* ctx, wv_font font)
{
	(void)ctx;
	(void)font;
}

static const pt_font_entry* font_entry_of(wv_font font)
{
	if (font == 0 || font > g_host.font_count)
	{
		return NULL;
	}
	return &g_host.fonts[font - 1];
}

static draw_font zoomed_face(wv_font font, double zoom)
{
	if (font == 0 || font > g_host.font_count)
	{
		return 0;
	}
	pt_font_entry* e = &g_host.fonts[font - 1];
	const int32_t hundredths = (int32_t)llround(zoom * 100.0);
	if (hundredths == 100)
	{
		return e->face;
	}
	for (uint32_t i = 0; i < e->zoom_count; ++i)
	{
		if (e->zooms[i].hundredths == hundredths)
		{
			return e->zooms[i].face;
		}
	}
	draw_text_cache* cache = pt_host_text_cache();
	if (cache == NULL)
	{
		return e->face;
	}
	draw_font_desc dfd;
	memset(&dfd, 0, sizeof dfd);
	dfd.family = dd_string_cstr(e->family);
	dfd.size = (float)fmax(1.0, (double)e->size * zoom);
	dfd.weight = e->weight;
	dfd.italic = e->italic;
	dfd.exact_size = true;
	draw_font face = 0;
	if (draw_font_make(cache, &dfd, &face) != DD_OK || face == 0)
	{
		return e->face;
	}
	if (e->zoom_count < PT_MAX_FONT_ZOOMS)
	{
		e->zooms[e->zoom_count].hundredths = hundredths;
		e->zooms[e->zoom_count].face = face;
		e->zoom_count++;
	}
	return face;
}

static uint64_t hash_word(const draw_text_cache* cache, wv_font font, dd_string text)
{
	uint64_t h = UINT64_C(14695981039346656037);
	const uintptr_t cp = (uintptr_t)cache;
	for (size_t i = 0; i < sizeof cp; ++i)
	{
		h ^= (uint8_t)((cp >> (i * 8)) & 0xFFu);
		h *= UINT64_C(1099511628211);
	}
	for (size_t i = 0; i < sizeof font; ++i)
	{
		h ^= (uint8_t)((font >> (i * 8)) & 0xFFu);
		h *= UINT64_C(1099511628211);
	}
	for (size_t i = 0; i < text.len; ++i)
	{
		h ^= text.p[i];
		h *= UINT64_C(1099511628211);
	}
	return h == 0 ? 1 : h;
}

static void word_cache_reset(void)
{
	if (g_host.word_slots != NULL)
	{
		memset(g_host.word_slots, 0, g_host.word_cap * sizeof g_host.word_slots[0]);
	}
	g_host.word_count = 0;
	g_host.word_bytes = 0;
	dd_arena_free(&g_host.word_arena);
	dd_arena_init_growable(&g_host.word_arena, g_host.alloc, 64 * 1024);
}

static bool word_cache_grow(void)
{
	const size_t new_cap = g_host.word_cap == 0 ? 8192 : g_host.word_cap * 2;
	pt_word_slot* next = (pt_word_slot*)dd_alloc(g_host.alloc, new_cap * sizeof *next);
	if (next == NULL)
	{
		return false;
	}
	memset(next, 0, new_cap * sizeof *next);
	for (size_t i = 0; i < g_host.word_cap; ++i)
	{
		const pt_word_slot* s = &g_host.word_slots[i];
		if (s->hash == 0)
		{
			continue;
		}
		size_t idx = (size_t)s->hash & (new_cap - 1);
		while (next[idx].hash != 0)
		{
			idx = (idx + 1) & (new_cap - 1);
		}
		next[idx] = *s;
	}
	if (g_host.word_slots != NULL)
	{
		dd_free(g_host.alloc, g_host.word_slots, g_host.word_cap * sizeof *next);
	}
	g_host.word_slots = next;
	g_host.word_cap = new_cap;
	return true;
}

static int host_text_width(void* ctx, wv_font font, dd_string text)
{
	(void)ctx;
	const pt_font_entry* entry = font_entry_of(font);
	draw_text_cache* cache = pt_host_text_cache();
	if (entry == NULL || cache == NULL || text.len == 0)
	{
		return 0;
	}
	if (g_host.word_count > PT_WORD_CACHE_LIMIT || g_host.word_bytes > PT_WORD_CACHE_BYTES)
	{
		word_cache_reset();
	}
	if (text.len > PT_WORD_CACHE_LONGEST ||
	    ((g_host.word_cap == 0 || (g_host.word_count + 1) * 2 > g_host.word_cap) && !word_cache_grow()))
	{
		ld_size sz = {0, 0};
		(void)draw_text_measure(cache, entry->face, DRAW_TEXT_SINGLE_LINE, text, 1000000, 1000, &sz);
		return sz.width;
	}
	const uint64_t h = hash_word(cache, font, text);
	size_t idx = (size_t)h & (g_host.word_cap - 1);
	while (g_host.word_slots[idx].hash != 0)
	{
		const pt_word_slot* s = &g_host.word_slots[idx];
		if (s->hash == h && s->font == font && s->cache == cache && s->len == text.len &&
		    memcmp(s->text, text.p, text.len) == 0)
		{
			return s->width;
		}
		idx = (idx + 1) & (g_host.word_cap - 1);
	}

	ld_size sz = {0, 0};
	(void)draw_text_measure(cache, entry->face, DRAW_TEXT_SINGLE_LINE, text, 1000000, 1000, &sz);
	char* copy = (char*)dd_arena_alloc_uninit(&g_host.word_arena, text.len + 1, 1);
	if (copy != NULL)
	{
		memcpy(copy, text.p, text.len);
		copy[text.len] = 0;
		g_host.word_slots[idx].hash = h;
		g_host.word_slots[idx].font = font;
		g_host.word_slots[idx].cache = cache;
		g_host.word_slots[idx].len = (uint32_t)text.len;
		g_host.word_slots[idx].width = sz.width;
		g_host.word_slots[idx].text = copy;
		g_host.word_count++;
		g_host.word_bytes += text.len + 1;
	}
	return sz.width;
}

/* ---- SVG images and image decoding ------------------------------------------------------------------------ */

/* A grey box with a cross, for a drawing whose shapes cannot be drawn. */
static bool make_placeholder(wv_image* img)
{
	const int32_t bw = img->size.width;
	const int32_t bh = img->size.height;
	size_t stride = 0;
	size_t bytes = 0;
	if (!draw_surface_layout(DD_PIXEL_BGRA8, bw, bh, &stride, &bytes))
	{
		return false;
	}
	uint8_t* pixels = (uint8_t*)dd_alloc(img->alloc, bytes);
	if (pixels == NULL)
	{
		return false;
	}
	dd_image_slice slice;
	if (draw_surface_make(dd_slice_u8_make(pixels, bytes), DD_PIXEL_BGRA8, bw, bh, &slice) != DD_OK)
	{
		dd_free(img->alloc, pixels, bytes);
		return false;
	}
	const uint32_t fill = 0xFFEEEEEEu;
	const uint32_t border = 0xFF999999u;
	const uint32_t diag = 0xFFBBBBBBu;
	for (int32_t y = 0; y < bh; ++y)
	{
		uint32_t* row = (uint32_t*)(void*)(pixels + (size_t)y * stride);
		for (int32_t x = 0; x < bw; ++x)
		{
			row[x] = (y == 0 || y == bh - 1 || x == 0 || x == bw - 1) ? border : fill;
		}
		if (y > 0 && y < bh - 1)
		{
			const int32_t d = bh > 1 ? y * (bw - 1) / (bh - 1) : 0;
			row[d] = diag;
			row[bw - 1 - d] = diag;
		}
	}
	img->pixels = pixels;
	img->pixel_bytes = bytes;
	img->view = dd_image_slice_view(slice);
	img->stand_in = true;
	return true;
}

/* The image of an SVG's text: a copy of it, drawn when its size on the page is known, or a placeholder. */
static wv_image* make_svg_image(dd_string text)
{
	wv_size size = {0, 0};
	if (!pt_svg_size(text, &size))
	{
		return NULL;
	}
	wv_image* img = (wv_image*)dd_alloc(g_host.alloc, sizeof *img);
	if (img == NULL)
	{
		return NULL;
	}
	memset(img, 0, sizeof *img);
	img->alloc = g_host.alloc;
	img->size = size;
	bool made = false;
	if (pt_svg_kind_of(text) == PT_SVG_UNDRAWABLE)
	{
		made = make_placeholder(img);
	}
	else
	{
		img->svg = (uint8_t*)dd_alloc(img->alloc, text.len);
		made = img->svg != NULL;
		if (made)
		{
			memcpy(img->svg, text.p, text.len);
			img->svg_len = text.len;
		}
	}
	if (!made)
	{
		dd_free(img->alloc, img, sizeof *img);
		return NULL;
	}
	return img;
}

/* The image of a decoded block, which it takes. Like a drawing, it is made with no texture, on any thread. */
static wv_image* make_image_from_block(const pf_image_block* block)
{
	wv_image* img = (wv_image*)dd_alloc(g_host.alloc, sizeof *img);
	if (img == NULL)
	{
		dd_block_free(&block->header, g_host.alloc);
		return NULL;
	}
	memset(img, 0, sizeof *img);
	img->alloc = g_host.alloc;
	img->block = block;
	img->view = pf_image_view(block);
	img->size.width = img->view.width;
	img->size.height = img->view.height;
	return img;
}

/* Puts an image in the texture table as it is answered, on the UI thread, which owns the table. */
static void give_texture(wv_image* img)
{
	if (img == NULL || img->tex_table != NULL)
	{
		return;
	}
	img->tex_table = pt_host_textures();
	if (img->tex_table != NULL && img->view.pixels != NULL)
	{
		(void)draw_textures_put(img->tex_table, img->view, &img->tex);
	}
}

void pt_release_image(wv_image* img)
{
	if (img == NULL)
	{
		return;
	}
	if (img->tex.generation != 0 && img->tex_table != NULL)
	{
		draw_textures_remove(img->tex_table, img->tex);
	}
	for (int32_t i = 0; i < img->variant_count; ++i)
	{
		if (img->variants[i].tex.generation != 0 && img->tex_table != NULL)
		{
			draw_textures_remove(img->tex_table, img->variants[i].tex);
		}
	}
	if (img->block != NULL)
	{
		dd_block_free(&img->block->header, img->alloc);
	}
	if (img->pixels != NULL)
	{
		dd_free(img->alloc, img->pixels, img->pixel_bytes);
	}
	if (img->svg != NULL)
	{
		dd_free(img->alloc, img->svg, img->svg_len);
	}
	dd_free(img->alloc, img, sizeof *img);
}

static void host_release_image(void* ctx, wv_image* img)
{
	(void)ctx;
	pt_release_image(img);
}

static wv_size host_image_size(void* ctx, const wv_image* img)
{
	(void)ctx;
	const wv_size none = {0, 0};
	return img != NULL ? img->size : none;
}

static bool host_image_stand_in(void* ctx, const wv_image* img)
{
	(void)ctx;
	return img != NULL && img->stand_in;
}

/* Reads a stylesheet into out, or decodes an image with out for its working memory, which it gives back. Safe on any
   thread: the image is made with no texture. */
static void decode_local_resource(wv_resource_kind kind, dd_string path, dd_arena* out, bool* ok, dd_string* text,
                                  wv_image** image)
{
	*ok = false;
	*text = dd_string_make(NULL, 0);
	*image = NULL;
	if (kind == WV_RESOURCE_STYLESHEET)
	{
		*ok = pt_read_local_file(path, PT_MAX_RESOURCE_BYTES, out, text) == DD_OK;
		return;
	}
	const dd_arena_mark mark = dd_arena_save(out);
	dd_pack pack = dd_pack_alloc(g_host.alloc);
	const pf_image_block* block = NULL;
	if (pf_image_load_file(path, NULL, &pack, out, &block) == DD_OK && block != NULL && pf_image_success(block))
	{
		*image = make_image_from_block(block);
		*ok = *image != NULL;
	}
	else
	{
		if (block != NULL)
		{
			dd_block_free(&block->header, g_host.alloc);
		}
		dd_string svg_text = dd_string_make(NULL, 0);
		if (pt_read_local_file(path, PT_MAX_RESOURCE_BYTES, out, &svg_text) == DD_OK && svg_text.len != 0)
		{
			*image = make_svg_image(svg_text);
			*ok = *image != NULL;
		}
	}
	dd_arena_restore(out, mark);
}

pt_data_result pt_read_data_url(wv_resource_kind kind, dd_string url, dd_arena* out)
{
	pt_data_result res;
	memset(&res, 0, sizeof res);
	web_data_url parsed;
	memset(&parsed, 0, sizeof parsed);
	size_t need = 0;
	if (web_data_url_parse(url, out, dd_slice_u8_make(NULL, 0), &parsed, &need) != DD_TOO_SMALL && need == 0)
	{
		return res;
	}
	uint8_t* buf = (uint8_t*)dd_arena_alloc_uninit(out, need + 1, 1);
	if (buf == NULL)
	{
		return res;
	}
	memset(&parsed, 0, sizeof parsed);
	if (web_data_url_parse(url, out, dd_slice_u8_make(buf, need + 1), &parsed, &need) != DD_OK)
	{
		return res;
	}
	if (kind == WV_RESOURCE_STYLESHEET)
	{
		res.text = parsed.data;
		res.ok = res.text.len != 0;
		return res;
	}
	const dd_view_u8 bytes = dd_string_bytes(parsed.data);
	dd_pack pack = dd_pack_alloc(g_host.alloc);
	const pf_image_block* block = NULL;
	if (pf_image_load_memory(bytes, NULL, &pack, out, &block) == DD_OK && block != NULL && pf_image_success(block))
	{
		res.image = make_image_from_block(block);
		if (res.image != NULL)
		{
			res.ok = true;
			res.dimensions = res.image->size;
		}
		return res;
	}
	if (block != NULL)
	{
		dd_block_free(&block->header, g_host.alloc);
	}
	res.image = make_svg_image(parsed.data);
	if (res.image != NULL)
	{
		res.ok = true;
		res.dimensions = res.image->size;
	}
	return res;
}

/* ---- Async resource loading --------------------------------------------------------------------------------- */

/* The local path a resource names, or empty when it names none. A file URL's path is decoded once, its query and
   fragment left off; a plain path ends at its first '?' or '#'. */
static dd_string local_resource_path(dd_string url, dd_arena* out)
{
	dd_string path = url;
	if (pt_is_file_url(url))
	{
		path = pt_file_url_path(url, out);
	}
	else
	{
		for (size_t i = 0; i < url.len; ++i)
		{
			if (url.p[i] == '?' || url.p[i] == '#')
			{
				path = dd_string_make(url.p, i);
				break;
			}
		}
	}
	const bool drive = path.len >= 3 && isalpha(path.p[0]) && path.p[1] == ':' &&
	                   (path.p[2] == '/' || path.p[2] == '\\');
	const bool rooted = path.len > 0 && (path.p[0] == '/' || path.p[0] == '\\');
	return drive || rooted ? path : dd_string_make(NULL, 0);
}

/* ---- Resource jobs ------------------------------------------------------------------------------------------ */

/* A job's ticket: its slot and the generation the slot was taken with. A generation is never 0, so neither is a
   ticket. */
static uint64_t job_ticket(uint32_t index, uint32_t generation)
{
	return ((uint64_t)generation << 32) | index;
}

/* The job a ticket names, or NULL once it has been answered or cancelled. jobs_lock is held. */
static pt_res_job* job_of(uint64_t ticket)
{
	const uint32_t index = (uint32_t)(ticket & UINT32_MAX);
	if (index >= PT_MAX_IN_FLIGHT)
	{
		return NULL;
	}
	pt_res_job* j = &g_host.jobs[index];
	return j->state != PT_JOB_FREE && j->generation == (uint32_t)(ticket >> 32) ? j : NULL;
}

/* Frees a job's slot, keeping its generation so that the job's ticket stays dead. jobs_lock is held, and the caller has
   taken what the job owned. */
static void retire_locked(pt_res_job* j)
{
	const uint32_t generation = j->generation;
	memset(j, 0, sizeof *j);
	j->generation = generation;
}

/* Tells the UI thread, from any thread, that a job is ready. A post refused - no run is going, as in tests and
   --render - or dropped because the page view is not shown loses nothing: the job stays ready, and a sweep answers
   it. */
static void post_ready(uint64_t ticket)
{
	(void)pf_post(&pt_app()->page_view.view, PT_POST_RESOURCE, 0, dd_view_of(&ticket, sizeof ticket));
}

/* Takes a free slot for a request, the job owning url from then on: false when every slot is taken. A web address
   waits for the session, a local file or a data: URL is to be decoded, and what nothing can load is ready to fail. */
static bool take_job(wv_document* doc, uint32_t request, wv_resource_kind kind, pt_res_mode mode, char* url,
                     size_t url_len, uint64_t* ticket)
{
	bool taken = false;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	for (uint32_t i = 0; i < PT_MAX_IN_FLIGHT && !taken; ++i)
	{
		pt_res_job* j = &g_host.jobs[i];
		if (j->state == PT_JOB_FREE)
		{
			const uint32_t generation = j->generation == UINT32_MAX ? 1u : j->generation + 1u;
			memset(j, 0, sizeof *j);
			j->generation = generation;
			j->state = mode == PT_RES_HTTP ? PT_JOB_WAITING : mode == PT_RES_FAIL ? PT_JOB_READY : PT_JOB_DECODING;
			j->ok = mode != PT_RES_FAIL;
			j->doc = doc;
			j->request = request;
			j->kind = kind;
			j->mode = mode;
			j->url = url;
			j->url_len = url_len;
			*ticket = job_ticket(i, generation);
			taken = true;
		}
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	return taken;
}

/* The ticket of a job in state, or 0 when there is none. */
static uint64_t next_ticket(pt_job_state state)
{
	uint64_t ticket = 0;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	for (uint32_t i = 0; i < PT_MAX_IN_FLIGHT && ticket == 0; ++i)
	{
		if (g_host.jobs[i].state == state)
		{
			ticket = job_ticket(i, g_host.jobs[i].generation);
		}
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	return ticket;
}

/* The ticket of the lowest waiting job, or 0 when there is none or the jobs fetching fill the session. Saves making a
   scratch file for a fetch the session would refuse. */
static uint64_t next_waiting(void)
{
	uint64_t ticket = 0;
	uint32_t fetching = 0;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	for (uint32_t i = 0; i < PT_MAX_IN_FLIGHT; ++i)
	{
		const pt_res_job* j = &g_host.jobs[i];
		fetching += j->state == PT_JOB_FETCHING ? 1u : 0u;
		if (ticket == 0 && j->state == PT_JOB_WAITING)
		{
			ticket = job_ticket(i, j->generation);
		}
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	return fetching < PT_SESSION_REQUESTS ? ticket : 0;
}

/* Lets go of what a job retired unanswered owned, cancelling its fetch. */
static void drop_job(const pt_res_job* job)
{
	if (job->state == PT_JOB_FETCHING && job->http_id != 0 && g_host.session != NULL)
	{
		web_async_cancel(g_host.session, job->http_id);
	}
	if (job->scratch != NULL)
	{
		pt_scratch_file_discard(job->scratch);
		pt_scratch_file_release(job->scratch);
	}
	if (job->url != NULL)
	{
		dd_free(g_host.alloc, job->url, job->url_len + 1);
	}
	if (job->landed != NULL)
	{
		dd_free(g_host.alloc, job->landed, job->landed_len + 1);
	}
	if (job->text != NULL)
	{
		dd_free(g_host.alloc, job->text, job->text_len + 1);
	}
	pt_release_image(job->image);
}

/* ---- Resource jobs: the decode strand ----------------------------------------------------------------------- */

static char* dup_cstr_alloc(dd_string s)
{
	char* p = (char*)dd_alloc(g_host.alloc, s.len + 1);
	if (p == NULL)
	{
		return NULL;
	}
	if (s.len != 0)
	{
		memcpy(p, s.p, s.len);
	}
	p[s.len] = 0;
	return p;
}

/* Reads and decodes what a job names - a stylesheet's text into out, or an image with no texture, out lending the
   decoder its working memory - on any thread. */
static void decode_resource(wv_resource_kind kind, pt_res_mode mode, uint32_t http_status, dd_string url,
                            const pt_scratch_file* scratch, dd_arena* out, bool* ok, dd_string* text, wv_image** image)
{
	*ok = false;
	*text = dd_string_make(NULL, 0);
	*image = NULL;
	switch (mode)
	{
	case PT_RES_FAIL: break;
	case PT_RES_LOCAL: decode_local_resource(kind, url, out, ok, text, image); break;
	case PT_RES_DATA:
	{
		const pt_data_result data = pt_read_data_url(kind, url, out);
		*ok = data.ok;
		*text = data.text;
		*image = data.image;
		break;
	}
	case PT_RES_HTTP:
		if (http_status < 400 && scratch != NULL)
		{
			decode_local_resource(kind, pt_scratch_file_path(scratch), out, ok, text, image);
		}
		break;
	}
}

/* Decodes one job on the strand, outside the lock, and gives the job what it made if the job is still waiting for it.
   A job answered or cancelled meanwhile, its document gone, leaves its ticket stale, and what was made for it is let
   go here: an image with no texture needs nothing of the UI thread. */
static void decode_task(void* ctx, dd_view_u8 payload)
{
	(void)ctx;
	uint64_t ticket = 0;
	if (payload.len != sizeof ticket)
	{
		return;
	}
	memcpy(&ticket, payload.p, sizeof ticket);

	wv_resource_kind kind = WV_RESOURCE_STYLESHEET;
	pt_res_mode mode = PT_RES_FAIL;
	uint32_t http_status = 0;
	char* url = NULL;
	size_t url_len = 0;
	pt_scratch_file* scratch = NULL;
	bool taken = false;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	pt_res_job* j = job_of(ticket);
	if (j != NULL && j->state == PT_JOB_DECODING)
	{
		kind = j->kind;
		mode = j->mode;
		http_status = j->http_status;
		/* A fetched job keeps its url: the UI thread may still be starting the fetch with it. */
		if (mode != PT_RES_HTTP)
		{
			url = j->url;
			url_len = j->url_len;
			j->url = NULL;
			j->url_len = 0;
		}
		scratch = j->scratch;
		j->scratch = NULL;
		taken = true;
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	if (!taken)
	{
		return;
	}

	if (g_host.decode_hook != NULL)
	{
		g_host.decode_hook(g_host.decode_hook_ctx);
	}
	const dd_arena_mark mark = dd_arena_save(&g_host.decode_scratch);
	bool ok = false;
	dd_string made = dd_string_make(NULL, 0);
	wv_image* image = NULL;
	decode_resource(kind, mode, http_status, dd_string_make((const uint8_t*)url, url_len), scratch,
	                &g_host.decode_scratch, &ok, &made, &image);
	char* text = NULL;
	size_t text_len = 0;
	if (made.len != 0)
	{
		text = dup_cstr_alloc(made);
		text_len = text != NULL ? made.len : 0;
		ok = ok && text != NULL;
	}
	dd_arena_restore(&g_host.decode_scratch, mark);
	if (url != NULL)
	{
		dd_free(g_host.alloc, url, url_len + 1);
	}
	pt_scratch_file_release(scratch);

	bool kept = false;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	j = job_of(ticket);
	if (j != NULL && j->state == PT_JOB_DECODING)
	{
		j->state = PT_JOB_READY;
		j->decoded = true;
		j->ok = ok;
		j->text = text;
		j->text_len = text_len;
		j->image = image;
		kept = true;
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	if (kept)
	{
		post_ready(ticket);
		return;
	}
	if (text != NULL)
	{
		dd_free(g_host.alloc, text, text_len + 1);
	}
	pt_release_image(image);
}

/* Hands a decoding job to the strand. When the strand refuses it - never started, as in tests and console modes,
   stopped or full - the job is made ready undecoded, and the UI thread decodes it as it answers it. */
static void begin_decode(uint64_t ticket)
{
	if (sys_queue_post(&g_host.decode_queue, decode_task, NULL, dd_view_of(&ticket, sizeof ticket)) == DD_OK)
	{
		return;
	}
	bool ready = false;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	pt_res_job* j = job_of(ticket);
	if (j != NULL && j->state == PT_JOB_DECODING)
	{
		j->state = PT_JOB_READY;
		ready = true;
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	if (ready)
	{
		post_ready(ticket);
	}
}

/* ---- Resource jobs: the session's callbacks ----------------------------------------------------------------- */

/* Each runs on a session thread with the job's ticket as its context, and touches the job only while it is fetching.
   The last hands a whole response to the decode strand. */

/* Where the response came from, once, before its headers. */
static void http_res_url(void* ctx, dd_string url)
{
	char* landed = dup_cstr_alloc(url);
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	pt_res_job* j = job_of((uint64_t)(uintptr_t)ctx);
	if (landed != NULL && j != NULL && j->state == PT_JOB_FETCHING && j->landed == NULL)
	{
		j->landed = landed;
		j->landed_len = url.len;
		landed = NULL;
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	if (landed != NULL)
	{
		dd_free(g_host.alloc, landed, url.len + 1);
	}
}

static void http_res_headers(void* ctx, int32_t status, dd_string content_type, uint64_t content_length,
                             dd_string content_range)
{
	(void)content_type;
	(void)content_length;
	(void)content_range;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	pt_res_job* j = job_of((uint64_t)(uintptr_t)ctx);
	if (j != NULL && j->state == PT_JOB_FETCHING)
	{
		j->http_status = status > 0 ? (uint32_t)status : 0u;
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
}

/* A reference to a fetching job's scratch file, to write or close outside the lock; NULL once the job is gone. */
static pt_scratch_file* fetching_scratch(uint64_t ticket)
{
	pt_scratch_file* f = NULL;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	const pt_res_job* j = job_of(ticket);
	if (j != NULL && j->state == PT_JOB_FETCHING && j->scratch != NULL)
	{
		f = j->scratch;
		pt_scratch_file_retain(f);
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	return f;
}

static void http_res_data(void* ctx, dd_view_u8 bytes)
{
	pt_scratch_file* f = fetching_scratch((uint64_t)(uintptr_t)ctx);
	if (f != NULL)
	{
		pt_scratch_file_write(f, bytes);
		pt_scratch_file_release(f);
	}
}

/* A whole response under 400 goes to the decode strand; anything else is ready to fail. */
static void http_res_finish(uint64_t ticket, bool ok)
{
	pt_scratch_file* f = fetching_scratch(ticket);
	const bool whole = f != NULL && pt_scratch_file_close(f);
	bool finished = false;
	bool decode = false;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	pt_res_job* j = job_of(ticket);
	if (j != NULL && j->state == PT_JOB_FETCHING)
	{
		decode = ok && whole && j->http_status < 400;
		j->state = decode ? PT_JOB_DECODING : PT_JOB_READY;
		j->ok = decode;
		finished = true;
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	pt_scratch_file_release(f);
	if (decode)
	{
		begin_decode(ticket);
	}
	else if (finished)
	{
		post_ready(ticket);
	}
}

static void http_res_complete(void* ctx)
{
	http_res_finish((uint64_t)(uintptr_t)ctx, true);
}

static void http_res_error(void* ctx, dd_string message)
{
	(void)message;
	http_res_finish((uint64_t)(uintptr_t)ctx, false);
}

/* ---- Resource jobs: the UI thread's side -------------------------------------------------------------------- */

/* Starts fetching a waiting job. False when the session has no room, and the job waits for a later sweep; a job that
   cannot be fetched is made ready, to be answered as failed. */
static bool start_http(uint64_t ticket)
{
	pt_scratch_file* scratch = pt_scratch_file_create(g_host.alloc, dd_string_cstr("pot"));
	dd_string url = dd_string_make(NULL, 0);
	bool fetch = false;
	bool failed = false;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	pt_res_job* j = job_of(ticket);
	if (j != NULL && j->state == PT_JOB_WAITING)
	{
		if (g_host.session == NULL || scratch == NULL)
		{
			j->state = PT_JOB_READY;
			j->ok = false;
			failed = true;
		}
		else
		{
			/* Only this thread retires a job, so its url stays put while it is fetched. */
			j->state = PT_JOB_FETCHING;
			j->scratch = scratch;
			scratch = NULL;
			url = dd_string_make((const uint8_t*)j->url, j->url_len);
			fetch = true;
		}
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	pt_scratch_file_release(scratch);
	if (failed)
	{
		post_ready(ticket);
	}
	if (!fetch)
	{
		return true;
	}

	web_async_callbacks cb;
	memset(&cb, 0, sizeof cb);
	cb.ctx = (void*)(uintptr_t)ticket;
	cb.url = http_res_url;
	cb.headers = http_res_headers;
	cb.data = http_res_data;
	cb.complete = http_res_complete;
	cb.error = http_res_error;
	web_request req;
	memset(&req, 0, sizeof req);
	req.max_response_bytes = PT_MAX_RESOURCE_BYTES;
	uint64_t id = 0;
	const dd_status st = web_async_get(g_host.session, url, &req, &cb, &id, NULL);

	/* The callbacks may have finished the job already; nothing else can have retired it. */
	pt_scratch_file* unused = NULL;
	bool ready = false;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	j = job_of(ticket);
	if (j != NULL && j->state == PT_JOB_FETCHING)
	{
		if (st == DD_OK)
		{
			j->http_id = id;
		}
		else
		{
			/* Nothing started, so no callback holds the file. */
			unused = j->scratch;
			j->scratch = NULL;
			j->state = st == DD_LIMIT ? PT_JOB_WAITING : PT_JOB_READY;
			j->ok = false;
			ready = st != DD_LIMIT;
		}
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	pt_scratch_file_release(unused);
	if (ready)
	{
		post_ready(ticket);
	}
	return st != DD_LIMIT;
}

/* Starts what waits for room in the session, lowest slot first, until the session has no more. */
static void start_waiting(void)
{
	for (uint32_t i = 0; i < PT_MAX_IN_FLIGHT; ++i)
	{
		const uint64_t ticket = next_waiting();
		if (ticket == 0 || !start_http(ticket))
		{
			return;
		}
	}
}

/* Answers a retired job's request with what the decode strand made or, when the strand did not take the job, decodes
   it here, outside the lock. An image gets its texture as it is answered. */
static void answer_job(const pt_res_job* job)
{
	const dd_arena_mark mark = dd_arena_save(&g_host.scratch);
	bool ok = false;
	dd_string text = dd_string_make(NULL, 0);
	wv_image* image = NULL;
	if (job->decoded)
	{
		ok = job->ok;
		text = dd_string_make((const uint8_t*)job->text, job->text_len);
		image = job->image;
	}
	else if (job->ok)
	{
		decode_resource(job->kind, job->mode, job->http_status, dd_string_make((const uint8_t*)job->url, job->url_len),
		                job->scratch, &g_host.scratch, &ok, &text, &image);
	}
	give_texture(image);
	pt_scratch_file_release(job->scratch);
	if (job->url != NULL)
	{
		dd_free(g_host.alloc, job->url, job->url_len + 1);
	}
	wv_document_resource_arrived(job->doc, job->request, ok,
	                             dd_string_make((const uint8_t*)job->landed, job->landed != NULL ? job->landed_len : 0),
	                             text, image);
	if (job->landed != NULL)
	{
		dd_free(g_host.alloc, job->landed, job->landed_len + 1);
	}
	if (job->text != NULL)
	{
		dd_free(g_host.alloc, job->text, job->text_len + 1);
	}
	dd_arena_restore(&g_host.scratch, mark);
}

/* Answers the job a ticket names if it is ready: false when it is not, having been answered or cancelled, or not yet
   fetched or decoded. */
static bool deliver_job(uint64_t ticket)
{
	pt_res_job job;
	memset(&job, 0, sizeof job);
	bool ready = false;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	pt_res_job* j = job_of(ticket);
	if (j != NULL && j->state == PT_JOB_READY)
	{
		job = *j;
		retire_locked(j);
		ready = true;
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	if (ready)
	{
		answer_job(&job);
	}
	return ready;
}

/* Makes room for one more deferred request: false when the array cannot grow. */
static bool deferred_room(void)
{
	if (g_host.deferred_head + g_host.deferred_count < g_host.deferred_cap)
	{
		return true;
	}
	if (g_host.deferred_head != 0)
	{
		memmove(g_host.deferred, g_host.deferred + g_host.deferred_head,
		        g_host.deferred_count * sizeof g_host.deferred[0]);
		g_host.deferred_head = 0;
		return true;
	}
	const size_t old_cap = g_host.deferred_cap;
	size_t cap = 64;
	size_t bytes = 0;
	if ((old_cap != 0 && !dd_mul_size(old_cap, 2, &cap)) || !dd_mul_size(cap, sizeof g_host.deferred[0], &bytes))
	{
		return false;
	}
	pt_res_deferred* grown = (pt_res_deferred*)dd_alloc(g_host.alloc, bytes);
	if (grown == NULL)
	{
		return false;
	}
	if (g_host.deferred_count != 0)
	{
		memcpy(grown, g_host.deferred, g_host.deferred_count * sizeof grown[0]);
	}
	if (g_host.deferred != NULL)
	{
		dd_free(g_host.alloc, g_host.deferred, old_cap * sizeof g_host.deferred[0]);
	}
	g_host.deferred = grown;
	g_host.deferred_cap = cap;
	return true;
}

/* Parks a request until a slot comes free. Takes its URL even on refusal. */
static bool defer_request(const pt_res_deferred* d)
{
	if (!deferred_room())
	{
		if (d->url != NULL)
		{
			dd_free(g_host.alloc, d->url, d->url_len + 1);
		}
		sys_log_write(pf_log(), SYS_LOG_MESSAGE, (dd_string)DD_STR("Potato resources"),
		              (dd_string)DD_STR("Deferred resource request refused: out of memory"));
		return false;
	}
	g_host.deferred[g_host.deferred_head + g_host.deferred_count] = *d;
	g_host.deferred_count++;
	return true;
}

/* Moves deferred requests into the slots that have come free, oldest first. Returns how many it moved. */
static size_t admit_deferred(void)
{
	size_t admitted = 0;
	while (g_host.deferred_count != 0)
	{
		const pt_res_deferred d = g_host.deferred[g_host.deferred_head];
		uint64_t ticket = 0;
		if (!take_job(d.doc, d.request, d.kind, d.mode, d.url, d.url_len, &ticket))
		{
			break;
		}
		g_host.deferred_head++;
		g_host.deferred_count--;
		if (g_host.deferred_count == 0)
		{
			g_host.deferred_head = 0;
		}
		if (d.mode == PT_RES_FAIL)
		{
			post_ready(ticket);
		}
		else if (d.mode != PT_RES_HTTP)
		{
			begin_decode(ticket);
		}
		admitted++;
	}
	return admitted;
}

/* One pass: answers up to PT_DELIVER_BATCH ready jobs, gives the slots they free to deferred requests, and starts what
   waits for the session. Returns how many requests it answered or admitted: none when it made no progress. */
static size_t deliver_batch(void)
{
	size_t answered = 0;
	while (answered < PT_DELIVER_BATCH)
	{
		const uint64_t ticket = next_ticket(PT_JOB_READY);
		if (ticket == 0 || !deliver_job(ticket))
		{
			break;
		}
		answered++;
	}
	const size_t admitted = admit_deferred();
	start_waiting();
	return answered + admitted;
}

/* Whether any request is still to be answered. */
static bool resources_pending(void)
{
	bool pending = g_host.deferred_count != 0;
	sys_mutex_lock_exclusive(&g_host.jobs_lock);
	for (uint32_t i = 0; i < PT_MAX_IN_FLIGHT && !pending; ++i)
	{
		pending = g_host.jobs[i].state != PT_JOB_FREE;
	}
	sys_mutex_unlock_exclusive(&g_host.jobs_lock);
	return pending;
}

static bool host_load_resource(void* ctx, wv_document* doc, uint32_t request, wv_resource_kind kind, dd_string url)
{
	(void)ctx;
	const dd_arena_mark mark = dd_arena_save(&g_host.scratch);
	const dd_string local = local_resource_path(url, &g_host.scratch);
	pt_res_mode mode = PT_RES_FAIL;
	dd_string source = url;
	if (local.len != 0)
	{
		/* A web page reads no file of this machine. A local path is held in PT_URL_CAP-sized buffers, so one that does
		   not fit is refused, and a path naming another machine is network access, which a session without the network
		   never makes. */
		const bool allowed = !pt_is_web_url(wv_document_url(doc)) && local.len < PT_URL_CAP &&
		                     (g_host.network_open || !pt_is_remote_file_path(local));
		if (allowed)
		{
			mode = PT_RES_LOCAL;
			source = local;
		}
	}
	else if (url.len >= 5 && pt_find_ignoring_case(dd_string_make(url.p, 5), dd_string_cstr("data:")) == 0)
	{
		mode = PT_RES_DATA;
	}
	else if (g_host.network_open && g_host.session != NULL)
	{
		mode = PT_RES_HTTP;
	}
	char* copy = NULL;
	size_t copy_len = 0;
	if (mode != PT_RES_FAIL)
	{
		copy = dup_cstr_alloc(source);
		copy_len = copy != NULL ? source.len : 0;
		mode = copy != NULL ? mode : PT_RES_FAIL;
	}
	dd_arena_restore(&g_host.scratch, mark);

	/* Answered later, never from inside the document's call; behind any request already waiting for a slot. */
	const pt_res_deferred d = {doc, request, kind, mode, copy, copy_len};
	uint64_t ticket = 0;
	if (g_host.deferred_count != 0 || !take_job(doc, request, kind, mode, copy, copy_len, &ticket))
	{
		if (!defer_request(&d))
		{
			return false;
		}
	}
	else if (mode == PT_RES_HTTP)
	{
		(void)start_http(ticket);
	}
	else if (mode == PT_RES_FAIL)
	{
		post_ready(ticket);
	}
	else
	{
		begin_decode(ticket);
	}
	pt_views_watch_resources();
	return true;
}

static void host_cancel_resources(void* ctx, wv_document* doc)
{
	(void)ctx;
	uint32_t next = 0;
	while (next < PT_MAX_IN_FLIGHT)
	{
		pt_res_job job;
		memset(&job, 0, sizeof job);
		bool found = false;
		sys_mutex_lock_exclusive(&g_host.jobs_lock);
		for (; next < PT_MAX_IN_FLIGHT && !found; ++next)
		{
			pt_res_job* j = &g_host.jobs[next];
			if (j->state != PT_JOB_FREE && j->doc == doc)
			{
				job = *j;
				retire_locked(j);
				found = true;
			}
		}
		sys_mutex_unlock_exclusive(&g_host.jobs_lock);
		if (found)
		{
			drop_job(&job);
		}
	}
	size_t kept = 0;
	for (size_t i = 0; i < g_host.deferred_count; ++i)
	{
		const pt_res_deferred d = g_host.deferred[g_host.deferred_head + i];
		if (d.doc != doc)
		{
			g_host.deferred[kept++] = d;
		}
		else if (d.url != NULL)
		{
			dd_free(g_host.alloc, d.url, d.url_len + 1);
		}
	}
	g_host.deferred_head = 0;
	g_host.deferred_count = kept;
}

bool pt_host_deliver_resources(void)
{
	(void)deliver_batch();
	return resources_pending();
}

void pt_host_handle_resource_post(dd_view_u8 payload)
{
	uint64_t ticket = 0;
	if (payload.len == sizeof ticket)
	{
		memcpy(&ticket, payload.p, sizeof ticket);
		(void)deliver_job(ticket);
	}
	(void)admit_deferred();
	start_waiting();
}

void pt_host_drain_headless(void)
{
	size_t answered = 0;
	do
	{
		answered = deliver_batch();
	} while (answered != 0);
}

/* ---- Screen, URL and charset hooks -------------------------------------------------------------------------- */

static wv_size host_screen_size(void* ctx)
{
	(void)ctx;
	pf_monitor mon;
	size_t count = 0;
	if (pf_is_running() && pf_monitors((pf_monitor_slice){&mon, 1}, &count) != DD_INVALID_ARGUMENT && count > 0)
	{
		const wv_size sz = {mon.bounds.right - mon.bounds.left, mon.bounds.bottom - mon.bounds.top};
		return sz;
	}
	return (wv_size){1920, 1080};
}

static int host_screen_dpi(void* ctx)
{
	(void)ctx;
	pf_monitor mon;
	size_t count = 0;
	if (pf_is_running() && pf_monitors((pf_monitor_slice){&mon, 1}, &count) != DD_INVALID_ARGUMENT && count > 0 &&
	    mon.scale > 0.0)
	{
		return (int)llround(mon.scale * 96.0);
	}
	return 96;
}

static dd_string host_resolve_url(void* ctx, dd_string base, dd_string rel, dd_arena* out)
{
	(void)ctx;
	return pt_resolve_url(base, rel, out);
}

static bool host_transcode_to_utf8(void* ctx, dd_string bytes, dd_string charset, dd_arena* out, dd_string* result)
{
	(void)ctx;
	uint32_t cp = 0;
	if (dd_string_eq(charset, dd_string_cstr("utf-16le")))
	{
		cp = 1200;
	}
	else if (dd_string_eq(charset, dd_string_cstr("utf-16be")))
	{
		cp = 1201;
	}
	else
	{
		cp = sys_charset_to_codepage(charset);
	}
	if (cp == 0)
	{
		return false;
	}
	return sys_transcode_to_utf8(dd_string_bytes(bytes), cp, out, result) == DD_OK;
}

/* ---- pt_device (wv_device over draw_recorder) --------------------------------------------------------------- */

static int32_t dev_scaled(const pt_device* dev, int v)
{
	return (int32_t)llround((double)v * dev->zoom);
}

static ld_rect dev_rect(const pt_device* dev, wv_pos p)
{
	ld_rect r;
	r.left = dev->origin.x + dev_scaled(dev, p.x);
	r.top = dev->origin.y + dev_scaled(dev, p.y);
	r.right = dev->origin.x + dev_scaled(dev, wv_pos_right(p));
	r.bottom = dev->origin.y + dev_scaled(dev, wv_pos_bottom(p));
	return r;
}

static draw_color dev_color(wv_color c)
{
	return draw_color_rgba8(c.red, c.green, c.blue, c.alpha);
}

static void dev_fill_rect(void* ctx, wv_pos pos, wv_color color)
{
	const pt_device* dev = (const pt_device*)ctx;
	draw_list_fill_rect(dev->rec, dev_rect(dev, pos), dev_color(color));
}

static void dev_draw_text(void* ctx, int x, int y, dd_string text, wv_font font, wv_color color)
{
	const pt_device* dev = (const pt_device*)ctx;
	const pt_font_entry* entry = font_entry_of(font);
	draw_text_cache* cache = pt_host_text_cache();
	if (entry == NULL || cache == NULL || text.len == 0)
	{
		return;
	}
	const draw_font face = zoomed_face(font, dev->zoom);
	const draw_text_layout* layout = NULL;
	if (draw_text_layout_build(cache, dev->rec->arena, face, DRAW_TEXT_SINGLE_LINE, text, INT32_MAX, 0, &layout) !=
	        DD_OK ||
	    layout == NULL)
	{
		return;
	}
	const ld_point pt = {dev->origin.x + dev_scaled(dev, x), dev->origin.y + dev_scaled(dev, y)};
	const draw_color col = dev_color(color);
	draw_list_text(dev->rec, layout, pt, col, (draw_highlight_view){NULL, 0});
	if (entry->underline || entry->strikeout)
	{
		draw_font_info info;
		memset(&info, 0, sizeof info);
		if (draw_font_metrics(cache, face, &info) == DD_OK && layout->extent.width > 0)
		{
			const float thickness = (float)fmax(1.0, dev->zoom);
			if (entry->underline)
			{
				const float uy = (float)(pt.y + info.ascent) + thickness * 0.5f;
				draw_list_line(dev->rec, (ld_pointf){(float)pt.x, uy},
				               (ld_pointf){(float)(pt.x + layout->extent.width), uy}, thickness, col);
			}
			if (entry->strikeout)
			{
				const int32_t mid = info.x_height > 0 ? info.x_height / 2 : info.ascent / 3;
				const float sy = (float)(pt.y + info.ascent - mid);
				draw_list_line(dev->rec, (ld_pointf){(float)pt.x, sy},
				               (ld_pointf){(float)(pt.x + layout->extent.width), sy}, thickness, col);
			}
		}
	}
}

/* Straight-alpha BGRA8 pixels in one colour, as opaque as they were. */
static void tint_pixels(uint8_t* pixels, size_t stride, int32_t width, int32_t height, wv_color c)
{
	for (int32_t y = 0; y < height; ++y)
	{
		uint8_t* px = pixels + (size_t)y * stride;
		for (int32_t x = 0; x < width; ++x, px += 4)
		{
			px[0] = c.blue;
			px[1] = c.green;
			px[2] = c.red;
			px[3] = (uint8_t)((px[3] * c.alpha + 127) / 255);
		}
	}
}

static bool same_tint(const pt_image_variant* v, const wv_color* tint)
{
	return v->tinted == (tint != NULL) && (tint == NULL || memcmp(&v->tint, tint, sizeof *tint) == 0);
}

/* A slot for a variant of a size, made by dropping the one longest out of use if enough are kept. NULL if this
   recording draws as many as an image may have: they cannot go until it has been drawn. */
static pt_image_variant* variant_slot(wv_image* image, int32_t width, int32_t height)
{
	int64_t area = (int64_t)width * height;
	int32_t oldest = -1;
	for (int32_t i = 0; i < image->variant_count; ++i)
	{
		const pt_image_variant* v = &image->variants[i];
		area += (int64_t)v->width * v->height;
		if (v->used != g_host.recording && (oldest < 0 || v->used < image->variants[oldest].used))
		{
			oldest = i;
		}
	}
	if (image->variant_count >= PT_IDLE_VARIANTS && oldest >= 0)
	{
		pt_image_variant* v = &image->variants[oldest];
		if (v->tex.generation != 0)
		{
			draw_textures_remove(image->tex_table, v->tex);
		}
		return v;
	}
	if (image->variant_count >= PT_IMAGE_VARIANTS ||
	    (image->variant_count >= PT_IDLE_VARIANTS && area > PT_VARIANT_MAX_AREA))
	{
		return NULL;
	}
	return &image->variants[image->variant_count++];
}

/* The alpha of a picture in out's pixels, averaged when out is the smaller. The colour is left for the tint. */
static void copy_alpha(uint8_t* out, size_t stride, int32_t width, int32_t height, dd_image_view from)
{
	for (int32_t y = 0; y < height; ++y)
	{
		const int32_t top = (int32_t)((int64_t)y * from.height / height);
		const int32_t bottom = (int32_t)(((int64_t)y + 1) * from.height / height);
		for (int32_t x = 0; x < width; ++x)
		{
			const int32_t left = (int32_t)((int64_t)x * from.width / width);
			const int32_t right = (int32_t)(((int64_t)x + 1) * from.width / width);
			uint64_t sum = 0;
			for (int32_t sy = top; sy < bottom; ++sy)
			{
				const uint8_t* row = from.pixels + (ptrdiff_t)sy * from.stride;
				for (int32_t sx = left; sx < right; ++sx)
				{
					sum += row[(size_t)sx * 4 + 3];
				}
			}
			const uint64_t n = (uint64_t)(bottom - top) * (uint64_t)(right - left);
			out[(size_t)y * stride + (size_t)x * 4 + 3] = (uint8_t)((sum + n / 2) / n);
		}
	}
}

/* The texture of image at a size, tinted unless tint is null: the one made before, or a new one. The UI thread's,
   which owns the table. */
static draw_texture_ref image_variant(wv_image* image, int32_t width, int32_t height, const wv_color* tint)
{
	const draw_texture_ref none = {0};
	if (image->svg == NULL)
	{
		/* A picture is scaled as it is drawn. Only one that has alpha masks anything. */
		if (image->view.pixels == NULL || image->view.format != DD_PIXEL_BGRA8)
		{
			return none;
		}
		width = image->view.width;
		height = image->view.height;
	}
	if (width <= 0 || height <= 0 || image->tex_table == NULL)
	{
		return none;
	}
	const int32_t longest = width > height ? width : height;
	if (longest > PT_VARIANT_MAX_SIDE)
	{
		width = (int32_t)((int64_t)width * PT_VARIANT_MAX_SIDE / longest);
		height = (int32_t)((int64_t)height * PT_VARIANT_MAX_SIDE / longest);
		width = width > 0 ? width : 1;
		height = height > 0 ? height : 1;
	}
	pt_image_variant* near_enough = NULL;
	for (int32_t i = 0; i < image->variant_count; ++i)
	{
		pt_image_variant* v = &image->variants[i];
		if (!same_tint(v, tint))
		{
			continue;
		}
		if (v->width == width && v->height == height)
		{
			v->used = g_host.recording;
			return v->tex;
		}
		near_enough = v;
	}
	size_t stride = 0;
	size_t bytes = 0;
	if (!draw_surface_layout(DD_PIXEL_BGRA8, width, height, &stride, &bytes))
	{
		return none;
	}
	uint8_t* pixels = (uint8_t*)dd_alloc(image->alloc, bytes);
	if (pixels == NULL)
	{
		return none;
	}
	pt_image_variant* v = variant_slot(image, width, height);
	if (v == NULL)
	{
		dd_free(image->alloc, pixels, bytes);
		if (near_enough == NULL)
		{
			return none;
		}
		near_enough->used = g_host.recording;
		return near_enough->tex;
	}
	dd_image_slice slice;
	bool drawn = draw_surface_make(dd_slice_u8_make(pixels, bytes), DD_PIXEL_BGRA8, width, height, &slice) == DD_OK;
	if (image->svg != NULL)
	{
		drawn = drawn &&
		        pt_svg_draw(dd_string_make(image->svg, image->svg_len), image->alloc, pixels, stride, width, height);
	}
	else
	{
		copy_alpha(pixels, stride, width, height, image->view);
	}
	memset(v, 0, sizeof *v);
	v->used = g_host.recording;
	v->width = width;
	v->height = height;
	v->tinted = tint != NULL;
	if (tint != NULL)
	{
		v->tint = *tint;
		tint_pixels(pixels, stride, width, height, *tint);
	}
	/* One with nothing to show is kept with no texture, not drawn again. */
	if (drawn)
	{
		dd_image_view view = dd_image_slice_view(slice);
		if (image->svg == NULL)
		{
			view.orientation = image->view.orientation;
		}
		if (draw_textures_put(image->tex_table, view, &v->tex) != DD_OK)
		{
			v->tex = none;
		}
	}
	dd_free(image->alloc, pixels, bytes);
	return v->tex;
}

static void draw_image_in(const pt_device* dev, const wv_image* image, wv_pos pos, const wv_color* tint)
{
	if (image == NULL)
	{
		return;
	}
	const ld_rect at = dev_rect(dev, pos);
	draw_texture_ref tex = image->tex;
	if (image->svg != NULL || tint != NULL)
	{
		/* The host made the image, and webvis only holds it for the host: its variants are the host's to change. */
		tex = image_variant((wv_image*)(uintptr_t)image, at.right - at.left, at.bottom - at.top, tint);
	}
	if (tex.generation == 0)
	{
		return;
	}
	const ld_rect empty_src = {0, 0, 0, 0};
	draw_list_image(dev->rec, tex, at, empty_src, 0, 1.0f, DRAW_SAMPLER_BILINEAR);
}

static void dev_draw_image(void* ctx, const wv_image* image, wv_pos pos)
{
	draw_image_in((const pt_device*)ctx, image, pos, NULL);
}

static void dev_draw_tinted_image(void* ctx, const wv_image* image, wv_pos pos, wv_color color)
{
	draw_image_in((const pt_device*)ctx, image, pos, &color);
}

static void dev_draw_ellipse(void* ctx, wv_pos pos, wv_color color, int line_width)
{
	const pt_device* dev = (const pt_device*)ctx;
	const float w = (float)(line_width > 0 ? dev_scaled(dev, line_width) : 1);
	draw_list_ellipse(dev->rec, dev_rect(dev, pos), w < 1.0f ? 1.0f : w, dev_color(color));
}

static void dev_fill_ellipse(void* ctx, wv_pos pos, wv_color color)
{
	const pt_device* dev = (const pt_device*)ctx;
	draw_list_fill_ellipse(dev->rec, dev_rect(dev, pos), dev_color(color));
}

static void dev_push_clip(void* ctx, wv_pos pos)
{
	const pt_device* dev = (const pt_device*)ctx;
	draw_list_clip_push(dev->rec, dev_rect(dev, pos));
}

static void dev_pop_clip(void* ctx)
{
	const pt_device* dev = (const pt_device*)ctx;
	draw_list_clip_pop(dev->rec);
}

void pt_device_init(pt_device* dev, draw_recorder* rec, ld_point origin, double zoom)
{
	g_host.recording++;
	memset(dev, 0, sizeof *dev);
	dev->rec = rec;
	dev->origin = origin;
	dev->zoom = zoom > 0.0 ? zoom : 1.0;
	dev->base.ctx = dev;
	dev->base.fill_rect = dev_fill_rect;
	dev->base.draw_text = dev_draw_text;
	dev->base.draw_image = dev_draw_image;
	dev->base.draw_tinted_image = dev_draw_tinted_image;
	dev->base.draw_ellipse = dev_draw_ellipse;
	dev->base.fill_ellipse = dev_fill_ellipse;
	dev->base.push_clip = dev_push_clip;
	dev->base.pop_clip = dev_pop_clip;
}

/* ---- Host lifecycle ----------------------------------------------------------------------------------------- */

void pt_host_init(const dd_allocator* alloc)
{
	memset(&g_host, 0, sizeof g_host);
	g_host.alloc = alloc;
	dd_arena_init_growable(&g_host.scratch, alloc, 64 * 1024);
	dd_arena_init_growable(&g_host.word_arena, alloc, 64 * 1024);
}

void pt_host_install(void)
{
	static wv_host host;
	memset(&host, 0, sizeof host);
	host.ctx = &g_host;
	host.alloc = g_host.alloc;
	host.create_font = host_create_font;
	host.destroy_font = host_destroy_font;
	host.text_width = host_text_width;
	host.load_resource = host_load_resource;
	host.cancel_resources = host_cancel_resources;
	host.image_size = host_image_size;
	host.image_stand_in = host_image_stand_in;
	host.release_image = host_release_image;
	host.screen_size = host_screen_size;
	host.screen_dpi = host_screen_dpi;
	host.resolve_url = host_resolve_url;
	host.transcode_to_utf8 = host_transcode_to_utf8;
	wv_set_host(&host);
}

bool pt_host_open_network(dd_string user_agent)
{
	if (g_host.network_open)
	{
		return true;
	}
	web_async_config cfg;
	memset(&cfg, 0, sizeof cfg);
	cfg.user_agent = user_agent;
	cfg.requests = PT_SESSION_REQUESTS;
	cfg.alloc = g_host.alloc;
	if (web_async_session_create(&cfg, g_host.alloc, &g_host.session, NULL) != DD_OK)
	{
		return false;
	}
	g_host.network_open = true;
	return true;
}

void pt_host_stop_network(void)
{
	if (g_host.session != NULL)
	{
		web_async_stop(g_host.session);
	}
}

bool pt_host_start_decoder(void)
{
	if (g_host.decode_tasks != NULL)
	{
		return !g_host.decode_stopped;
	}
	const sys_tasks_config config = {.threads = 1, .max_strands = 1};
	sys_tasks* tasks = NULL;
	if (sys_tasks_create(&config, g_host.alloc, &tasks, NULL) != DD_OK)
	{
		return false;
	}
	dd_arena_init_growable(&g_host.decode_scratch, g_host.alloc, 64 * 1024);
	sys_queue_init(&g_host.decode_queue, tasks, (sys_task_slice){g_host.decode_items, PT_MAX_IN_FLIGHT});
	g_host.decode_queue_ptr = &g_host.decode_queue;
	const sys_strand_options options = {.priority = SYS_PRIORITY_NORMAL, .max_concurrency = 1};
	if (sys_strand_start(tasks, (sys_queue_list){&g_host.decode_queue_ptr, 1}, &options, &g_host.decode_strand) !=
	    DD_OK)
	{
		sys_tasks_destroy(tasks, g_host.alloc);
		memset(&g_host.decode_queue, 0, sizeof g_host.decode_queue);
		memset(&g_host.decode_strand, 0, sizeof g_host.decode_strand);
		g_host.decode_queue_ptr = NULL;
		dd_arena_free(&g_host.decode_scratch);
		return false;
	}
	g_host.decode_tasks = tasks;
	return true;
}

void pt_host_stop_decoder(void)
{
	if (g_host.decode_tasks == NULL || g_host.decode_stopped)
	{
		return;
	}
	sys_queue_close(&g_host.decode_queue);
	sys_strand_stop(&g_host.decode_strand);
	g_host.decode_stopped = true;
	/* A job the strand dropped unbegun still owns all it names: refused now, it is made ready for the UI thread. */
	for (uint32_t i = 0; i < PT_MAX_IN_FLIGHT; ++i)
	{
		const uint64_t ticket = next_ticket(PT_JOB_DECODING);
		if (ticket == 0)
		{
			break;
		}
		begin_decode(ticket);
	}
}

void pt_set_decode_hook_for_test(void (*hook)(void* ctx), void* ctx)
{
	g_host.decode_hook = hook;
	g_host.decode_hook_ctx = ctx;
}

void pt_host_shutdown(void)
{
	pt_host_stop_network();
	if (g_host.session != NULL)
	{
		web_async_session_destroy(g_host.session, g_host.alloc);
		g_host.session = NULL;
	}
	g_host.network_open = false;

	/* With the session gone nothing more is handed to the strand, and once it has stopped it holds nothing. */
	pt_host_stop_decoder();
	if (g_host.decode_tasks != NULL)
	{
		sys_tasks_destroy(g_host.decode_tasks, g_host.alloc);
		g_host.decode_tasks = NULL;
		g_host.decode_stopped = false;
		memset(&g_host.decode_queue, 0, sizeof g_host.decode_queue);
		memset(&g_host.decode_strand, 0, sizeof g_host.decode_strand);
		g_host.decode_queue_ptr = NULL;
		dd_arena_free(&g_host.decode_scratch);
	}

	/* No callback or decode runs or is to come, and every document has cancelled its requests: what is left is
	   unanswered work. */
	for (uint32_t i = 0; i < PT_MAX_IN_FLIGHT; ++i)
	{
		pt_res_job job;
		memset(&job, 0, sizeof job);
		sys_mutex_lock_exclusive(&g_host.jobs_lock);
		pt_res_job* j = &g_host.jobs[i];
		if (j->state != PT_JOB_FREE)
		{
			job = *j;
			retire_locked(j);
		}
		sys_mutex_unlock_exclusive(&g_host.jobs_lock);
		drop_job(&job);
	}
	if (g_host.deferred != NULL)
	{
		for (size_t i = 0; i < g_host.deferred_count; ++i)
		{
			const pt_res_deferred* d = &g_host.deferred[g_host.deferred_head + i];
			if (d->url != NULL)
			{
				dd_free(g_host.alloc, d->url, d->url_len + 1);
			}
		}
		dd_free(g_host.alloc, g_host.deferred, g_host.deferred_cap * sizeof g_host.deferred[0]);
		g_host.deferred = NULL;
	}
	g_host.deferred_head = 0;
	g_host.deferred_count = 0;
	g_host.deferred_cap = 0;

	if (g_host.word_slots != NULL)
	{
		dd_free(g_host.alloc, g_host.word_slots, g_host.word_cap * sizeof g_host.word_slots[0]);
		g_host.word_slots = NULL;
		g_host.word_cap = 0;
		g_host.word_count = 0;
		g_host.word_bytes = 0;
	}
	dd_arena_free(&g_host.word_arena);
	pt_host_release_standalone();
	dd_arena_free(&g_host.scratch);
}
