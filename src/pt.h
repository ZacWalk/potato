/* pt.h - Potato browser: shared types, IDs, tables and module interfaces. */

#ifndef PT_H
#define PT_H

#include "wv.h"

#include "libdesktop/draw.h"
#include "libdesktop/platform.h"
#include "libdesktop/sys.h"
#include "libdesktop/ui.h"
#include "libdesktop/web.h"

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

/* ---- Constants and enumerations ----------------------------------------------------------------------------- */

enum
{
	PT_WINDOW_MAIN = 1,

	PT_SLOT_TITLE = 1,
	PT_SLOT_FIND = 2,
	PT_SLOT_PAGE = 3,

	PT_MENU_MAIN = 100,
	PT_MENU_HISTORY = 101,
	PT_MENU_BOOKMARKS = 102,
	PT_MENU_BAR = 103,
	PT_MENU_FILE = 104,
	PT_MENU_EDIT = 105,
	PT_MENU_VIEW = 106,
	PT_MENU_HELP = 107,
	PT_MENU_APPEARANCE = 108,

	PT_SEC_HISTORY_PAGES = 1,
	PT_SEC_ZOOM_CURRENT = 2,
	PT_SEC_FULL_SCREEN = 3,
	PT_SEC_NAVIGATION = 4,

	PT_POST_RESOURCE = 1,
	PT_POST_PAGE_HEADERS = 2,
	PT_POST_PAGE_DONE = 3,
	PT_POST_OPEN_FILE = 4,
	PT_POST_PAGE_FAILED = 5,

	PT_ZOOM_USUAL = 7,
	PT_ZOOM_COUNT = 17,
	PT_BOOKMARK_COUNT = 8,
	PT_HISTORY_CAP = 256,
	PT_MAX_SUGGESTIONS = 8,
	PT_URL_CAP = 4096,
	PT_TITLE_CAP = 512,
	PT_FIND_CAP = 256,
	PT_EVAL_STEPS_CAP = 64,
	/* The most of a document a page download or a local file holds: a larger one fails rather than growing without end. */
	PT_MAX_DOCUMENT_BYTES = 64 * 1024 * 1024
};

/* Code points of FluentSystemIcons-Resizable.ttf embedded in src\res\. */
enum
{
	PT_ICON_NONE = 0,
	PT_ICON_APP = 0xE99B,
	PT_ICON_BACK = 0xE115,
	PT_ICON_FORWARD = 0xE141,
	PT_ICON_REFRESH = 0xE0BF,
	PT_ICON_HOME = 0xEA32,
	PT_ICON_MORE = 0xEC72,
	PT_ICON_OPEN = 0xECF4,
	PT_ICON_HISTORY = 0xEA2E,
	PT_ICON_BOOKMARKS = 0xE272,
	PT_ICON_CUT = 0xE617,
	PT_ICON_COPY = 0xE5D7,
	PT_ICON_PASTE = 0xE4F2,
	PT_ICON_ABOUT = 0xEA88,
	PT_ICON_EXIT = 0xE7D1,
	PT_ICON_ZOOM_IN = 0xF60F,
	PT_ICON_ZOOM_OUT = 0xF611,
	PT_ICON_FULL_SCREEN = 0xE951,
	PT_ICON_EXIT_FULL = 0xE953,
	PT_ICON_FIND = 0xEFD7,
	PT_ICON_PREVIOUS = 0xE490,
	PT_ICON_NEXT = 0xE488,
	PT_ICON_CHECK = 0xE460,
	PT_ICON_CLOSE = 0xE6D3,
	PT_ICON_MAXIMISE = 0xEC2A,
	PT_ICON_MINIMISE = 0xEB4E,
	PT_ICON_RESTORE = 0xF149
};

/* Control IDs per view. */
enum
{
	PT_ID_CAPTION = 1,
	PT_ID_BACK = 2,
	PT_ID_FORWARD = 3,
	PT_ID_REFRESH = 4,
	PT_ID_HOME = 5,
	PT_ID_APP_ICON = 6,
	PT_ID_ADDRESS = 8,
	PT_ID_MENU_BTN = 9,
	PT_ID_MINIMISE = 10,
	PT_ID_MAXIMISE = 11,
	PT_ID_CAPTION_CLOSE = 12,
	PT_ID_WINDOW_BUTTONS = 13,

	PT_ID_FIND_BAR = 20,
	PT_ID_FIND_EDIT = 21,
	PT_ID_FIND_COUNT = 22,
	PT_ID_FIND_PREV = 23,
	PT_ID_FIND_NEXT = 24,
	PT_ID_FIND_CLOSE = 25,
	PT_ID_FIND_TOTAL = 26,

	PT_ID_PAGE_ROOT = 30,
	PT_ID_PAGE_CANVAS = 31
};

/* Application commands (all < UI_CMD_FIRST). */
typedef enum pt_command
{
	PT_CMD_OPEN_FILE = 1,
	PT_CMD_BACK,
	PT_CMD_FORWARD,
	PT_CMD_REFRESH,
	PT_CMD_HOME,
	PT_CMD_HISTORY_OPEN,
	PT_CMD_BOOKMARK_0,
	PT_CMD_BOOKMARK_1,
	PT_CMD_BOOKMARK_2,
	PT_CMD_BOOKMARK_3,
	PT_CMD_BOOKMARK_4,
	PT_CMD_BOOKMARK_5,
	PT_CMD_BOOKMARK_6,
	PT_CMD_BOOKMARK_7,
	PT_CMD_CUT,
	PT_CMD_COPY,
	PT_CMD_PASTE,
	PT_CMD_ZOOM_OUT,
	PT_CMD_ZOOM_RESET,
	PT_CMD_ZOOM_IN,
	PT_CMD_FULL_SCREEN,
	PT_CMD_FIND,
	PT_CMD_FIND_NEXT,
	PT_CMD_FIND_PREV,
	PT_CMD_FIND_CLOSE,
	PT_CMD_ABOUT,
	PT_CMD_EXIT,
	PT_CMD_THEME_SYSTEM,
	PT_CMD_THEME_LIGHT,
	PT_CMD_THEME_DARK
} pt_command;

enum
{
	PT_COMMAND_COUNT = PT_CMD_THEME_DARK
};

typedef enum pt_appearance
{
	PT_APPEARANCE_SYSTEM,
	PT_APPEARANCE_LIGHT,
	PT_APPEARANCE_DARK
} pt_appearance;

/* ---- Bookmarks and history ---------------------------------------------------------------------------------- */

typedef struct pt_bookmark
{
	dd_string name;
	dd_string url;
} pt_bookmark;

typedef struct pt_history_entry
{
	char url[PT_URL_CAP];
	char title[PT_TITLE_CAP];
	int32_t scroll_y;
} pt_history_entry;

/* ---- Options and capture ------------------------------------------------------------------------------------ */

typedef struct pt_capture_options
{
	dd_string source;
	dd_string png_path;
	int32_t width;
	int32_t height;
	int32_t preview_width;
	bool verbose;
} pt_capture_options;

typedef struct pt_options
{
	bool console;
	bool self_test;
	bool network_test;
	bool width_given;
	bool layout_verbose;
	bool layout_dump_json;
	int32_t layout_width;
	int32_t layout_repeats;
	int32_t layout_dump;
	dd_string layout_path;
	pt_capture_options capture;
	dd_string eval_url;
	dd_string eval_steps[PT_EVAL_STEPS_CAP];
	size_t eval_step_count;
	dd_string startup_url;
} pt_options;

/* ---- Views -------------------------------------------------------------------------------------------------- */

typedef struct pt_title_view
{
	ui_view view;
	ui_box_state caption;
	ui_button_state back;
	ui_button_state forward;
	ui_button_state refresh;
	ui_button_state home;
	ui_picture_state app_icon;
	ui_edit_state address;
	char address_buf[PT_URL_CAP];
	uint8_t address_undo[8192];
	ui_button_state menu_btn;
	ui_box_state window_buttons;
	ui_button_state minimise;
	ui_button_state maximise;
	char maximise_label[16];
	ui_button_state caption_close;
} pt_title_view;

typedef struct pt_find_view
{
	ui_view view;
	ui_box_state root;
	ui_edit_state edit;
	char find_buf[PT_FIND_CAP];
	uint8_t find_undo[2048];
	ui_label_state count;
	char count_buf[32];
	ui_label_state total;
	char total_buf[24];
	ui_button_state prev;
	ui_button_state next;
	ui_button_state close;
} pt_find_view;

typedef struct pt_page_view
{
	ui_view view;
	ui_box_state root;
	ui_canvas_state canvas;
} pt_page_view;

/* ---- Page state --------------------------------------------------------------------------------------------- */

typedef struct pt_page_state
{
	wv_document* doc;
	dd_arena find_arena;
	wv_matches matches;
	int32_t match_index;
	char find_query[PT_FIND_CAP];
	double zoom;
	int32_t scroll_y;
	int32_t content_height;
	int32_t viewport_h;
	int32_t viewport_w;
	int32_t last_layout_width;
	int32_t last_viewport_w;
	int32_t last_viewport_h;
	int32_t layout_pass;
	char anchor[256];
	int32_t restore_scroll;
	bool dragging_thumb;
	int32_t drag_offset;
	/* A link the document asked to open, followed once the pointer event that clicked it has returned. */
	char open_url[PT_URL_CAP];
	bool open_pending;
} pt_page_state;

/* ---- Browser application state ------------------------------------------------------------------------------ */

typedef struct pt_eval_state
{
	bool active;
	bool page_loaded;
	/* The shown page's resources: those it asked for that have not been answered, and those that failed. */
	int32_t pending_resources;
	int32_t failed_resources;
	size_t step_index;
	uint64_t started_ns;
	uint64_t last_activity_ns;
} pt_eval_state;

typedef struct pt_app_state
{
	const dd_allocator* alloc;
	dd_arena scratch;
	pt_options options;

	pt_title_view title_view;
	pt_find_view find_view;
	pt_page_view page_view;
	pt_page_state page;

	uint8_t command_states[PT_COMMAND_COUNT];
	ui_app_def tables;
	ui_theme theme_override;
	pt_appearance appearance;

	bool finding;
	bool full_screen;
	bool unseen;
	bool agent_mode;
	ui_agent_options agent_options;
	size_t zoom_index;

	char current_url[PT_URL_CAP];
	char page_title[PT_TITLE_CAP];

	pt_history_entry history[PT_HISTORY_CAP];
	size_t history_count;
	size_t history_pos;
	int32_t pending_restore;

	web_async_session* http;
	uint64_t pending_http_id;
	uint64_t load_token;
	bool page_loading;
	/* The page view's resource timer is running: it sweeps up resources whose post was refused or dropped, and the
	   ending of a page download whose post was refused. */
	bool resource_timer;

	pt_eval_state eval;

	char arg_storage[8192];
	dd_string arg_tokens[128];
} pt_app_state;

pt_app_state* pt_app(void);

/* ---- URL, path and string helpers (pt_url.c) ---------------------------------------------------------------- */

extern const pt_bookmark pt_bookmarks[PT_BOOKMARK_COUNT];
extern const int32_t pt_zoom_levels[PT_ZOOM_COUNT];

bool pt_is_web_url(dd_string url);
bool pt_is_file_url(dd_string url);
/* The path a file URL names, decoded once, with its query and fragment left off; empty when url is not a file URL. */
dd_string pt_file_url_path(dd_string url, dd_arena* out);
/* A typed address that begins with a scheme: "localhost:8080" is a host and its port, so it does not. */
bool pt_has_scheme(dd_string text);
/* A URL that begins with a scheme, as a link's may: "tel:5551234" does. */
bool pt_is_absolute_url(dd_string url);
bool pt_is_switch(dd_string arg);
bool pt_same_document(dd_string a, dd_string b);
bool pt_is_plain_text(dd_string content_type);
size_t pt_find_ignoring_case(dd_string text, dd_string needle);
dd_string pt_percent_decode(dd_string text, dd_arena* out);
void pt_split_fragment(dd_string url, dd_string* out_doc, dd_string* out_fragment);
dd_string pt_redirected_url(dd_string asked, dd_string landed, dd_arena* out);
dd_string pt_resolve_url(dd_string base, dd_string rel, dd_arena* out);
/* Copies url, NUL-terminated, into a PT_URL_CAP buffer. An address is kept whole or not at all: false, with dst as it
   was, when it does not fit. */
bool pt_url_copy(char dst[PT_URL_CAP], dd_string url);
/* Reads the file at path whole into out, at most max_bytes long. An empty file is DD_OK with no bytes; any failure is
   its status, never an empty file. */
dd_status pt_read_local_file(dd_string path, size_t max_bytes, dd_arena* out, dd_string* bytes);
dd_string pt_absolute_file_path(dd_string value, dd_arena* out);
bool pt_is_text_file_path(dd_string path);
/* Whether opening value, a file URL or path, would reach another machine: file://host/ or, on Windows, a UNC or
   device path. Without the network tier such a path is not opened. */
bool pt_is_remote_file_path(dd_string value);
dd_string pt_typed_url(dd_string text, dd_arena* out);
dd_string pt_html_escape(dd_string text, dd_arena* out);
dd_string pt_plain_text_page(dd_string bytes, dd_string content_type, dd_arena* out);
size_t pt_suggest_urls(const pt_history_entry* history, size_t history_count, dd_string text, dd_slice_string out,
                       size_t* match_offsets, size_t* match_lengths);
size_t pt_command_line_tokens(dd_string command_line, dd_slice_u8 storage, dd_slice_string out);
dd_string pt_menu_text(dd_string text, dd_arena* out);
bool pt_windows_path_semantics(void);
bool pt_case_insensitive_paths(void);

/* ---- Text host (pt_text_*.c, fenced) ----------------------------------------------------------------------- */

dd_status pt_text_host_create(const dd_allocator* alloc, draw_text_host* out);
void pt_text_host_destroy(draw_text_host* host, const dd_allocator* alloc);

/* ---- Host, device, images and scratch files (pt_host.c) ----------------------------------------------------- */

typedef struct pt_scratch_file pt_scratch_file;

typedef struct pt_device
{
	wv_device base;
	draw_recorder* rec;
	ld_point origin;
	double zoom;
} pt_device;

void pt_host_init(const dd_allocator* alloc);
void pt_host_shutdown(void);
bool pt_host_open_network(dd_string user_agent);
void pt_host_stop_network(void);
/* Starts the decode strand, which reads local files and decodes stylesheets and images off the UI thread; the
   allocator pt_host_init was given must then be safe on any thread. Until it starts, and once it stops, the UI thread
   decodes each resource as it answers it. False when no thread could be started, or it has been stopped: it starts
   once between pt_host_init and pt_host_shutdown. */
bool pt_host_start_decoder(void);
/* Stops the decode strand, waiting for a decode under way; what was handed to it and not begun is made ready for the
   UI thread to decode as it answers it. Safe to call twice. */
void pt_host_stop_decoder(void);
/* Tests only: hook runs on the decode strand before each decode. */
void pt_set_decode_hook_for_test(void (*hook)(void* ctx), void* ctx);
void pt_host_install(void);
/* Answers every resource that is ready, on a thread with no run going: tests and --render call it, with no decode
   strand started, until their documents settle. */
void pt_host_drain_headless(void);
/* One sweep of the page view's resource timer: answers a batch of ready resources and starts waiting fetches. False
   when no request is left to answer, and the timer can stop. */
bool pt_host_deliver_resources(void);
draw_text_cache* pt_host_text_cache(void);
draw_textures* pt_host_textures(void);
draw_atlas* pt_host_atlas(void);
dd_status pt_host_ensure_standalone_text(void);
dd_status pt_host_ensure_standalone_render(void);
void pt_host_release_standalone(void);

dd_string pt_platform_font_families(dd_string css_families, dd_arena* out);

void pt_device_init(pt_device* dev, draw_recorder* rec, ld_point origin, double zoom);
/* A PT_POST_RESOURCE: answers the job its ticket names if that job is still ready. */
void pt_host_handle_resource_post(dd_view_u8 payload);

typedef struct pt_data_result
{
	bool ok;
	dd_string text;
	wv_image* image;
	wv_size dimensions;
} pt_data_result;

/* Decodes a data: URL on any thread: its text, or its image, which has no texture until it answers a document's
   request, into out, which also lends the decoder its working memory. */
pt_data_result pt_read_data_url(wv_resource_kind kind, dd_string url, dd_arena* out);
void pt_release_image(wv_image* img);

/* pt_svg.c: an SVG drawing's own size, from 1 to 2048 a side; whether its shapes can be drawn; and the drawing of
   them, over a surface of straight-alpha BGRA8 it clears first. pt_svg_draw is false when nothing was drawn. Any
   thread. */
typedef enum pt_svg_kind
{
	PT_SVG_EMPTY,
	PT_SVG_SHAPES,
	PT_SVG_UNDRAWABLE, /* Only text or pictures, which are not drawn. */
} pt_svg_kind;

bool pt_svg_size(dd_string text, wv_size* size);
pt_svg_kind pt_svg_kind_of(dd_string text);
bool pt_svg_draw(dd_string text, const dd_allocator* alloc, uint8_t* pixels, size_t stride, int32_t width,
                 int32_t height);

pt_scratch_file* pt_scratch_file_create(const dd_allocator* alloc, dd_string prefix);
void pt_scratch_file_retain(pt_scratch_file* f);
void pt_scratch_file_release(pt_scratch_file* f);
void pt_scratch_file_write(pt_scratch_file* f, dd_view_u8 data);
/* Closes the file for reading back: true when every write landed whole and it was not discarded. */
bool pt_scratch_file_close(pt_scratch_file* f);
void pt_scratch_file_discard(pt_scratch_file* f);
dd_string pt_scratch_file_path(const pt_scratch_file* f);

/* ---- Capture and headless layout (pt_capture.c) ------------------------------------------------------------- */

dd_string pt_preview_path(dd_string png_path, dd_arena* out);
dd_status pt_encode_capture(dd_image_view picture, const dd_allocator* alloc, dd_arena* scratch,
                            const pf_bytes_block** out);
bool pt_write_png_file(dd_string path, dd_image_view picture, const dd_allocator* alloc, dd_arena* scratch);
int pt_run_layout(dd_string path, int32_t width, int32_t height, int32_t repeats, bool verbose, int32_t dump_depth,
                  bool dump_json);
int pt_run_capture(const pt_capture_options* options);

/* ---- Page view controller (pt_page.c) ----------------------------------------------------------------------- */

void pt_page_init(pt_page_state* p, const dd_allocator* alloc);
void pt_page_fini(pt_page_state* p);
/* Destroys the document, whose images hold the run's textures: the app's stop calls it before they go. */
void pt_page_close(pt_page_state* p);
void pt_page_load_html(pt_page_state* p, dd_string url, dd_string html, dd_string content_type, dd_string anchor,
                       int32_t restore_scroll);
void pt_page_do_layout(pt_page_state* p, int32_t window_w, int32_t window_h);
void pt_page_paint(pt_page_state* p, const ui_paint_event* paint);
bool pt_page_pointer(pt_page_state* p, const ui_input* in, ui_canvas_state* canvas);
bool pt_page_wheel(pt_page_state* p, float delta_y);
bool pt_page_key_down(pt_page_state* p, uint16_t key, uint16_t mods);
void pt_page_set_zoom(pt_page_state* p, double zoom);
void pt_page_find(pt_page_state* p, dd_string query);
void pt_page_find_step(pt_page_state* p, bool forward);
bool pt_page_click_link(pt_page_state* p, dd_string text);
void pt_page_scroll_by_reader(pt_page_state* p, int32_t y);
void pt_page_scroll_to_anchor(pt_page_state* p, dd_string anchor);
void pt_page_scroll_to_position(pt_page_state* p, int32_t y);
/* Whether the page may follow link, an address resolved against it: a web page follows only web addresses. */
bool pt_page_may_open(const pt_page_state* p, dd_string link);

typedef struct pt_heading
{
	int32_t level;
	dd_string text;
	dd_string id;
} pt_heading;

typedef struct pt_visible_text
{
	dd_string text;
	pt_heading* headings;
	size_t heading_count;
} pt_visible_text;

pt_visible_text pt_collect_visible_text(const wv_element* root, dd_arena* out);

typedef struct pt_link_entry
{
	dd_string text;
	dd_string href;
	dd_string raw_href;
} pt_link_entry;

typedef struct pt_link_list
{
	pt_link_entry* items;
	size_t count;
	size_t total;
} pt_link_list;

pt_link_list pt_collect_links(const wv_element* root, dd_string base_url, dd_string filter, size_t limit,
                              dd_arena* out);

/* ---- Views and browser actions (pt_views.c, pt_app.c) ------------------------------------------------------- */

void pt_tables_init(void);
const ui_app_def* pt_tables(void);
const ui_command* pt_command_named(const char* name);

dd_status pt_views_attach(ui_window* w);
/* Starts the page view's resource timer once it is shown, if it is not running: a request was made, or a page download
   started. */
void pt_views_watch_resources(void);

/* What a page download posts to the page view: pt_app.c posts, pt_views.c hears. Each carries the load_token it was
   started with, and is dropped once another navigation has begun. PT_POST_PAGE_HEADERS copies a pt_page_headers_msg,
   PT_POST_PAGE_DONE hands over a pt_page_done_header block, and PT_POST_PAGE_FAILED copies the token alone, when the
   block could not be made. An ending whose post is refused is parked for pt_page_take_parked. */
typedef struct pt_page_headers_msg
{
	uint64_t token;
	uint64_t content_length;
	int32_t status;
} pt_page_headers_msg;

enum
{
	PT_PAGE_DONE_MAGIC = 0x50545047,
	PT_PAGE_DONE_VERSION = 1
};

typedef struct pt_page_done_header
{
	dd_block header;
	uint64_t token;
	dd_ref asked_url;
	dd_ref landed_url;
	dd_ref content_type;
	dd_ref body;
	dd_ref error;
} pt_page_done_header;

/* Takes the ending of a page download whose post the platform refused, on the UI thread: a pt_page_done_header block,
   the caller's to free with dd_block_free and the app's allocator, or a failed token alone. False when none waits. */
bool pt_page_take_parked(const dd_block** block, uint64_t* failed_token);

/* A test's fetch, in place of the HTTP session: a web page's load hands it the page's address and the callbacks the
   session would call, and it calls them on the calling thread. Null restores the session. */
typedef void (*pt_page_fetch_fn)(void* ctx, dd_string url, const web_async_callbacks* callbacks);
void pt_set_page_fetch_for_test(pt_page_fetch_fn fetch, void* ctx);

uint32_t pt_window_callback(void* ctx, ui_window* w, const ui_event* e, ui_reply* reply);

void pt_app_init(const dd_allocator* alloc);
void pt_app_fini(void);
void pt_parse_options(dd_view_string args, pt_options* out);
bool pt_unseen_run(int argc, char** argv);
int pt_run_self_test(bool network);

/* Opens url as a navigation: relative_to_page resolves it against the page's address first. False, with nothing
   changed, when the address does not fit PT_URL_CAP. The url may point into the history: it is copied before anything
   moves. */
bool pt_navigate(dd_string url, bool relative_to_page);
/* Records where a page asked for as asked has landed, after redirects. */
void pt_page_landed(dd_string asked, dd_string landed);
void pt_navigate_typed(dd_string text);
void pt_reload(void);
void pt_go_back(void);
void pt_go_forward(void);
void pt_set_zoom(size_t level);
void pt_set_full_screen(bool full);
void pt_open_find(void);
void pt_close_find(void);
void pt_find_step(bool forward);
void pt_open_main_menu(void);
void pt_focus_address(void);
void pt_restore_address(void);
void pt_show_title(dd_string title);
void pt_load_appearance(void);
void pt_update_commands(void);
void pt_eval_log(dd_string message);
void pt_eval_tick(void);
bool pt_run_command(uint32_t id, uint64_t item);
bool pt_handle_key(uint16_t key, uint16_t mods);

/* ---- Agent integration (pt_agent.c) ------------------------------------------------------------------------- */

const ui_agent_app* pt_agent_app(void);
dd_string pt_agent_write_view(txt_json_writer* json, dd_slice_u8 text_storage, size_t listed);

#ifdef __cplusplus
}
#endif

#endif
