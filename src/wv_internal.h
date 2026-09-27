/* wv_internal.h - webvis's own types and functions: the strings, vectors and maps it builds with, the CSS
   values, the cascade, the DOM, the box tree, the display list and the document. Only the engine's files and its
   tests include it; potato reads a document through wv.h.

   Memory: a document owns arenas from the host's allocator. Its DOM, stylesheets, computed styles and every string
   they hold come from doc->arena and live as long as it does; the box tree comes from doc->boxes, given back each
   time the tree is built again; the display list from doc->paint, given back each time it is recorded. A string
   helper never answers null: when an arena refuses it answers "" and the arena remembers it failed. */

#ifndef WV_INTERNAL_H
#define WV_INTERNAL_H

#include "wv.h"

#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WV_NPOS ((size_t)-1)

static inline int wv_min(int a, int b)
{
	return a < b ? a : b;
}
static inline int wv_max(int a, int b)
{
	return a > b ? a : b;
}
static inline int wv_clamp(int v, int lo, int hi)
{
	return v < lo ? lo : v > hi ? hi : v;
}
/* The largest length, in pixels, layout works with. CSS can name any number; past this a length is clamped, so every
   conversion to int and every sum of a few lengths stays defined. */
enum
{
	WV_MAX_PX = 1 << 24
};

/* The deepest the parser builds the element tree, counting the root as 1. The tree's traversals recurse, so this
   bounds their stack: a level of layout under AddressSanitizer takes about 4 KiB, so 128 levels stay well inside a
   1 MiB thread stack. Deeper markup is attached at this depth. */
enum
{
	WV_MAX_TREE_DEPTH = 128
};

/* v as a pixel count, truncated: NaN is 0 and anything beyond WV_MAX_PX either way is clamped to it. */
static inline int wv_px_d(double v)
{
	if (!(v == v))
	{
		return 0;
	}
	if (v > (double)WV_MAX_PX)
	{
		return WV_MAX_PX;
	}
	if (v < -(double)WV_MAX_PX)
	{
		return -WV_MAX_PX;
	}
	return (int)v;
}
static inline float wv_px_clamp_f(float v)
{
	if (!(v == v))
	{
		return 0.0f;
	}
	return v > (float)WV_MAX_PX ? (float)WV_MAX_PX : v < -(float)WV_MAX_PX ? -(float)WV_MAX_PX : v;
}
static inline int wv_round_d(double v)
{
	return wv_px_d(v < 0.0 ? v - 0.5 : v + 0.5);
}
static inline int wv_round_f(float v)
{
	return wv_round_d((double)v);
}
/* a + b, held at INT_MIN or INT_MAX rather than overflowing. */
static inline int wv_add_sat(int a, int b)
{
	const int64_t s = (int64_t)a + (int64_t)b;
	return s > INT32_MAX ? INT32_MAX : s < INT32_MIN ? INT32_MIN : (int)s;
}
/* a + b in pixels, clamped to WV_MAX_PX either way: a running sum of many lengths that is itself a length. */
static inline int wv_px_add(int a, int b)
{
	const int64_t s = (int64_t)a + (int64_t)b;
	return s > WV_MAX_PX ? WV_MAX_PX : s < -WV_MAX_PX ? -WV_MAX_PX : (int)s;
}
/* The length of n gaps. */
static inline int wv_px_gaps(int gap, int n)
{
	return wv_px_d((double)gap * (double)n);
}

/* ---- Vectors and maps -------------------------------------------------------------------------------------- */

#define WV_VEC(T)                                                                                                      \
	struct                                                                                                             \
	{                                                                                                                  \
		T* p;                                                                                                          \
		uint32_t len;                                                                                                  \
		uint32_t cap;                                                                                                  \
	}

/* p grown in `a` to hold at least `need` items of `size`: the new p, or p as it was, cap unchanged, when refused. */
void* wv_grow_(dd_arena* a, void* p, uint32_t* cap, uint32_t need, size_t size);

#define WV_RESERVE(a, v, n)                                                                                            \
	((uint32_t)(n) <= (v)->cap ||                                                                                      \
	 ((v)->p = wv_grow_((a), (v)->p, &(v)->cap, (uint32_t)(n), sizeof *(v)->p), (uint32_t)(n) <= (v)->cap))
/* Both true when the item went in. Written with && so a statement that ignores the answer warns nowhere. */
#define WV_PUSH(a, v, x) (WV_RESERVE((a), (v), (v)->len + 1) && ((v)->p[(v)->len++] = (x), true))
#define WV_INSERT(a, v, at, x)                                                                                         \
	(WV_RESERVE((a), (v), (v)->len + 1) &&                                                                             \
	 (memmove((v)->p + (at) + 1, (v)->p + (at), ((v)->len - (at)) * sizeof *(v)->p), (v)->p[(at)] = (x), (v)->len++,   \
	  true))
#define WV_REMOVE(v, at) (memmove((v)->p + (at), (v)->p + (at) + 1, ((v)->len - (at) - 1) * sizeof *(v)->p), (v)->len--)
#define WV_BACK(v) ((v)->p[(v)->len - 1])

typedef WV_VEC(const char*) wv_strs;
typedef WV_VEC(wv_pos) wv_pos_vec;
typedef WV_VEC(int) wv_int_vec;

/* Keys are bytes, copied into the map's arena; values are pointers. Case is ignored for ASCII letters when icase. */
typedef struct wv_map_slot
{
	const char* key;
	uint32_t len;
	uint32_t hash;
	void* value;
} wv_map_slot;

typedef struct wv_map
{
	wv_map_slot* slots;
	uint32_t cap;
	uint32_t count;
	bool icase;
} wv_map;

/* The value's place for key, or null when it has none. */
void** wv_map_find(const wv_map* m, const void* key, size_t len);
/* The same, made (holding null) when it is new; null only when the arena refuses. */
void** wv_map_put(wv_map* m, dd_arena* a, const void* key, size_t len);
static inline void** wv_map_find_s(const wv_map* m, const char* key)
{
	return wv_map_find(m, key, strlen(key));
}
static inline void* wv_map_get_s(const wv_map* m, const char* key)
{
	void** v = wv_map_find(m, key, strlen(key));
	return v ? *v : NULL;
}
static inline void wv_map_clear(wv_map* m)
{
	if (m->slots)
	{
		memset(m->slots, 0, m->cap * sizeof *m->slots);
	}
	m->count = 0;
}
uint32_t wv_hash_bytes(const void* p, size_t len, bool icase);

/* ---- Strings ----------------------------------------------------------------------------------------------- */

extern const char wv_empty[];

const char* wv_strndup(dd_arena* a, const char* p, size_t n);
static inline const char* wv_strdup(dd_arena* a, const char* s)
{
	return s ? wv_strndup(a, s, strlen(s)) : wv_empty;
}
static inline const char* wv_dup_str(dd_arena* a, dd_string s)
{
	return wv_strndup(a, (const char*)s.p, s.len);
}
static inline dd_string wv_s(const char* s)
{
	return dd_string_make((const uint8_t*)s, s ? strlen(s) : 0);
}
const char* wv_concat(dd_arena* a, const char* x, const char* y);
const char* wv_concat3(dd_arena* a, const char* x, const char* y, const char* z);
const char* wv_printf(dd_arena* a, const char* fmt, ...);

/* A string being built in an arena: wv_sb_str is never null, and terminated. */
typedef struct wv_sb
{
	char* p;
	size_t len;
	size_t cap;
	dd_arena* a;
} wv_sb;

void wv_sb_init(wv_sb* b, dd_arena* a);
void wv_sb_add(wv_sb* b, const char* p, size_t n);
static inline void wv_sb_adds(wv_sb* b, const char* s)
{
	wv_sb_add(b, s, strlen(s));
}
void wv_sb_addc(wv_sb* b, char c);
void wv_sb_addf(wv_sb* b, const char* fmt, ...);
void wv_sb_utf8(wv_sb* b, uint32_t ch);
const char* wv_sb_str(wv_sb* b);
static inline void wv_sb_clear(wv_sb* b)
{
	b->len = 0;
}

static inline int wv_ascii_lower(int c)
{
	return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}
int wv_nicmp(const char* l, const char* r, size_t count);
int wv_icmp(const char* l, const char* r);
/* is_equal: l and r the same, ignoring ASCII case. */
static inline bool wv_ieq(const char* l, const char* r)
{
	return wv_icmp(l, r) == 0;
}
/* The view l of length n is r, ignoring case. */
bool wv_ieq_n(const char* l, size_t n, const char* r);
static inline bool wv_eq(const char* l, const char* r)
{
	return strcmp(l, r) == 0;
}
static inline bool wv_empty_s(const char* s)
{
	return s == NULL || s[0] == 0;
}
/* text starts with `with`, ignoring case. */
bool wv_starts(const char* text, const char* with);
static inline bool wv_starts_cs(const char* text, const char* with)
{
	return strncmp(text, with, strlen(with)) == 0;
}
bool wv_ends_with(const char* text, const char* with);
static inline bool wv_contains(const char* text, const char* what)
{
	return strstr(text, what) != NULL;
}
static inline int wv_is_space_char(int ch)
{
	return isspace((unsigned char)ch) || ch == 0;
}
static inline bool wv_is_space(int c)
{
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == '\f' || c == '\v';
}
/* s without its leading and trailing whitespace. */
const char* wv_trim(dd_arena* a, const char* s);
const char* wv_trim_n(dd_arena* a, const char* p, size_t n);
/* trimmed and lowercased */
const char* wv_trim_lower(dd_arena* a, const char* s);
const char* wv_trim_lower_n(dd_arena* a, const char* p, size_t n);
const char* wv_lower(dd_arena* a, const char* s);
/* The view [*p, *p + *n) without its whitespace at either end. */
void wv_trim_view(const char** p, size_t* n);
const char* wv_substr(dd_arena* a, const char* s, size_t from, size_t count);
size_t wv_find(const char* s, const char* what, size_t from);
size_t wv_find_c(const char* s, char c, size_t from);
size_t wv_find_first_of(const char* s, const char* chars, size_t from);
size_t wv_find_first_not_of(const char* s, const char* chars, size_t from);
size_t wv_find_last_of(const char* s, char c);

int wv_stoi(const char* s, int def);
long wv_stol(const char* s, int base, long def);

/* The index of val among the delim-separated words of strings, ignoring case; def when it is none. */
int wv_value_index_n(const char* val, size_t len, const char* strings, int def, char delim);
static inline int wv_value_index(const char* val, const char* strings, int def)
{
	return wv_value_index_n(val, strlen(val), strings, def, ';');
}
static inline bool wv_value_in_list(const char* val, const char* strings)
{
	return wv_value_index(val, strings, -1) >= 0;
}

/* The words of s between delims: never split inside quotes or parentheses; each trimmed, empty ones dropped. */
wv_strs wv_split(dd_arena* a, const char* s, const char* delims, const char* quotes);
/* split_string(s, c): one delimiter, quoted by " or '. */
static inline wv_strs wv_split_c(dd_arena* a, const char* s, char delim)
{
	char d[2] = {delim, 0};
	return wv_split(a, s, d, "\"'");
}
/* split_string(s, delims): quoted by " alone. */
static inline wv_strs wv_split_s(dd_arena* a, const char* s, const char* delims)
{
	return wv_split(a, s, delims, "\"");
}

size_t wv_find_close_bracket(const char* s, size_t off, char open_b, char close_b);
const char* wv_make_url(dd_arena* a, const char* url, const char* base);

typedef enum wv_draw_flag
{
	WV_DRAW_ROOT,
	WV_DRAW_BLOCK,
	WV_DRAW_FLOATS,
	WV_DRAW_INLINES,
	WV_DRAW_POSITIONED,
} wv_draw_flag;

#define WV_STYLE_DISPLAY_STRINGS                                                                                       \
	"none;block;inline;inline-block;list-item;table;table-caption;table-cell;table-column;table-column-group;table-footer-group;table-header-group;table-row;table-row-group;flex;inline-flex"
typedef enum wv_style_display
{
	WV_DISPLAY_NONE,
	WV_DISPLAY_BLOCK,
	WV_DISPLAY_INLINE,
	WV_DISPLAY_INLINE_BLOCK,
	WV_DISPLAY_LIST_ITEM,
	WV_DISPLAY_TABLE,
	WV_DISPLAY_TABLE_CAPTION,
	WV_DISPLAY_TABLE_CELL,
	WV_DISPLAY_TABLE_COLUMN,
	WV_DISPLAY_TABLE_COLUMN_GROUP,
	WV_DISPLAY_TABLE_FOOTER_GROUP,
	WV_DISPLAY_TABLE_HEADER_GROUP,
	WV_DISPLAY_TABLE_ROW,
	WV_DISPLAY_TABLE_ROW_GROUP,
	WV_DISPLAY_FLEX,
	WV_DISPLAY_INLINE_FLEX,
	WV_DISPLAY_INLINE_TEXT,
	WV_DISPLAY_CONTENTS,
} wv_style_display;

#define WV_FLEX_DIRECTION_STRINGS "row;row-reverse;column;column-reverse"
typedef enum wv_flex_direction
{
	WV_FLEX_DIRECTION_ROW,
	WV_FLEX_DIRECTION_ROW_REVERSE,
	WV_FLEX_DIRECTION_COLUMN,
	WV_FLEX_DIRECTION_COLUMN_REVERSE,
} wv_flex_direction;

#define WV_FLEX_WRAP_STRINGS "nowrap;wrap;wrap-reverse"
typedef enum wv_flex_wrap
{
	WV_FLEX_WRAP_NOWRAP,
	WV_FLEX_WRAP_WRAP,
	WV_FLEX_WRAP_WRAP_REVERSE,
} wv_flex_wrap;

/* align-content's keywords too. stretch, what both start as, lengthens lines and auto tracks, and is flex-start where
   there are none to lengthen. */
#define WV_FLEX_JUSTIFY_CONTENT_STRINGS "flex-start;flex-end;center;space-between;space-around;space-evenly;stretch"
typedef enum wv_flex_justify_content
{
	WV_FLEX_JUSTIFY_CONTENT_FLEX_START,
	WV_FLEX_JUSTIFY_CONTENT_FLEX_END,
	WV_FLEX_JUSTIFY_CONTENT_CENTER,
	WV_FLEX_JUSTIFY_CONTENT_SPACE_BETWEEN,
	WV_FLEX_JUSTIFY_CONTENT_SPACE_AROUND,
	WV_FLEX_JUSTIFY_CONTENT_SPACE_EVENLY,
	WV_FLEX_JUSTIFY_CONTENT_STRETCH,
} wv_flex_justify_content;

/* auto, of align-self and justify-self only, is the container's alignment. */
#define WV_FLEX_ALIGN_ITEMS_STRINGS "stretch;flex-start;flex-end;center;baseline;auto"
typedef enum wv_flex_align_items
{
	WV_FLEX_ALIGN_ITEMS_STRETCH,
	WV_FLEX_ALIGN_ITEMS_FLEX_START,
	WV_FLEX_ALIGN_ITEMS_FLEX_END,
	WV_FLEX_ALIGN_ITEMS_CENTER,
	WV_FLEX_ALIGN_ITEMS_BASELINE,
	WV_FLEX_ALIGN_ITEMS_AUTO,
} wv_flex_align_items;

#define WV_OBJECT_FIT_STRINGS "fill;contain;cover;none;scale-down"
typedef enum wv_object_fit
{
	WV_OBJECT_FIT_FILL,
	WV_OBJECT_FIT_CONTAIN,
	WV_OBJECT_FIT_COVER,
	WV_OBJECT_FIT_NONE,
	WV_OBJECT_FIT_SCALE_DOWN,
} wv_object_fit;

#define WV_FONT_SIZE_STRINGS "xx-small;x-small;small;medium;large;x-large;xx-large;smaller;larger"
typedef enum wv_font_size
{
	WV_FONT_SIZE_XX_SMALL,
	WV_FONT_SIZE_X_SMALL,
	WV_FONT_SIZE_SMALL,
	WV_FONT_SIZE_MEDIUM,
	WV_FONT_SIZE_LARGE,
	WV_FONT_SIZE_X_LARGE,
	WV_FONT_SIZE_XX_LARGE,
	WV_FONT_SIZE_SMALLER,
	WV_FONT_SIZE_LARGER,
} wv_font_size;

#define WV_FONT_STYLE_STRINGS "normal;italic"
typedef enum wv_font_style
{
	WV_FONT_STYLE_NORMAL,
	WV_FONT_STYLE_ITALIC,
} wv_font_style;

#define WV_FONT_VARIANT_STRINGS "normal;small-caps"
typedef enum wv_font_variant
{
	WV_FONT_VARIANT_NORMAL,
	WV_FONT_VARIANT_SMALL_CAPS,
} wv_font_variant;

#define WV_FONT_WEIGHT_STRINGS "normal;bold;bolder;lighter;100;200;300;400;500;600;700"
typedef enum wv_font_weight
{
	WV_FONT_WEIGHT_NORMAL,
	WV_FONT_WEIGHT_BOLD,
	WV_FONT_WEIGHT_BOLDER,
	WV_FONT_WEIGHT_LIGHTER,
	WV_FONT_WEIGHT_100,
	WV_FONT_WEIGHT_200,
	WV_FONT_WEIGHT_300,
	WV_FONT_WEIGHT_400,
	WV_FONT_WEIGHT_500,
	WV_FONT_WEIGHT_600,
	WV_FONT_WEIGHT_700,
} wv_font_weight;

#define WV_LIST_STYLE_TYPE_STRINGS                                                                                     \
	"none;circle;disc;square;armenian;cjk-ideographic;decimal;decimal-leading-zero;georgian;hebrew;hiragana;hiragana-iroha;katakana;katakana-iroha;lower-alpha;lower-greek;lower-latin;lower-roman;upper-alpha;upper-latin;upper-roman;disclosure-closed;disclosure-open"
typedef enum wv_list_style_type
{
	WV_LIST_STYLE_TYPE_NONE,
	WV_LIST_STYLE_TYPE_CIRCLE,
	WV_LIST_STYLE_TYPE_DISC,
	WV_LIST_STYLE_TYPE_SQUARE,
	WV_LIST_STYLE_TYPE_ARMENIAN,
	WV_LIST_STYLE_TYPE_CJK_IDEOGRAPHIC,
	WV_LIST_STYLE_TYPE_DECIMAL,
	WV_LIST_STYLE_TYPE_DECIMAL_LEADING_ZERO,
	WV_LIST_STYLE_TYPE_GEORGIAN,
	WV_LIST_STYLE_TYPE_HEBREW,
	WV_LIST_STYLE_TYPE_HIRAGANA,
	WV_LIST_STYLE_TYPE_HIRAGANA_IROHA,
	WV_LIST_STYLE_TYPE_KATAKANA,
	WV_LIST_STYLE_TYPE_KATAKANA_IROHA,
	WV_LIST_STYLE_TYPE_LOWER_ALPHA,
	WV_LIST_STYLE_TYPE_LOWER_GREEK,
	WV_LIST_STYLE_TYPE_LOWER_LATIN,
	WV_LIST_STYLE_TYPE_LOWER_ROMAN,
	WV_LIST_STYLE_TYPE_UPPER_ALPHA,
	WV_LIST_STYLE_TYPE_UPPER_LATIN,
	WV_LIST_STYLE_TYPE_UPPER_ROMAN,
	WV_LIST_STYLE_TYPE_DISCLOSURE_CLOSED,
	WV_LIST_STYLE_TYPE_DISCLOSURE_OPEN,
} wv_list_style_type;

#define WV_LIST_STYLE_POSITION_STRINGS "inside;outside"
typedef enum wv_list_style_position
{
	WV_LIST_STYLE_POSITION_INSIDE,
	WV_LIST_STYLE_POSITION_OUTSIDE,
} wv_list_style_position;

#define WV_VERTICAL_ALIGN_STRINGS "baseline;sub;super;top;text-top;middle;bottom;text-bottom"
typedef enum wv_vertical_align
{
	WV_VA_BASELINE,
	WV_VA_SUB,
	WV_VA_SUPER,
	WV_VA_TOP,
	WV_VA_TEXT_TOP,
	WV_VA_MIDDLE,
	WV_VA_BOTTOM,
	WV_VA_TEXT_BOTTOM,
} wv_vertical_align;

#define WV_BORDER_WIDTH_STRINGS "thin;medium;thick"
typedef enum wv_border_width
{
	WV_BORDER_WIDTH_THIN,
	WV_BORDER_WIDTH_MEDIUM,
	WV_BORDER_WIDTH_THICK,
} wv_border_width;

#define WV_BORDER_STYLE_STRINGS "none;hidden;dotted;dashed;solid;double;groove;ridge;inset;outset"
typedef enum wv_border_style
{
	WV_BORDER_STYLE_NONE,
	WV_BORDER_STYLE_HIDDEN,
	WV_BORDER_STYLE_DOTTED,
	WV_BORDER_STYLE_DASHED,
	WV_BORDER_STYLE_SOLID,
	WV_BORDER_STYLE_DOUBLE,
	WV_BORDER_STYLE_GROOVE,
	WV_BORDER_STYLE_RIDGE,
	WV_BORDER_STYLE_INSET,
	WV_BORDER_STYLE_OUTSET,
} wv_border_style;

#define WV_ELEMENT_FLOAT_STRINGS "none;left;right"
typedef enum wv_element_float
{
	WV_FLOAT_NONE,
	WV_FLOAT_LEFT,
	WV_FLOAT_RIGHT,
} wv_element_float;

#define WV_ELEMENT_CLEAR_STRINGS "none;left;right;both"
typedef enum wv_element_clear
{
	WV_CLEAR_NONE,
	WV_CLEAR_LEFT,
	WV_CLEAR_RIGHT,
	WV_CLEAR_BOTH,
} wv_element_clear;

#define WV_CSS_UNITS_STRINGS "none;%;in;cm;mm;em;ex;pt;pc;px;dpi;dpcm;rem;vw;vh;vmin;vmax"
typedef enum wv_css_units
{
	WV_CSS_UNITS_NONE,
	WV_CSS_UNITS_PERCENTAGE,
	WV_CSS_UNITS_IN,
	WV_CSS_UNITS_CM,
	WV_CSS_UNITS_MM,
	WV_CSS_UNITS_EM,
	WV_CSS_UNITS_EX,
	WV_CSS_UNITS_PT,
	WV_CSS_UNITS_PC,
	WV_CSS_UNITS_PX,
	WV_CSS_UNITS_DPI,
	WV_CSS_UNITS_DPCM,
	WV_CSS_UNITS_REM,
	WV_CSS_UNITS_VW,
	WV_CSS_UNITS_VH,
	WV_CSS_UNITS_VMIN,
	WV_CSS_UNITS_VMAX,
} wv_css_units;

/* The one reader of CSS numbers. A number is an optional sign, digits with at most one point, and no exponent, and
   its magnitude is at most WV_MAX_PX. A unit is a percentage, one of WV_CSS_UNITS_STRINGS, or none. Each scan returns
   false, leaving *pos where it was, for anything else; the parse functions also refuse trailing text. */
bool wv_css_scan_number(const char* s, size_t len, size_t* pos, float* out);
bool wv_css_scan_unit(const char* s, size_t len, size_t* pos, wv_css_units* units);
bool wv_css_parse_number(const char* s, size_t len, float* out);
bool wv_css_parse_dimension(const char* s, size_t len, float* value, wv_css_units* units);

#define WV_BACKGROUND_ATTACHMENT_STRINGS "scroll;fixed"
typedef enum wv_background_attachment
{
	WV_BACKGROUND_ATTACHMENT_SCROLL,
	WV_BACKGROUND_ATTACHMENT_FIXED,
} wv_background_attachment;

#define WV_BACKGROUND_REPEAT_STRINGS "repeat;repeat-x;repeat-y;no-repeat"
typedef enum wv_background_repeat
{
	WV_BACKGROUND_REPEAT_REPEAT,
	WV_BACKGROUND_REPEAT_REPEAT_X,
	WV_BACKGROUND_REPEAT_REPEAT_Y,
	WV_BACKGROUND_REPEAT_NO_REPEAT,
} wv_background_repeat;

#define WV_BACKGROUND_BOX_STRINGS "border-box;padding-box;content-box;text"
typedef enum wv_background_box
{
	WV_BACKGROUND_BOX_BORDER,
	WV_BACKGROUND_BOX_PADDING,
	WV_BACKGROUND_BOX_CONTENT,
	/* Only the text shows the background, which is not painted. */
	WV_BACKGROUND_BOX_TEXT,
} wv_background_box;

#define WV_ELEMENT_POSITION_STRINGS "static;relative;absolute;fixed;sticky"
typedef enum wv_element_position
{
	WV_ELEMENT_POSITION_STATIC,
	WV_ELEMENT_POSITION_RELATIVE,
	WV_ELEMENT_POSITION_ABSOLUTE,
	WV_ELEMENT_POSITION_FIXED,
	/* Only while a style is computed: such a box is then a relative one with no offsets, as nothing sticks. */
	WV_ELEMENT_POSITION_STICKY,
} wv_element_position;

#define WV_TEXT_ALIGN_STRINGS "left;right;center;justify"
typedef enum wv_text_align
{
	WV_TEXT_ALIGN_LEFT,
	WV_TEXT_ALIGN_RIGHT,
	WV_TEXT_ALIGN_CENTER,
	WV_TEXT_ALIGN_JUSTIFY,
} wv_text_align;

#define WV_TEXT_TRANSFORM_STRINGS "none;capitalize;uppercase;lowercase"
typedef enum wv_text_transform
{
	WV_TEXT_TRANSFORM_NONE,
	WV_TEXT_TRANSFORM_CAPITALIZE,
	WV_TEXT_TRANSFORM_UPPERCASE,
	WV_TEXT_TRANSFORM_LOWERCASE,
} wv_text_transform;

#define WV_WHITE_SPACE_STRINGS "normal;nowrap;pre;pre-line;pre-wrap"
typedef enum wv_white_space
{
	WV_WHITE_SPACE_NORMAL,
	WV_WHITE_SPACE_NOWRAP,
	WV_WHITE_SPACE_PRE,
	WV_WHITE_SPACE_PRE_LINE,
	WV_WHITE_SPACE_PRE_WRAP,
} wv_white_space;

#define WV_OVERFLOW_STRINGS "visible;hidden;scroll;auto;no-display;no-content"
typedef enum wv_overflow
{
	WV_OVERFLOW_VISIBLE,
	WV_OVERFLOW_HIDDEN,
	WV_OVERFLOW_SCROLL,
	WV_OVERFLOW_AUTO,
	WV_OVERFLOW_NO_DISPLAY,
	WV_OVERFLOW_NO_CONTENT,
} wv_overflow;

#define WV_BACKGROUND_SIZE_STRINGS "auto;cover;contain"
typedef enum wv_background_size
{
	WV_BACKGROUND_SIZE_AUTO,
	WV_BACKGROUND_SIZE_COVER,
	WV_BACKGROUND_SIZE_CONTAIN,
} wv_background_size;

#define WV_VISIBILITY_STRINGS "visible;hidden;collapse"
typedef enum wv_visibility
{
	WV_VISIBILITY_VISIBLE,
	WV_VISIBILITY_HIDDEN,
	WV_VISIBILITY_COLLAPSE,
} wv_visibility;

#define WV_BORDER_COLLAPSE_STRINGS "collapse;separate"
typedef enum wv_border_collapse
{
	WV_BORDER_COLLAPSE_COLLAPSE,
	WV_BORDER_COLLAPSE_SEPARATE,
} wv_border_collapse;

#define WV_CAPTION_SIDE_STRINGS "top;bottom"
typedef enum wv_caption_side
{
	WV_CAPTION_SIDE_TOP,
	WV_CAPTION_SIDE_BOTTOM,
} wv_caption_side;

#define WV_PSEUDO_CLASS_STRINGS                                                                                        \
	"only-child;only-of-type;first-child;first-of-type;last-child;last-of-type;nth-child;nth-of-type;nth-last-child;nth-last-of-type;not;root;is;where"
typedef enum wv_pseudo_class
{
	WV_PSEUDO_CLASS_ONLY_CHILD,
	WV_PSEUDO_CLASS_ONLY_OF_TYPE,
	WV_PSEUDO_CLASS_FIRST_CHILD,
	WV_PSEUDO_CLASS_FIRST_OF_TYPE,
	WV_PSEUDO_CLASS_LAST_CHILD,
	WV_PSEUDO_CLASS_LAST_OF_TYPE,
	WV_PSEUDO_CLASS_NTH_CHILD,
	WV_PSEUDO_CLASS_NTH_OF_TYPE,
	WV_PSEUDO_CLASS_NTH_LAST_CHILD,
	WV_PSEUDO_CLASS_NTH_LAST_OF_TYPE,
	WV_PSEUDO_CLASS_NOT,
	WV_PSEUDO_CLASS_ROOT,
	WV_PSEUDO_CLASS_IS,
	WV_PSEUDO_CLASS_WHERE,
} wv_pseudo_class;

typedef enum wv_content_property
{
	WV_CONTENT_PROPERTY_NONE,
	WV_CONTENT_PROPERTY_NORMAL,
	WV_CONTENT_PROPERTY_OPEN_QUOTE,
	WV_CONTENT_PROPERTY_CLOSE_QUOTE,
	WV_CONTENT_PROPERTY_NO_OPEN_QUOTE,
	WV_CONTENT_PROPERTY_NO_CLOSE_QUOTE,
} wv_content_property;

typedef enum wv_select_result
{
	WV_SELECT_NO_MATCH = 0x00,
	WV_SELECT_MATCH = 0x01,
	WV_SELECT_MATCH_PSEUDO_CLASS = 0x02,
	WV_SELECT_MATCH_WITH_BEFORE = 0x10,
	WV_SELECT_MATCH_WITH_AFTER = 0x20,
} wv_select_result;

#define WV_MEDIA_ORIENTATION_STRINGS "portrait;landscape"
typedef enum wv_media_orientation
{
	WV_MEDIA_ORIENTATION_PORTRAIT,
	WV_MEDIA_ORIENTATION_LANDSCAPE,
} wv_media_orientation;

#define WV_MEDIA_FEATURE_STRINGS                                                                                       \
	"width;height;device-width;device-height;aspect-ratio;device-aspect-ratio;orientation;resolution;color;color-index;monochrome;grid;hover;any-hover;pointer;any-pointer;prefers-color-scheme;prefers-reduced-motion;prefers-reduced-transparency;prefers-reduced-data;prefers-contrast;forced-colors;inverted-colors;scripting;update;display-mode;overflow-block;overflow-inline;color-gamut;dynamic-range;video-dynamic-range"
typedef enum wv_media_feature
{
	WV_MEDIA_FEATURE_WIDTH,
	WV_MEDIA_FEATURE_HEIGHT,
	WV_MEDIA_FEATURE_DEVICE_WIDTH,
	WV_MEDIA_FEATURE_DEVICE_HEIGHT,
	WV_MEDIA_FEATURE_ASPECT_RATIO,
	WV_MEDIA_FEATURE_DEVICE_ASPECT_RATIO,
	WV_MEDIA_FEATURE_ORIENTATION,
	WV_MEDIA_FEATURE_RESOLUTION,
	WV_MEDIA_FEATURE_COLOR,
	WV_MEDIA_FEATURE_COLOR_INDEX,
	WV_MEDIA_FEATURE_MONOCHROME,
	WV_MEDIA_FEATURE_GRID,
	WV_MEDIA_FEATURE_HOVER,
	WV_MEDIA_FEATURE_ANY_HOVER,
	WV_MEDIA_FEATURE_POINTER,
	WV_MEDIA_FEATURE_ANY_POINTER,
	WV_MEDIA_FEATURE_PREFERS_COLOR_SCHEME,
	WV_MEDIA_FEATURE_PREFERS_REDUCED_MOTION,
	WV_MEDIA_FEATURE_PREFERS_REDUCED_TRANSPARENCY,
	WV_MEDIA_FEATURE_PREFERS_REDUCED_DATA,
	WV_MEDIA_FEATURE_PREFERS_CONTRAST,
	WV_MEDIA_FEATURE_FORCED_COLORS,
	WV_MEDIA_FEATURE_INVERTED_COLORS,
	WV_MEDIA_FEATURE_SCRIPTING,
	WV_MEDIA_FEATURE_UPDATE,
	WV_MEDIA_FEATURE_DISPLAY_MODE,
	WV_MEDIA_FEATURE_OVERFLOW_BLOCK,
	WV_MEDIA_FEATURE_OVERFLOW_INLINE,
	WV_MEDIA_FEATURE_COLOR_GAMUT,
	WV_MEDIA_FEATURE_DYNAMIC_RANGE,
	WV_MEDIA_FEATURE_VIDEO_DYNAMIC_RANGE,
} wv_media_feature;

#define WV_BOX_SIZING_STRINGS "content-box;border-box"
typedef enum wv_box_sizing
{
	WV_BOX_SIZING_CONTENT_BOX,
	WV_BOX_SIZING_BORDER_BOX,
} wv_box_sizing;

#define WV_MEDIA_TYPE_STRINGS "none;all;screen;print;braille;embossed;handheld;projection;speech;tty;tv"
typedef enum wv_media_type
{
	WV_MEDIA_TYPE_NONE,
	WV_MEDIA_TYPE_ALL,
	WV_MEDIA_TYPE_SCREEN,
	WV_MEDIA_TYPE_PRINT,
	WV_MEDIA_TYPE_BRAILLE,
	WV_MEDIA_TYPE_EMBOSSED,
	WV_MEDIA_TYPE_HANDHELD,
	WV_MEDIA_TYPE_PROJECTION,
	WV_MEDIA_TYPE_SPEECH,
	WV_MEDIA_TYPE_TTY,
	WV_MEDIA_TYPE_TV,
} wv_media_type;

typedef enum wv_render_type
{
	WV_RENDER_ALL,
	WV_RENDER_NO_FIXED,
	WV_RENDER_FIXED_ONLY,
} wv_render_type;

#define WV_ELEMENT_FONT_DECORATION_NONE 0
#define WV_FONT_DECORATION_UNDERLINE 1
#define WV_FONT_DECORATION_LINETHROUGH 2
#define WV_FONT_DECORATION_OVERLINE 4

void wv_transform_text(char* text, wv_text_transform tt);

/* ---- CSS values -------------------------------------------------------------------------------------------- */

/* A sum of lengths: calc_percent to calc_vh of a wv_length, for one of its bounds. */
typedef struct wv_calc_bound
{
	float percent;
	float fixed;
	float em;
	float rem;
	float vw;
	float vh;
} wv_calc_bound;

/* A CSS length: a number in units, a keyword's index among a property's predefined words, or a calc(). */
typedef struct wv_length
{
	float value;
	int predef_value;
	wv_css_units units;
	bool predefined;
	bool calc;
	float calc_percent;
	float calc_fixed;
	/* The font- and viewport-relative terms of a calc(). Parsing folds em and rem into the fixed part at 16px;
	   wv_length_resolve_calc corrects them for the element's font and adds the viewport terms. */
	float calc_em;
	float calc_rem;
	float calc_vw;
	float calc_vh;
	/* What min(), max() and clamp() hold the sum between; the lower bound wins. */
	bool calc_has_lo;
	bool calc_has_hi;
	wv_calc_bound calc_lo;
	wv_calc_bound calc_hi;
} wv_length;

static inline bool wv_length_is_predefined(const wv_length* l)
{
	return l->predefined && !l->calc;
}
static inline void wv_length_set_predef(wv_length* l, int v)
{
	l->predef_value = v;
	l->predefined = true;
	l->calc = false;
}
static inline wv_length wv_length_predef_of(int v)
{
	wv_length l = {0};
	wv_length_set_predef(&l, v);
	return l;
}
static inline int wv_length_predef(const wv_length* l)
{
	return l->predefined ? l->predef_value : 0;
}
static inline void wv_length_set(wv_length* l, float v, wv_css_units units)
{
	l->value = wv_px_clamp_f(v);
	l->predefined = false;
	l->calc = false;
	l->units = units;
}
/* Finite and within WV_MAX_PX either way, so it converts to int. */
static inline float wv_length_val(const wv_length* l)
{
	return l->predefined ? 0 : wv_px_clamp_f(l->value);
}
static inline bool wv_length_has_percent(const wv_length* l)
{
	return l->calc ? l->calc_percent != 0 || (l->calc_has_lo && l->calc_lo.percent != 0) ||
	                     (l->calc_has_hi && l->calc_hi.percent != 0)
	               : !l->predefined && l->units == WV_CSS_UNITS_PERCENTAGE;
}
int wv_length_calc_percent(const wv_length* l, int width);
/* A width, height or one of their limits: never negative, as a calc() that goes below zero is clamped to it. */
static inline int wv_length_size(const wv_length* l, int width)
{
	const int v = wv_length_calc_percent(l, width);
	return v > 0 ? v : 0;
}
/* A row-gap or column-gap in pixels, a percentage being of base. */
static inline int wv_gap_of(const wv_length* gap, int base)
{
	return wv_length_is_predefined(gap) ? 0 : wv_length_size(gap, base);
}
bool wv_length_eq(const wv_length* a, const wv_length* b);
void wv_length_resolve_calc(wv_length* l, float font_size, float root_font_size, float vw, float vh);
float wv_resolve_term_to_px(float value, wv_css_units units);
/* text read as a length: a calc(), one of predefs (a ;-list) as its index, or a number and its unit; def when
   none of them. */
void wv_length_from_string(wv_length* l, const char* text, const char* predefs, int def);
/* Whether text is a calc(), min(), max() or clamp(). */
bool wv_is_calc(const char* text);
/* A calc(), min(), max() or clamp() into l, which holds zero when the expression does not read whole; false then. */
bool wv_length_parse_calc(wv_length* l, const char* text);

typedef struct wv_css_margins
{
	wv_length left;
	wv_length right;
	wv_length top;
	wv_length bottom;
} wv_css_margins;

typedef struct wv_css_offsets
{
	wv_length left;
	wv_length top;
	wv_length right;
	wv_length bottom;
} wv_css_offsets;

typedef struct wv_css_position
{
	wv_length x;
	wv_length y;
	wv_length width;
	wv_length height;
} wv_css_position;

typedef struct wv_font_item
{
	wv_font font;
	wv_font_metrics metrics;
} wv_font_item;

typedef struct wv_floated_box
{
	wv_pos pos;
	wv_element_float float_side;
	wv_element_clear clear_floats;
	wv_box* el;
} wv_floated_box;

typedef struct wv_int_cache
{
	int hash;
	int val;
	bool is_valid;
	bool is_default;
} wv_int_cache;

static inline void wv_int_cache_invalidate(wv_int_cache* c)
{
	c->is_valid = false;
	c->is_default = false;
}
static inline void wv_int_cache_set(wv_int_cache* c, int hash, int val)
{
	c->hash = hash;
	c->val = val;
	c->is_valid = true;
}

typedef struct wv_media_features
{
	wv_media_type type;
	int width;
	int height;
	int device_width;
	int device_height;
	int color;
	int color_index;
	int monochrome;
	int resolution;
} wv_media_features;

typedef struct wv_border
{
	wv_length width;
	wv_border_style style;
	wv_color color;
} wv_border;

typedef struct wv_border_radius
{
	wv_length top_left_x;
	wv_length top_left_y;
	wv_length top_right_x;
	wv_length top_right_y;
	wv_length bottom_right_x;
	wv_length bottom_right_y;
	wv_length bottom_left_x;
	wv_length bottom_left_y;
} wv_border_radius;

typedef struct wv_borders
{
	wv_border left;
	wv_border top;
	wv_border right;
	wv_border bottom;
	wv_border_radius radius;
} wv_borders;

enum
{
	WV_GRADIENT_STOPS = 12
};

typedef struct wv_gradient_stop
{
	/* A share of the gradient line, or pixels along it; neither where the page left it to be spaced. */
	double at;
	bool in_px;
	bool placed;
	wv_color color;
} wv_gradient_stop;

/* A linear-gradient(). */
typedef struct wv_gradient
{
	/* The way it runs, y downwards. */
	double dx;
	double dy;
	bool to_corner;
	bool repeating;
	/* A url() is a layer above it. */
	bool below_picture;
	int count;
	wv_gradient_stop stops[WV_GRADIENT_STOPS];
} wv_gradient;

typedef struct wv_background
{
	const char* image;
	/* The first linear gradient among the layers, or null. */
	const wv_gradient* gradient;
	const char* baseurl;
	wv_color color;
	wv_background_attachment attachment;
	wv_css_position position;
	wv_background_repeat repeat;
	wv_background_box clip;
	wv_background_box origin;
	wv_border_radius radius;
} wv_background;

typedef struct wv_background_paint
{
	const wv_image* image;
	const wv_gradient* gradient;
	/* The gradient's first tile. */
	wv_pos gradient_box;
	wv_background_attachment attachment;
	wv_background_repeat repeat;
	wv_color color;
	wv_pos clip_box;
	wv_pos origin_box;
	wv_pos border_box;
	wv_border_radius border_radius;
	wv_size image_size;
	int position_x;
	int position_y;
	/* The image is a mask: it is drawn in the colour, which fills nothing. */
	bool masked;
	bool is_root;
} wv_background_paint;

typedef struct wv_list_marker
{
	const char* image;
	const char* baseurl;
	wv_list_style_type marker_type;
	wv_color color;
	wv_pos pos;
	/* A counter style's marker: the item's number as that style writes it, drawn in font at pos. */
	const char* text;
	wv_font font;
} wv_list_marker;

/* Every property the engine reads, in the order of WV_PROP_STRINGS. Author CSS naming anything else is dropped
   as it is parsed. */
typedef enum wv_prop
{
	WV_PROP_POTATO_BORDER_SPACING_X,
	WV_PROP_POTATO_BORDER_SPACING_Y,
	WV_PROP_POTATO_MASK_BASEURL,
	WV_PROP_POTATO_MASK_IMAGE,
	WV_PROP_POTATO_MASK_POSITION,
	WV_PROP_POTATO_MASK_REPEAT,
	WV_PROP_POTATO_MASK_SIZE,
	WV_PROP_ALIGN_CONTENT,
	WV_PROP_ALIGN_ITEMS,
	WV_PROP_ALIGN_SELF,
	WV_PROP_BACKGROUND_ATTACHMENT,
	WV_PROP_BACKGROUND_CLIP,
	WV_PROP_BACKGROUND_COLOR,
	WV_PROP_BACKGROUND_IMAGE,
	WV_PROP_BACKGROUND_IMAGE_BASEURL,
	WV_PROP_BACKGROUND_ORIGIN,
	WV_PROP_BACKGROUND_POSITION,
	WV_PROP_BACKGROUND_REPEAT,
	WV_PROP_BACKGROUND_SIZE,
	WV_PROP_BORDER_BOTTOM_COLOR,
	WV_PROP_BORDER_BOTTOM_LEFT_RADIUS_X,
	WV_PROP_BORDER_BOTTOM_LEFT_RADIUS_Y,
	WV_PROP_BORDER_BOTTOM_RIGHT_RADIUS_X,
	WV_PROP_BORDER_BOTTOM_RIGHT_RADIUS_Y,
	WV_PROP_BORDER_BOTTOM_STYLE,
	WV_PROP_BORDER_BOTTOM_WIDTH,
	WV_PROP_BORDER_COLLAPSE,
	WV_PROP_BORDER_LEFT_COLOR,
	WV_PROP_BORDER_LEFT_STYLE,
	WV_PROP_BORDER_LEFT_WIDTH,
	WV_PROP_BORDER_RADIUS_X,
	WV_PROP_BORDER_RADIUS_Y,
	WV_PROP_BORDER_RIGHT_COLOR,
	WV_PROP_BORDER_RIGHT_STYLE,
	WV_PROP_BORDER_RIGHT_WIDTH,
	WV_PROP_BORDER_SPACING,
	WV_PROP_BORDER_TOP_COLOR,
	WV_PROP_BORDER_TOP_LEFT_RADIUS_X,
	WV_PROP_BORDER_TOP_LEFT_RADIUS_Y,
	WV_PROP_BORDER_TOP_RIGHT_RADIUS_X,
	WV_PROP_BORDER_TOP_RIGHT_RADIUS_Y,
	WV_PROP_BORDER_TOP_STYLE,
	WV_PROP_BORDER_TOP_WIDTH,
	WV_PROP_BORDER_WIDTH,
	WV_PROP_BOTTOM,
	WV_PROP_BOX_SIZING,
	WV_PROP_CAPTION_SIDE,
	WV_PROP_CLEAR,
	WV_PROP_COLOR,
	WV_PROP_COLUMN_GAP,
	WV_PROP_CONTENT,
	WV_PROP_CURSOR,
	WV_PROP_DISPLAY,
	WV_PROP_FILL,
	WV_PROP_FLEX_BASIS,
	WV_PROP_FLEX_DIRECTION,
	WV_PROP_FLEX_GROW,
	WV_PROP_FLEX_SHRINK,
	WV_PROP_FLEX_WRAP,
	WV_PROP_FLOAT,
	WV_PROP_FONT_FAMILY,
	WV_PROP_FONT_SIZE,
	WV_PROP_FONT_STYLE,
	WV_PROP_FONT_VARIANT,
	WV_PROP_FONT_WEIGHT,
	WV_PROP_GRID_AUTO_COLUMNS,
	WV_PROP_GRID_AUTO_FLOW,
	WV_PROP_GRID_AUTO_ROWS,
	WV_PROP_GRID_COLUMN_END,
	WV_PROP_GRID_COLUMN_START,
	WV_PROP_GRID_ROW_END,
	WV_PROP_GRID_ROW_START,
	WV_PROP_GRID_TEMPLATE_AREAS,
	WV_PROP_GRID_TEMPLATE_COLUMNS,
	WV_PROP_GRID_TEMPLATE_ROWS,
	WV_PROP_HEIGHT,
	WV_PROP_JUSTIFY_CONTENT,
	WV_PROP_JUSTIFY_ITEMS,
	WV_PROP_JUSTIFY_SELF,
	WV_PROP_LEFT,
	WV_PROP_LINE_HEIGHT,
	WV_PROP_LIST_STYLE_IMAGE,
	WV_PROP_LIST_STYLE_IMAGE_BASEURL,
	WV_PROP_LIST_STYLE_POSITION,
	WV_PROP_LIST_STYLE_TYPE,
	WV_PROP_MARGIN_BOTTOM,
	WV_PROP_MARGIN_LEFT,
	WV_PROP_MARGIN_RIGHT,
	WV_PROP_MARGIN_TOP,
	WV_PROP_MAX_HEIGHT,
	WV_PROP_MAX_WIDTH,
	WV_PROP_MIN_HEIGHT,
	WV_PROP_MIN_WIDTH,
	WV_PROP_OBJECT_FIT,
	WV_PROP_OPACITY,
	WV_PROP_ORDER,
	WV_PROP_OVERFLOW,
	WV_PROP_PADDING_BOTTOM,
	WV_PROP_PADDING_LEFT,
	WV_PROP_PADDING_RIGHT,
	WV_PROP_PADDING_TOP,
	WV_PROP_POSITION,
	WV_PROP_RIGHT,
	WV_PROP_ROW_GAP,
	WV_PROP_TEXT_ALIGN,
	WV_PROP_TEXT_DECORATION,
	WV_PROP_TEXT_INDENT,
	WV_PROP_TEXT_TRANSFORM,
	WV_PROP_TOP,
	WV_PROP_VERTICAL_ALIGN,
	WV_PROP_VISIBILITY,
	WV_PROP_WHITE_SPACE,
	WV_PROP_WIDTH,
	WV_PROP_Z_INDEX,

	WV_PROP_COUNT,
	WV_PROP_UNKNOWN = 0xFFFF,
} wv_prop;

extern const char wv_prop_strings[];
wv_prop wv_prop_from_name(const char* name);

/* A declared value, parsed once as its stylesheet is. Which fields mean anything depends on the property. A
   value using var() can be read only for an element, once its variables are substituted. */
typedef enum wv_value_kind
{
	/* Read from the declaration's text when an element is styled: url(), font-family, content, the grid
	   templates and placements, background-position and -size, cursor, text-decoration. */
	WV_VALUE_TEXT,
	/* keyword indexes the property's keyword table, or is -1 for a word the table does not have. */
	WV_VALUE_KEYWORD,
	WV_VALUE_LENGTH,
	WV_VALUE_COLOR,
	WV_VALUE_NUMBER,
	WV_VALUE_INHERIT,
	WV_VALUE_INITIAL,
	/* unset, revert and revert-layer. */
	WV_VALUE_UNSET,
	WV_VALUE_VARIABLE,
} wv_value_kind;

typedef struct wv_value
{
	wv_value_kind type;
	int keyword;
	float number;
	wv_color color;
	wv_length length;
} wv_value;

wv_value wv_parse_css_value(wv_prop id, const char* text);

/* display keywords beyond wv_style_display: blocks or inline blocks that are also these. */
#define WV_CSS_DISPLAY_GRID 100
#define WV_CSS_DISPLAY_INLINE_GRID 101
#define WV_CSS_DISPLAY_FLOW_ROOT 102
#define WV_CSS_DISPLAY_CONTENTS 103

/* One property set by one rule, the style attribute or a presentational hint. */
typedef struct wv_decl
{
	wv_prop id;
	bool important;
	const char* value;
	wv_value parsed;
	/* Set for a longhand whose shorthand holds a var(): value is then the shorthand's whole text, and which part of it
	   is this property's is known only once the variable is. */
	const char* shorthand;
	const char* baseurl;
} wv_decl;

/* A rule's declarations, sorted by property; and its --custom properties, by name. */
typedef struct wv_style
{
	WV_VEC(wv_decl) props;
	wv_map custom;
} wv_style;

/* The last shorthand expanded for its var(): its properties are read one after another. */
typedef struct wv_expansion
{
	const char* value;
	const char* shorthand;
	const wv_map* custom;
	wv_style style;
} wv_expansion;

typedef struct wv_document wv_document;

void wv_style_add(wv_style* st, dd_arena* a, const char* text, const char* baseurl);
void wv_style_add_property(wv_style* st, dd_arena* a, const char* name, const char* value, const char* baseurl,
                           bool important);
const wv_decl* wv_style_find(const wv_style* st, wv_prop id);
const char* wv_style_get(const wv_style* st, wv_prop id);
bool wv_style_is_known_property(const char* name);

/* `value` with every var() replaced by what resolve says the custom property it names holds, or its fallback. */
typedef const char* wv_resolve_var_fn(void* ctx, const char* name);
const char* wv_substitute_var_references(dd_arena* a, const char* value, wv_resolve_var_fn* resolve, void* ctx);

/* What the cascade decided for one element: for each property the declaration that won, in the rule, style
   attribute or hints holding it, all of which outlive the decision; and the custom properties. */
typedef struct wv_declared
{
	WV_VEC(const wv_decl*) values;
	wv_map custom;
} wv_declared;

void wv_declared_clear(wv_declared* d);
void wv_declared_add(wv_declared* d, dd_arena* a, const wv_style* rules);
const wv_decl* wv_declared_find(const wv_declared* d, wv_prop id);
const char* wv_declared_get(const wv_declared* d, wv_prop id);
/* A custom property's value, its name lowercased; null when it has none. */
const char* wv_declared_find_custom(const wv_declared* d, const char* lowered_name);

/* ---- Media queries ----------------------------------------------------------------------------------------- */

typedef enum wv_media_comparison
{
	WV_MEDIA_BOOLEAN,
	WV_MEDIA_EQUAL,
	WV_MEDIA_AT_LEAST,
	WV_MEDIA_AT_MOST,
	WV_MEDIA_GREATER,
	WV_MEDIA_LESS,
} wv_media_comparison;

typedef struct wv_media_expr
{
	wv_media_feature feature;
	wv_media_comparison comparison;
	float number;
	const char* keyword;
} wv_media_expr;

typedef enum wv_media_condition_kind
{
	WV_MEDIA_TEST,
	WV_MEDIA_ALL_OF,
	WV_MEDIA_ANY_OF,
	WV_MEDIA_NEGATION,
} wv_media_condition_kind;

typedef struct wv_media_condition wv_media_condition;
struct wv_media_condition
{
	wv_media_condition_kind type;
	wv_media_expr test;
	WV_VEC(wv_media_condition) terms;
};

typedef struct wv_media_query
{
	bool has_condition;
	wv_media_condition condition;
	wv_media_type media_type;
	bool negated;
	bool valid;
} wv_media_query;

typedef struct wv_media_list wv_media_list;
struct wv_media_list
{
	WV_VEC(wv_media_query*) queries;
	/* An enclosing @media's list, which has to match as well. */
	wv_media_list* outer;
	bool is_used;
};

wv_media_query* wv_media_query_parse(dd_arena* a, const char* text);
bool wv_media_query_check(const wv_media_query* q, const wv_media_features* f);
/* Null for an empty list - unless it is nested in an outer one, which is answered. */
wv_media_list* wv_media_list_parse(dd_arena* a, const char* text, wv_media_list* outer);
bool wv_media_list_check(const wv_media_list* l, const wv_media_features* f);
/* True when is_used changed. */
bool wv_media_list_apply(wv_media_list* l, const wv_media_features* f);

/* ---- Selectors --------------------------------------------------------------------------------------------- */

typedef enum wv_attr_condition
{
	WV_SELECT_EXISTS,
	WV_SELECT_EQUAL,
	WV_SELECT_CONTAIN_STR,
	WV_SELECT_CONTAIN_WORD,
	WV_SELECT_DASH_MATCH,
	WV_SELECT_START_STR,
	WV_SELECT_END_STR,
	WV_SELECT_PSEUDO_CLASS,
	WV_SELECT_PSEUDO_ELEMENT,
} wv_attr_condition;

typedef struct wv_element_selector wv_element_selector;

typedef struct wv_attr_selector
{
	const char* attribute;
	const char* val;
	wv_attr_condition condition;
	/* A pseudo-class's index in WV_PSEUDO_CLASS_STRINGS, or -1 for one matched by name against the element's state;
	   the An+B of the nth- family; the compound :not() negates; the compounds :is() and :where() match any of. */
	int pseudo;
	int nth_a;
	int nth_b;
	wv_element_selector* negated;
	WV_VEC(wv_element_selector*) any_of;
} wv_attr_selector;

struct wv_element_selector
{
	const char* tag;
	WV_VEC(wv_attr_selector) attrs;
};

void wv_element_selector_parse(wv_element_selector* s, dd_arena* a, const char* text);
void wv_parse_nth(const char* param, int* a, int* b);

typedef enum wv_combinator
{
	WV_COMBINATOR_DESCENDANT,
	WV_COMBINATOR_CHILD,
	WV_COMBINATOR_ADJACENT_SIBLING,
	WV_COMBINATOR_GENERAL_SIBLING,
} wv_combinator;

typedef enum wv_bucket
{
	WV_BUCKET_ID,
	WV_BUCKET_CLASS,
	WV_BUCKET_TAG,
	WV_BUCKET_UNIVERSAL,
} wv_bucket;

/* A counting Bloom filter of the tags, ids and classes of the ancestors of the element being matched. */
typedef struct wv_ancestor_filter
{
	uint8_t counts[4096];
} wv_ancestor_filter;

static inline uint32_t wv_ancestor_hash(char kind, const char* name, size_t len)
{
	uint32_t h = 2166136261u ^ (uint8_t)kind;
	for (size_t i = 0; i < len; i++)
	{
		h = (h ^ (uint8_t)name[i]) * 16777619u;
	}
	return h;
}
static inline void wv_ancestor_add(wv_ancestor_filter* f, uint32_t h)
{
	uint32_t slots[2] = {h & 4095u, (h >> 12) & 4095u};
	for (int i = 0; i < 2; i++)
	{
		if (f->counts[slots[i]] < 255)
		{
			++f->counts[slots[i]];
		}
	}
}
static inline void wv_ancestor_remove(wv_ancestor_filter* f, uint32_t h)
{
	uint32_t slots[2] = {h & 4095u, (h >> 12) & 4095u};
	for (int i = 0; i < 2; i++)
	{
		if (f->counts[slots[i]] > 0 && f->counts[slots[i]] < 255)
		{
			--f->counts[slots[i]];
		}
	}
}
static inline bool wv_ancestor_may_contain(const wv_ancestor_filter* f, uint32_t h)
{
	return f->counts[h & 4095u] && f->counts[(h >> 12) & 4095u];
}

typedef struct wv_selector wv_selector;
struct wv_selector
{
	int specificity;
	wv_element_selector right;
	wv_selector* left;
	wv_combinator combinator;
	wv_style* style;
	int order;
	/* The stylesheet's place in cascade order (wv_sheet_place); 0 for the user-agent sheet. */
	uint64_t sheet;
	/* Place in cascade order among all the selectors. */
	int rank;
	WV_VEC(uint32_t) ancestor_hashes;
	wv_media_list* media;
	wv_bucket key_kind;
	/* From the user-agent stylesheet, which loses to every author rule. */
	bool user_agent;
};

bool wv_selector_parse(wv_selector* s, dd_arena* a, const char* text);
void wv_selector_calc_specificity(wv_selector* s);
static inline bool wv_selector_media_valid(const wv_selector* s)
{
	return !s->media || s->media->is_used;
}
/* Cascade order: origin, then specificity, then the sheet's place, then source order. */
int wv_selector_compare(const wv_selector* a, const wv_selector* b);

/* A stylesheet's place in cascade order. A sheet the document holds or links has its number in document order in the
   top 16 bits; below them, 4 levels of 12 bits number the @imports that lead to an imported sheet. A level a sheet
   does not reach is all ones, so its own rules rank after those of the sheets it imports, as CSS ranks them. */
uint64_t wv_sheet_place(int number);
/* The place of the sheet the importer's number'th @import brings, or 0 where none fits: imports nest 4 deep. */
uint64_t wv_sheet_import_place(uint64_t importer, uint32_t number);
/* Whether the sheet at place outer is the one at inner or brings it in, directly or not. */
bool wv_sheet_holds(uint64_t outer, uint64_t inner);

typedef struct wv_used_selector
{
	const wv_selector* selector;
	bool used;
} wv_used_selector;

typedef WV_VEC(const wv_selector*) wv_selector_list;

/* A stylesheet, or all of a document's: its selectors in cascade order, and indexed by their rightmost compound's
   id, class or tag, so an element probes only the buckets it could match. */
typedef struct wv_css
{
	WV_VEC(wv_selector*) selectors;
	wv_map by_id;
	wv_map by_class;
	wv_map by_tag;
	wv_selector_list universal;
	bool parsing_user_agent;
	uint64_t parsing_sheet;
	/* The @imports met so far in the sheet being parsed. */
	uint32_t parsing_imports;
	/* The sheet being parsed has had a rule other than @charset, @import or an @layer statement: CSS ignores an
	   @import after one. */
	bool parsing_past_imports;
	/* The at-rules around the rules being parsed. */
	int parsing_depth;
} wv_css;

/* The document's side of a stylesheet: the media lists its rules use, and the sheets it imports. An imported sheet
   applies where media matches and, when outer is not null, where its importer's list does. */
void wv_doc_add_media_list(wv_document* doc, wv_media_list* media);
void wv_doc_import_css(wv_document* doc, const char* url, const char* baseurl, const char* media, wv_media_list* outer,
                       uint64_t sheet);

void wv_css_parse(wv_css* css, wv_document* doc, const char* text, const char* baseurl, wv_media_list* media,
                  uint64_t sheet);
void wv_css_parse_user_agent(wv_css* css, wv_document* doc, const char* text);
void wv_css_sort(wv_css* css, dd_arena* a);
const char* wv_css_parse_url(dd_arena* a, const char* text);
bool wv_css_supports(dd_arena* a, const char* condition);
static inline const wv_selector_list* wv_css_bucket(const wv_map* m, const char* key, size_t len)
{
	void** v = wv_map_find(m, key, len);
	return v ? (const wv_selector_list*)*v : NULL;
}

/* ---- Computed styles --------------------------------------------------------------------------------------- */

typedef enum wv_line_height_kind
{
	WV_LINE_HEIGHT_NORMAL,
	WV_LINE_HEIGHT_NUMBER,
	WV_LINE_HEIGHT_PIXELS,
} wv_line_height_kind;

/* The inherited properties: a child starts from its parent's and changes only those it declares. */
typedef struct wv_inherited
{
	wv_color color;
	/* The font-family list as declared, the document's default font when empty. */
	const char* font_family;
	int font_weight;
	const char* font_style;
	/* Not inherited in CSS, but drawn through the text of every descendant, which this approximates. */
	const char* text_decoration;
	wv_line_height_kind line_height;
	float line_height_value;
	wv_text_align text_align;
	wv_white_space white_space;
	wv_visibility visibility;
	wv_text_transform text_transform;
	wv_list_style_type list_style_type;
	wv_list_style_position list_style_position;
	const char* list_style_image;
	const char* list_style_image_baseurl;
	const char* cursor;
	/* The fill of an SVG's shapes; empty for none declared. */
	const char* fill;
	wv_length text_indent;
	wv_border_collapse border_collapse;
	wv_caption_side caption_side;
	wv_length border_spacing_x;
	wv_length border_spacing_y;
} wv_inherited;

typedef struct wv_computed
{
	wv_inherited inherited;
	/* The custom properties, inherited: the parent's, with this element's own on top; shared until an element
	   declares one. Null for none. */
	const wv_map* custom;

	int font_size;
	wv_font font;
	wv_font_metrics font_metrics;
	/* In pixels; normal is the font's own height. */
	int line_height;
	bool line_height_normal;

	wv_style_display display;
	bool grid_container;
	bool flow_root;
	wv_element_position position;
	wv_element_float float_side;
	wv_element_clear clear;
	wv_overflow overflow;
	wv_box_sizing box_sizing;
	wv_vertical_align vertical_align;
	int z_index;

	/* Pixels or percentages: font and viewport units, and calc()'s terms in them, are resolved. */
	wv_length width;
	wv_length height;
	wv_length min_width;
	wv_length min_height;
	wv_length max_width;
	wv_length max_height;
	wv_css_offsets offsets;
	wv_css_margins margins;
	wv_css_margins padding;
	/* A border styled none or hidden has no width. */
	wv_borders borders;
	wv_background bg;
	/* The image that cuts the background to its shape, or null. */
	const wv_background* mask;
	wv_object_fit object_fit;
	/* An opacity of 0, the only one that changes anything here: a form control with it is not drawn. */
	bool see_through;

	wv_flex_direction flex_direction;
	wv_flex_wrap flex_wrap;
	wv_flex_justify_content justify_content;
	wv_flex_justify_content align_content;
	wv_flex_align_items align_items;
	wv_flex_align_items align_self;
	wv_flex_align_items justify_items;
	wv_flex_align_items justify_self;
	float flex_grow;
	float flex_shrink;
	wv_length flex_basis;
	int order;

	wv_length row_gap;
	wv_length column_gap;
	const char* grid_template_columns;
	const char* grid_template_rows;
	const char* grid_template_areas;
	const char* grid_auto_columns;
	const char* grid_auto_rows;
	const char* grid_row_start;
	const char* grid_row_end;
	const char* grid_column_start;
	const char* grid_column_end;

	int border_spacing_x;
	int border_spacing_y;

	/* What a ::before or ::after shows, as declared; empty for none. */
	const char* content;
} wv_computed;

/* Every property's initial value: the style of what nothing styles. */
const wv_computed* wv_computed_initial(void);

typedef enum wv_style_change
{
	WV_CHANGE_NONE,
	WV_CHANGE_PAINT,
	WV_CHANGE_LAYOUT,
	WV_CHANGE_BOXES,
} wv_style_change;

wv_style_change wv_compare_styles(const wv_computed* before, const wv_computed* after, bool* fonts);
const wv_computed* wv_anonymous_style(wv_document* doc, const wv_computed* parent, wv_style_display display);
const wv_computed* wv_table_wrapper_style(wv_document* doc, const wv_computed* table);
const wv_computed* wv_table_box_style(wv_document* doc, const wv_computed* table);

/* The document's default font, and its fonts and units: wv_computed.c. */
#define WV_DEFAULT_FONT_SIZE 16
#define WV_DEFAULT_FONT_NAME "Times New Roman"

int wv_pt_to_px(float pt);
/* val in pixels, percentages of size; a font- or viewport-relative val is left in pixels. 0 for a keyword. */
int wv_doc_cvt_units(const wv_document* doc, wv_length* val, int font_size, int size);
int wv_doc_cvt_units_str(const wv_document* doc, const char* str, int font_size, bool* is_percent);
/* The host's font for these properties, made the first time they are asked for; fm, when not null, its metrics. */
wv_font wv_doc_get_font(wv_document* doc, const char* name, int size, int weight, const char* style,
                        const char* decoration, wv_font_metrics* fm);
void wv_doc_destroy_fonts(wv_document* doc);

/* ---- The DOM ----------------------------------------------------------------------------------------------- */

typedef enum wv_element_type
{
	WV_EL_HTML,
	WV_EL_ANCHOR,
	WV_EL_BASE,
	WV_EL_BEFORE,
	WV_EL_AFTER,
	WV_EL_BODY,
	WV_EL_BREAK,
	WV_EL_CDATA,
	WV_EL_COMMENT,
	WV_EL_DIV,
	/* A form control: replaced content, drawn by wv_field.c. */
	WV_EL_FIELD,
	WV_EL_FONT,
	WV_EL_IMAGE,
	WV_EL_LINK,
	WV_EL_PARA,
	WV_EL_SCRIPT,
	WV_EL_SPACE,
	WV_EL_STYLE,
	WV_EL_SVG,
	WV_EL_TABLE,
	WV_EL_TD,
	WV_EL_TEXT,
	WV_EL_TITLE,
	WV_EL_TR,
	/* Boxes no element is: a list item's marker, an anonymous box, the box around a table and its captions. */
	WV_EL_MARKER,
	WV_EL_ANONYMOUS,
	WV_EL_TABLE_WRAPPER,
} wv_element_type;

typedef struct wv_attr
{
	const char* name;
	const char* value;
} wv_attr;

/* An SVG's markup as a data: URL, with the CSS colour and fill it is drawn with. */
typedef struct wv_svg_url
{
	const char* url; /* Null for none. */
	const char* fill;
	wv_color color;
} wv_svg_url;

struct wv_element
{
	wv_element_type type;
	wv_element* parent;
	wv_document* doc;
	bool skip;
	bool loaded;
	WV_VEC(wv_element*) children;

	const char* id;
	const char* cls;
	const char* text;
	const char* src;
	const char* tag;
	wv_declared declared;
	wv_style* inline_style;
	/* The presentational hints: hints_store, made on first use and emptied by each cascade, or null for none. */
	wv_style* hints;
	wv_style* hints_store;
	const wv_computed* css;
	WV_VEC(wv_attr) attrs;
	wv_strs pseudo_classes;
	WV_VEC(wv_used_selector) used_styles;
	/* An inline SVG as image URLs, in the colours it was last drawn in. */
	wv_svg_url svg_urls[2];
	wv_box* layout;
};

wv_element* wv_element_make(wv_document* doc, wv_element_type type, const char* text);
static inline bool wv_el_is_text(const wv_element* el)
{
	return el->type == WV_EL_TEXT || el->type == WV_EL_SPACE;
}
static inline const wv_computed* wv_el_computed(const wv_element* el)
{
	return el->css;
}
static inline const wv_inherited* wv_el_inherited(const wv_element* el)
{
	return wv_el_is_text(el) && el->parent ? &el->parent->css->inherited : &el->css->inherited;
}
static inline wv_style_display wv_el_display(const wv_element* el)
{
	return wv_el_is_text(el) ? WV_DISPLAY_INLINE_TEXT : el->css->display;
}
wv_white_space wv_el_white_space(const wv_element* el);
/* The image URL of an inline SVG in its present colours, whose image it asks for when they are new. */
const char* wv_el_svg_url(wv_element* el);
/* False when the child was refused; it stays the caller's. */
bool wv_el_append_child(wv_element* el, wv_element* child);
/* A word or space of n bytes, to be a child of parent or one near it; NULL when the arena refuses. */
wv_element* wv_el_make_text(wv_element* parent, wv_element_type type, const char* p, size_t n);
bool wv_el_append_space(wv_element* el, const char* p, size_t n);
bool wv_el_append_text(wv_element* el, const char* p, size_t n);
bool wv_el_find_styles_changes(wv_element* el, wv_boxes* redraw);
bool wv_el_is_ancestor(const wv_element* el, const wv_element* of);
bool wv_el_is_white_space(const wv_element* el);
bool wv_el_on_lbutton_down(wv_element* el);
bool wv_el_on_lbutton_up(wv_element* el);
bool wv_el_on_mouse_leave(wv_element* el);
bool wv_el_on_mouse_over(wv_element* el);
/* pclass is kept, not copied: a literal. */
bool wv_el_set_pseudo_class(wv_element* el, const char* pclass, bool add);
const char* wv_el_get_attr(const wv_element* el, const char* name, const char* def);
const char* wv_el_get_cursor(const wv_element* el);
const char* wv_el_get_style_property(const wv_element* el, wv_prop name, bool inherited, const char* def);
/* All the text below, made in a. */
const char* wv_el_get_text(const wv_element* el, dd_arena* a);
int wv_el_select(wv_element* el, const wv_selector* sel, bool apply_pseudo);
int wv_el_select_compound(wv_element* el, const wv_element_selector* sel, bool apply_pseudo);
void wv_el_add_style(wv_element* el, wv_style* st);
void wv_el_apply_stylesheet(wv_element* el, const wv_css* styles, wv_ancestor_filter* ancestors);
void wv_el_on_click(wv_element* el);
void wv_el_parse_attributes(wv_element* el);
void wv_el_add_presentational_hints(wv_element* el);
void wv_el_parse_styles(wv_element* el);
void wv_el_refresh_styles(wv_element* el);
void wv_el_set_attr(wv_element* el, const char* name, size_t name_len, const char* val, size_t val_len);
void wv_el_set_data(wv_element* el, const char* p, size_t n);
void wv_el_set_tag_name(wv_element* el, const char* p, size_t n);
int wv_el_list_item_ordinal(const wv_element* el);
const char* wv_el_list_marker_text(const wv_element* el, int ordinal, dd_arena* a);
static inline wv_list_style_type wv_el_marker_style(const wv_element* el)
{
	return el->css->display == WV_DISPLAY_LIST_ITEM ? el->css->inherited.list_style_type : WV_LIST_STYLE_TYPE_NONE;
}
/* Every property's computed value from the parent's and the declarations that won: wv_computed.c. */
void wv_el_compute_style(wv_element* el);
/* value with its var()s substituted from the element's and its ancestors' custom properties. The strings these
   two answer live until the next full cascade. */
const char* wv_el_substitute_vars(const wv_element* el, const char* value);

/* The document's side of the DOM: wv_document.c. */
void wv_doc_set_caption(wv_document* doc, const char* caption);
void wv_doc_add_stylesheet(wv_document* doc, const char* text, const char* baseurl, const char* media, uint64_t sheet);
/* The place in cascade order of the stylesheet about to be named (wv_sheet_place). */
uint64_t wv_doc_next_sheet(wv_document* doc);
void wv_doc_link(wv_document* doc, const wv_element* el);
void wv_doc_set_base_url(wv_document* doc, const char* base_url);
void wv_doc_load_image(wv_document* doc, const char* url, const char* base);
/* The boxes catch up with a restyle of el's subtree: a repaint, a relayout or a new box tree, as it needs. */
void wv_doc_restyled(wv_document* doc, wv_element* el);
void wv_doc_on_anchor_click(wv_document* doc, const char* url, wv_element* el);

/* ---- The box tree ------------------------------------------------------------------------------------------ */

typedef enum wv_box_type
{
	WV_BOX_BLOCK,
	WV_BOX_LINE,
} wv_box_type;

typedef WV_VEC(wv_box*) wv_box_vec;

typedef struct wv_line_box
{
	wv_box_type type;
	/* Where items grows: the document's doc->boxes. */
	dd_arena* arena;
	int box_top;
	int box_left;
	int box_right;
	wv_box* element;
	wv_box_vec items;
	int height;
	int width;
	int line_height;
	wv_font_metrics font_metrics;
	int baseline;
	wv_text_align text_align;
} wv_line_box;

typedef struct wv_table_row
{
	int height;
	int border_top;
	int border_bottom;
	wv_box* el_row;
	int top;
	int bottom;
} wv_table_row;

typedef struct wv_table_column
{
	int min_width;
	int max_width;
	int width;
	wv_length css_width;
	int border_left;
	int border_right;
	int left;
	int right;
} wv_table_column;

typedef struct wv_table_cell
{
	wv_box* el;
	int colspan;
	int rowspan;
	int min_width;
	int min_height;
	int max_width;
	int max_height;
	int width;
	int height;
	wv_margins borders;
} wv_table_cell;

typedef WV_VEC(wv_table_cell) wv_table_cell_row;

typedef struct wv_table_grid
{
	int rows_count;
	int cols_count;
	WV_VEC(wv_table_cell_row) cells;
	WV_VEC(wv_table_column) columns;
	WV_VEC(wv_table_row) rows;
	/* The row below the last each column is taken to by a cell spanning rows. */
	wv_int_vec row_span_ends;
} wv_table_grid;

typedef struct wv_layout_memo
{
	int epoch;
	int x;
	int y;
	int max_width;
	bool second_pass;
	int given_width;
	int definite_height;
	int width;
	wv_pos pos;
	wv_margins margin;
	wv_margins padding;
	wv_margins border;
} wv_layout_memo;

typedef struct wv_measured_width
{
	int epoch;
	int available;
	int width;
} wv_measured_width;

/* What a flex row measured this box at as its item: its intrinsic width, and its min-content width. */
typedef struct wv_measured_item
{
	int epoch;
	int base_size;
	int min_content;
} wv_measured_item;

/* As many as a table asks of a nested one: a pixel, all the room there is, and its least and greatest widths. */
enum
{
	WV_MEASURED_WIDTHS = 4,
};

typedef struct wv_layout_cache
{
	wv_layout_memo memo;
	wv_measured_width measured[WV_MEASURED_WIDTHS];
	wv_measured_item row_item;
} wv_layout_cache;

/* A box of the box tree: an element's, a run of text's, or an anonymous one (element null). Layout sets its
   position relative to its parent's content box. */
struct wv_box
{
	wv_element_type type;
	wv_box* parent;
	wv_document* doc;
	wv_element* element;
	const wv_computed* css;

	wv_pos pos;
	wv_margins margins;
	wv_margins padding;
	wv_margins borders;
	bool skip;
	/* A table box whose style is what its captions' wrapper left it. */
	bool split_style;
	wv_box_vec children;

	/* A text box's text: its text node's; a list marker's is its own. */
	const char* text;
	size_t text_len;
	const char* transformed_text;
	wv_size size;
	wv_text_transform text_transform;
	bool use_transformed;
	bool draw_spaces;
	wv_box* marker;
	WV_VEC(wv_floated_box) floats_left;
	WV_VEC(wv_floated_box) floats_right;
	wv_box_vec positioned;

	wv_line_box* box;
	WV_VEC(wv_line_box*) boxes;

	wv_int_cache cache_line_left;
	wv_int_cache cache_line_right;

	wv_table_grid* grid;
	bool has_column_width;
	wv_length column_width;

	wv_layout_cache* cache;
	/* The content width a flex or grid container gave this item, in place of its CSS width; -1 for none. */
	int given_width;
	/* A height the box's place gives it, over its CSS one. */
	int given_height;
	bool has_given_height;
	/* How many lines a flex container's items took. */
	int flex_lines;
	int valign_shift;
	/* The line boxes boxes.p holds that a layout made: those past boxes.len are reused by the next. */
	uint32_t lines_made;
};

/* position += margins: the box grown by them; -= shrunk. */
static inline void wv_pos_add_margins(wv_pos* p, wv_margins m)
{
	p->x -= m.left;
	p->y -= m.top;
	p->width += m.left + m.right;
	p->height += m.top + m.bottom;
}
static inline void wv_pos_sub_margins(wv_pos* p, wv_margins m)
{
	p->x += m.left;
	p->y += m.top;
	p->width -= m.left + m.right;
	p->height -= m.top + m.bottom;
}
/* Edges included, as layout and paint test them; false for no val. */
static inline bool wv_pos_touches(wv_pos p, const wv_pos* val)
{
	return val && p.x <= wv_pos_right(*val) && wv_pos_right(p) >= val->x && wv_pos_bottom(p) >= val->y &&
	       p.y <= wv_pos_bottom(*val);
}
static inline bool wv_pos_holds(wv_pos p, int x, int y)
{
	return x >= p.x && x <= wv_pos_right(p) && y >= p.y && y <= wv_pos_bottom(p);
}
static inline int wv_margins_w(wv_margins m)
{
	return m.left + m.right;
}
static inline int wv_margins_h(wv_margins m)
{
	return m.top + m.bottom;
}

/* Appends to a pointer event's repaint boxes; false when the arena refuses. */
bool wv_boxes_push(wv_boxes* b, wv_pos p);

static inline bool wv_box_is_text(const wv_box* b)
{
	return b->type == WV_EL_TEXT || b->type == WV_EL_SPACE;
}
static inline int wv_box_left(const wv_box* b)
{
	return b->pos.x - b->margins.left - b->padding.left - b->borders.left;
}
static inline int wv_box_top(const wv_box* b)
{
	return b->pos.y - b->margins.top - b->padding.top - b->borders.top;
}
static inline int wv_box_width(const wv_box* b)
{
	return b->pos.width + wv_margins_w(b->margins) + wv_margins_w(b->padding) + wv_margins_w(b->borders);
}
static inline int wv_box_height(const wv_box* b)
{
	return b->pos.height + wv_margins_h(b->margins) + wv_margins_h(b->padding) + wv_margins_h(b->borders);
}
static inline int wv_box_right(const wv_box* b)
{
	return wv_box_left(b) + wv_box_width(b);
}
static inline int wv_box_bottom(const wv_box* b)
{
	return wv_box_top(b) + wv_box_height(b);
}
/* content_margins_*: the margin, padding and border on one side. */
static inline int wv_box_cm_top(const wv_box* b)
{
	return b->margins.top + b->padding.top + b->borders.top;
}
static inline int wv_box_cm_bottom(const wv_box* b)
{
	return b->margins.bottom + b->padding.bottom + b->borders.bottom;
}
static inline int wv_box_cm_left(const wv_box* b)
{
	return b->margins.left + b->padding.left + b->borders.left;
}
static inline int wv_box_cm_right(const wv_box* b)
{
	return b->margins.right + b->padding.right + b->borders.right;
}
static inline wv_style_display wv_box_display(const wv_box* b)
{
	return wv_box_is_text(b) ? WV_DISPLAY_INLINE_TEXT : b->css->display;
}
static inline wv_white_space wv_box_white_space(const wv_box* b)
{
	return b->css->inherited.white_space;
}
static inline bool wv_box_is_white_space(const wv_box* b)
{
	if (b->type != WV_EL_SPACE)
	{
		return false;
	}
	const wv_white_space ws = wv_box_white_space(b);
	return ws == WV_WHITE_SPACE_NORMAL || ws == WV_WHITE_SPACE_NOWRAP || ws == WV_WHITE_SPACE_PRE_LINE;
}
static inline bool wv_box_is_break(const wv_box* b)
{
	if (b->type == WV_EL_SPACE)
	{
		const wv_white_space ws = wv_box_white_space(b);
		return (ws == WV_WHITE_SPACE_PRE || ws == WV_WHITE_SPACE_PRE_LINE || ws == WV_WHITE_SPACE_PRE_WRAP) &&
		       b->text_len == 1 && b->text[0] == '\n';
	}
	return b->type == WV_EL_BREAK;
}
static inline bool wv_box_is_replaced(const wv_box* b)
{
	return b->type == WV_EL_IMAGE || b->type == WV_EL_SVG || b->type == WV_EL_FIELD;
}
static inline bool wv_box_is_inline_box(const wv_box* b)
{
	const wv_style_display d = wv_box_display(b);
	return d == WV_DISPLAY_INLINE || d == WV_DISPLAY_INLINE_BLOCK || d == WV_DISPLAY_INLINE_FLEX ||
	       d == WV_DISPLAY_INLINE_TEXT;
}
static inline wv_element_float wv_box_float(const wv_box* b)
{
	return b->css->float_side;
}
static inline wv_element_clear wv_box_clear(const wv_box* b)
{
	return wv_box_is_text(b) ? WV_CLEAR_NONE : b->css->clear;
}
static inline wv_overflow wv_box_overflow(const wv_box* b)
{
	return b->css->overflow;
}
static inline int wv_box_zindex(const wv_box* b)
{
	return b->css->z_index;
}
static inline bool wv_box_is_body(const wv_box* b)
{
	return b->type == WV_EL_BODY;
}
/* A flex or grid container lays its children out as items, each a formatting context of its own. */
static inline bool wv_box_lays_out_items(const wv_box* b)
{
	return b->css->display == WV_DISPLAY_FLEX || b->css->display == WV_DISPLAY_INLINE_FLEX || b->css->grid_container;
}
/* The marker a list item draws: none for anything else. */
static inline wv_list_style_type wv_box_marker_style(const wv_box* b)
{
	return b->css->display == WV_DISPLAY_LIST_ITEM ? b->css->inherited.list_style_type : WV_LIST_STYLE_TYPE_NONE;
}
static inline wv_margins wv_box_margins(const wv_box* b)
{
	return b->margins;
}

/* The used position of a box, and for a text box its nearest relatively positioned inline ancestor's; offsets,
   when not null, set to the offsets that apply. */
wv_element_position wv_box_position(const wv_box* b, wv_css_offsets* offsets);
wv_css_offsets wv_box_css_offsets(const wv_box* b);
wv_length wv_box_css_left(const wv_box* b);
wv_length wv_box_css_right(const wv_box* b);
wv_length wv_box_css_top(const wv_box* b);
wv_length wv_box_css_bottom(const wv_box* b);
/* A column's width where a table set one for every cell of it. */
wv_length wv_box_css_width(const wv_box* b);
wv_length wv_box_css_height(const wv_box* b);
void wv_box_set_css_width(wv_box* b, wv_length w);

static inline bool wv_box_in_normal_flow(const wv_box* b)
{
	return wv_box_position(b, NULL) != WV_ELEMENT_POSITION_ABSOLUTE && wv_box_display(b) != WV_DISPLAY_NONE;
}
static inline bool wv_box_is_positioned(const wv_box* b)
{
	return wv_box_position(b, NULL) > WV_ELEMENT_POSITION_STATIC;
}
static inline bool wv_box_is_visible(const wv_box* b)
{
	return !(b->skip || wv_box_display(b) == WV_DISPLAY_NONE || b->css->inherited.visibility != WV_VISIBILITY_VISIBLE);
}

/* wv_box.c: the box tree a styled DOM generates, rooted at the root element's box, made in doc->boxes. */
wv_box* wv_box_build(wv_element* root);
wv_box* wv_box_make(wv_document* doc, wv_element* el, wv_element_type type, const wv_computed* css);
/* The element an event at this box goes to: the nearest that is not text or generated content. */
wv_element* wv_box_event_target(const wv_box* b);
/* An attribute of the box's element; def (or "") for an anonymous box. */
const char* wv_box_attr(const wv_box* b, const char* name, const char* def);
const char* wv_box_tag(const wv_box* b);
const char* wv_box_image_src(const wv_box* b);
/* A box's text as it is drawn: transformed, or as its element has it. */
static inline const char* wv_box_draw_text(const wv_box* b, size_t* len)
{
	if (b->use_transformed)
	{
		*len = strlen(b->transformed_text);
		return b->transformed_text;
	}
	*len = b->text_len;
	return b->text;
}
/* A text box's transformed text and size, measured in its parent's font. */
void wv_box_init_text(wv_box* b);
/* Document-space boxes to repaint for a change to this box's style. */
void wv_box_get_redraw_boxes(wv_box* b, wv_boxes* boxes);
void wv_box_get_redraw_box(const wv_box* b, wv_pos* pos, int x, int y);
/* Something in this box changed in a way layout sees: it and every box around it forget their last layout. */
void wv_box_mark_dirty(wv_box* b);
/* The boxes of el's subtree, after a restyle of it, given the styles it has now where only the paint or the
   layout changes: what was needed, or WV_CHANGE_BOXES when the tree must be built again. */
wv_style_change wv_box_apply_restyle(wv_element* el);
/* The boxes showing an image that arrived, and the list items marked with it, laid out again. */
void wv_box_image_arrived(wv_box* b, const char* url);
bool wv_box_is_ancestor(const wv_box* b, const wv_box* of);
/* The box's content box in document space. */
wv_pos wv_box_get_placement(const wv_box* b);
void wv_box_get_content_size(const wv_box* b, wv_size* sz, int max_width);
/* wv_field.c: a form control's size without CSS, and the space below its text's baseline. */
wv_size wv_field_natural_size(const wv_box* b);
int wv_field_base_line(const wv_box* b);

wv_font wv_box_get_font(const wv_box* b, wv_font_metrics* fm);
void wv_box_calc_document_size(wv_box* b, wv_size* sz, int x, int y);

/* A walk of a box's descendants: into those go_inside picks, answering those select picks. */
typedef bool wv_box_pick(const wv_box* b);
typedef struct wv_box_iter_item
{
	int idx;
	wv_box* el;
} wv_box_iter_item;
typedef struct wv_box_iter
{
	WV_VEC(wv_box_iter_item) stack;
	dd_arena* arena;
	wv_box* el;
	int idx;
	wv_box_pick* go_inside;
	wv_box_pick* select;
} wv_box_iter;
void wv_box_iter_init(wv_box_iter* it, wv_box* el, wv_box_pick* go_inside, wv_box_pick* select, dd_arena* a);
wv_box* wv_box_iter_next(wv_box_iter* it, bool ret_parent);
bool wv_box_pick_inline(const wv_box* b);
bool wv_box_pick_row_group(const wv_box* b);
bool wv_box_pick_row(const wv_box* b);
bool wv_box_pick_cell(const wv_box* b);

/* wv_table.c, wv_flex.c and wv_grid.c: the table, flex and grid formatting contexts. */
wv_table_grid* wv_box_grid(wv_box* b);
void wv_box_init_table(wv_box* b);
int wv_box_layout_table(wv_box* b, int x, int y, int max_width);
int wv_box_layout_flex(wv_box* b, int x, int y, int max_width);
/* Makes a laid out flex or grid item `height` pixels high, moving a flex container's own items to suit. */
void wv_box_stretch(wv_box* b, int height);
/* How wide a flex or grid item is with all the room it could want, margins and all. Lays it out. */
int wv_box_max_content_width(wv_box* b);
/* `fits` for a grid only as wide as its content, up to content_width. */
int wv_box_layout_grid(wv_box* b, int content_width, bool fits);
/* Shares `remaining` pixels among item_count items: what comes before the first, and what is added to each gap. */
void wv_justify(wv_flex_justify_content jc, int remaining, int item_count, int* main_offset, int* gap_extra);

/* wv_block.c: block layout, floats and positioned boxes. */
int wv_box_render(wv_box* b, int x, int y, int max_width, bool second_pass);
/* wv_box_render for a flex or grid item whose container has settled its content width: given, or -1 for none.
   max_width is still what its percentages are of. */
int wv_box_render_given(wv_box* b, int x, int y, int max_width, int given);
/* The width a box takes given available, from what an earlier layout this epoch found when it can. */
int wv_box_measure(wv_box* b, int available);
bool wv_box_collapse_top_margin(const wv_box* b);
bool wv_box_collapse_bottom_margin(const wv_box* b);
/* The content height b's CSS height names, when that is definite: a percentage of a definite parent height, and for
   border-box sizing less the box's own edges. False, with b's current height, when it is auto. */
bool wv_box_get_predefined_height(const wv_box* b, int* p_height);
/* The content height limit a min-height or max-height puts on b: false when it does not apply (auto, none, or a
   percentage of a containing height that is not definite). */
bool wv_box_height_limit(const wv_box* b, const wv_length* l, int* limit);
int wv_box_calc_width(const wv_box* b, int def_val);
/* An inline drawing's size when nothing gives it one: 24 pixels wide, in its viewBox's shape. */
wv_size wv_svg_natural_size(const char* viewbox);
int wv_box_get_floats_height(const wv_box* b, wv_element_float el_float);
int wv_box_get_left_floats_height(const wv_box* b);
int wv_box_get_right_floats_height(const wv_box* b);
int wv_box_get_line_left(wv_box* b, int y);
int wv_box_get_line_right(wv_box* b, int y, int def_right);
void wv_box_get_line_left_right(wv_box* b, int y, int def_right, int* ln_left, int* ln_right);
void wv_box_add_float(wv_box* b, wv_box* el, int x, int y);
int wv_box_find_next_line_top(wv_box* b, int top, int width, int def_right);
void wv_box_add_positioned(wv_box* b, wv_box* el);
void wv_box_resolve_box_edges(wv_box* b, int parent_width);
void wv_box_calc_outlines(wv_box* b, int parent_width);
int wv_box_place_element(wv_box* b, wv_box* el, int max_width);
int wv_box_finish_last_box(wv_box* b, bool end_of_render);
int wv_box_new_box(wv_box* b, const wv_box* el, int max_width);
int wv_box_get_cleared_top(wv_box* b, const wv_box* el, int line_top);
bool wv_box_is_floats_holder(const wv_box* b);
bool wv_box_fetch_positioned(wv_box* b);
void wv_box_render_positioned(wv_box* b, wv_render_type rt);
void wv_box_update_floats(wv_box* b, int dy, wv_box* parent);

/* wv_inline.c: inline boxes and line boxes. */
int wv_box_get_inline_shift_left(const wv_box* b);
int wv_box_get_inline_shift_right(const wv_box* b);
int wv_box_get_base_line(const wv_box* b);
void wv_box_get_inline_boxes(const wv_box* b, wv_pos_vec* boxes, dd_arena* a);
int wv_box_render_inline(wv_box* b, wv_box* container, int max_width);
int wv_box_line_height(const wv_box* b);
bool wv_box_is_first_child_inline(const wv_box* b, const wv_box* el);
bool wv_box_is_last_child_inline(const wv_box* b, const wv_box* el);
void wv_box_apply_vertical_align(wv_box* b);
bool wv_box_have_inline_child(const wv_box* b);

int wv_line_height(const wv_line_box* l);
int wv_line_width(const wv_line_box* l);
static inline int wv_line_top(const wv_line_box* l)
{
	return l->box_top;
}
static inline int wv_line_bottom(const wv_line_box* l)
{
	return l->box_top + wv_line_height(l);
}
static inline int wv_line_left(const wv_line_box* l)
{
	return l->box_left;
}
static inline int wv_line_right(const wv_line_box* l)
{
	return l->box_left + wv_line_width(l);
}
void wv_line_add_element(wv_line_box* l, wv_box* el);
bool wv_line_can_hold(const wv_line_box* l, const wv_box* el, wv_white_space ws);
/* How many words at the end of the line no break may separate from next, which does not fit after them. */
size_t wv_line_glued_tail(const wv_line_box* l, const wv_box* next);
/* Whether the last count items are all the line shows. */
bool wv_line_holds_only(const wv_line_box* l, size_t count);
/* Takes the last count items off the line, for the next, into tail. False leaves both unchanged. */
bool wv_line_take_tail(wv_line_box* l, size_t count, wv_box_vec* tail, dd_arena* a);
void wv_line_finish(wv_line_box* l, bool last_box);
bool wv_line_is_empty(const wv_line_box* l);
int wv_line_baseline(const wv_line_box* l);
/* The line's boxes put before those els holds. */
void wv_line_get_elements(const wv_line_box* l, wv_box_vec* els, dd_arena* a);
int wv_line_top_margin(const wv_line_box* l);
int wv_line_bottom_margin(const wv_line_box* l);
void wv_line_y_shift(wv_line_box* l, int shift);
/* The line given new edges; the items that no longer fit go before those els holds. */
void wv_line_new_width(wv_line_box* l, int left, int right, wv_box_vec* els, dd_arena* a);

/* ---- The display list -------------------------------------------------------------------------------------- */

typedef enum wv_item_kind
{
	WV_ITEM_TEXT,
	WV_ITEM_BACKGROUND,
	WV_ITEM_BORDERS,
	WV_ITEM_MARKER,
	WV_ITEM_CLIP,
	/* The clip set by the first `index` clips in force, or none, until the next WV_ITEM_UNCLIP. */
	WV_ITEM_CLIP_BASE,
	WV_ITEM_UNCLIP,
} wv_item_kind;

typedef struct wv_item
{
	wv_pos pos;
	uint8_t type;
	bool fixed;
	bool valid_x;
	bool valid_y;
	uint32_t index;
} wv_item;

typedef struct wv_text_item
{
	const char* text;
	size_t len;
	wv_font font;
	wv_color color;
} wv_text_item;

typedef struct wv_borders_item
{
	wv_borders borders;
	bool root;
} wv_borders_item;

typedef struct wv_display_list
{
	dd_arena* arena;
	WV_VEC(wv_item) items;
	WV_VEC(wv_text_item) texts;
	WV_VEC(wv_background_paint) backgrounds;
	WV_VEC(wv_borders_item) borders;
	WV_VEC(wv_list_marker) markers;
	int fixed;
	int clip_depth;
	/* The clips that apply to the absolutely positioned boxes of the positioned pass being recorded. */
	int absolute_clips;
} wv_display_list;

/* What draws: the clip stack over a device. Each clip lies within the one below it; one of a negative width is none. */
typedef struct wv_renderer
{
	const wv_device* dc;
	wv_pos client_pos;
	wv_pos_vec clips;
	dd_arena* arena;
	int clip_depth;
	/* The rectangle being painted, set by wv_list_replay; a repeated background is tiled only across it. */
	const wv_pos* visible;
} wv_renderer;

void wv_list_draw_text(wv_display_list* l, const char* text, size_t len, wv_font font, wv_color color, wv_pos pos);
void wv_list_draw_background(wv_display_list* l, const wv_background_paint* bg);
void wv_list_draw_borders(wv_display_list* l, const wv_borders* borders, wv_pos pos, bool root);
void wv_list_draw_marker(wv_display_list* l, const wv_list_marker* marker);
void wv_list_set_clip(wv_display_list* l, wv_pos pos, bool valid_x, bool valid_y);
void wv_list_set_clip_base(wv_display_list* l, int depth);
void wv_list_del_clip(wv_display_list* l);

/* What is drawn inside a form control, whose content box is `pos`. */
void wv_field_draw(const wv_box* b, wv_display_list* list, wv_pos pos);
void wv_list_clear(wv_display_list* l);
void wv_list_replay(const wv_display_list* l, wv_renderer* r, int x, int y, const wv_pos* clip);
const wv_pos* wv_list_everything(void);

/* wv_draw.c: draws what the display list records. */
/* The first linear gradient among the layers of a background-image, made in `styles`; null for none. */
const wv_gradient* wv_gradient_parse(wv_document* doc, const char* text, wv_color current, int font_size);

void wv_renderer_draw_text(wv_renderer* r, const char* text, size_t len, wv_font font, wv_color color, wv_pos pos);
void wv_renderer_draw_background(wv_renderer* r, const wv_background_paint* bg);
void wv_renderer_draw_borders(wv_renderer* r, const wv_borders* borders, wv_pos pos, bool root);
void wv_renderer_draw_marker(wv_renderer* r, const wv_list_marker* marker);
void wv_renderer_set_clip(wv_renderer* r, wv_pos pos, bool valid_x, bool valid_y);
void wv_renderer_set_clip_base(wv_renderer* r, uint32_t depth);
void wv_renderer_del_clip(wv_renderer* r);
void wv_renderer_fill_rect(wv_renderer* r, wv_pos pos, wv_color color);
void wv_renderer_draw_image(wv_renderer* r, const wv_image* img, wv_pos pos);
wv_size wv_image_size(const wv_image* img);

/* wv_paint.c: the paint walk, which records a box tree into a display list, and hit testing. */
/* The background a box paints: its own, the body's for the root, none for a body whose parent paints it. */
const wv_background* wv_box_get_background(const wv_box* b, bool own_only);
void wv_box_draw(wv_box* b, wv_display_list* list, int x, int y, const wv_pos* clip);
void wv_box_draw_stacking_context(wv_box* b, wv_display_list* list, int x, int y, const wv_pos* clip,
                                  bool with_positioned);
bool wv_box_is_point_inside(const wv_box* b, int x, int y);
/* The deepest box at (x, y) in its parent's content space, with (client_x, client_y) for fixed boxes. */
wv_box* wv_box_get_element_by_point(wv_box* b, int x, int y, int client_x, int client_y);

/* ---- The document ----------------------------------------------------------------------------------------- */

/* A stylesheet or an image asked of the host: the request number is its index. */
typedef struct wv_request
{
	wv_resource_kind kind;
	const char* url;
	const char* media;
	/* A stylesheet's: its importer's media list, or null, and its place in cascade order. */
	wv_media_list* outer;
	uint64_t sheet;
	bool answered;
} wv_request;

struct wv_document
{
	const wv_host* host;
	wv_view view;

	/* The tree, the stylesheets, the fonts and the images' URLs: they live as long as the document. */
	dd_arena arena;
	/* The cascade's: emptied before each. */
	dd_arena styles;
	/* The box tree's: emptied before each is built. */
	dd_arena boxes;
	/* The display list's: emptied before each is recorded. */
	dd_arena paint;
	/* A call's: each restores what it took. */
	dd_arena scratch;

	wv_element* root;
	wv_box* layout_root;
	wv_display_list display_list;
	wv_css css;
	wv_media_features media;
	WV_VEC(wv_media_list*) media_lists;
	wv_pos_vec fixed_boxes;
	/* The places in the box tree's table grids that no cell begins in. */
	int empty_cells;

	/* Fonts by their description; images by URL, null while loading; text widths by font and text. */
	wv_map fonts;
	wv_map images;
	wv_map text_widths;
	/* Computed styles shared by elements that declared the same, and anonymous boxes' styles: in styles. */
	wv_map style_cache;
	wv_expansion expansion;
	wv_map anonymous_styles;
	WV_VEC(uintptr_t) style_key;
	wv_selector_list candidates;
	WV_VEC(wv_request) requests;

	wv_element* over_element;
	const char* url;
	const char* base_path;
	const char* caption;
	const char* cursor;
	wv_color def_color;
	wv_pos client_pos;
	wv_size size;
	int layout_epoch;
	int stretch_depth;
	int last_render_width;
	int next_sheet;
	struct
	{
		int computed;
		int shared;
	} style_counts;
	struct
	{
		int laid_out;
		int reused;
	} layout_counts;
	bool styles_dirty;
	bool layout_tree_dirty;
	bool layout_needed;
	bool display_list_dirty;
};

/* The image loaded from src against base (null or empty: the document's base), or null. */
const wv_image* wv_doc_find_image(wv_document* doc, const char* src, const char* base);
const char* wv_doc_image_url(const wv_document* doc, const char* src, const char* base, dd_arena* a);
/* The host's width of text in font, measured once. */
int wv_doc_text_width(wv_document* doc, const char* text, size_t len, wv_font font);
void wv_doc_add_fixed_box(wv_document* doc, wv_pos pos);

/* ---- The HTML scanner: wv_document.c ------------------------------------------------------------------------ */

typedef enum wv_token
{
	WV_TT_EOF,
	WV_TT_TAG_START,
	WV_TT_TAG_END,
	WV_TT_TAG_END_EMPTY,
	WV_TT_ATTR,
	WV_TT_WORD,
	WV_TT_SPACE,
	WV_TT_DATA,
	WV_TT_COMMENT_START,
	WV_TT_COMMENT_END,
	WV_TT_CDATA_START,
	WV_TT_CDATA_END,
	WV_TT_PI_START,
	WV_TT_PI_END,
	WV_TT_ENTITY_START,
	WV_TT_ENTITY_END,
	WV_TT_DOCTYPE_START,
	WV_TT_DOCTYPE_END,
} wv_token;

typedef enum wv_scan_state
{
	WV_SCAN_TEXT,
	WV_SCAN_ATTRIBUTES,
	WV_SCAN_RAW_TEXT,
	WV_SCAN_ESCAPABLE_TEXT,
	WV_SCAN_DELIMITED,
	WV_SCAN_MARKUP_DECL,
} wv_scan_state;

/* Tokens of UTF-8 HTML. A value is the source's bytes, or the decoded buffer's where it held an entity: either way
   good until the next token. Tag and attribute names are lowercased, and terminated. */
typedef struct wv_scanner
{
	const char* src;
	size_t len;
	size_t pos;
	const char* value;
	size_t value_len;
	wv_sb decoded;
	wv_sb tag;
	wv_sb attr;
	wv_scan_state state;
	const char* close;
	wv_token end_token;
	bool got_tail;
	bool svg_unclosed;
	/* Where the title's or textarea's text being scanned ends. */
	size_t text_end;
} wv_scanner;

/* The buffers grow in a. */
void wv_scanner_init(wv_scanner* sc, const char* src, size_t len, dd_arena* a);
wv_token wv_scanner_next(wv_scanner* sc);
static inline const char* wv_scanner_tag(const wv_scanner* sc)
{
	return sc->tag.p ? sc->tag.p : wv_empty;
}
static inline const char* wv_scanner_attr(const wv_scanner* sc)
{
	return sc->attr.p ? sc->attr.p : wv_empty;
}

#endif
