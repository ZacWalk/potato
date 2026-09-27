/* wv.h - webvis, potato's HTML and CSS engine, in C17 on dd.h alone.

   It parses a page, runs the cascade, builds the box tree, lays it out and paints it, and knows nothing of
   windows, sockets or files: everything a platform does reaches it through two tables the application gives it.
   wv_host measures text, makes fonts, loads stylesheets and images and resolves URLs; wv_device draws. A
   document tells whoever shows it what changed through a third, wv_view.

   Every document owns its memory, arenas from the host's allocator, and gives it back when it is destroyed. One
   thread drives a document: the host answers an accepted resource request later, on that thread, through
   wv_document_resource_arrived, never from inside load_resource. */

#ifndef WV_H
#define WV_H

#include "dd.h"

#ifdef __cplusplus
extern "C"
{
#endif

typedef struct wv_margins
{
	int left;
	int right;
	int top;
	int bottom;
} wv_margins;

typedef struct wv_size
{
	int width;
	int height;
} wv_size;

typedef struct wv_pos
{
	int x;
	int y;
	int width;
	int height;
} wv_pos;

static inline int wv_pos_left(wv_pos p)
{
	return p.x;
}
static inline int wv_pos_right(wv_pos p)
{
	return p.x + p.width;
}
static inline int wv_pos_top(wv_pos p)
{
	return p.y;
}
static inline int wv_pos_bottom(wv_pos p)
{
	return p.y + p.height;
}
static inline bool wv_pos_empty(wv_pos p)
{
	return p.width == 0 && p.height == 0;
}
static inline bool wv_pos_inside(wv_pos p, int x, int y)
{
	return x >= p.x && x < p.x + p.width && y >= p.y && y < p.y + p.height;
}
static inline bool wv_pos_intersects(wv_pos a, wv_pos b)
{
	if (wv_pos_empty(a) || wv_pos_empty(b))
	{
		return false;
	}
	return a.x < b.x + b.width && b.x < a.x + a.width && a.y < b.y + b.height && b.y < a.y + a.height;
}

/* Blue, green, red, alpha: the order a 32-bit BGRA pixel holds them. */
typedef struct wv_color
{
	uint8_t blue;
	uint8_t green;
	uint8_t red;
	uint8_t alpha;
} wv_color;

static inline wv_color wv_rgba(int r, int g, int b, int a)
{
	wv_color c;
	c.red = (uint8_t)r;
	c.green = (uint8_t)g;
	c.blue = (uint8_t)b;
	c.alpha = (uint8_t)a;
	return c;
}

static inline bool wv_color_eq(wv_color a, wv_color b)
{
	return a.red == b.red && a.green == b.green && a.blue == b.blue && a.alpha == b.alpha;
}

/* A colour from CSS text: #rgb, #rgba, #rrggbb, #rrggbbaa, rgb(), rgba(), hsl(), hsla() or a name; opaque black
   for what is none of them. */
wv_color wv_color_from_string(const char* text);
bool wv_is_color(const char* text);

typedef struct wv_font_metrics
{
	int height;
	int ascent;
	int descent;
	int x_height;
	bool draw_spaces;
} wv_font_metrics;

/* An opaque, host-owned font. Zero is none. */
typedef uintptr_t wv_font;

typedef struct wv_font_desc
{
	/* The CSS font-family list, most preferred first, separated by commas and unquoted. The host draws with the
	   first family it has, or the face of a generic family (serif, sans-serif, monospace ...). */
	const char* face;
	int size;
	int weight;
	bool italic;
	bool underline;
	bool strikeout;
} wv_font_desc;

/* A decoded image, owned by the host. The document holds each it is given until it is destroyed, when it hands
   them back through release_image. */
typedef struct wv_image wv_image;

typedef enum wv_resource_kind
{
	WV_RESOURCE_STYLESHEET,
	WV_RESOURCE_IMAGE,
} wv_resource_kind;

typedef struct wv_document wv_document;

typedef struct wv_host
{
	void* ctx;
	/* Every document's memory comes from it. */
	const dd_allocator* alloc;

	wv_font (*create_font)(void* ctx, const wv_font_desc* desc, wv_font_metrics* metrics);
	void (*destroy_font)(void* ctx, wv_font font);
	int (*text_width)(void* ctx, wv_font font, dd_string text);

	/* Asks for a stylesheet or an image, borrowing url for the call. True accepts responsibility for one answer
	   via wv_document_resource_arrived, later on the document's thread, unless cancel_resources names the document
	   first. False retains and posts nothing: Webvis reports failure after the callback returns. Null also refuses. */
	bool (*load_resource)(void* ctx, wv_document* doc, uint32_t request, wv_resource_kind kind, dd_string url);
	/* The document is going: no answer to its requests may follow. May be null. */
	void (*cancel_resources)(void* ctx, wv_document* doc);

	/* An image's size in pixels, and whether it is a stand-in: a frame of a picture's size made in place of one
	   the host cannot draw (an SVG), which sizes an <img> but is not painted as a background. */
	wv_size (*image_size)(void* ctx, const wv_image* image);
	bool (*image_stand_in)(void* ctx, const wv_image* image);
	void (*release_image)(void* ctx, wv_image* image);

	wv_size (*screen_size)(void* ctx);
	int (*screen_dpi)(void* ctx);

	/* rel against base: an absolute URL or path, written into `out` with a terminating zero. */
	dd_string (*resolve_url)(void* ctx, dd_string base, dd_string rel, dd_arena* out);
	/* bytes from the charset named into UTF-8, made in `out`; false for a label it does not know. "utf-16le",
	   "utf-16be" and "windows-1252" must be known: the engine names them for a byte-order mark and for the
	   legacy default. */
	bool (*transcode_to_utf8)(void* ctx, dd_string bytes, dd_string charset, dd_arena* out, dd_string* result);
} wv_host;

/* The host every document uses: set before the first is made, and outliving the last. */
void wv_set_host(const wv_host* host);
const wv_host* wv_current_host(void);

/* A stateless drawing surface. Every call is fully described by its arguments - there is no current colour, font
   or origin - but for the clip, which push_clip intersects and pop_clip restores, strictly nested. Coordinates are
   in the surface's pixels. */
typedef struct wv_device
{
	void* ctx;
	void (*fill_rect)(void* ctx, wv_pos pos, wv_color color);
	/* Transparent background. */
	void (*draw_text)(void* ctx, int x, int y, dd_string text, wv_font font, wv_color color);
	/* Scales the image into pos. */
	void (*draw_image)(void* ctx, const wv_image* image, wv_pos pos);
	/* As draw_image, every pixel in color at the image's alpha: an icon drawn as a CSS mask. May be null, which draws
	   no such icon. */
	void (*draw_tinted_image)(void* ctx, const wv_image* image, wv_pos pos, wv_color color);
	void (*draw_ellipse)(void* ctx, wv_pos pos, wv_color color, int line_width);
	void (*fill_ellipse)(void* ctx, wv_pos pos, wv_color color);
	void (*push_clip)(void* ctx, wv_pos pos);
	void (*pop_clip)(void* ctx);
} wv_device;

/* What a document tells whoever shows it. Any function may be null. */
typedef struct wv_view
{
	void* ctx;
	/* The page needs laying out again: a stylesheet or an image arrived. */
	void (*layout)(void* ctx);
	void (*invalidate)(void* ctx);
	/* A link was clicked: called from inside the pointer event, so the host navigates later, never destroying the
	   document within the call. */
	void (*open)(void* ctx, dd_string url);
	void (*diagnostic)(void* ctx, dd_string message);
	/* The <title>, each time the cascade reads it. */
	void (*title_changed)(void* ctx, dd_string title);
	void (*resource_started)(void* ctx, dd_string kind, dd_string url);
	void (*resource_finished)(void* ctx, dd_string kind, dd_string url, bool ok);
} wv_view;

/* The user-agent stylesheet compiled into the engine. */
dd_string wv_master_stylesheet(void);

/* `bytes` in any encoding as UTF-8: a byte-order mark, then the charset of content_type, then a <meta> charset,
   then the bytes themselves when they are valid UTF-8, else windows-1252. Made in `out`. */
dd_string wv_decode_to_utf8(dd_string bytes, dd_string content_type, dd_arena* out);

/* ---- Documents ---------------------------------------------------------------------------------------------- */

typedef struct wv_element wv_element;
typedef struct wv_box wv_box;

/* A page parsed from bytes in any encoding. Null when the allocator refuses. */
wv_document* wv_document_create(const wv_view* view, dd_string url, dd_string bytes, dd_string content_type);
void wv_document_destroy(wv_document* doc);

/* Answers an accepted resource request: `text` for a stylesheet, `image` for an image, which the document then holds.
   `url` is where the answer came from once any redirects were followed, borrowed for the call; a stylesheet's relative
   URLs resolve against it. Empty means the URL asked for. */
void wv_document_resource_arrived(wv_document* doc, uint32_t request, bool ok, dd_string url, dd_string text,
                                  wv_image* image);

/* The viewport: its size decides the media queries and the viewport units. */
void wv_document_set_client(wv_document* doc, wv_pos client);
wv_pos wv_document_client(const wv_document* doc);

/* Lays the page out no wider than max_width; the width it takes. */
int wv_document_render(wv_document* doc, int max_width);
/* Runs the cascade if anything it reads changed: render calls it; a caller timing the phases calls it first. */
void wv_document_update_styles(wv_document* doc);
/* Draws with the document's origin at (x, y), only what may touch clip (null: everything). */
void wv_document_draw(wv_document* doc, const wv_device* device, int x, int y, const wv_pos* clip);

int wv_document_width(const wv_document* doc);
int wv_document_height(const wv_document* doc);
dd_string wv_document_url(const wv_document* doc);
dd_string wv_document_caption(const wv_document* doc);
dd_string wv_document_cursor(const wv_document* doc);
wv_element* wv_document_root(wv_document* doc);
wv_box* wv_document_layout_root(wv_document* doc);

/* Repaint boxes, in document space, that a pointer event changed. */
typedef struct wv_boxes
{
	wv_pos* p;
	size_t len;
	size_t cap;
	dd_arena* arena;
} wv_boxes;

/* Pointer events at (x, y) in document space, with (client_x, client_y) in the viewport's. True when something
   changed; redraw collects what to repaint. */
bool wv_document_mouse_over(wv_document* doc, int x, int y, int client_x, int client_y, wv_boxes* redraw);
bool wv_document_lbutton_down(wv_document* doc, int x, int y, int client_x, int client_y, wv_boxes* redraw);
bool wv_document_lbutton_up(wv_document* doc, int x, int y, int client_x, int client_y, wv_boxes* redraw);
bool wv_document_mouse_leave(wv_document* doc, wv_boxes* redraw);

/* The document-space top of what a fragment names: the first element with that id, or an <a> with that name; -1
   when nothing visible does. */
int wv_document_anchor_top(wv_document* doc, dd_string name);
/* The box of the first word of the first visible link whose text holds `text`, where a pointer clicks it; empty
   when there is none. */
wv_pos wv_document_link_box(wv_document* doc, dd_string text);

/* Each match of needle in the page's text, in reading order: the boxes of the words it spans, each cut to the
   matched part, in document space. ASCII case is ignored; a match never runs from one line into the next unless a
   space joins them. Made in `out`; the matches are boxes[first[i]] to boxes[first[i + 1]]. */
typedef struct wv_matches
{
	wv_pos* boxes;
	size_t box_count;
	size_t* first;
	size_t count;
} wv_matches;
wv_matches wv_document_find_text(wv_document* doc, dd_string needle, dd_arena* out);

/* ---- The tree, read ----------------------------------------------------------------------------------------- */

dd_string wv_element_tag(const wv_element* el);
dd_string wv_element_attr(const wv_element* el, const char* name);
size_t wv_element_child_count(const wv_element* el);
wv_element* wv_element_child(const wv_element* el, size_t index);
wv_element* wv_element_parent(const wv_element* el);
bool wv_element_is_text(const wv_element* el);
/* A text node's text; empty for an element. */
dd_string wv_element_text(const wv_element* el);
/* Every text below, as one string, made in `out`. */
dd_string wv_element_all_text(const wv_element* el, dd_arena* out);
/* The box it generated in the last box tree, or null. */
wv_box* wv_element_box(const wv_element* el);
/* Nothing a reader sees: a script, a style, a comment, the <title>, what the parser set aside, or an element whose
   display is none. Its subtree is hidden with it. */
bool wv_element_hidden(const wv_element* el);
/* A run of whitespace between words. */
bool wv_element_is_space(const wv_element* el);

/* ---- Headless layout ---------------------------------------------------------------------------------------- */

/* A structural summary of a laid-out tree, from box geometry alone. */
typedef struct wv_layout_stats
{
	int elements;
	int text_nodes;
	int images;
	int max_depth;
	/* The right-most edge any visible box reaches. */
	int right_edge;
	int overflow_x;      /* boxes past the viewport */
	int negative_x;      /* boxes left of the origin */
	int zero_area_text;  /* text laid out with no area to draw in */
	int unsized_image;   /* an <img> with no box */
	int negative_size;   /* a negative width or height */
	int hidden_subtrees; /* display: none roots, not descended into */
} wv_layout_stats;

wv_layout_stats wv_document_analyse(const wv_document* doc, dd_view_string* samples, dd_arena* out);
/* One line per box to max_depth, made in `out`. */
dd_view_string wv_document_dump_boxes(const wv_document* doc, int max_depth, dd_arena* out);
dd_string wv_document_dump_json(const wv_document* doc, dd_arena* out);
/* What a laid-out page reports of itself, one line each: its nodes and right edge, then its anomalies with a sample
   of each, as the diagnostics show them. */
dd_view_string wv_document_anomalies(const wv_document* doc, dd_arena* out);
/* How many elements the last cascade gave a style of their own, and how many shared one. */
void wv_document_style_counts(const wv_document* doc, int* computed, int* shared);
/* How many boxes the last layout laid out, and how many it put back as an earlier layout left them. */
void wv_document_layout_counts(const wv_document* doc, int* laid_out, int* reused);

typedef struct wv_layout_result
{
	int width;
	int height;
	int64_t parse_style_us;
	int64_t layout_us;
	wv_layout_stats stats;
	dd_view_string anomalies;
	dd_view_string box_dump;
	dd_string layout_json;
} wv_layout_result;

/* html laid out offline in a viewport width by height, with the current host's fonts; what it reports is made in
   `out`. */
wv_layout_result wv_layout_html_headless(dd_string html, int width, int height, bool verbose, int dump_depth,
                                         bool dump_json, dd_arena* out);
/* A snippet laid out, and the document-space box of the element with that id: empty when there is none. */
wv_pos wv_layout_html_headless_probe(dd_string html, int width, const char* id);

#ifdef __cplusplus
}
#endif

#endif
