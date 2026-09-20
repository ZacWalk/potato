/* wv_style.c - CSS declarations and their shorthands, the values they declare, media queries, selectors and
   their specificity, the stylesheet with its at-rules and buckets, and the renderer that paints through the
   host's device. */

#include "wv_internal.h"

const char wv_prop_strings[] =
	"-potato-border-spacing-x;-potato-border-spacing-y;-potato-mask;align-items;align-self;"
	"background-attachment;background-clip;background-color;background-image;"
	"background-image-baseurl;background-origin;background-position;background-repeat;"
	"background-size;border-bottom-color;border-bottom-left-radius-x;border-bottom-left-radius-y;"
	"border-bottom-right-radius-x;border-bottom-right-radius-y;border-bottom-style;border-bottom-width;"
	"border-collapse;border-left-color;border-left-style;border-left-width;"
	"border-radius-x;border-radius-y;border-right-color;border-right-style;"
	"border-right-width;border-spacing;border-top-color;border-top-left-radius-x;"
	"border-top-left-radius-y;border-top-right-radius-x;border-top-right-radius-y;border-top-style;"
	"border-top-width;border-width;bottom;box-sizing;caption-side;"
	"clear;color;column-gap;content;cursor;"
	"display;flex-basis;flex-direction;flex-grow;"
	"flex-shrink;flex-wrap;float;font-family;"
	"font-size;font-style;font-variant;font-weight;"
	"gap;grid-auto-columns;grid-auto-flow;grid-auto-rows;"
	"grid-column-end;grid-column-start;grid-row-end;grid-row-start;"
	"grid-template-areas;grid-template-columns;grid-template-rows;"
	"height;justify-content;justify-self;left;"
	"line-height;list-style-image;list-style-image-baseurl;list-style-position;"
	"list-style-type;margin-bottom;margin-left;margin-right;"
	"margin-top;max-height;max-width;min-height;"
	"min-width;overflow;padding-bottom;padding-left;"
	"padding-right;padding-top;position;right;row-gap;"
	"text-align;text-decoration;text-indent;text-transform;"
	"top;vertical-align;visibility;white-space;"
	"width;z-index";

wv_prop wv_prop_from_name(const char* name)
{
	const int i = wv_value_index(name, wv_prop_strings, -1);
	return i < 0 ? WV_PROP_UNKNOWN : (wv_prop)i;
}

bool wv_style_is_known_property(const char* name)
{
	/* The shorthands wv_style_add_property expands into the properties of wv_prop_strings. */
	static const char shorthands[] =
		"background;border;border-left;border-right;border-top;border-bottom;border-color;border-style;"
		"border-radius;border-top-left-radius;border-top-right-radius;border-bottom-left-radius;"
		"border-bottom-right-radius;font;list-style;margin;padding;flex;flex-flow;grid-template;grid-area;"
		"grid-row;grid-column;grid-gap;grid-row-gap;grid-column-gap";
	return wv_prop_from_name(name) != WV_PROP_UNKNOWN || wv_value_in_list(name, shorthands);
}

static uint32_t decl_lower_bound(const wv_decl* p, uint32_t len, wv_prop id)
{
	uint32_t lo = 0;
	uint32_t hi = len;
	while (lo < hi)
	{
		const uint32_t mid = lo + (hi - lo) / 2;
		if (p[mid].id < id)
		{
			lo = mid + 1;
		}
		else
		{
			hi = mid;
		}
	}
	return lo;
}

static uint32_t decl_ptr_lower_bound(const wv_decl* const* p, uint32_t len, wv_prop id)
{
	uint32_t lo = 0;
	uint32_t hi = len;
	while (lo < hi)
	{
		const uint32_t mid = lo + (hi - lo) / 2;
		if (p[mid]->id < id)
		{
			lo = mid + 1;
		}
		else
		{
			hi = mid;
		}
	}
	return lo;
}

static wv_decl* style_find(wv_style* st, wv_prop id)
{
	const uint32_t i = decl_lower_bound(st->props.p, st->props.len, id);
	return i < st->props.len && st->props.p[i].id == id ? &st->props.p[i] : NULL;
}

const wv_decl* wv_style_find(const wv_style* st, wv_prop id)
{
	const uint32_t i = decl_lower_bound(st->props.p, st->props.len, id);
	return i < st->props.len && st->props.p[i].id == id ? &st->props.p[i] : NULL;
}

const char* wv_style_get(const wv_style* st, wv_prop id)
{
	const wv_decl* d = wv_style_find(st, id);
	return d ? d->value : wv_empty;
}

/* ---- Declared values --------------------------------------------------------------------------------------- */

wv_value wv_parse_css_value(wv_prop id, const char* declared)
{
	wv_value value;
	memset(&value, 0, sizeof value);
	value.type = WV_VALUE_TEXT;
	value.keyword = -1;
	value.color = wv_rgba(0, 0, 0, 255);

	/* Values are kept trimmed as they are added; one that is not, and short enough, is read trimmed. */
	const char* p = declared;
	size_t n = strlen(declared);
	wv_trim_view(&p, &n);
	char buffer[512];
	const char* text = declared;
	if (n != strlen(declared) && n < sizeof buffer)
	{
		memcpy(buffer, p, n);
		buffer[n] = 0;
		text = buffer;
	}

	if (strstr(text, "var("))
	{
		value.type = WV_VALUE_VARIABLE;
		return value;
	}
	if (wv_ieq(text, "inherit"))
	{
		value.type = WV_VALUE_INHERIT;
		return value;
	}
	if (wv_ieq(text, "initial"))
	{
		value.type = WV_VALUE_INITIAL;
		return value;
	}
	if (wv_ieq(text, "unset") || wv_ieq(text, "revert") || wv_ieq(text, "revert-layer"))
	{
		value.type = WV_VALUE_UNSET;
		return value;
	}

	const char* keywords = NULL;
	const char* length_keywords = NULL;
	bool color = false;
	bool number = false;

	switch (id)
	{
	case WV_PROP_POTATO_BORDER_SPACING_X:
	case WV_PROP_POTATO_BORDER_SPACING_Y:
	case WV_PROP_MIN_HEIGHT:
	case WV_PROP_PADDING_LEFT:
	case WV_PROP_PADDING_RIGHT:
	case WV_PROP_PADDING_TOP:
	case WV_PROP_PADDING_BOTTOM:
	case WV_PROP_BORDER_TOP_LEFT_RADIUS_X:
	case WV_PROP_BORDER_TOP_LEFT_RADIUS_Y:
	case WV_PROP_BORDER_TOP_RIGHT_RADIUS_X:
	case WV_PROP_BORDER_TOP_RIGHT_RADIUS_Y:
	case WV_PROP_BORDER_BOTTOM_RIGHT_RADIUS_X:
	case WV_PROP_BORDER_BOTTOM_RIGHT_RADIUS_Y:
	case WV_PROP_BORDER_BOTTOM_LEFT_RADIUS_X:
	case WV_PROP_BORDER_BOTTOM_LEFT_RADIUS_Y: length_keywords = ""; break;
	case WV_PROP_WIDTH:
	case WV_PROP_HEIGHT:
	case WV_PROP_LEFT:
	case WV_PROP_RIGHT:
	case WV_PROP_TOP:
	case WV_PROP_BOTTOM:
	case WV_PROP_MARGIN_LEFT:
	case WV_PROP_MARGIN_RIGHT:
	case WV_PROP_MARGIN_TOP:
	case WV_PROP_MARGIN_BOTTOM:
	case WV_PROP_MIN_WIDTH:
	case WV_PROP_FLEX_BASIS: length_keywords = "auto"; break;
	case WV_PROP_MAX_WIDTH:
	case WV_PROP_MAX_HEIGHT: length_keywords = "none"; break;
	case WV_PROP_BORDER_LEFT_WIDTH:
	case WV_PROP_BORDER_RIGHT_WIDTH:
	case WV_PROP_BORDER_TOP_WIDTH:
	case WV_PROP_BORDER_BOTTOM_WIDTH: length_keywords = WV_BORDER_WIDTH_STRINGS; break;
	case WV_PROP_GAP:
	case WV_PROP_ROW_GAP:
	case WV_PROP_COLUMN_GAP: length_keywords = "normal"; break;
	case WV_PROP_FONT_SIZE: length_keywords = WV_FONT_SIZE_STRINGS; break;
	case WV_PROP_LINE_HEIGHT: length_keywords = "normal"; break;
	case WV_PROP_TEXT_INDENT: length_keywords = "0"; break;
	case WV_PROP_COLOR:
	case WV_PROP_BACKGROUND_COLOR:
	case WV_PROP_BORDER_LEFT_COLOR:
	case WV_PROP_BORDER_RIGHT_COLOR:
	case WV_PROP_BORDER_TOP_COLOR:
	case WV_PROP_BORDER_BOTTOM_COLOR: color = true; break;
	case WV_PROP_BORDER_LEFT_STYLE:
	case WV_PROP_BORDER_RIGHT_STYLE:
	case WV_PROP_BORDER_TOP_STYLE:
	case WV_PROP_BORDER_BOTTOM_STYLE: keywords = WV_BORDER_STYLE_STRINGS; break;
	case WV_PROP_BORDER_COLLAPSE: keywords = WV_BORDER_COLLAPSE_STRINGS; break;
	case WV_PROP_ALIGN_ITEMS:
	case WV_PROP_ALIGN_SELF: keywords = WV_FLEX_ALIGN_ITEMS_STRINGS; break;
	case WV_PROP_BACKGROUND_ATTACHMENT: keywords = WV_BACKGROUND_ATTACHMENT_STRINGS; break;
	case WV_PROP_BACKGROUND_CLIP:
	case WV_PROP_BACKGROUND_ORIGIN: keywords = WV_BACKGROUND_BOX_STRINGS; break;
	case WV_PROP_BACKGROUND_REPEAT: keywords = WV_BACKGROUND_REPEAT_STRINGS; break;
	case WV_PROP_BOX_SIZING: keywords = WV_BOX_SIZING_STRINGS; break;
	case WV_PROP_CAPTION_SIDE: keywords = WV_CAPTION_SIDE_STRINGS; break;
	case WV_PROP_CLEAR: keywords = WV_ELEMENT_CLEAR_STRINGS; break;
	case WV_PROP_FLOAT: keywords = WV_ELEMENT_FLOAT_STRINGS; break;
	case WV_PROP_FLEX_DIRECTION: keywords = WV_FLEX_DIRECTION_STRINGS; break;
	case WV_PROP_FLEX_WRAP: keywords = WV_FLEX_WRAP_STRINGS; break;
	case WV_PROP_JUSTIFY_CONTENT: keywords = WV_FLEX_JUSTIFY_CONTENT_STRINGS; break;
	case WV_PROP_LIST_STYLE_POSITION: keywords = WV_LIST_STYLE_POSITION_STRINGS; break;
	case WV_PROP_LIST_STYLE_TYPE: keywords = WV_LIST_STYLE_TYPE_STRINGS; break;
	case WV_PROP_OVERFLOW: keywords = WV_OVERFLOW_STRINGS; break;
	case WV_PROP_TEXT_TRANSFORM: keywords = WV_TEXT_TRANSFORM_STRINGS; break;
	case WV_PROP_VERTICAL_ALIGN: keywords = WV_VERTICAL_ALIGN_STRINGS; break;
	case WV_PROP_VISIBILITY: keywords = WV_VISIBILITY_STRINGS; break;
	case WV_PROP_POTATO_MASK:
	case WV_PROP_FLEX_GROW:
	case WV_PROP_FLEX_SHRINK: number = true; break;
	case WV_PROP_Z_INDEX:
		/* auto is the integer 0, as wv_stoi reads it. The integer is kept exactly in keyword: a float cannot hold
		   every int, and the stacking order compares them. */
		value.type = WV_VALUE_NUMBER;
		value.keyword = wv_stoi(text, 0);
		value.number = (float)value.keyword;
		return value;
	case WV_PROP_DISPLAY:
		value.type = WV_VALUE_KEYWORD;
		value.keyword = wv_value_index(text, WV_STYLE_DISPLAY_STRINGS, -1);
		if (value.keyword < 0)
		{
			if (wv_ieq(text, "grid"))
			{
				value.keyword = WV_CSS_DISPLAY_GRID;
			}
			else if (wv_ieq(text, "inline-grid"))
			{
				value.keyword = WV_CSS_DISPLAY_INLINE_GRID;
			}
			else if (wv_ieq(text, "flow-root"))
			{
				value.keyword = WV_CSS_DISPLAY_FLOW_ROOT;
			}
			else if (wv_ieq(text, "contents"))
			{
				value.keyword = WV_CSS_DISPLAY_CONTENTS;
			}
		}
		return value;
	case WV_PROP_POSITION:
		value.type = WV_VALUE_KEYWORD;
		value.keyword = wv_value_index(text, WV_ELEMENT_POSITION_STRINGS, -1);
		if (wv_ieq(text, "sticky"))
		{
			value.keyword = WV_ELEMENT_POSITION_RELATIVE;
		}
		return value;
	case WV_PROP_TEXT_ALIGN:
		value.type = WV_VALUE_KEYWORD;
		value.keyword = wv_value_index(text, WV_TEXT_ALIGN_STRINGS, -1);
		if (wv_ieq(text, "start"))
		{
			value.keyword = WV_TEXT_ALIGN_LEFT;
		}
		else if (wv_ieq(text, "end"))
		{
			value.keyword = WV_TEXT_ALIGN_RIGHT;
		}
		else if (wv_ieq(text, "-webkit-center"))
		{
			value.keyword = WV_TEXT_ALIGN_CENTER;
		}
		return value;
	case WV_PROP_WHITE_SPACE:
		value.type = WV_VALUE_KEYWORD;
		value.keyword = wv_value_index(text, WV_WHITE_SPACE_STRINGS, -1);
		if (wv_ieq(text, "break-spaces"))
		{
			value.keyword = WV_WHITE_SPACE_PRE_WRAP;
		}
		return value;
	case WV_PROP_FONT_STYLE:
		value.type = WV_VALUE_KEYWORD;
		value.keyword = wv_ieq(text, "italic") || wv_starts(text, "oblique") ? 1 : 0;
		return value;
	case WV_PROP_FONT_WEIGHT:
		/* A weight, or bolder (keyword 0) or lighter (1), which depend on the parent's. Anything else keeps it. */
		if (wv_ieq(text, "normal"))
		{
			value.type = WV_VALUE_NUMBER;
			value.number = 400;
		}
		else if (wv_ieq(text, "bold"))
		{
			value.type = WV_VALUE_NUMBER;
			value.number = 700;
		}
		else if (wv_ieq(text, "bolder") || wv_ieq(text, "lighter"))
		{
			value.type = WV_VALUE_KEYWORD;
			value.keyword = wv_ieq(text, "bolder") ? 0 : 1;
		}
		else
		{
			float weight = 0.0f;
			if (wv_css_parse_number(text, strlen(text), &weight) && weight >= 1.0f)
			{
				value.type = WV_VALUE_NUMBER;
				value.number = (float)wv_clamp((int)weight, 1, 1000);
			}
		}
		return value;
	case WV_PROP_BACKGROUND_IMAGE:
	case WV_PROP_BACKGROUND_IMAGE_BASEURL:
	case WV_PROP_BACKGROUND_POSITION:
	case WV_PROP_BACKGROUND_SIZE:
	case WV_PROP_BORDER_RADIUS_X:
	case WV_PROP_BORDER_RADIUS_Y:
	case WV_PROP_BORDER_SPACING:
	case WV_PROP_BORDER_WIDTH:
	case WV_PROP_CONTENT:
	case WV_PROP_CURSOR:
	case WV_PROP_FONT_FAMILY:
	case WV_PROP_FONT_VARIANT:
	case WV_PROP_GRID_AUTO_COLUMNS:
	case WV_PROP_GRID_AUTO_FLOW:
	case WV_PROP_GRID_AUTO_ROWS:
	case WV_PROP_GRID_COLUMN_END:
	case WV_PROP_GRID_COLUMN_START:
	case WV_PROP_GRID_ROW_END:
	case WV_PROP_GRID_ROW_START:
	case WV_PROP_GRID_TEMPLATE_AREAS:
	case WV_PROP_GRID_TEMPLATE_COLUMNS:
	case WV_PROP_GRID_TEMPLATE_ROWS:
	case WV_PROP_JUSTIFY_SELF:
	case WV_PROP_LIST_STYLE_IMAGE:
	case WV_PROP_LIST_STYLE_IMAGE_BASEURL:
	case WV_PROP_TEXT_DECORATION:
	case WV_PROP_COUNT:
	case WV_PROP_UNKNOWN: return value;
	}

	if (keywords)
	{
		value.type = WV_VALUE_KEYWORD;
		value.keyword = wv_value_index(text, keywords, -1);
	}
	else if (length_keywords)
	{
		value.type = WV_VALUE_LENGTH;
		wv_length_from_string(&value.length, text, length_keywords, 0);
	}
	else if (color)
	{
		/* currentColor is the keyword 0; a colour the engine cannot name is left as text. */
		if (wv_ieq(text, "currentcolor"))
		{
			value.type = WV_VALUE_KEYWORD;
			value.keyword = 0;
		}
		else if (wv_is_color(text))
		{
			value.type = WV_VALUE_COLOR;
			value.color = wv_color_from_string(text);
		}
	}
	else if (number)
	{
		if (wv_css_parse_number(text, strlen(text), &value.number))
		{
			value.type = WV_VALUE_NUMBER;
		}
	}
	return value;
}

const char* wv_substitute_var_references(dd_arena* a, const char* value, wv_resolve_var_fn* resolve, void* ctx)
{
	/* The overwhelming majority of values hold no var(), so stop here. */
	if (!strstr(value, "var("))
	{
		return value;
	}

	enum
	{
		max_var_depth = 32
	};
	const char* seen[max_var_depth];
	int seen_count = 0;
	const char* result = value;
	size_t var_pos = wv_find(result, "var(", 0);
	int var_depth = 0;

	while (var_pos != WV_NPOS && var_depth < max_var_depth)
	{
		var_depth++;
		const size_t close = wv_find_close_bracket(result, var_pos + 3, '(', ')');
		if (close == WV_NPOS)
		{
			break;
		}

		const char* content = result + var_pos + 4;
		const size_t content_len = close - var_pos - 4;
		const char* name = content;
		size_t name_len = content_len;
		const char* fallback = content;
		size_t fallback_len = 0;
		const char* comma = memchr(content, ',', content_len);
		if (comma)
		{
			name_len = (size_t)(comma - content);
			fallback = comma + 1;
			fallback_len = content_len - name_len - 1;
			wv_trim_view(&fallback, &fallback_len);
		}
		wv_trim_view(&name, &name_len);

		const char* resolved = NULL;
		if (name_len > 2 && name[0] == '-' && name[1] == '-')
		{
			const char* key = wv_strndup(a, name, name_len);
			/* A name already followed falls to the fallback, so --a: var(--a) ends. */
			bool cycle = false;
			for (int i = 0; i < seen_count; i++)
			{
				cycle = cycle || wv_eq(seen[i], key);
			}
			if (!cycle)
			{
				seen[seen_count++] = key;
				resolved = resolve(ctx, key);
			}
		}

		wv_sb b;
		wv_sb_init(&b, a);
		wv_sb_add(&b, result, var_pos);
		if (resolved && resolved[0])
		{
			wv_sb_adds(&b, resolved);
		}
		else
		{
			wv_sb_add(&b, fallback, fallback_len);
		}
		wv_sb_adds(&b, result + close + 1);
		result = wv_sb_str(&b);
		var_pos = wv_find(result, "var(", var_pos);
	}

	return result;
}

static void copy_custom(wv_map* to, dd_arena* a, const wv_map* from)
{
	for (uint32_t i = 0; i < from->cap; i++)
	{
		const wv_map_slot* s = &from->slots[i];
		if (s->key)
		{
			void** v = wv_map_put(to, a, s->key, s->len);
			if (v)
			{
				*v = s->value;
			}
		}
	}
}

void wv_declared_clear(wv_declared* d)
{
	d->values.len = 0;
	wv_map_clear(&d->custom);
}

void wv_declared_add(wv_declared* d, dd_arena* a, const wv_style* rules)
{
	for (uint32_t i = 0; i < rules->props.len; i++)
	{
		const wv_decl* decl = &rules->props.p[i];
		const uint32_t at = decl_ptr_lower_bound(d->values.p, d->values.len, decl->id);
		if (at < d->values.len && d->values.p[at]->id == decl->id)
		{
			if (!d->values.p[at]->important || decl->important)
			{
				d->values.p[at] = decl;
			}
		}
		else
		{
			WV_INSERT(a, &d->values, at, decl);
		}
	}
	if (rules->custom.count)
	{
		copy_custom(&d->custom, a, &rules->custom);
	}
}

const wv_decl* wv_declared_find(const wv_declared* d, wv_prop id)
{
	const uint32_t at = decl_ptr_lower_bound(d->values.p, d->values.len, id);
	return at < d->values.len && d->values.p[at]->id == id ? d->values.p[at] : NULL;
}

const char* wv_declared_get(const wv_declared* d, wv_prop id)
{
	const wv_decl* found = wv_declared_find(d, id);
	return found ? found->value : wv_empty;
}

const char* wv_declared_find_custom(const wv_declared* d, const char* lowered_name)
{
	return d->custom.count ? (const char*)wv_map_get_s(&d->custom, lowered_name) : NULL;
}

/* ---- Declarations and shorthands --------------------------------------------------------------------------- */

static void add_parsed_id(wv_style* st, dd_arena* a, wv_prop id, const char* val, size_t len, bool important)
{
	if (id == WV_PROP_UNKNOWN)
	{
		return;
	}
	const uint32_t at = decl_lower_bound(st->props.p, st->props.len, id);
	if (at < st->props.len && st->props.p[at].id == id)
	{
		wv_decl* d = &st->props.p[at];
		if (!d->important || important)
		{
			d->value = wv_strndup(a, val, len);
			d->important = important;
			d->parsed = wv_parse_css_value(id, d->value);
		}
		return;
	}
	wv_decl d;
	d.id = id;
	d.important = important;
	d.value = wv_strndup(a, val, len);
	d.parsed = wv_parse_css_value(id, d.value);
	WV_INSERT(a, &st->props, at, d);
}

static void add_id(wv_style* st, dd_arena* a, wv_prop id, const char* val, bool important)
{
	add_parsed_id(st, a, id, val, strlen(val), important);
}

static void add_parsed(wv_style* st, dd_arena* a, const char* name, const char* val, bool important)
{
	size_t len = strlen(val);
	/* Unquoted: but content's quotes are what tell its text from its keywords and functions. */
	if (len > 1 && val[0] == '"' && val[len - 1] == '"' && !wv_eq(name, "content"))
	{
		val++;
		len -= 2;
	}
	if (name[0] == '-' && name[1] == '-')
	{
		void** v = wv_map_put(&st->custom, a, name, strlen(name));
		if (v)
		{
			char* copy = dd_arena_alloc_uninit(a, len + 1, 1);
			if (copy)
			{
				if (len > 0)
				{
					memcpy(copy, val, len);
				}
				copy[len] = '\0';
				*v = copy;
			}
		}
		return;
	}
	add_parsed_id(st, a, wv_prop_from_name(name), val, len, important);
}

static void add_parsed2(wv_style* st, dd_arena* a, const char* name, const char* suffix, const char* val,
                        bool important)
{
	add_parsed(st, a, wv_concat(a, name, suffix), val, important);
}

static void parse_short_border(wv_style* st, dd_arena* a, const char* key, const char* val, bool important)
{
	const wv_strs tokens = wv_split_s(a, val, " ");
	if (tokens.len >= 3)
	{
		add_parsed2(st, a, key, "-width", tokens.p[0], important);
		add_parsed2(st, a, key, "-style", tokens.p[1], important);
		add_parsed2(st, a, key, "-color", tokens.p[2], important);
	}
	else if (tokens.len == 2)
	{
		if (isdigit((unsigned char)tokens.p[0][0]) || wv_value_index(val, WV_BORDER_WIDTH_STRINGS, -1) >= 0)
		{
			add_parsed2(st, a, key, "-width", tokens.p[0], important);
			add_parsed2(st, a, key, "-style", tokens.p[1], important);
		}
		else
		{
			add_parsed2(st, a, key, "-style", tokens.p[0], important);
			add_parsed2(st, a, key, "-color", tokens.p[1], important);
		}
	}
}

/* margin, padding and border-width, -style and -color: one to four values, clockwise from the top. */
static void parse_four_sides(wv_style* st, dd_arena* a, const char* top, const char* right, const char* bottom,
                             const char* left, const char* val, bool important)
{
	const wv_strs t = wv_split_c(a, val, ' ');
	if (t.len >= 4)
	{
		add_parsed(st, a, top, t.p[0], important);
		add_parsed(st, a, right, t.p[1], important);
		add_parsed(st, a, bottom, t.p[2], important);
		add_parsed(st, a, left, t.p[3], important);
	}
	else if (t.len == 3)
	{
		add_parsed(st, a, top, t.p[0], important);
		add_parsed(st, a, right, t.p[1], important);
		add_parsed(st, a, left, t.p[1], important);
		add_parsed(st, a, bottom, t.p[2], important);
	}
	else if (t.len == 2)
	{
		add_parsed(st, a, top, t.p[0], important);
		add_parsed(st, a, bottom, t.p[0], important);
		add_parsed(st, a, right, t.p[1], important);
		add_parsed(st, a, left, t.p[1], important);
	}
	else if (t.len == 1)
	{
		add_parsed(st, a, top, t.p[0], important);
		add_parsed(st, a, bottom, t.p[0], important);
		add_parsed(st, a, right, t.p[0], important);
		add_parsed(st, a, left, t.p[0], important);
	}
}

static void parse_border_style(wv_style* st, dd_arena* a, const char* style, const char* val, bool important)
{
	parse_four_sides(st, a, wv_concat(a, "border-top-", style), wv_concat(a, "border-right-", style),
	                 wv_concat(a, "border-bottom-", style), wv_concat(a, "border-left-", style), val, important);
}

static void parse_short_background(wv_style* st, dd_arena* a, const char* val, const char* baseurl, bool important)
{
	add_parsed(st, a, "background-color", "transparent", important);
	add_parsed(st, a, "background-image", wv_empty, important);
	add_parsed(st, a, "background-image-baseurl", wv_empty, important);
	add_parsed(st, a, "background-repeat", "repeat", important);
	add_parsed(st, a, "background-origin", "padding-box", important);
	add_parsed(st, a, "background-clip", "border-box", important);
	add_parsed(st, a, "background-attachment", "scroll", important);

	if (wv_eq(val, "none"))
	{
		return;
	}

	const wv_strs tokens = wv_split_s(a, val, " ");
	bool origin_found = false;
	bool clip_found = false;
	const char* last_box = wv_empty;

	for (uint32_t i = 0; i < tokens.len; i++)
	{
		const char* tok = tokens.p[i];
		if (wv_is_color(tok))
		{
			add_parsed(st, a, "background-color", tok, important);
		}
		else if (wv_starts_cs(tok, "url"))
		{
			add_parsed(st, a, "background-image", tok, important);
			if (baseurl[0])
			{
				add_parsed(st, a, "background-image-baseurl", baseurl, important);
			}
		}
		else if (wv_value_in_list(tok, WV_BACKGROUND_REPEAT_STRINGS))
		{
			add_parsed(st, a, "background-repeat", tok, important);
		}
		else if (wv_value_in_list(tok, WV_BACKGROUND_ATTACHMENT_STRINGS))
		{
			add_parsed(st, a, "background-attachment", tok, important);
		}
		else if (wv_value_in_list(tok, WV_BACKGROUND_BOX_STRINGS))
		{
			if (!origin_found)
			{
				add_parsed(st, a, "background-origin", tok, important);
				origin_found = true;
				last_box = tok;
			}
			else
			{
				add_parsed(st, a, "background-clip", tok, important);
				clip_found = true;
			}
		}
		else if (wv_value_in_list(tok, "left;right;top;bottom;center") || isdigit((unsigned char)tok[0]) ||
		         tok[0] == '-' || tok[0] == '.' || tok[0] == '+')
		{
			wv_decl* e = style_find(st, WV_PROP_BACKGROUND_POSITION);
			if (e)
			{
				e->value = wv_concat3(a, e->value, " ", tok);
			}
			else
			{
				add_parsed(st, a, "background-position", tok, important);
			}
		}
	}

	/* One <box> given in the shorthand applies to both background-origin and background-clip. */
	if (origin_found && !clip_found)
	{
		add_parsed(st, a, "background-clip", last_box, important);
	}
}

static void parse_short_font(wv_style* st, dd_arena* a, const char* val, bool important)
{
	if (wv_eq(val, "inherit") || wv_eq(val, "initial") || wv_eq(val, "unset"))
	{
		add_parsed(st, a, "font-style", val, important);
		add_parsed(st, a, "font-variant", val, important);
		add_parsed(st, a, "font-weight", val, important);
		add_parsed(st, a, "font-size", val, important);
		add_parsed(st, a, "line-height", val, important);
		add_parsed(st, a, "font-family", val, important);
		return;
	}

	add_parsed(st, a, "font-style", "normal", important);
	add_parsed(st, a, "font-variant", "normal", important);
	add_parsed(st, a, "font-weight", "normal", important);
	add_parsed(st, a, "font-size", "medium", important);
	add_parsed(st, a, "line-height", "normal", important);

	const wv_strs tokens = wv_split_s(a, val, " ");
	bool is_family = false;
	wv_sb font_family;
	wv_sb_init(&font_family, a);

	for (uint32_t i = 0; i < tokens.len; i++)
	{
		const char* tok = tokens.p[i];
		const int idx = wv_value_index(tok, WV_FONT_STYLE_STRINGS, -1);
		if (is_family)
		{
			wv_sb_adds(&font_family, tok);
		}
		else if (idx == 0)
		{
			add_parsed(st, a, "font-weight", tok, important);
			add_parsed(st, a, "font-variant", tok, important);
			add_parsed(st, a, "font-style", tok, important);
		}
		else if (idx > 0)
		{
			add_parsed(st, a, "font-style", tok, important);
		}
		else if (wv_value_in_list(tok, WV_FONT_WEIGHT_STRINGS))
		{
			add_parsed(st, a, "font-weight", tok, important);
		}
		else if (wv_value_in_list(tok, WV_FONT_VARIANT_STRINGS))
		{
			add_parsed(st, a, "font-variant", tok, important);
		}
		else if (isdigit((unsigned char)tok[0]))
		{
			const wv_strs szlh = wv_split_c(a, tok, '/');
			if (szlh.len >= 1)
			{
				add_parsed(st, a, "font-size", szlh.p[0], important);
			}
			if (szlh.len >= 2)
			{
				add_parsed(st, a, "line-height", szlh.p[1], important);
			}
		}
		else
		{
			is_family = true;
			wv_sb_adds(&font_family, tok);
		}
	}

	add_parsed(st, a, "font-family", wv_sb_str(&font_family), important);
}

static void parse_grid_template(wv_style* st, dd_arena* a, const char* val, bool important)
{
	const char* value = wv_trim(a, val);
	if (wv_eq(value, "none"))
	{
		add_id(st, a, WV_PROP_GRID_TEMPLATE_ROWS, "none", important);
		add_id(st, a, WV_PROP_GRID_TEMPLATE_COLUMNS, "none", important);
		add_id(st, a, WV_PROP_GRID_TEMPLATE_AREAS, "none", important);
		return;
	}

	const wv_strs parts = wv_split_c(a, value, '/');
	const char* rows = wv_trim(a, parts.len ? parts.p[0] : value);
	const char* columns = parts.len > 1 ? wv_trim(a, parts.p[1]) : "none";

	if (wv_find_first_of(rows, "\"'", 0) == WV_NPOS)
	{
		add_id(st, a, WV_PROP_GRID_TEMPLATE_ROWS, rows, important);
		add_id(st, a, WV_PROP_GRID_TEMPLATE_AREAS, "none", important);
	}
	else
	{
		/* Each area string may be followed by its row's size, auto when it is not. */
		wv_sb areas;
		wv_sb sizes;
		wv_sb_init(&areas, a);
		wv_sb_init(&sizes, a);
		bool sized = true;
		const wv_strs tokens = wv_split_c(a, rows, ' ');
		for (uint32_t i = 0; i < tokens.len; i++)
		{
			const char* token = tokens.p[i];
			if (!token[0])
			{
				continue;
			}
			if (token[0] == '"' || token[0] == '\'')
			{
				if (!sized)
				{
					wv_sb_adds(&sizes, " auto");
				}
				wv_sb_addc(&areas, ' ');
				wv_sb_adds(&areas, token);
				sized = false;
			}
			else if (token[0] != '[')
			{
				wv_sb_addc(&sizes, ' ');
				wv_sb_adds(&sizes, token);
				sized = true;
			}
		}
		if (!sized)
		{
			wv_sb_adds(&sizes, " auto");
		}
		add_id(st, a, WV_PROP_GRID_TEMPLATE_AREAS, wv_trim(a, wv_sb_str(&areas)), important);
		add_id(st, a, WV_PROP_GRID_TEMPLATE_ROWS, wv_trim(a, wv_sb_str(&sizes)), important);
	}
	add_id(st, a, WV_PROP_GRID_TEMPLATE_COLUMNS, columns, important);
}

/* A grid line that names an area, rather than auto, a number or a span. */
static bool is_grid_name(const char* part)
{
	return part[0] && isalpha((unsigned char)part[0]) && !wv_eq(part, "auto") && !wv_starts(part, "span");
}

static void add_flex(wv_style* st, dd_arena* a, const char* grow, const char* shrink, const char* basis, bool imp)
{
	add_parsed(st, a, "flex-grow", grow, imp);
	add_parsed(st, a, "flex-shrink", shrink, imp);
	add_parsed(st, a, "flex-basis", basis, imp);
}

static void add_four_corners(wv_style* st, dd_arena* a, const char* axis, const char* val, const char* baseurl,
                             bool important)
{
	static const char* const corners[] = {"border-top-left-radius-", "border-top-right-radius-",
	                                      "border-bottom-right-radius-", "border-bottom-left-radius-"};
	const wv_strs tokens = wv_split_c(a, val, ' ');
	if (!tokens.len)
	{
		return;
	}
	/* 1 value is all; 2 are top-left and bottom-right, then top-right and bottom-left; 3 are top-left, top-right
	   and bottom-left, bottom-right; 4 each. */
	size_t idx[4] = {0, 0, 0, 0};
	if (tokens.len == 2)
	{
		idx[1] = 1;
		idx[3] = 1;
	}
	else if (tokens.len == 3)
	{
		idx[1] = 1;
		idx[2] = 2;
		idx[3] = 1;
	}
	else if (tokens.len >= 4)
	{
		idx[1] = 1;
		idx[2] = 2;
		idx[3] = 3;
	}
	for (int i = 0; i < 4; i++)
	{
		wv_style_add_property(st, a, wv_concat(a, corners[i], axis), tokens.p[idx[i]], baseurl, important);
	}
}

void wv_style_add_property(wv_style* st, dd_arena* a, const char* name, const char* val, const char* baseurl,
                           bool important)
{
	if (!name[0] || !val[0])
	{
		return;
	}
	if (baseurl == NULL)
	{
		baseurl = wv_empty;
	}

	if (wv_eq(name, "background-image"))
	{
		add_parsed(st, a, name, val, important);
		if (baseurl[0])
		{
			add_parsed(st, a, "background-image-baseurl", baseurl, important);
		}
	}
	else if (wv_eq(name, "border-spacing"))
	{
		const wv_strs tokens = wv_split_c(a, val, ' ');
		if (tokens.len == 1 || tokens.len == 2)
		{
			wv_style_add_property(st, a, "-potato-border-spacing-x", tokens.p[0], baseurl, important);
			wv_style_add_property(st, a, "-potato-border-spacing-y", tokens.p[tokens.len - 1], baseurl, important);
		}
	}
	else if (wv_eq(name, "border"))
	{
		const wv_strs tokens = wv_split_s(a, val, " ");
		for (uint32_t i = 0; i < tokens.len; i++)
		{
			const char* tok = tokens.p[i];
			const char* what = wv_value_index(tok, WV_BORDER_STYLE_STRINGS, -1) >= 0 ? "-style"
			                   : wv_is_color(tok)                                    ? "-color"
			                                                                         : "-width";
			wv_style_add_property(st, a, wv_concat(a, "border-left", what), tok, baseurl, important);
			wv_style_add_property(st, a, wv_concat(a, "border-right", what), tok, baseurl, important);
			wv_style_add_property(st, a, wv_concat(a, "border-top", what), tok, baseurl, important);
			wv_style_add_property(st, a, wv_concat(a, "border-bottom", what), tok, baseurl, important);
		}
	}
	else if (wv_eq(name, "border-bottom-left-radius") || wv_eq(name, "border-bottom-right-radius") ||
	         wv_eq(name, "border-top-right-radius") || wv_eq(name, "border-top-left-radius"))
	{
		const wv_strs tokens = wv_split_c(a, val, ' ');
		if (tokens.len)
		{
			wv_style_add_property(st, a, wv_concat(a, name, "-x"), tokens.p[0], baseurl, important);
			wv_style_add_property(st, a, wv_concat(a, name, "-y"), tokens.len >= 2 ? tokens.p[1] : tokens.p[0], baseurl,
			                      important);
		}
	}
	else if (wv_eq(name, "border-radius"))
	{
		const wv_strs tokens = wv_split_c(a, val, '/');
		if (tokens.len >= 1)
		{
			wv_style_add_property(st, a, "border-radius-x", tokens.p[0], baseurl, important);
			wv_style_add_property(st, a, "border-radius-y", tokens.len >= 2 ? tokens.p[1] : tokens.p[0], baseurl,
			                      important);
		}
	}
	else if (wv_eq(name, "border-radius-x") || wv_eq(name, "border-radius-y"))
	{
		add_four_corners(st, a, name + strlen(name) - 1, val, baseurl, important);
	}
	else if (wv_eq(name, "list-style"))
	{
		add_parsed(st, a, "list-style-type", "disc", important);
		add_parsed(st, a, "list-style-position", "outside", important);
		add_parsed(st, a, "list-style-image", wv_empty, important);
		add_parsed(st, a, "list-style-image-baseurl", wv_empty, important);

		const wv_strs tokens = wv_split_s(a, val, " ");
		for (uint32_t i = 0; i < tokens.len; i++)
		{
			const char* tok = tokens.p[i];
			if (wv_value_index(tok, WV_LIST_STYLE_TYPE_STRINGS, -1) >= 0)
			{
				add_parsed(st, a, "list-style-type", tok, important);
			}
			else if (wv_value_index(tok, WV_LIST_STYLE_POSITION_STRINGS, -1) >= 0)
			{
				add_parsed(st, a, "list-style-position", tok, important);
			}
			else if (wv_starts(tok, "url"))
			{
				add_parsed(st, a, "list-style-image", tok, important);
				if (baseurl[0])
				{
					add_parsed(st, a, "list-style-image-baseurl", baseurl, important);
				}
			}
		}
	}
	else if (wv_eq(name, "list-style-image"))
	{
		add_parsed(st, a, name, val, important);
		if (baseurl[0])
		{
			add_parsed(st, a, "list-style-image-baseurl", baseurl, important);
		}
	}
	else if (wv_eq(name, "background"))
	{
		parse_short_background(st, a, val, baseurl, important);
	}
	/* Masks are not drawn. An icon drawn as a mask is its background colour cut to the mask's shape, so the element
	   keeps a note that it has one and paints no background, rather than a solid block of colour. */
	else if (wv_eq(name, "mask-image") || wv_eq(name, "-webkit-mask-image") || wv_eq(name, "mask") ||
	         wv_eq(name, "-webkit-mask"))
	{
		const bool masked = wv_contains(val, "url(") || wv_contains(val, "gradient(");
		add_id(st, a, WV_PROP_POTATO_MASK, masked ? "1" : "0", important);
	}
	else if (wv_eq(name, "margin") || wv_eq(name, "padding"))
	{
		parse_four_sides(st, a, wv_concat(a, name, "-top"), wv_concat(a, name, "-right"), wv_concat(a, name, "-bottom"),
		                 wv_concat(a, name, "-left"), val, important);
	}
	else if (wv_eq(name, "border-left") || wv_eq(name, "border-right") || wv_eq(name, "border-top") ||
	         wv_eq(name, "border-bottom"))
	{
		parse_short_border(st, a, name, val, important);
	}
	else if (wv_eq(name, "border-width"))
	{
		parse_border_style(st, a, "width", val, important);
	}
	else if (wv_eq(name, "border-style"))
	{
		parse_border_style(st, a, "style", val, important);
	}
	else if (wv_eq(name, "border-color"))
	{
		parse_border_style(st, a, "color", val, important);
	}
	else if (wv_eq(name, "font"))
	{
		parse_short_font(st, a, val, important);
	}
	else if (wv_eq(name, "overflow"))
	{
		/* overflow-x alone: one value, or the first of two. */
		const wv_strs tokens = wv_split_c(a, val, ' ');
		if (tokens.len)
		{
			add_parsed(st, a, name, tokens.p[0], important);
		}
	}
	else if (wv_eq(name, "flex"))
	{
		const wv_strs tokens = wv_split_c(a, val, ' ');
		if (wv_eq(val, "none"))
		{
			add_flex(st, a, "0", "0", "auto", important);
		}
		else if (wv_eq(val, "auto"))
		{
			add_flex(st, a, "1", "1", "auto", important);
		}
		else if (tokens.len == 1)
		{
			add_flex(st, a, tokens.p[0], "1", "0", important);
		}
		else if (tokens.len == 2)
		{
			add_flex(st, a, tokens.p[0], tokens.p[1], "0", important);
		}
		else if (tokens.len >= 3)
		{
			add_flex(st, a, tokens.p[0], tokens.p[1], tokens.p[2], important);
		}
	}
	else if (wv_eq(name, "flex-flow"))
	{
		const wv_strs tokens = wv_split_c(a, val, ' ');
		for (uint32_t i = 0; i < tokens.len; i++)
		{
			if (wv_value_index(tokens.p[i], WV_FLEX_DIRECTION_STRINGS, -1) >= 0)
			{
				add_parsed(st, a, "flex-direction", tokens.p[i], important);
			}
			else if (wv_value_index(tokens.p[i], WV_FLEX_WRAP_STRINGS, -1) >= 0)
			{
				add_parsed(st, a, "flex-wrap", tokens.p[i], important);
			}
		}
	}
	/* gap sets both, and is kept whole for flex layout. */
	else if (wv_eq(name, "gap") || wv_eq(name, "grid-gap"))
	{
		const wv_strs tokens = wv_split_c(a, val, ' ');
		if (tokens.len)
		{
			add_parsed(st, a, "gap", tokens.p[0], important);
			add_parsed(st, a, "row-gap", tokens.p[0], important);
			add_parsed(st, a, "column-gap", tokens.len > 1 ? tokens.p[1] : tokens.p[0], important);
		}
	}
	else if (wv_eq(name, "grid-row-gap") || wv_eq(name, "grid-column-gap"))
	{
		add_parsed(st, a, name + 5, val, important);
	}
	/* "a / b" for a row or column; a lone name stands for both edges of the area it names. */
	else if (wv_eq(name, "grid-row") || wv_eq(name, "grid-column"))
	{
		const wv_strs parts = wv_split_c(a, val, '/');
		const char* start = wv_trim(a, parts.len ? parts.p[0] : val);
		const char* end = parts.len > 1 ? wv_trim(a, parts.p[1]) : "auto";
		if (parts.len < 2 && is_grid_name(start))
		{
			end = start;
		}
		add_parsed2(st, a, name, "-start", start, important);
		add_parsed2(st, a, name, "-end", end, important);
	}
	/* "row-start / column-start / row-end / column-end": an edge left out repeats the name of its opposite start
	   edge, or is auto. */
	else if (wv_eq(name, "grid-area"))
	{
		wv_strs parts = wv_split_c(a, val, '/');
		for (uint32_t i = 0; i < parts.len; i++)
		{
			parts.p[i] = wv_trim(a, parts.p[i]);
		}
		if (!parts.len)
		{
			WV_PUSH(a, &parts, val);
		}
		if (!parts.len)
		{
			return;
		}
		const char* row_start = parts.p[0];
		const char* column_start = parts.len > 1 ? parts.p[1] : is_grid_name(row_start) ? row_start : "auto";
		const char* row_end = parts.len > 2 ? parts.p[2] : is_grid_name(row_start) ? row_start : "auto";
		const char* column_end = parts.len > 3 ? parts.p[3] : is_grid_name(column_start) ? column_start : "auto";
		add_parsed(st, a, "grid-row-start", row_start, important);
		add_parsed(st, a, "grid-column-start", column_start, important);
		add_parsed(st, a, "grid-row-end", row_end, important);
		add_parsed(st, a, "grid-column-end", column_end, important);
	}
	/* "rows / columns", where the rows may carry the area strings: "'a b' auto 'c d' 1fr / 10em 1fr". */
	else if (wv_eq(name, "grid-template"))
	{
		parse_grid_template(st, a, val, important);
	}
	else if (wv_eq(name, "grid-template-areas"))
	{
		/* Kept with its quotes, which add_parsed would strip. */
		add_id(st, a, WV_PROP_GRID_TEMPLATE_AREAS, val, important);
	}
	else
	{
		add_parsed(st, a, name, val, important);
	}
}

static void parse_property(wv_style* st, dd_arena* a, const char* text, const char* baseurl)
{
	const size_t colon = wv_find_c(text, ':', 0);
	if (colon == WV_NPOS)
	{
		return;
	}
	const char* name = wv_trim_lower_n(a, text, colon);
	const char* val = wv_trim(a, text + colon + 1);
	if (!name[0] || !val[0])
	{
		return;
	}
	const size_t bang = wv_find_c(val, '!', 0);
	if (bang == WV_NPOS)
	{
		wv_style_add_property(st, a, name, val, baseurl, false);
	}
	else
	{
		wv_style_add_property(st, a, name, wv_trim_n(a, val, bang), baseurl, wv_ieq(val + bang + 1, "important"));
	}
}

void wv_style_add(wv_style* st, dd_arena* a, const char* text, const char* baseurl)
{
	const wv_strs declarations = wv_split_c(a, text, ';');
	for (uint32_t i = 0; i < declarations.len; i++)
	{
		parse_property(st, a, declarations.p[i], baseurl ? baseurl : wv_empty);
	}
}

/* ---- Media queries ----------------------------------------------------------------------------------------- */

static bool is_media_space(char c)
{
	return c == ' ' || c == '\t' || c == '\r' || c == '\n' || c == '\f';
}

typedef struct view
{
	const char* p;
	size_t n;
} view;

static view view_of(const char* p, size_t n)
{
	view v = {p, n};
	return v;
}

static view trim_media(view v)
{
	while (v.n && is_media_space(v.p[0]))
	{
		v.p++;
		v.n--;
	}
	while (v.n && is_media_space(v.p[v.n - 1]))
	{
		v.n--;
	}
	return v;
}

static bool view_is(view v, const char* s)
{
	return strlen(s) == v.n && memcmp(v.p, s, v.n) == 0;
}

static bool view_starts(view v, const char* s)
{
	const size_t n = strlen(s);
	return v.n >= n && memcmp(v.p, s, n) == 0;
}

static size_t view_find(view v, char c)
{
	const char* at = v.n ? memchr(v.p, c, v.n) : NULL;
	return at ? (size_t)(at - v.p) : WV_NPOS;
}

/* A length in a media query, in CSS pixels: em and rem are the initial 16px, and calc() is resolved. False for what
   CSS rejects there, so that the query matches nothing: an unknown unit, a number other than 0 without a unit, a
   percentage, or a calc() that does not read whole. */
static bool media_length(const char* text, float* px)
{
	wv_length length;
	memset(&length, 0, sizeof length);
	if (strncmp(text, "calc(", 5) == 0)
	{
		if (!wv_length_parse_calc(&length, text) || length.calc_percent != 0)
		{
			return false;
		}
		*px = (float)wv_length_calc_percent(&length, 0);
		return true;
	}
	wv_length_from_string(&length, text, "", 0);
	if (wv_length_is_predefined(&length) || length.calc)
	{
		return false;
	}
	const float value = wv_length_val(&length);
	switch (length.units)
	{
	case WV_CSS_UNITS_NONE:
		/* Only 0 is a length without a unit. */
		if (value != 0)
		{
			return false;
		}
		*px = 0;
		return true;
	case WV_CSS_UNITS_PX: *px = value; return true;
	case WV_CSS_UNITS_EM:
	case WV_CSS_UNITS_REM: *px = value * 16.0f; return true;
	case WV_CSS_UNITS_PT: *px = value * 96.0f / 72.0f; return true;
	case WV_CSS_UNITS_PC: *px = value * 16.0f; return true;
	case WV_CSS_UNITS_IN: *px = value * 96.0f; return true;
	case WV_CSS_UNITS_CM: *px = value * 96.0f / 2.54f; return true;
	case WV_CSS_UNITS_MM: *px = value * 96.0f / 25.4f; return true;
	case WV_CSS_UNITS_PERCENTAGE:
	case WV_CSS_UNITS_EX:
	case WV_CSS_UNITS_DPI:
	case WV_CSS_UNITS_DPCM:
	case WV_CSS_UNITS_VW:
	case WV_CSS_UNITS_VH:
	case WV_CSS_UNITS_VMIN:
	case WV_CSS_UNITS_VMAX: return false;
	}
	return false;
}

/* "16/9", "16 / 9" or "1.78". */
static bool media_ratio(view text, float* ratio)
{
	const size_t slash = view_find(text, '/');
	const view num = trim_media(view_of(text.p, slash == WV_NPOS ? text.n : slash));
	float numerator = 0.0f;
	float denominator = 1.0f;
	if (!wv_css_parse_number(num.p, num.n, &numerator))
	{
		return false;
	}
	if (slash != WV_NPOS)
	{
		const view den = trim_media(view_of(text.p + slash + 1, text.n - slash - 1));
		if (!wv_css_parse_number(den.p, den.n, &denominator))
		{
			return false;
		}
	}
	if (numerator < 0 || denominator <= 0)
	{
		return false;
	}
	*ratio = numerator / denominator;
	return true;
}

/* "2dppx", "2x", "192dpi" or "75dpcm", in dots per CSS inch. */
static bool media_resolution(const char* value, float* dpi)
{
	const size_t len = strlen(value);
	size_t pos = 0;
	float number = 0.0f;
	if (!wv_css_scan_number(value, len, &pos, &number))
	{
		return false;
	}
	const char* unit = value + pos;
	if (wv_ieq(unit, "dpi"))
	{
		*dpi = number;
	}
	else if (wv_ieq(unit, "dpcm"))
	{
		*dpi = number * 2.54f;
	}
	else if (wv_ieq(unit, "dppx") || wv_ieq(unit, "x"))
	{
		*dpi = number * 96.0f;
	}
	else
	{
		return false;
	}
	return true;
}

static bool is_discrete_feature(wv_media_feature feature)
{
	return feature == WV_MEDIA_FEATURE_ORIENTATION || feature >= WV_MEDIA_FEATURE_HOVER;
}

/* The value given a feature, in the feature's own terms. False when it cannot be read as one. */
static bool media_value(dd_arena* a, wv_media_expr* expr, view text)
{
	const view value = trim_media(text);
	if (!value.n)
	{
		return false;
	}
	const char* s = wv_strndup(a, value.p, value.n);
	if (is_discrete_feature(expr->feature))
	{
		expr->keyword = s;
		return true;
	}
	switch (expr->feature)
	{
	case WV_MEDIA_FEATURE_ASPECT_RATIO:
	case WV_MEDIA_FEATURE_DEVICE_ASPECT_RATIO: return media_ratio(value, &expr->number);
	case WV_MEDIA_FEATURE_RESOLUTION: return media_resolution(s, &expr->number);
	case WV_MEDIA_FEATURE_COLOR:
	case WV_MEDIA_FEATURE_COLOR_INDEX:
	case WV_MEDIA_FEATURE_MONOCHROME:
	case WV_MEDIA_FEATURE_GRID: return wv_css_parse_number(s, value.n, &expr->number);
	case WV_MEDIA_FEATURE_WIDTH:
	case WV_MEDIA_FEATURE_HEIGHT:
	case WV_MEDIA_FEATURE_DEVICE_WIDTH:
	case WV_MEDIA_FEATURE_DEVICE_HEIGHT:
	case WV_MEDIA_FEATURE_ORIENTATION:
	case WV_MEDIA_FEATURE_HOVER:
	case WV_MEDIA_FEATURE_ANY_HOVER:
	case WV_MEDIA_FEATURE_POINTER:
	case WV_MEDIA_FEATURE_ANY_POINTER:
	case WV_MEDIA_FEATURE_PREFERS_COLOR_SCHEME:
	case WV_MEDIA_FEATURE_PREFERS_REDUCED_MOTION:
	case WV_MEDIA_FEATURE_PREFERS_REDUCED_TRANSPARENCY:
	case WV_MEDIA_FEATURE_PREFERS_REDUCED_DATA:
	case WV_MEDIA_FEATURE_PREFERS_CONTRAST:
	case WV_MEDIA_FEATURE_FORCED_COLORS:
	case WV_MEDIA_FEATURE_INVERTED_COLORS:
	case WV_MEDIA_FEATURE_SCRIPTING:
	case WV_MEDIA_FEATURE_UPDATE:
	case WV_MEDIA_FEATURE_DISPLAY_MODE:
	case WV_MEDIA_FEATURE_OVERFLOW_BLOCK:
	case WV_MEDIA_FEATURE_OVERFLOW_INLINE:
	case WV_MEDIA_FEATURE_COLOR_GAMUT:
	case WV_MEDIA_FEATURE_DYNAMIC_RANGE:
	case WV_MEDIA_FEATURE_VIDEO_DYNAMIC_RANGE: return media_length(s, &expr->number);
	}
	return false;
}

/* Reads a media query text, which is lowercase, by recursive descent. */
typedef struct media_reader
{
	dd_arena* a;
	view text;
	size_t pos;
	bool failed;
} media_reader;

static media_reader reader_of(dd_arena* a, view text)
{
	media_reader r = {a, text, 0, false};
	return r;
}

static void skip_space(media_reader* r)
{
	while (r->pos < r->text.n && is_media_space(r->text.p[r->pos]))
	{
		++r->pos;
	}
}

static bool reader_at_end(media_reader* r)
{
	skip_space(r);
	return r->pos >= r->text.n;
}

static char reader_peek(media_reader* r)
{
	skip_space(r);
	return r->pos < r->text.n ? r->text.p[r->pos] : 0;
}

static view peek_word(media_reader* r)
{
	skip_space(r);
	size_t end = r->pos;
	while (end < r->text.n &&
	       (isalnum((unsigned char)r->text.p[end]) || r->text.p[end] == '-' || r->text.p[end] == '_'))
	{
		++end;
	}
	return view_of(r->text.p + r->pos, end - r->pos);
}

static view take_any_word(media_reader* r)
{
	const view word = peek_word(r);
	r->pos += word.n;
	return word;
}

static bool take_word(media_reader* r, view word)
{
	const view next = peek_word(r);
	if (next.n != word.n || memcmp(next.p, word.p, word.n) != 0)
	{
		return false;
	}
	r->pos += word.n;
	return true;
}

static bool take_word_s(media_reader* r, const char* word)
{
	return take_word(r, view_of(word, strlen(word)));
}

/* The text inside the next "( ... )", its own parentheses balanced. */
static bool take_group(media_reader* r, view* inner)
{
	if (reader_peek(r) != '(')
	{
		return false;
	}
	int depth = 0;
	for (size_t i = r->pos; i < r->text.n; ++i)
	{
		if (r->text.p[i] == '(')
		{
			++depth;
		}
		else if (r->text.p[i] == ')' && --depth == 0)
		{
			*inner = view_of(r->text.p + r->pos + 1, i - r->pos - 1);
			r->pos = i + 1;
			return true;
		}
	}
	return false;
}

static wv_media_condition empty_condition(void)
{
	wv_media_condition c;
	memset(&c, 0, sizeof c);
	c.type = WV_MEDIA_TEST;
	c.test.feature = WV_MEDIA_FEATURE_WIDTH;
	c.test.comparison = WV_MEDIA_BOOLEAN;
	c.test.keyword = wv_empty;
	return c;
}

static wv_media_condition reader_condition(media_reader* r);

static bool feature_named(view name, wv_media_feature* feature)
{
	const view n = trim_media(name);
	const int index = wv_value_index_n(n.p, n.n, WV_MEDIA_FEATURE_STRINGS, -1, ';');
	if (index < 0)
	{
		return false;
	}
	*feature = (wv_media_feature)index;
	return true;
}

/* "value op name" reads the operator from the feature's side. */
static wv_media_comparison compare_op(view op, bool feature_first)
{
	if (view_is(op, "="))
	{
		return WV_MEDIA_EQUAL;
	}
	if (view_is(op, "<"))
	{
		return feature_first ? WV_MEDIA_LESS : WV_MEDIA_GREATER;
	}
	if (view_is(op, "<="))
	{
		return feature_first ? WV_MEDIA_AT_MOST : WV_MEDIA_AT_LEAST;
	}
	if (view_is(op, ">"))
	{
		return feature_first ? WV_MEDIA_GREATER : WV_MEDIA_LESS;
	}
	return feature_first ? WV_MEDIA_AT_LEAST : WV_MEDIA_AT_MOST;
}

static wv_media_condition make_test(media_reader* r, wv_media_feature feature, view op, bool first, view value)
{
	wv_media_condition test = empty_condition();
	test.test.feature = feature;
	test.test.comparison = compare_op(op, first);
	if (is_discrete_feature(feature) || !media_value(r->a, &test.test, value))
	{
		r->failed = true;
	}
	return test;
}

/* "name: value", "name" alone, or a range: "name op value", "value op name", "value op name op value". */
static wv_media_condition reader_feature(media_reader* r, view content)
{
	wv_media_condition result = empty_condition();
	const size_t colon = view_find(content, ':');
	if (colon != WV_NPOS)
	{
		view name = trim_media(view_of(content.p, colon));
		wv_media_comparison comparison = WV_MEDIA_EQUAL;
		if (view_starts(name, "min-"))
		{
			comparison = WV_MEDIA_AT_LEAST;
		}
		else if (view_starts(name, "max-"))
		{
			comparison = WV_MEDIA_AT_MOST;
		}
		if (comparison != WV_MEDIA_EQUAL)
		{
			name.p += 4;
			name.n -= 4;
		}
		wv_media_feature known;
		if (!feature_named(name, &known) || (comparison != WV_MEDIA_EQUAL && is_discrete_feature(known)))
		{
			r->failed = true;
			return result;
		}
		result.test.feature = known;
		result.test.comparison = comparison;
		if (!media_value(r->a, &result.test, view_of(content.p + colon + 1, content.n - colon - 1)))
		{
			r->failed = true;
		}
		return result;
	}

	/* Split a range at its comparison operators, outside any calc(). */
	view parts[8];
	view operators[8];
	size_t part_count = 0;
	size_t operator_count = 0;
	size_t start = 0;
	int depth = 0;
	for (size_t i = 0; i < content.n; ++i)
	{
		const char c = content.p[i];
		if (c == '(')
		{
			++depth;
		}
		else if (c == ')')
		{
			--depth;
		}
		else if (depth == 0 && (c == '<' || c == '>' || c == '='))
		{
			const size_t length = (c != '=' && i + 1 < content.n && content.p[i + 1] == '=') ? 2 : 1;
			if (part_count >= 7)
			{
				r->failed = true;
				return result;
			}
			parts[part_count++] = view_of(content.p + start, i - start);
			operators[operator_count++] = view_of(content.p + i, length);
			i += length - 1;
			start = i + 1;
		}
	}
	parts[part_count++] = view_of(content.p + start, content.n - start);

	if (!operator_count)
	{
		wv_media_feature known;
		if (!feature_named(content, &known))
		{
			r->failed = true;
		}
		else
		{
			result.test.feature = known;
		}
		return result;
	}

	wv_media_feature known;
	if (operator_count == 1)
	{
		if (feature_named(parts[0], &known))
		{
			return make_test(r, known, operators[0], true, parts[1]);
		}
		if (feature_named(parts[1], &known))
		{
			return make_test(r, known, operators[0], false, parts[0]);
		}
		r->failed = true;
		return result;
	}

	if (operator_count != 2 || !feature_named(parts[1], &known))
	{
		r->failed = true;
		return result;
	}
	result.type = WV_MEDIA_ALL_OF;
	WV_PUSH(r->a, &result.terms, make_test(r, known, operators[0], false, parts[0]));
	WV_PUSH(r->a, &result.terms, make_test(r, known, operators[1], true, parts[2]));
	return result;
}

static wv_media_condition reader_in_parens(media_reader* r)
{
	view inner;
	if (!take_group(r, &inner))
	{
		r->failed = true;
		return empty_condition();
	}
	const view content = trim_media(inner);
	media_reader nested = reader_of(r->a, content);
	if ((content.n && content.p[0] == '(') || view_is(peek_word(&nested), "not"))
	{
		wv_media_condition result = reader_condition(&nested);
		if (nested.failed || !reader_at_end(&nested))
		{
			r->failed = true;
		}
		return result;
	}
	return reader_feature(r, content);
}

/* not <in-parens> | <in-parens> [and <in-parens>]* | <in-parens> [or <in-parens>]* */
static wv_media_condition reader_condition(media_reader* r)
{
	if (take_word_s(r, "not"))
	{
		wv_media_condition negation = empty_condition();
		negation.type = WV_MEDIA_NEGATION;
		wv_media_condition term = reader_in_parens(r);
		WV_PUSH(r->a, &negation.terms, term);
		return negation;
	}

	wv_media_condition first = reader_in_parens(r);
	const view joiner = peek_word(r);
	if (!view_is(joiner, "and") && !view_is(joiner, "or"))
	{
		return first;
	}

	wv_media_condition joined = empty_condition();
	joined.type = view_is(joiner, "and") ? WV_MEDIA_ALL_OF : WV_MEDIA_ANY_OF;
	WV_PUSH(r->a, &joined.terms, first);
	while (!r->failed && take_word(r, joiner))
	{
		wv_media_condition term = reader_in_parens(r);
		WV_PUSH(r->a, &joined.terms, term);
	}
	return joined;
}

wv_media_query* wv_media_query_parse(dd_arena* a, const char* text)
{
	wv_media_query* query = dd_arena_alloc(a, sizeof *query, _Alignof(wv_media_query));
	if (!query)
	{
		return NULL;
	}
	query->media_type = WV_MEDIA_TYPE_ALL;
	query->valid = true;
	const view all = view_of(text, strlen(text));
	media_reader reader = reader_of(a, all);

	if (reader_peek(&reader) != '(')
	{
		view word = take_any_word(&reader);
		if (view_is(word, "not") && reader_peek(&reader) == '(')
		{
			/* "not (color)" is a condition, not a negated media type. */
			media_reader again = reader_of(a, all);
			query->condition = reader_condition(&again);
			query->has_condition = true;
			query->valid = !again.failed && reader_at_end(&again);
			return query;
		}
		if (view_is(word, "not") || view_is(word, "only"))
		{
			query->negated = view_is(word, "not");
			word = take_any_word(&reader);
		}

		const int type = word.n ? wv_value_index_n(word.p, word.n, WV_MEDIA_TYPE_STRINGS, -1, ';') : -1;
		if (type < 0)
		{
			query->valid = false;
			return query;
		}
		query->media_type = (wv_media_type)type;

		if (reader_at_end(&reader))
		{
			return query;
		}
		if (!take_word_s(&reader, "and"))
		{
			query->valid = false;
			return query;
		}
	}

	query->condition = reader_condition(&reader);
	query->has_condition = true;
	query->valid = !reader.failed && reader_at_end(&reader);
	return query;
}

/* A desktop browser's answers: a mouse that hovers, light colours, no scripting. */
static bool media_expr_check(const wv_media_expr* e, const wv_media_features* f)
{
	float actual = 0;
	const char* discrete = NULL;

	switch (e->feature)
	{
	case WV_MEDIA_FEATURE_WIDTH: actual = (float)f->width; break;
	case WV_MEDIA_FEATURE_HEIGHT: actual = (float)f->height; break;
	case WV_MEDIA_FEATURE_DEVICE_WIDTH: actual = (float)f->device_width; break;
	case WV_MEDIA_FEATURE_DEVICE_HEIGHT: actual = (float)f->device_height; break;
	case WV_MEDIA_FEATURE_ASPECT_RATIO: actual = f->height ? (float)f->width / (float)f->height : 0; break;
	case WV_MEDIA_FEATURE_DEVICE_ASPECT_RATIO:
		actual = f->device_height ? (float)f->device_width / (float)f->device_height : 0;
		break;
	case WV_MEDIA_FEATURE_ORIENTATION: discrete = f->height >= f->width ? "portrait" : "landscape"; break;
	case WV_MEDIA_FEATURE_RESOLUTION: actual = (float)f->resolution; break;
	case WV_MEDIA_FEATURE_COLOR: actual = (float)f->color; break;
	case WV_MEDIA_FEATURE_COLOR_INDEX: actual = (float)f->color_index; break;
	case WV_MEDIA_FEATURE_MONOCHROME: actual = (float)f->monochrome; break;
	case WV_MEDIA_FEATURE_GRID: actual = 0; break;
	case WV_MEDIA_FEATURE_HOVER:
	case WV_MEDIA_FEATURE_ANY_HOVER: discrete = "hover"; break;
	case WV_MEDIA_FEATURE_POINTER:
	case WV_MEDIA_FEATURE_ANY_POINTER: discrete = "fine"; break;
	case WV_MEDIA_FEATURE_PREFERS_COLOR_SCHEME: discrete = "light"; break;
	case WV_MEDIA_FEATURE_PREFERS_REDUCED_MOTION:
	case WV_MEDIA_FEATURE_PREFERS_REDUCED_TRANSPARENCY:
	case WV_MEDIA_FEATURE_PREFERS_REDUCED_DATA:
	case WV_MEDIA_FEATURE_PREFERS_CONTRAST: discrete = "no-preference"; break;
	case WV_MEDIA_FEATURE_FORCED_COLORS:
	case WV_MEDIA_FEATURE_INVERTED_COLORS:
	case WV_MEDIA_FEATURE_SCRIPTING: discrete = "none"; break;
	case WV_MEDIA_FEATURE_UPDATE: discrete = "fast"; break;
	case WV_MEDIA_FEATURE_DISPLAY_MODE: discrete = "browser"; break;
	case WV_MEDIA_FEATURE_OVERFLOW_BLOCK:
	case WV_MEDIA_FEATURE_OVERFLOW_INLINE: discrete = "scroll"; break;
	case WV_MEDIA_FEATURE_COLOR_GAMUT: discrete = "srgb"; break;
	case WV_MEDIA_FEATURE_DYNAMIC_RANGE:
	case WV_MEDIA_FEATURE_VIDEO_DYNAMIC_RANGE: discrete = "standard"; break;
	}

	if (discrete)
	{
		if (e->comparison == WV_MEDIA_BOOLEAN)
		{
			return !wv_eq(discrete, "none") && !wv_eq(discrete, "no-preference");
		}
		return e->comparison == WV_MEDIA_EQUAL && e->keyword && wv_eq(discrete, e->keyword);
	}

	/* Ratios compare at the precision they are written to. */
	const bool close = fabsf(actual - e->number) < 0.001f;
	switch (e->comparison)
	{
	case WV_MEDIA_BOOLEAN: return actual != 0;
	case WV_MEDIA_EQUAL: return close;
	case WV_MEDIA_AT_LEAST: return actual >= e->number || close;
	case WV_MEDIA_AT_MOST: return actual <= e->number || close;
	case WV_MEDIA_GREATER: return actual > e->number && !close;
	case WV_MEDIA_LESS: return actual < e->number && !close;
	}
	return false;
}

static bool media_condition_check(const wv_media_condition* c, const wv_media_features* f)
{
	switch (c->type)
	{
	case WV_MEDIA_TEST: return media_expr_check(&c->test, f);
	case WV_MEDIA_NEGATION: return c->terms.len && !media_condition_check(&c->terms.p[0], f);
	case WV_MEDIA_ALL_OF:
		for (uint32_t i = 0; i < c->terms.len; i++)
		{
			if (!media_condition_check(&c->terms.p[i], f))
			{
				return false;
			}
		}
		return true;
	case WV_MEDIA_ANY_OF:
		for (uint32_t i = 0; i < c->terms.len; i++)
		{
			if (media_condition_check(&c->terms.p[i], f))
			{
				return true;
			}
		}
		return false;
	}
	return false;
}

bool wv_media_query_check(const wv_media_query* q, const wv_media_features* f)
{
	if (!q->valid)
	{
		return false;
	}
	bool result = q->media_type == WV_MEDIA_TYPE_ALL || q->media_type == f->type;
	if (result && q->has_condition)
	{
		result = media_condition_check(&q->condition, f);
	}
	return q->negated ? !result : result;
}

wv_media_list* wv_media_list_parse(dd_arena* a, const char* text, wv_media_list* outer)
{
	wv_media_list* list = dd_arena_alloc(a, sizeof *list, _Alignof(wv_media_list));
	if (!list)
	{
		return outer;
	}
	const wv_strs tokens = wv_split_c(a, text, ',');
	for (uint32_t i = 0; i < tokens.len; i++)
	{
		const char* query_text = wv_trim_lower(a, tokens.p[i]);
		if (!query_text[0])
		{
			continue;
		}
		wv_media_query* q = wv_media_query_parse(a, query_text);
		if (q)
		{
			WV_PUSH(a, &list->queries, q);
		}
	}
	if (!list->queries.len)
	{
		return outer;
	}
	list->outer = outer;
	return list;
}

bool wv_media_list_check(const wv_media_list* l, const wv_media_features* f)
{
	bool matches = false;
	for (uint32_t i = 0; i < l->queries.len && !matches; i++)
	{
		matches = wv_media_query_check(l->queries.p[i], f);
	}
	return matches && (!l->outer || wv_media_list_check(l->outer, f));
}

bool wv_media_list_apply(wv_media_list* l, const wv_media_features* f)
{
	const bool apply = wv_media_list_check(l, f);
	const bool changed = apply != l->is_used;
	l->is_used = apply;
	return changed;
}

/* ---- Selectors --------------------------------------------------------------------------------------------- */

void wv_parse_nth(const char* param, int* a, int* b)
{
	*a = 0;
	*b = 0;

	char s[64];
	size_t n = 0;
	for (const char* p = param; *p && n + 1 < sizeof s; p++)
	{
		if (!wv_is_space_char(*p))
		{
			s[n++] = (char)tolower((unsigned char)*p);
		}
	}
	s[n] = 0;

	if (wv_eq(s, "odd"))
	{
		*a = 2;
		*b = 1;
		return;
	}
	if (wv_eq(s, "even"))
	{
		*a = 2;
		return;
	}

	char* at_n = strchr(s, 'n');
	if (!at_n)
	{
		*b = wv_stoi(s, 0);
		return;
	}

	*at_n = 0;
	*a = !s[0] || wv_eq(s, "+") ? 1 : wv_eq(s, "-") ? -1 : wv_stoi(s, 0);
	*b = wv_stoi(at_n + 1, 0);
}

static void attr_init(wv_attr_selector* attr)
{
	memset(attr, 0, sizeof *attr);
	attr->attribute = wv_empty;
	attr->val = wv_empty;
	attr->condition = WV_SELECT_EXISTS;
	attr->pseudo = -1;
}

static wv_element_selector* new_compound(dd_arena* a, const char* text)
{
	wv_element_selector* s = dd_arena_alloc(a, sizeof *s, _Alignof(wv_element_selector));
	if (s)
	{
		wv_element_selector_parse(s, a, text);
	}
	return s;
}

/* The compound selectors :is() and :where() take. A complex one, which only a compound can stand for here, makes
   the list match nothing: false, and out is left as it was. */
static bool parse_selector_list_arg(dd_arena* a, const char* param, wv_attr_selector* out)
{
	const size_t n = strlen(param);
	int depth = 0;
	size_t from = 0;
	for (size_t at = 0; at <= n; ++at)
	{
		const char c = at < n ? param[at] : ',';
		if (c == '(' || c == '[')
		{
			++depth;
		}
		else if (c == ')' || c == ']')
		{
			--depth;
		}
		else if (depth == 0 && c == ',')
		{
			const char* part = param + from;
			size_t len = at - from;
			wv_trim_view(&part, &len);
			from = at + 1;
			if (!len)
			{
				continue;
			}
			/* A combinator inside brackets or parentheses is not one. */
			int inner = 0;
			for (size_t i = 0; i < len; i++)
			{
				const char p = part[i];
				if (p == '(' || p == '[')
				{
					++inner;
				}
				else if (p == ')' || p == ']')
				{
					--inner;
				}
				else if (inner == 0 && (p == ' ' || p == '>' || p == '+' || p == '~'))
				{
					return false;
				}
			}
		}
	}

	from = 0;
	depth = 0;
	for (size_t at = 0; at <= n; ++at)
	{
		const char c = at < n ? param[at] : ',';
		if (c == '(' || c == '[')
		{
			++depth;
		}
		else if (c == ')' || c == ']')
		{
			--depth;
		}
		else if (depth == 0 && c == ',')
		{
			const char* part = param + from;
			size_t len = at - from;
			wv_trim_view(&part, &len);
			from = at + 1;
			if (len)
			{
				wv_element_selector* compound = new_compound(a, wv_strndup(a, part, len));
				if (compound)
				{
					WV_PUSH(a, &out->any_of, compound);
				}
			}
		}
	}
	return true;
}

static size_t parse_pseudo_selector(dd_arena* a, const char* text, size_t el_end, wv_element_selector* s)
{
	const size_t n = strlen(text);
	wv_attr_selector attribute;
	attr_init(&attribute);
	if (el_end + 1 < n && text[el_end + 1] == ':')
	{
		const size_t pos = wv_find_first_of(text, ".#[:", el_end + 2);
		attribute.val = wv_trim_lower_n(a, text + el_end + 2, (pos == WV_NPOS ? n : pos) - el_end - 2);
		attribute.condition = WV_SELECT_PSEUDO_ELEMENT;
		attribute.attribute = "pseudo-el";
		WV_PUSH(a, &s->attrs, attribute);
		return pos;
	}

	size_t pos = wv_find_first_of(text, ".#[:(", el_end + 1);
	if (pos != WV_NPOS && text[pos] == '(')
	{
		pos = wv_find_close_bracket(text, pos, '(', ')');
		if (pos != WV_NPOS)
		{
			pos++;
		}
	}
	const size_t end = pos == WV_NPOS || pos > n ? n : pos;
	attribute.val = wv_trim_lower_n(a, text + el_end + 1, end - el_end - 1);

	if (wv_eq(attribute.val, "after") || wv_eq(attribute.val, "before"))
	{
		attribute.condition = WV_SELECT_PSEUDO_ELEMENT;
	}
	else
	{
		attribute.condition = WV_SELECT_PSEUDO_CLASS;
		/* The name and argument are read now rather than each time an element is matched. */
		const char* val = attribute.val;
		const size_t open = wv_find_c(val, '(', 0);
		const size_t close = open == WV_NPOS ? WV_NPOS : wv_find_close_bracket(val, open, '(', ')');
		const char* name = open == WV_NPOS ? val : wv_trim_n(a, val, open);
		const char* param = open != WV_NPOS && close != WV_NPOS ? wv_substr(a, val, open + 1, close - open - 1)
		                                                        : wv_empty;
		attribute.pseudo = wv_value_index(name, WV_PSEUDO_CLASS_STRINGS, -1);
		switch (attribute.pseudo)
		{
		case WV_PSEUDO_CLASS_NTH_CHILD:
		case WV_PSEUDO_CLASS_NTH_OF_TYPE:
		case WV_PSEUDO_CLASS_NTH_LAST_CHILD:
		case WV_PSEUDO_CLASS_NTH_LAST_OF_TYPE: wv_parse_nth(param, &attribute.nth_a, &attribute.nth_b); break;
		case WV_PSEUDO_CLASS_NOT: attribute.negated = new_compound(a, param); break;
		case WV_PSEUDO_CLASS_IS:
		case WV_PSEUDO_CLASS_WHERE: (void)parse_selector_list_arg(a, param, &attribute); break;
		default: break;
		}
	}

	attribute.attribute = "pseudo";
	WV_PUSH(a, &s->attrs, attribute);
	return pos;
}

static size_t parse_attribute_selector(dd_arena* a, const char* text, size_t el_end, wv_element_selector* s)
{
	const size_t n = strlen(text);
	wv_attr_selector attribute;
	attr_init(&attribute);
	size_t pos = wv_find_first_of(text, "]~=|$*^", el_end + 1);
	attribute.attribute = wv_trim_lower_n(a, text + el_end + 1, (pos == WV_NPOS ? n : pos) - el_end - 1);

	if (pos == WV_NPOS)
	{
		WV_PUSH(a, &s->attrs, attribute);
		return pos;
	}

	if (text[pos] == ']')
	{
		attribute.condition = WV_SELECT_EXISTS;
	}
	else if (text[pos] == '=')
	{
		attribute.condition = WV_SELECT_EQUAL;
		pos++;
	}
	else if (strncmp(text + pos, "~=", 2) == 0)
	{
		attribute.condition = WV_SELECT_CONTAIN_WORD;
		pos += 2;
	}
	else if (strncmp(text + pos, "|=", 2) == 0)
	{
		attribute.condition = WV_SELECT_DASH_MATCH;
		pos += 2;
	}
	else if (strncmp(text + pos, "^=", 2) == 0)
	{
		attribute.condition = WV_SELECT_START_STR;
		pos += 2;
	}
	else if (strncmp(text + pos, "$=", 2) == 0)
	{
		attribute.condition = WV_SELECT_END_STR;
		pos += 2;
	}
	else if (strncmp(text + pos, "*=", 2) == 0)
	{
		attribute.condition = WV_SELECT_CONTAIN_STR;
		pos += 2;
	}
	else
	{
		attribute.condition = WV_SELECT_EXISTS;
		pos += 1;
	}

	pos = wv_find_first_not_of(text, " \t", pos);
	if (pos != WV_NPOS)
	{
		if (text[pos] == '"' || text[pos] == '\'')
		{
			/* Either quote: "mw:File/Thumb" and 'mw:File/Thumb' are the same value. */
			const size_t pos2 = wv_find_c(text, text[pos], pos + 1);
			attribute.val = wv_substr(a, text, pos + 1, pos2 == WV_NPOS ? WV_NPOS : pos2 - pos - 1);
			pos = pos2 == WV_NPOS ? WV_NPOS : wv_find_c(text, ']', pos2 + 1);
			if (pos != WV_NPOS)
			{
				pos++;
			}
		}
		else if (text[pos] == ']')
		{
			pos++;
		}
		else
		{
			const size_t pos2 = wv_find_c(text, ']', pos + 1);
			size_t len = (pos2 == WV_NPOS ? n : pos2) - pos;
			/* A trailing " i" asks for a case-insensitive match, which every match here is. */
			if (len > 2 && text[pos + len - 2] == ' ' && text[pos + len - 1] == 'i')
			{
				len -= 2;
			}
			attribute.val = wv_trim_n(a, text + pos, len);
			pos = pos2 == WV_NPOS ? WV_NPOS : pos2 + 1;
		}
	}

	WV_PUSH(a, &s->attrs, attribute);
	return pos;
}

void wv_element_selector_parse(wv_element_selector* s, dd_arena* a, const char* text)
{
	const size_t n = strlen(text);
	size_t el_end = wv_find_first_of(text, ".#[:", 0);
	s->tag = wv_trim_lower_n(a, text, el_end == WV_NPOS ? n : el_end);

	while (el_end != WV_NPOS)
	{
		const char c = text[el_end];
		if (c == '.' || c == '#')
		{
			const size_t pos = wv_find_first_of(text, ".#[:", el_end + 1);
			wv_attr_selector attribute;
			attr_init(&attribute);
			attribute.val = wv_substr(a, text, el_end + 1, pos == WV_NPOS ? WV_NPOS : pos - el_end - 1);
			attribute.condition = WV_SELECT_EQUAL;
			attribute.attribute = c == '.' ? "class" : "id";
			WV_PUSH(a, &s->attrs, attribute);
			el_end = pos;
		}
		else if (c == ':')
		{
			el_end = parse_pseudo_selector(a, text, el_end, s);
		}
		else if (c == '[')
		{
			el_end = parse_attribute_selector(a, text, el_end, s);
		}
		else
		{
			el_end++;
		}

		el_end = el_end == WV_NPOS ? WV_NPOS : wv_find_first_of(text, ".#[:", el_end);
	}
}

/* The rightmost combinator at nesting depth zero: inside ( ) or [ ] a character belongs to a functional
   pseudo-class or an attribute selector, so ":nth-child(2n+1)" is not split at its '+'. */
static size_t find_last_combinator(const char* text)
{
	size_t found = WV_NPOS;
	int depth = 0;
	for (size_t i = 0; text[i]; ++i)
	{
		const char c = text[i];
		if (c == '(' || c == '[')
		{
			++depth;
		}
		else if ((c == ')' || c == ']') && depth)
		{
			--depth;
		}
		else if (!depth && (c == ' ' || c == '\t' || c == '>' || c == '+' || c == '~'))
		{
			found = i;
		}
	}
	return found;
}

bool wv_selector_parse(wv_selector* s, dd_arena* a, const char* text)
{
	if (!text[0])
	{
		return false;
	}

	const size_t split = find_last_combinator(text);
	if (split == WV_NPOS)
	{
		wv_element_selector_parse(&s->right, a, wv_trim_lower(a, text));
		return true;
	}

	wv_element_selector_parse(&s->right, a, wv_trim_lower(a, text + split + 1));

	/* The combinator is whatever sits in the run of whitespace and operators between the two compounds, so "a>b"
	   and "a > b" agree. */
	size_t left = split + 1;
	while (left)
	{
		const char c = text[left - 1];
		if (c == '>')
		{
			s->combinator = WV_COMBINATOR_CHILD;
		}
		else if (c == '+')
		{
			s->combinator = WV_COMBINATOR_ADJACENT_SIBLING;
		}
		else if (c == '~')
		{
			s->combinator = WV_COMBINATOR_GENERAL_SIBLING;
		}
		else if (c != ' ' && c != '\t')
		{
			break;
		}
		left--;
	}

	if (left)
	{
		s->left = dd_arena_alloc(a, sizeof *s->left, _Alignof(wv_selector));
		if (!s->left || !wv_selector_parse(s->left, a, wv_trim_lower_n(a, text, left)))
		{
			return false;
		}
	}
	return true;
}

/* The words of s between spaces, each trimmed, as split_string reads them. */
static bool next_word(const char** s, const char** word, size_t* len)
{
	while (**s)
	{
		const char* start = *s;
		while (**s && **s != ' ')
		{
			(*s)++;
		}
		const char* w = start;
		size_t n = (size_t)(*s - start);
		if (**s)
		{
			(*s)++;
		}
		wv_trim_view(&w, &n);
		if (n)
		{
			*word = w;
			*len = n;
			return true;
		}
	}
	return false;
}

/* A compound selector's specificity: :where() adds nothing, and :is() its most specific argument's. */
static int compound_specificity(const wv_element_selector* compound)
{
	int specificity = compound->tag && compound->tag[0] && !wv_eq(compound->tag, "*") ? 0x0001 : 0;
	for (uint32_t i = 0; i < compound->attrs.len; i++)
	{
		const wv_attr_selector* attr = &compound->attrs.p[i];
		if (wv_eq(attr->attribute, "id"))
		{
			specificity += 0x0100;
		}
		else if (wv_eq(attr->attribute, "class"))
		{
			const char* s = attr->val;
			const char* word;
			size_t len;
			while (next_word(&s, &word, &len))
			{
				specificity += 0x0010;
			}
		}
		else if (attr->condition == WV_SELECT_PSEUDO_ELEMENT)
		{
			specificity += 0x0001;
		}
		else if (attr->pseudo == WV_PSEUDO_CLASS_WHERE)
		{
		}
		else if (attr->pseudo == WV_PSEUDO_CLASS_IS)
		{
			int most = 0;
			for (uint32_t j = 0; j < attr->any_of.len; j++)
			{
				most = wv_max(most, compound_specificity(attr->any_of.p[j]));
			}
			specificity += most;
		}
		else
		{
			specificity += 0x0010;
		}
	}
	return specificity;
}

void wv_selector_calc_specificity(wv_selector* s)
{
	s->specificity += compound_specificity(&s->right);
	if (s->left)
	{
		wv_selector_calc_specificity(s->left);
		s->specificity += s->left->specificity;
	}
}

int wv_selector_compare(const wv_selector* a, const wv_selector* b)
{
	if (a->user_agent != b->user_agent)
	{
		return a->user_agent ? -1 : 1;
	}
	if (a->specificity != b->specificity)
	{
		return a->specificity < b->specificity ? -1 : 1;
	}
	if (a->sheet != b->sheet)
	{
		return a->sheet < b->sheet ? -1 : 1;
	}
	return a->order < b->order ? -1 : a->order > b->order ? 1 : 0;
}

uint64_t wv_sheet_place(int number)
{
	const uint64_t top = number < 0 ? 0 : number > 0xFFFF ? 0xFFFF : (uint64_t)number;
	return top << 48 | (((uint64_t)1 << 48) - 1);
}

uint64_t wv_sheet_import_place(uint64_t importer, uint32_t number)
{
	if (number >= 0xFFF)
	{
		return 0;
	}
	for (int shift = 36; shift >= 0; shift -= 12)
	{
		const uint64_t level = (uint64_t)0xFFF << shift;
		if ((importer & level) == level)
		{
			return (importer & ~level) | (uint64_t)number << shift;
		}
	}
	return 0;
}

bool wv_sheet_holds(uint64_t outer, uint64_t inner)
{
	uint64_t mask = (uint64_t)0xFFFF << 48;
	for (int shift = 36; shift >= 0; shift -= 12)
	{
		const uint64_t level = (uint64_t)0xFFF << shift;
		if ((outer & level) == level)
		{
			break;
		}
		mask |= level;
	}
	return (outer & mask) == (inner & mask);
}

/* ---- Stylesheets ------------------------------------------------------------------------------------------- */

static void add_selector(wv_css* css, dd_arena* a, wv_selector* selector)
{
	selector->order = (int)css->selectors.len;
	selector->user_agent = css->parsing_user_agent;
	selector->sheet = css->parsing_sheet;
	WV_PUSH(a, &css->selectors, selector);
}

static void parse_selectors(wv_css* css, dd_arena* a, const char* text, wv_style* st, wv_media_list* media)
{
	const wv_strs tokens = wv_split_c(a, text, ',');
	for (uint32_t i = 0; i < tokens.len; i++)
	{
		wv_selector* selector = dd_arena_alloc(a, sizeof *selector, _Alignof(wv_selector));
		if (!selector)
		{
			return;
		}
		selector->style = st;
		selector->media = media;
		if (wv_selector_parse(selector, a, tokens.p[i]))
		{
			wv_selector_calc_specificity(selector);
			add_selector(css, a, selector);
		}
	}
}

/* The quote that closes the string opening at text[open], a backslash escaping the character after it; WV_NPOS when
   the string does not close. */
static size_t string_close(const char* text, size_t open)
{
	for (size_t i = open + 1; text[i]; i++)
	{
		if (text[i] == '\\' && text[i + 1])
		{
			i++;
		}
		else if (text[i] == text[open])
		{
			return i;
		}
	}
	return WV_NPOS;
}

/* The ')' that closes the bracket at text[open], outside any quoted string; WV_NPOS when none does. */
static size_t url_close(const char* text, size_t open)
{
	for (size_t i = open + 1; text[i]; i++)
	{
		if (text[i] == '\\' && text[i + 1])
		{
			i++;
		}
		else if (text[i] == '"' || text[i] == '\'')
		{
			i = string_close(text, i);
			if (i == WV_NPOS)
			{
				return WV_NPOS;
			}
		}
		else if (text[i] == ')')
		{
			return i;
		}
	}
	return WV_NPOS;
}

/* The address in url(...): its quoted string, or its text without the spaces around it, escapes as written. Empty
   when the bracket or the string does not close. */
const char* wv_css_parse_url(dd_arena* a, const char* str)
{
	const size_t open = wv_find_c(str, '(', 0);
	const size_t close = open != WV_NPOS ? url_close(str, open) : WV_NPOS;
	if (close == WV_NPOS)
	{
		return wv_empty;
	}
	const char* p = str + open + 1;
	size_t len = close - open - 1;
	wv_trim_view(&p, &len);
	if (len && (p[0] == '"' || p[0] == '\''))
	{
		/* url_close passed over the string, so it closes before the ')'. */
		return wv_strndup(a, p + 1, string_close(p, 0) - 1);
	}
	return wv_strndup(a, p, len);
}

/* Whether the engine reads a declaration: a property it knows, and for display a value it lays out. */
static bool supports_declaration(dd_arena* a, view declaration)
{
	const size_t colon = view_find(declaration, ':');
	if (colon == WV_NPOS)
	{
		return false;
	}
	const char* name = wv_trim_lower_n(a, declaration.p, colon);
	const char* value = wv_trim_lower_n(a, declaration.p + colon + 1, declaration.n - colon - 1);
	if (wv_eq(name, "display"))
	{
		return wv_value_index(value, WV_STYLE_DISPLAY_STRINGS, -1) >= 0 || wv_eq(value, "grid") ||
		       wv_eq(value, "inline-grid") || wv_eq(value, "contents") || wv_eq(value, "flow-root");
	}
	return wv_style_is_known_property(name);
}

static bool supports_condition(media_reader* r);

static bool supports_term(media_reader* r)
{
	if (reader_peek(r) == '(')
	{
		view inner;
		if (!take_group(r, &inner))
		{
			r->failed = true;
			return false;
		}
		const view content = trim_media(inner);
		media_reader nested = reader_of(r->a, content);
		const view first = peek_word(&nested);
		if ((content.n && content.p[0] == '(') || view_is(first, "not") || view_is(first, "selector") ||
		    view_is(first, "font-tech") || view_is(first, "font-format"))
		{
			const bool result = supports_condition(&nested);
			if (nested.failed || !reader_at_end(&nested))
			{
				r->failed = true;
			}
			return result;
		}
		return supports_declaration(r->a, content);
	}

	/* selector(), font-tech() and font-format() name features the engine does not test for. */
	const view function = take_any_word(r);
	view group;
	if (!function.n || !take_group(r, &group))
	{
		r->failed = true;
	}
	return false;
}

/* not <term> | <term> [and <term>]* | <term> [or <term>]* */
static bool supports_condition(media_reader* r)
{
	if (take_word_s(r, "not"))
	{
		return !supports_term(r);
	}

	bool result = supports_term(r);
	const view joiner = peek_word(r);
	if (!view_is(joiner, "and") && !view_is(joiner, "or"))
	{
		return result;
	}
	const bool all = view_is(joiner, "and");
	while (!r->failed && take_word(r, joiner))
	{
		const bool next = supports_term(r);
		result = all ? result && next : result || next;
	}
	return result;
}

bool wv_css_supports(dd_arena* a, const char* condition)
{
	const char* text = wv_trim_lower(a, condition);
	media_reader reader = reader_of(a, view_of(text, strlen(text)));
	const bool result = supports_condition(&reader);
	return result && !reader.failed && reader_at_end(&reader);
}

/* The rules between an at-rule's first '{' and its last '}', or to its end. */
static const char* atrule_block(dd_arena* a, const char* text, size_t b1)
{
	const size_t b2 = wv_find_last_of(text, '}');
	return b2 != WV_NPOS && b2 > b1 ? wv_substr(a, text, b1 + 1, b2 - b1 - 1) : wv_substr(a, text, b1 + 1, WV_NPOS);
}

/* Where the at-rule at pos ends: a statement such as @import at the ';' that comes before any block, quotes and
   brackets aside; a block at-rule at the '}' that closes its block; WV_NPOS when it runs to the end. */
static size_t atrule_end(const char* text, size_t pos)
{
	const size_t brace = wv_find_c(text, '{', pos);
	const size_t stop = brace != WV_NPOS ? brace : strlen(text);
	int depth = 0;
	char quote = 0;
	for (size_t i = pos; i < stop; i++)
	{
		const char c = text[i];
		if (quote)
		{
			/* A string ends at its quote or, unclosed, at the line's end. */
			if (c == '\\' && i + 1 < stop)
			{
				i++;
			}
			else if (c == quote || c == '\n')
			{
				quote = 0;
			}
		}
		else if (c == '"' || c == '\'')
		{
			quote = c;
		}
		else if (c == '(')
		{
			depth++;
		}
		else if (c == ')' && depth > 0)
		{
			depth--;
		}
		else if (c == ';' && depth == 0)
		{
			return i;
		}
	}
	return brace != WV_NPOS ? wv_find_close_bracket(text, brace, '{', '}') : WV_NPOS;
}

/* An @import's address, a quoted string or url(...), or empty; query takes what follows it: the media it applies in. */
static const char* import_url(dd_arena* a, const char* target, const char** query)
{
	size_t end = strlen(target);
	const char* url = wv_empty;
	const bool quoted = target[0] == '"' || target[0] == '\'';
	const size_t open = quoted ? 0 : wv_find_c(target, '(', 0);
	const size_t close = open == WV_NPOS ? WV_NPOS : quoted ? string_close(target, 0) : url_close(target, open);
	if (close != WV_NPOS)
	{
		end = close + 1;
		url = quoted ? wv_strndup(a, target + 1, close - 1) : wv_css_parse_url(a, wv_substr(a, target, 0, end));
	}
	*query = wv_trim(a, target + end);
	return url;
}

static void parse_rules(wv_css* css, wv_document* doc, const char* str, const char* baseurl, wv_media_list* media);

static void parse_atrule(wv_css* css, wv_document* doc, const char* text, const char* baseurl, wv_media_list* media)
{
	dd_arena* a = &doc->arena;
	const bool import = wv_starts_cs(text, "@import");
	const bool layer_statement = wv_starts_cs(text, "@layer") && wv_find_c(text, '{', 0) == WV_NPOS;
	if (!import && !layer_statement && !wv_starts_cs(text, "@charset"))
	{
		/* Before its block is read, so an @import inside one is ignored too. */
		css->parsing_past_imports = true;
	}
	if (import)
	{
		if (css->parsing_past_imports)
		{
			return;
		}
		const char* rest = text + 7;
		size_t len = strlen(rest);
		if (len && rest[len - 1] == ';')
		{
			len--;
		}
		/* Numbered whether it loads or not, so the imports that do keep their order. */
		const uint32_t number = css->parsing_imports;
		css->parsing_imports = number < 0xFFF ? number + 1 : number;
		const char* query = wv_empty;
		const char* url = import_url(a, wv_trim_n(a, rest, len), &query);
		const uint64_t place = wv_sheet_import_place(css->parsing_sheet, number);
		if (url[0] && place != 0)
		{
			wv_doc_import_css(doc, url, baseurl, query, media, place);
		}
	}
	else if (wv_starts_cs(text, "@media"))
	{
		const size_t b1 = wv_find_c(text, '{', 0);
		if (b1 != WV_NPOS)
		{
			const char* media_type = wv_trim_n(a, text + 6, b1 - 6);
			/* A rule nested in another @media applies where both match. */
			wv_media_list* new_media = wv_media_list_parse(a, media_type, media);
			parse_rules(css, doc, atrule_block(a, text, b1), baseurl, new_media);
		}
	}
	else if (wv_starts_cs(text, "@supports"))
	{
		/* Only the rules of a condition the engine meets apply: Wikipedia's icons are masks where masks are
		   supported and background images where they are not. */
		const size_t b1 = wv_find_c(text, '{', 0);
		if (b1 != WV_NPOS && b1 >= 9 && wv_css_supports(a, wv_substr(a, text, 9, b1 - 9)))
		{
			parse_rules(css, doc, atrule_block(a, text, b1), baseurl, media);
		}
	}
}

/* sheet is the stylesheet's place in cascade order: wv_sheet_place. */
void wv_css_parse(wv_css* css, wv_document* doc, const char* str, const char* baseurl, wv_media_list* media,
                  uint64_t sheet)
{
	css->parsing_sheet = sheet;
	css->parsing_imports = 0;
	css->parsing_past_imports = false;
	parse_rules(css, doc, str, baseurl, media);
}

/* A sheet's rules, or an at-rule's: they keep the sheet's place. */
static void parse_rules(wv_css* css, wv_document* doc, const char* str, const char* baseurl, wv_media_list* media)
{
	dd_arena* a = &doc->arena;
	if (baseurl == NULL)
	{
		baseurl = wv_empty;
	}

	/* Comments go first: each runs to its "*" "/", or to the end. */
	const char* text = str;
	if (strstr(str, "/*"))
	{
		wv_sb b;
		wv_sb_init(&b, a);
		const char* p = str;
		const char* c_start;
		while ((c_start = strstr(p, "/*")) != NULL)
		{
			wv_sb_add(&b, p, (size_t)(c_start - p));
			const char* c_end = strstr(c_start + 2, "*/");
			p = c_end ? c_end + 2 : c_start + strlen(c_start);
		}
		wv_sb_adds(&b, p);
		text = wv_sb_str(&b);
	}

	static const char spaces[] = " \n\r\t";
	size_t pos = wv_find_first_not_of(text, spaces, 0);
	while (pos != WV_NPOS)
	{
		while (pos != WV_NPOS && text[pos] == '@')
		{
			const size_t s_pos = pos;
			pos = atrule_end(text, pos);
			parse_atrule(css, doc, wv_substr(a, text, s_pos, pos != WV_NPOS ? pos - s_pos + 1 : WV_NPOS), baseurl,
			             media);
			if (pos != WV_NPOS)
			{
				pos = wv_find_first_not_of(text, spaces, pos + 1);
			}
		}
		if (pos == WV_NPOS)
		{
			break;
		}

		const size_t style_start = wv_find_c(text, '{', pos);
		const size_t style_end = wv_find_c(text, '}', pos);
		if (style_start == WV_NPOS || style_end == WV_NPOS)
		{
			break;
		}

		const char* selectors = wv_substr(a, text, pos, style_start - pos);
		const char* styles = wv_substr(a, text, style_start + 1,
		                               style_end > style_start ? style_end - style_start - 1 : WV_NPOS);
		wv_style* st = dd_arena_alloc(a, sizeof *st, _Alignof(wv_style));
		if (!st)
		{
			return;
		}
		wv_style_add(st, a, styles, baseurl);
		const uint32_t selectors_before = css->selectors.len;
		parse_selectors(css, a, selectors, st, media);
		if (css->selectors.len != selectors_before)
		{
			css->parsing_past_imports = true;
		}
		if (media)
		{
			wv_doc_add_media_list(doc, media);
		}
		pos = wv_find_first_not_of(text, spaces, style_end + 1);
	}
}

void wv_css_parse_user_agent(wv_css* css, wv_document* doc, const char* text)
{
	css->parsing_user_agent = true;
	wv_css_parse(css, doc, text, wv_empty, NULL, 0);
	css->parsing_user_agent = false;
}

static int selector_order(const void* l, const void* r)
{
	return wv_selector_compare(*(wv_selector* const*)l, *(wv_selector* const*)r);
}

/* Empties every list of a bucket map, keeping the lists for the selectors to come. */
static void empty_buckets(wv_map* m)
{
	for (uint32_t i = 0; i < m->cap; i++)
	{
		if (m->slots[i].key && m->slots[i].value)
		{
			((wv_selector_list*)m->slots[i].value)->len = 0;
		}
	}
}

static void bucket_push(wv_map* m, dd_arena* a, const char* key, size_t len, const wv_selector* sel)
{
	void** v = wv_map_put(m, a, key, len);
	if (!v)
	{
		return;
	}
	if (!*v)
	{
		*v = dd_arena_alloc(a, sizeof(wv_selector_list), _Alignof(wv_selector_list));
		if (!*v)
		{
			return;
		}
	}
	WV_PUSH(a, (wv_selector_list*)*v, sel);
}

static uint32_t hash_lower(char kind, const char* name, size_t len)
{
	uint32_t h = 2166136261u ^ (uint8_t)kind;
	for (size_t i = 0; i < len; i++)
	{
		h = (h ^ (uint8_t)wv_ascii_lower((unsigned char)name[i])) * 16777619u;
	}
	return h;
}

/* What an ancestor of any element the selector matches must carry: the id, classes and tag of each compound beyond a
   descendant or child combinator. Compounds joined to the subject only by sibling combinators are siblings, and add
   nothing. */
static void ancestor_hashes(wv_selector* sel, dd_arena* a)
{
	sel->ancestor_hashes.len = 0;
	bool ancestor = false;
	for (const wv_selector* s = sel; s->left && sel->ancestor_hashes.len < 8; s = s->left)
	{
		if (s->combinator == WV_COMBINATOR_DESCENDANT || s->combinator == WV_COMBINATOR_CHILD)
		{
			ancestor = true;
		}
		if (!ancestor)
		{
			continue;
		}
		const wv_element_selector* compound = &s->left->right;
		if (compound->tag[0] && !wv_eq(compound->tag, "*"))
		{
			WV_PUSH(a, &sel->ancestor_hashes, wv_ancestor_hash('t', compound->tag, strlen(compound->tag)));
		}
		for (uint32_t i = 0; i < compound->attrs.len; i++)
		{
			const wv_attr_selector* attr = &compound->attrs.p[i];
			const bool id = wv_eq(attr->attribute, "id");
			if (attr->condition != WV_SELECT_EQUAL || (!id && !wv_eq(attr->attribute, "class")))
			{
				continue;
			}
			const char* words = attr->val;
			const char* word;
			size_t len;
			while (next_word(&words, &word, &len))
			{
				WV_PUSH(a, &sel->ancestor_hashes, hash_lower(id ? '#' : '.', word, len));
			}
		}
	}
}

/* Each selector goes in the bucket of the most specific part of its rightmost compound: id, then class, then tag,
   then universal. One needing several classes (".foo.bar") goes in each class's bucket, so an element finds it by
   any of them; matching checks the rest. */
static void bucket_selector(wv_css* css, dd_arena* a, wv_selector* sel)
{
	const wv_element_selector* right = &sel->right;
	for (uint32_t i = 0; i < right->attrs.len; i++)
	{
		const wv_attr_selector* attr = &right->attrs.p[i];
		if (attr->condition == WV_SELECT_EQUAL && wv_eq(attr->attribute, "id"))
		{
			sel->key_kind = WV_BUCKET_ID;
			bucket_push(&css->by_id, a, attr->val, strlen(attr->val), sel);
			return;
		}
	}

	bool classed = false;
	for (uint32_t i = 0; i < right->attrs.len; i++)
	{
		const wv_attr_selector* attr = &right->attrs.p[i];
		if (attr->condition == WV_SELECT_EQUAL && wv_eq(attr->attribute, "class"))
		{
			const char* words = attr->val;
			const char* word;
			size_t len;
			while (next_word(&words, &word, &len))
			{
				bucket_push(&css->by_class, a, word, len, sel);
				classed = true;
			}
		}
	}
	if (classed)
	{
		sel->key_kind = WV_BUCKET_CLASS;
		return;
	}

	if (right->tag[0] && !wv_eq(right->tag, "*"))
	{
		sel->key_kind = WV_BUCKET_TAG;
		bucket_push(&css->by_tag, a, right->tag, strlen(right->tag), sel);
		return;
	}

	sel->key_kind = WV_BUCKET_UNIVERSAL;
	WV_PUSH(a, &css->universal, sel);
}

void wv_css_sort(wv_css* css, dd_arena* a)
{
	if (css->selectors.len > 1)
	{
		qsort(css->selectors.p, css->selectors.len, sizeof *css->selectors.p, selector_order);
	}

	empty_buckets(&css->by_id);
	empty_buckets(&css->by_class);
	empty_buckets(&css->by_tag);
	css->universal.len = 0;

	for (uint32_t i = 0; i < css->selectors.len; i++)
	{
		wv_selector* sel = css->selectors.p[i];
		sel->rank = (int)i;
		ancestor_hashes(sel, a);
		bucket_selector(css, a, sel);
	}
}

/* ---- Painting ---------------------------------------------------------------------------------------------- */

wv_size wv_image_size(const wv_image* img)
{
	const wv_host* h = wv_current_host();
	if (img && h && h->image_size)
	{
		return h->image_size(h->ctx, img);
	}
	wv_size none = {0, 0};
	return none;
}

static wv_pos pos_of(int x, int y, int width, int height)
{
	wv_pos p = {x, y, width, height};
	return p;
}

static void apply_clip(wv_renderer* r)
{
	if (r->clips.len)
	{
		r->dc->push_clip(r->dc->ctx, WV_BACK(&r->clips));
		++r->clip_depth;
	}
}

static void release_clip(wv_renderer* r)
{
	if (r->clip_depth > 0)
	{
		r->dc->pop_clip(r->dc->ctx);
		--r->clip_depth;
	}
}

/* Corners are cascaded and measured but not yet painted rounded. */
static void fill_rect(wv_renderer* r, wv_pos pos, wv_color color)
{
	r->dc->fill_rect(r->dc->ctx, pos, color);
}

void wv_renderer_fill_rect(wv_renderer* r, wv_pos pos, wv_color color)
{
	apply_clip(r);
	fill_rect(r, pos, color);
	release_clip(r);
}

void wv_renderer_draw_image(wv_renderer* r, const wv_image* img, wv_pos pos)
{
	if (img && pos.width > 0 && pos.height > 0)
	{
		r->dc->draw_image(r->dc->ctx, img, pos);
	}
}

void wv_renderer_draw_text(wv_renderer* r, const char* text, size_t len, wv_font font, wv_color color, wv_pos pos)
{
	apply_clip(r);
	r->dc->draw_text(r->dc->ctx, wv_pos_left(pos), wv_pos_top(pos), dd_string_make((const uint8_t*)text, len), font,
	                 color);
	release_clip(r);
}

void wv_renderer_draw_marker(wv_renderer* r, const wv_list_marker* marker)
{
	apply_clip(r);
	/* The element already sized the marker box to the bullet. */
	const wv_pos p = marker->pos;
	switch (marker->marker_type)
	{
	case WV_LIST_STYLE_TYPE_CIRCLE: r->dc->draw_ellipse(r->dc->ctx, p, marker->color, 1); break;
	case WV_LIST_STYLE_TYPE_DISC: r->dc->fill_ellipse(r->dc->ctx, p, marker->color); break;
	case WV_LIST_STYLE_TYPE_SQUARE: fill_rect(r, p, marker->color); break;
	case WV_LIST_STYLE_TYPE_NONE:
	case WV_LIST_STYLE_TYPE_ARMENIAN:
	case WV_LIST_STYLE_TYPE_CJK_IDEOGRAPHIC:
	case WV_LIST_STYLE_TYPE_DECIMAL:
	case WV_LIST_STYLE_TYPE_DECIMAL_LEADING_ZERO:
	case WV_LIST_STYLE_TYPE_GEORGIAN:
	case WV_LIST_STYLE_TYPE_HEBREW:
	case WV_LIST_STYLE_TYPE_HIRAGANA:
	case WV_LIST_STYLE_TYPE_HIRAGANA_IROHA:
	case WV_LIST_STYLE_TYPE_KATAKANA:
	case WV_LIST_STYLE_TYPE_KATAKANA_IROHA:
	case WV_LIST_STYLE_TYPE_LOWER_ALPHA:
	case WV_LIST_STYLE_TYPE_LOWER_GREEK:
	case WV_LIST_STYLE_TYPE_LOWER_LATIN:
	case WV_LIST_STYLE_TYPE_LOWER_ROMAN:
	case WV_LIST_STYLE_TYPE_UPPER_ALPHA:
	case WV_LIST_STYLE_TYPE_UPPER_LATIN:
	case WV_LIST_STYLE_TYPE_UPPER_ROMAN:
		if (marker->text && marker->text[0])
		{
			r->dc->draw_text(r->dc->ctx, p.x, p.y, wv_s(marker->text), marker->font, marker->color);
		}
		break;
	}
	release_clip(r);
}

/* Tiles drawn for one background at most: a tiny image repeated over a huge box would otherwise make millions of
   draws. */
enum
{
	WV_MAX_BACKGROUND_TILES = 1 << 16
};

/* The first tile edge at or before lo, on the grid of tiles of size step through origin. */
static int64_t tile_start(int64_t origin, int64_t step, int64_t lo)
{
	int64_t k = (lo - origin) / step;
	if (origin + k * step > lo)
	{
		--k;
	}
	return origin + k * step;
}

/* The image at its painted size, at (bg->position_x, bg->position_y) and repeated as bg->repeat asks, across area
   and no further: area is already clipped to. */
static void draw_img_bg(wv_renderer* r, const wv_background_paint* bg, wv_pos area)
{
	const int w = bg->image_size.width;
	const int h = bg->image_size.height;
	if (w <= 0 || h <= 0 || area.width <= 0 || area.height <= 0)
	{
		return;
	}
	const bool repeat_x = bg->repeat == WV_BACKGROUND_REPEAT_REPEAT_X || bg->repeat == WV_BACKGROUND_REPEAT_REPEAT;
	const bool repeat_y = bg->repeat == WV_BACKGROUND_REPEAT_REPEAT_Y || bg->repeat == WV_BACKGROUND_REPEAT_REPEAT;
	const int64_t left = repeat_x ? tile_start(bg->position_x, w, area.x) : bg->position_x;
	const int64_t top = repeat_y ? tile_start(bg->position_y, h, area.y) : bg->position_y;
	const int64_t right = repeat_x ? (int64_t)area.x + area.width : left + 1;
	const int64_t bottom = repeat_y ? (int64_t)area.y + area.height : top + 1;
	const wv_device* dc = r->dc;
	int32_t drawn = 0;
	for (int64_t y = top; y < bottom; y += h)
	{
		for (int64_t x = left; x < right; x += w)
		{
			if (drawn++ == WV_MAX_BACKGROUND_TILES)
			{
				return;
			}
			dc->draw_image(dc->ctx, bg->image, pos_of((int)x, (int)y, w, h));
		}
	}
}

void wv_renderer_draw_background(wv_renderer* r, const wv_background_paint* bg)
{
	apply_clip(r);
	/* The root's background is the canvas's, unclipped; any other is clipped to its background-clip box. */
	const wv_pos paint_box = bg->is_root ? bg->border_box : bg->clip_box;
	if (bg->color.alpha > 0)
	{
		wv_renderer_fill_rect(r, paint_box, bg->color);
	}
	if (bg->image)
	{
		/* Tiles are needed only where they can be seen. */
		wv_pos area = paint_box;
		if (r->visible != NULL)
		{
			const int64_t x0 = area.x > r->visible->x ? area.x : r->visible->x;
			const int64_t y0 = area.y > r->visible->y ? area.y : r->visible->y;
			const int64_t x1 = wv_min(wv_pos_right(area), wv_pos_right(*r->visible));
			const int64_t y1 = wv_min(wv_pos_bottom(area), wv_pos_bottom(*r->visible));
			area = pos_of((int)x0, (int)y0, x1 > x0 ? (int)(x1 - x0) : 0, y1 > y0 ? (int)(y1 - y0) : 0);
		}
		const wv_device* dc = r->dc;
		dc->push_clip(dc->ctx, paint_box);
		draw_img_bg(r, bg, area);
		dc->pop_clip(dc->ctx);
	}
	release_clip(r);
}

void wv_renderer_set_clip(wv_renderer* r, wv_pos pos, bool valid_x, bool valid_y)
{
	wv_pos clip = pos;
	if (!valid_x)
	{
		clip.x = r->client_pos.x;
		clip.width = r->client_pos.width;
	}
	if (!valid_y)
	{
		clip.y = r->client_pos.y;
		clip.height = r->client_pos.height;
	}
	WV_PUSH(r->arena, &r->clips, clip);
}

void wv_renderer_del_clip(wv_renderer* r)
{
	if (r->clips.len)
	{
		r->clips.len--;
	}
}

void wv_renderer_draw_borders(wv_renderer* r, const wv_borders* borders, wv_pos pos, bool root)
{
	(void)root;
	apply_clip(r);
	if (wv_length_val(&borders->left.width) != 0 && borders->left.style > WV_BORDER_STYLE_HIDDEN)
	{
		const int w = wv_round_f(wv_length_val(&borders->left.width));
		fill_rect(r, pos_of(wv_pos_left(pos), wv_pos_top(pos), w, pos.height), borders->left.color);
	}
	if (wv_length_val(&borders->right.width) != 0 && borders->right.style > WV_BORDER_STYLE_HIDDEN)
	{
		const int w = wv_round_f(wv_length_val(&borders->right.width));
		fill_rect(r, pos_of(wv_pos_right(pos) - w, wv_pos_top(pos), w, pos.height), borders->right.color);
	}
	if (wv_length_val(&borders->top.width) != 0 && borders->top.style > WV_BORDER_STYLE_HIDDEN)
	{
		const int h = wv_round_f(wv_length_val(&borders->top.width));
		fill_rect(r, pos_of(wv_pos_left(pos), wv_pos_top(pos), pos.width, h), borders->top.color);
	}
	if (wv_length_val(&borders->bottom.width) != 0 && borders->bottom.style > WV_BORDER_STYLE_HIDDEN)
	{
		const int h = wv_round_f(wv_length_val(&borders->bottom.width));
		fill_rect(r, pos_of(wv_pos_left(pos), wv_pos_bottom(pos) - h, pos.width, h), borders->bottom.color);
	}
	release_clip(r);
}
