/* wv_computed.c - Computing an element's style: every property's computed value, from its parent's and the
   declarations that won the cascade for it, which were parsed when their stylesheets were. Only the properties an
   element declares are visited; the rest keep their initial or inherited values. An element styled by the same
   declarations under a parent of the same style shares the style resolved first. Also the document's fonts and
   its conversion of lengths to pixels, which the cascade is the first to need. */

#include "wv_internal.h"

#define LEN_AUTO {.predefined = true}
#define LEN_PX0 {.units = WV_CSS_UNITS_PX}
#define LEN_PCT0 {.units = WV_CSS_UNITS_PERCENTAGE}
#define LEN_PREDEF(v) {.predefined = true, .predef_value = (v)}
#define BORDER_INITIAL {.width = LEN_PX0, .style = WV_BORDER_STYLE_NONE, .color = {0, 0, 0, 255}}

static const wv_computed initial_style = {
	.inherited =
		{
			.color = {0, 0, 0, 255},
			.font_family = wv_empty,
			.font_weight = 400,
			.font_style = "normal",
			.text_decoration = "none",
			.line_height = WV_LINE_HEIGHT_NORMAL,
			.text_align = WV_TEXT_ALIGN_LEFT,
			.white_space = WV_WHITE_SPACE_NORMAL,
			.visibility = WV_VISIBILITY_VISIBLE,
			.text_transform = WV_TEXT_TRANSFORM_NONE,
			.list_style_type = WV_LIST_STYLE_TYPE_DISC,
			.list_style_position = WV_LIST_STYLE_POSITION_OUTSIDE,
			.list_style_image = wv_empty,
			.list_style_image_baseurl = wv_empty,
			.cursor = "auto",
			.fill = wv_empty,
			.border_collapse = WV_BORDER_COLLAPSE_SEPARATE,
			.caption_side = WV_CAPTION_SIDE_TOP,
		},
	/* An element no rule styles has no font until it is styled; a text node takes its parent's. */
	.font_size = 0,
	.line_height_normal = true,
	.display = WV_DISPLAY_INLINE,
	.position = WV_ELEMENT_POSITION_STATIC,
	.float_side = WV_FLOAT_NONE,
	.clear = WV_CLEAR_NONE,
	.overflow = WV_OVERFLOW_VISIBLE,
	.box_sizing = WV_BOX_SIZING_CONTENT_BOX,
	.vertical_align = WV_VA_BASELINE,
	.width = LEN_AUTO,
	.height = LEN_AUTO,
	/* auto: no minimum, except the automatic minimum of a flex item. */
	.min_width = LEN_AUTO,
	.min_height = LEN_AUTO,
	.max_width = LEN_AUTO,
	.max_height = LEN_AUTO,
	.offsets = {LEN_AUTO, LEN_AUTO, LEN_AUTO, LEN_AUTO},
	.borders = {.left = BORDER_INITIAL, .top = BORDER_INITIAL, .right = BORDER_INITIAL, .bottom = BORDER_INITIAL},
	.bg =
		{
			.image = wv_empty,
			.baseurl = wv_empty,
			.color = {0, 0, 0, 0},
			.attachment = WV_BACKGROUND_ATTACHMENT_SCROLL,
			.position = {LEN_PCT0, LEN_PCT0, LEN_PREDEF(WV_BACKGROUND_SIZE_AUTO), LEN_PREDEF(WV_BACKGROUND_SIZE_AUTO)},
			.repeat = WV_BACKGROUND_REPEAT_REPEAT,
			.clip = WV_BACKGROUND_BOX_BORDER,
			.origin = WV_BACKGROUND_BOX_PADDING,
		},
	.flex_direction = WV_FLEX_DIRECTION_ROW,
	.flex_wrap = WV_FLEX_WRAP_NOWRAP,
	.justify_content = WV_FLEX_JUSTIFY_CONTENT_STRETCH,
	.align_content = WV_FLEX_JUSTIFY_CONTENT_STRETCH,
	.align_items = WV_FLEX_ALIGN_ITEMS_STRETCH,
	.align_self = WV_FLEX_ALIGN_ITEMS_AUTO,
	.justify_items = WV_FLEX_ALIGN_ITEMS_STRETCH,
	.justify_self = WV_FLEX_ALIGN_ITEMS_AUTO,
	.flex_shrink = 1,
	.flex_basis = LEN_AUTO,
	.row_gap = LEN_AUTO,
	.column_gap = LEN_AUTO,
	.grid_template_columns = wv_empty,
	.grid_template_rows = wv_empty,
	.grid_template_areas = wv_empty,
	.grid_auto_columns = wv_empty,
	.grid_auto_rows = wv_empty,
	.grid_row_start = wv_empty,
	.grid_row_end = wv_empty,
	.grid_column_start = wv_empty,
	.grid_column_end = wv_empty,
	.content = wv_empty,
};

const wv_computed* wv_computed_initial(void)
{
	return &initial_style;
}

/* ---- Units and fonts --------------------------------------------------------------------------------------- */

int wv_pt_to_px(float pt)
{
	return wv_round_f(pt * 96.0f / 72.0f);
}

int wv_doc_cvt_units(const wv_document* doc, wv_length* val, int font_size, int size)
{
	if (val->predefined && !val->calc)
	{
		return 0;
	}
	const float viewport_width = (float)doc->client_pos.width;
	const float viewport_height = (float)doc->client_pos.height;
	if (val->calc)
	{
		/* calc() keeps its own percentage and fixed parts and never sets units, so the switch below would read a
		   value that was never stored. Its font- and viewport-relative terms are folded into the fixed part. */
		wv_length_resolve_calc(val, (float)font_size, (float)WV_DEFAULT_FONT_SIZE, viewport_width, viewport_height);
		return wv_length_calc_percent(val, size);
	}

	const float v = wv_length_val(val);
	int ret = 0;
	switch (val->units)
	{
	case WV_CSS_UNITS_PERCENTAGE: return wv_length_calc_percent(val, size);
	case WV_CSS_UNITS_EM: ret = wv_round_f(v * (float)font_size); break;
	case WV_CSS_UNITS_EX: ret = wv_round_f(v * (float)font_size / 2.0f); break;
	case WV_CSS_UNITS_REM: ret = wv_round_f(v * (float)WV_DEFAULT_FONT_SIZE); break;
	case WV_CSS_UNITS_VW: ret = wv_round_f(v * viewport_width / 100.0f); break;
	case WV_CSS_UNITS_VH: ret = wv_round_f(v * viewport_height / 100.0f); break;
	case WV_CSS_UNITS_VMIN:
		ret = wv_round_f(v * (viewport_width < viewport_height ? viewport_width : viewport_height) / 100.0f);
		break;
	case WV_CSS_UNITS_VMAX:
		ret = wv_round_f(v * (viewport_width > viewport_height ? viewport_width : viewport_height) / 100.0f);
		break;
	case WV_CSS_UNITS_PT: ret = wv_pt_to_px(v); break;
	case WV_CSS_UNITS_PC: ret = wv_pt_to_px(v * 12); break;
	case WV_CSS_UNITS_IN: ret = wv_pt_to_px(v * 72); break;
	case WV_CSS_UNITS_CM: ret = wv_pt_to_px(v * 72 / 2.54f); break;
	case WV_CSS_UNITS_MM: ret = wv_pt_to_px(v * 72 / 25.4f); break;
	case WV_CSS_UNITS_NONE:
	case WV_CSS_UNITS_PX:
	case WV_CSS_UNITS_DPI:
	case WV_CSS_UNITS_DPCM: return (int)v;
	}
	wv_length_set(val, (float)ret, WV_CSS_UNITS_PX);
	return ret;
}

int wv_doc_cvt_units_str(const wv_document* doc, const char* str, int font_size, bool* is_percent)
{
	if (!str || !str[0])
	{
		return 0;
	}
	wv_length val = {0};
	wv_length_from_string(&val, str, wv_empty, 0);
	if (is_percent && val.units == WV_CSS_UNITS_PERCENTAGE && !wv_length_is_predefined(&val))
	{
		*is_percent = true;
	}
	return wv_doc_cvt_units(doc, &val, font_size, 0);
}

/* The family list as the host takes it: each family trimmed and unquoted, joined by commas. */
static const char* host_families(dd_arena* a, const char* name)
{
	const wv_strs parts = wv_split_c(a, name, ',');
	wv_sb b;
	wv_sb_init(&b, a);
	for (uint32_t i = 0; i < parts.len; i++)
	{
		const char* family = parts.p[i];
		size_t len = strlen(family);
		if (len >= 2 && (family[0] == '"' || family[0] == '\'') && family[len - 1] == family[0])
		{
			family++;
			len -= 2;
		}
		wv_trim_view(&family, &len);
		if (!len)
		{
			continue;
		}
		if (b.len)
		{
			wv_sb_addc(&b, ',');
		}
		wv_sb_add(&b, family, len);
	}
	return wv_sb_str(&b);
}

static wv_font_item* add_font(wv_document* doc, const char* key, size_t key_len, const char* name, int size, int weight,
                              const char* style, const char* decoration)
{
	dd_arena* a = &doc->arena;
	wv_font_item* fi = dd_arena_alloc(a, sizeof *fi, _Alignof(wv_font_item));
	void** slot = fi ? wv_map_put(&doc->fonts, a, key, key_len) : NULL;
	if (!slot)
	{
		return NULL;
	}

	unsigned decor = 0;
	const wv_strs tokens = wv_split_c(a, decoration, ' ');
	for (uint32_t i = 0; i < tokens.len; i++)
	{
		if (wv_ieq(tokens.p[i], "underline"))
		{
			decor |= WV_FONT_DECORATION_UNDERLINE;
		}
		else if (wv_ieq(tokens.p[i], "line-through"))
		{
			decor |= WV_FONT_DECORATION_LINETHROUGH;
		}
		else if (wv_ieq(tokens.p[i], "overline"))
		{
			decor |= WV_FONT_DECORATION_OVERLINE;
		}
	}

	/* The whole family list goes to the host, which knows which of them this machine has. */
	const char* families = host_families(a, name);
	wv_font_desc desc = {0};
	desc.face = families[0] ? families : WV_DEFAULT_FONT_NAME;
	desc.size = size;
	desc.weight = weight < 100 ? 400 : weight;
	desc.italic = wv_value_index(style, WV_FONT_STYLE_STRINGS, WV_FONT_STYLE_NORMAL) == WV_FONT_STYLE_ITALIC;
	desc.underline = (decor & WV_FONT_DECORATION_UNDERLINE) != 0;
	desc.strikeout = (decor & WV_FONT_DECORATION_LINETHROUGH) != 0;

	wv_font_metrics m = {0};
	const wv_host* host = wv_current_host();
	fi->font = host && host->create_font ? host->create_font(host->ctx, &desc, &m) : 0;
	fi->metrics = m;
	fi->metrics.draw_spaces = true;
	*slot = fi;
	return fi;
}

wv_font wv_doc_get_font(wv_document* doc, const char* name, int size, int weight, const char* style,
                        const char* decoration, wv_font_metrics* fm)
{
	if (!name || !name[0] || wv_ieq(name, "inherit"))
	{
		name = WV_DEFAULT_FONT_NAME;
	}
	if (!size)
	{
		size = WV_DEFAULT_FONT_SIZE;
	}

	char buffer[256];
	const char* key = buffer;
	int n = snprintf(buffer, sizeof buffer, "%s:%d:%d:%s:%s", name, size, weight, style, decoration);
	if (n < 0)
	{
		return 0;
	}
	if ((size_t)n >= sizeof buffer)
	{
		key = wv_printf(&doc->arena, "%s:%d:%d:%s:%s", name, size, weight, style, decoration);
		n = (int)strlen(key);
	}

	void** found = wv_map_find(&doc->fonts, key, (size_t)n);
	const wv_font_item* fi = found ? (const wv_font_item*)*found : NULL;
	if (!fi)
	{
		fi = add_font(doc, key, (size_t)n, name, size, weight, style, decoration);
	}
	if (!fi)
	{
		return 0;
	}
	if (fm)
	{
		*fm = fi->metrics;
	}
	return fi->font;
}

void wv_doc_destroy_fonts(wv_document* doc)
{
	const wv_host* host = wv_current_host();
	for (uint32_t i = 0; i < doc->fonts.cap; i++)
	{
		const wv_font_item* fi = doc->fonts.slots[i].key ? doc->fonts.slots[i].value : NULL;
		if (fi && fi->font && host && host->destroy_font)
		{
			host->destroy_font(host->ctx, fi->font);
		}
	}
	wv_map_clear(&doc->fonts);
}

/* ---- Comparing styles -------------------------------------------------------------------------------------- */

static bool margins_eq(const wv_css_margins* x, const wv_css_margins* y)
{
	return wv_length_eq(&x->left, &y->left) && wv_length_eq(&x->right, &y->right) && wv_length_eq(&x->top, &y->top) &&
	       wv_length_eq(&x->bottom, &y->bottom);
}

static bool offsets_eq(const wv_css_offsets* x, const wv_css_offsets* y)
{
	return wv_length_eq(&x->left, &y->left) && wv_length_eq(&x->right, &y->right) && wv_length_eq(&x->top, &y->top) &&
	       wv_length_eq(&x->bottom, &y->bottom);
}

static bool border_widths_eq(const wv_borders* x, const wv_borders* y)
{
	return wv_length_eq(&x->left.width, &y->left.width) && wv_length_eq(&x->right.width, &y->right.width) &&
	       wv_length_eq(&x->top.width, &y->top.width) && wv_length_eq(&x->bottom.width, &y->bottom.width);
}

wv_style_change wv_compare_styles(const wv_computed* before, const wv_computed* after, bool* fonts)
{
	*fonts = false;
	if (before == after)
	{
		return WV_CHANGE_NONE;
	}

	const wv_inherited* a = &before->inherited;
	const wv_inherited* b = &after->inherited;
	if (before->display != after->display || !wv_eq(before->content, after->content) ||
	    a->list_style_type != b->list_style_type || a->list_style_position != b->list_style_position ||
	    !wv_eq(a->list_style_image, b->list_style_image) || a->white_space != b->white_space ||
	    a->text_transform != b->text_transform || a->caption_side != b->caption_side)
	{
		return WV_CHANGE_BOXES;
	}

	*fonts = before->font != after->font || before->font_size != after->font_size;

	const bool same_layout =
		before->line_height == after->line_height && before->line_height_normal == after->line_height_normal &&
		a->text_align == b->text_align && wv_length_eq(&a->text_indent, &b->text_indent) &&
		a->border_collapse == b->border_collapse && wv_length_eq(&a->border_spacing_x, &b->border_spacing_x) &&
		wv_length_eq(&a->border_spacing_y, &b->border_spacing_y) && before->grid_container == after->grid_container &&
		before->flow_root == after->flow_root && before->position == after->position &&
		before->float_side == after->float_side && before->clear == after->clear &&
		before->overflow == after->overflow && before->box_sizing == after->box_sizing &&
		before->vertical_align == after->vertical_align && wv_length_eq(&before->width, &after->width) &&
		wv_length_eq(&before->height, &after->height) && wv_length_eq(&before->min_width, &after->min_width) &&
		wv_length_eq(&before->min_height, &after->min_height) && wv_length_eq(&before->max_width, &after->max_width) &&
		wv_length_eq(&before->max_height, &after->max_height) && offsets_eq(&before->offsets, &after->offsets) &&
		margins_eq(&before->margins, &after->margins) && margins_eq(&before->padding, &after->padding) &&
		border_widths_eq(&before->borders, &after->borders) && before->flex_direction == after->flex_direction &&
		before->flex_wrap == after->flex_wrap && before->justify_content == after->justify_content &&
		before->align_content == after->align_content && before->align_items == after->align_items &&
		before->align_self == after->align_self && before->flex_grow == after->flex_grow &&
		before->flex_shrink == after->flex_shrink && wv_length_eq(&before->flex_basis, &after->flex_basis) &&
		before->order == after->order && before->justify_items == after->justify_items &&
		before->justify_self == after->justify_self && wv_length_eq(&before->row_gap, &after->row_gap) &&
		wv_length_eq(&before->column_gap, &after->column_gap) &&
		wv_eq(before->grid_template_columns, after->grid_template_columns) &&
		wv_eq(before->grid_template_rows, after->grid_template_rows) &&
		wv_eq(before->grid_template_areas, after->grid_template_areas) &&
		wv_eq(before->grid_auto_columns, after->grid_auto_columns) &&
		wv_eq(before->grid_auto_rows, after->grid_auto_rows) && wv_eq(before->grid_row_start, after->grid_row_start) &&
		wv_eq(before->grid_row_end, after->grid_row_end) &&
		wv_eq(before->grid_column_start, after->grid_column_start) &&
		wv_eq(before->grid_column_end, after->grid_column_end) && before->border_spacing_x == after->border_spacing_x &&
		before->border_spacing_y == after->border_spacing_y;
	return same_layout ? WV_CHANGE_PAINT : WV_CHANGE_LAYOUT;
}

/* ---- The styles of boxes no element generates -------------------------------------------------------------- */

/* Keys beside the displays. */
enum
{
	TABLE_WRAPPER_KEY = -1,
	TABLE_BOX_KEY = -2,
};

typedef struct anonymous_key
{
	const wv_computed* parent;
	intptr_t kind;
} anonymous_key;

static void** anonymous_slot(wv_document* doc, const wv_computed* parent, int kind)
{
	anonymous_key key;
	memset(&key, 0, sizeof key);
	key.parent = parent;
	key.kind = kind;
	return wv_map_put(&doc->anonymous_styles, &doc->styles, &key, sizeof key);
}

static wv_computed* new_style(wv_document* doc, const wv_computed* from)
{
	wv_computed* cs = dd_arena_alloc(&doc->styles, sizeof *cs, _Alignof(wv_computed));
	if (cs)
	{
		*cs = *from;
	}
	return cs;
}

const wv_computed* wv_anonymous_style(wv_document* doc, const wv_computed* parent, wv_style_display display)
{
	void** slot = anonymous_slot(doc, parent, (int)display);
	if (!slot)
	{
		return parent;
	}
	if (*slot)
	{
		return *slot;
	}

	wv_computed* cs = new_style(doc, &initial_style);
	if (!cs)
	{
		return parent;
	}
	cs->inherited = parent->inherited;
	cs->custom = parent->custom;
	cs->font_size = parent->font_size;
	cs->font = parent->font;
	cs->font_metrics = parent->font_metrics;
	cs->line_height = parent->line_height;
	cs->line_height_normal = parent->line_height_normal;
	cs->display = display;
	cs->borders.left.color = cs->inherited.color;
	cs->borders.right.color = cs->inherited.color;
	cs->borders.top.color = cs->inherited.color;
	cs->borders.bottom.color = cs->inherited.color;
	*slot = cs;
	return cs;
}

const wv_computed* wv_table_wrapper_style(wv_document* doc, const wv_computed* table)
{
	void** slot = anonymous_slot(doc, table, TABLE_WRAPPER_KEY);
	if (slot && *slot)
	{
		return *slot;
	}
	wv_computed* cs = slot ? new_style(doc, wv_anonymous_style(doc, table, WV_DISPLAY_BLOCK)) : NULL;
	if (!cs)
	{
		return table;
	}
	cs->margins = table->margins;
	cs->float_side = table->float_side;
	cs->clear = table->clear;
	cs->position = table->position;
	cs->offsets = table->offsets;
	cs->z_index = table->z_index;
	/* wv_anonymous_style may have grown the map: find the place again. */
	slot = anonymous_slot(doc, table, TABLE_WRAPPER_KEY);
	if (slot)
	{
		*slot = cs;
	}
	return cs;
}

const wv_computed* wv_table_box_style(wv_document* doc, const wv_computed* table)
{
	void** slot = anonymous_slot(doc, table, TABLE_BOX_KEY);
	if (slot && *slot)
	{
		return *slot;
	}
	wv_computed* cs = slot ? new_style(doc, table) : NULL;
	if (!cs)
	{
		return table;
	}
	cs->margins = initial_style.margins;
	cs->float_side = WV_FLOAT_NONE;
	cs->clear = WV_CLEAR_NONE;
	cs->position = WV_ELEMENT_POSITION_STATIC;
	cs->offsets = initial_style.offsets;
	cs->z_index = 0;
	*slot = cs;
	return cs;
}

/* ---- Computing a style ------------------------------------------------------------------------------------- */

static int font_weight_of(const wv_value* value, int parent)
{
	if (value->type == WV_VALUE_NUMBER)
	{
		return wv_clamp(wv_px_d((double)value->number), 1, 1000);
	}
	/* Relative to the parent's weight, as CSS Fonts 4 tabulates them. */
	if (value->type == WV_VALUE_KEYWORD && value->keyword == 0)
	{
		return parent < 350 ? 400 : parent < 550 ? 700 : 900;
	}
	if (value->type == WV_VALUE_KEYWORD && value->keyword == 1)
	{
		return parent < 550 ? 100 : parent < 750 ? 400 : 700;
	}
	return parent;
}

/* "left top", "50% 2em", "center": the position of a background image, which defaults to the top left. */
static void parse_background_position(dd_arena* a, const char* text, wv_css_position* position)
{
	const wv_strs parts = wv_split_s(a, text, " \t");
	if (!parts.len)
	{
		wv_length_set(&position->x, 0, WV_CSS_UNITS_PERCENTAGE);
		wv_length_set(&position->y, 0, WV_CSS_UNITS_PERCENTAGE);
		return;
	}
	if (parts.len == 1)
	{
		const char* p0 = parts.p[0];
		if (wv_value_in_list(p0, "top;bottom;center") && !wv_value_in_list(p0, "left;right"))
		{
			wv_length_from_string(&position->y, p0, "top;bottom;center", 0);
			wv_length_set(&position->x, 50, WV_CSS_UNITS_PERCENTAGE);
		}
		else
		{
			wv_length_from_string(&position->x, p0, "left;right;center", 0);
			wv_length_set(&position->y, 50, WV_CSS_UNITS_PERCENTAGE);
		}
		if (wv_value_in_list(p0, "center"))
		{
			wv_length_from_string(&position->x, p0, "left;right;center", 0);
		}
	}
	else
	{
		const bool swapped = wv_value_in_list(parts.p[0], "top;bottom") ||
		                     (!wv_value_in_list(parts.p[0], "left;right") &&
		                      wv_value_in_list(parts.p[1], "left;right"));
		wv_length_from_string(&position->x, swapped ? parts.p[1] : parts.p[0], "left;right;center", 0);
		wv_length_from_string(&position->y, swapped ? parts.p[0] : parts.p[1], "top;bottom;center", 0);
	}
	wv_length* axes[2] = {&position->x, &position->y};
	for (int i = 0; i < 2; i++)
	{
		if (!wv_length_is_predefined(axes[i]))
		{
			continue;
		}
		switch (wv_length_predef(axes[i]))
		{
		case 0: wv_length_set(axes[i], 0, WV_CSS_UNITS_PERCENTAGE); break;
		case 1: wv_length_set(axes[i], 100, WV_CSS_UNITS_PERCENTAGE); break;
		default: wv_length_set(axes[i], 50, WV_CSS_UNITS_PERCENTAGE); break;
		}
	}
}

/* The first image a list of background layers names by URL. */
static const char* first_url(dd_arena* a, const char* text)
{
	const char* url = strstr(text, "url(");
	return url ? wv_css_parse_url(a, url) : wv_empty;
}

static void parse_background_size(dd_arena* a, const char* text, wv_css_position* position)
{
	const wv_strs parts = wv_split_s(a, text, " \t");
	if (!parts.len)
	{
		wv_length_set_predef(&position->width, WV_BACKGROUND_SIZE_AUTO);
		wv_length_set_predef(&position->height, WV_BACKGROUND_SIZE_AUTO);
		return;
	}
	wv_length_from_string(&position->width, parts.p[0], WV_BACKGROUND_SIZE_STRINGS, 0);
	if (parts.len > 1)
	{
		wv_length_from_string(&position->height, parts.p[1], WV_BACKGROUND_SIZE_STRINGS, 0);
	}
	else
	{
		wv_length_set_predef(&position->height, WV_BACKGROUND_SIZE_AUTO);
	}
}

/* clang-format off */
static const int font_size_table[8][7] = {
	{9, 9, 9, 9, 11, 14, 18},
	{9, 9, 9, 10, 12, 15, 20},
	{9, 9, 9, 11, 13, 17, 22},
	{9, 9, 10, 12, 14, 18, 24},
	{9, 9, 10, 13, 16, 20, 26},
	{9, 9, 11, 14, 17, 21, 28},
	{9, 10, 12, 15, 17, 23, 30},
	{9, 10, 13, 16, 18, 24, 32},
};
/* clang-format on */

/* The font size a declared value gives, from the parent's and the document's default. inherit, and anything this
   engine cannot read, keep the parent's. */
static int font_size_of(const wv_value* value, int parent, int default_size, const wv_document* doc)
{
	if (!value || (value->type != WV_VALUE_LENGTH && value->type != WV_VALUE_INITIAL))
	{
		return parent;
	}
	wv_length size = value->length;
	if (value->type == WV_VALUE_INITIAL)
	{
		size = wv_length_predef_of(WV_FONT_SIZE_MEDIUM);
	}
	if (size.calc)
	{
		/* em and percentages in a font size are the parent's. */
		return wv_max(1, wv_doc_cvt_units(doc, &size, parent, parent));
	}
	if (wv_length_is_predefined(&size))
	{
		const int predef = wv_length_predef(&size);
		/* The relative keywords scale the parent's size by the 1.2 ratio between neighbouring absolute keywords,
		   not the document default. */
		if (predef == WV_FONT_SIZE_SMALLER)
		{
			return wv_max(1, wv_round_d(parent / 1.2));
		}
		if (predef == WV_FONT_SIZE_LARGER)
		{
			return wv_round_d(parent * 1.2);
		}
		const int row = default_size - 9;
		if (row >= 0 && row <= 7)
		{
			return predef >= WV_FONT_SIZE_XX_SMALL && predef <= WV_FONT_SIZE_XX_LARGE ? font_size_table[row][predef]
			                                                                          : default_size;
		}
		switch (predef)
		{
		case WV_FONT_SIZE_XX_SMALL: return default_size * 3 / 5;
		case WV_FONT_SIZE_X_SMALL: return default_size * 3 / 4;
		case WV_FONT_SIZE_SMALL: return default_size * 8 / 9;
		case WV_FONT_SIZE_LARGE: return default_size * 6 / 5;
		case WV_FONT_SIZE_X_LARGE: return default_size * 3 / 2;
		case WV_FONT_SIZE_XX_LARGE: return default_size * 2;
		default: return default_size;
		}
	}
	if (size.units == WV_CSS_UNITS_PERCENTAGE)
	{
		return wv_length_calc_percent(&size, parent);
	}
	if (size.units == WV_CSS_UNITS_NONE)
	{
		return parent;
	}
	return wv_doc_cvt_units(doc, &size, parent, 0);
}

typedef struct eval_ctx
{
	wv_document* doc;
	const wv_declared* declared;
	wv_computed* cs;
	const wv_computed* parent;
	int font_size;
	bool border_color_set[4];
	bool display_declared;
	wv_background* mask;
} eval_ctx;

static wv_length resolve(const eval_ctx* ctx, wv_length length)
{
	wv_doc_cvt_units(ctx->doc, &length, ctx->font_size, 0);
	return length;
}

static int keyword_of(const wv_value* v, int fallback)
{
	return v->type == WV_VALUE_KEYWORD && v->keyword >= 0 ? v->keyword : fallback;
}

/* A property this element owns: inherit takes the parent's (the initial value at the root), initial and unset
   keep the initial value, and anything else is the value given. */
#define OWN(field, value)                                                                                              \
	do                                                                                                                 \
	{                                                                                                                  \
		if (inherit)                                                                                                   \
		{                                                                                                              \
			cs->field = parent ? parent->field : initial_style.field;                                                  \
		}                                                                                                              \
		else if (!initial && !unset)                                                                                   \
		{                                                                                                              \
			cs->field = (value);                                                                                       \
		}                                                                                                              \
	} while (0)
#define OWN_KEYWORD(field, type, fallback) OWN(field, (type)keyword_of(v, (fallback)))

static void own_length(const eval_ctx* ctx, wv_length* field, const wv_length* parent_value, const wv_value* v)
{
	if (v->type == WV_VALUE_INHERIT)
	{
		if (ctx->parent)
		{
			*field = *parent_value;
		}
	}
	else if (v->type == WV_VALUE_LENGTH)
	{
		*field = resolve(ctx, v->length);
	}
}

/* The parent's field, or the element's own where it has no parent. */
#define FROM_PARENT(field) (parent ? &parent->field : &cs->field)
#define OWN_LENGTH(field) own_length(ctx, &cs->field, FROM_PARENT(field), v)
/* inherit keeps a corner's own: the radius is not read from the parent. */
#define OWN_RADIUS(field) own_length(ctx, &cs->borders.radius.field, &cs->borders.radius.field, v)

static void border_style(const eval_ctx* ctx, wv_border* side, const wv_border* parent_side, const wv_value* v)
{
	const wv_value_kind kind = v->type;
	if (kind == WV_VALUE_INHERIT && ctx->parent)
	{
		side->style = parent_side->style;
	}
	else if (kind != WV_VALUE_INITIAL && kind != WV_VALUE_UNSET)
	{
		side->style = (wv_border_style)keyword_of(v, WV_BORDER_STYLE_NONE);
	}
}

static void apply_mask(eval_ctx* ctx, wv_prop id, const wv_value* v, const char* text)
{
	if (v->type != WV_VALUE_TEXT && v->type != WV_VALUE_KEYWORD)
	{
		return;
	}
	if (!ctx->mask)
	{
		ctx->mask = dd_arena_alloc(&ctx->doc->styles, sizeof *ctx->mask, _Alignof(wv_background));
		if (!ctx->mask)
		{
			return;
		}
		*ctx->mask = initial_style.bg;
	}
	wv_background* mask = ctx->mask;
	dd_arena* a = &ctx->doc->styles;
	if (id == WV_PROP_POTATO_MASK_BASEURL)
	{
		mask->baseurl = text;
	}
	else if (id == WV_PROP_POTATO_MASK_IMAGE)
	{
		mask->image = first_url(a, text);
	}
	else if (id == WV_PROP_POTATO_MASK_REPEAT)
	{
		mask->repeat = (wv_background_repeat)keyword_of(v, WV_BACKGROUND_REPEAT_REPEAT);
	}
	else if (id == WV_PROP_POTATO_MASK_POSITION)
	{
		parse_background_position(a, text, &mask->position);
		wv_doc_cvt_units(ctx->doc, &mask->position.x, ctx->font_size, 0);
		wv_doc_cvt_units(ctx->doc, &mask->position.y, ctx->font_size, 0);
	}
	else
	{
		parse_background_size(a, text, &mask->position);
		wv_doc_cvt_units(ctx->doc, &mask->position.width, ctx->font_size, 0);
		wv_doc_cvt_units(ctx->doc, &mask->position.height, ctx->font_size, 0);
	}
}

static void apply_property(eval_ctx* ctx, wv_prop id, const wv_value* v, const char* text)
{
	wv_computed* cs = ctx->cs;
	wv_inherited* inherited = &cs->inherited;
	const wv_computed* parent = ctx->parent;
	dd_arena* a = &ctx->doc->styles;
	const wv_value_kind kind = v->type;
	const bool initial = kind == WV_VALUE_INITIAL;
	const bool inherit = kind == WV_VALUE_INHERIT;
	const bool unset = kind == WV_VALUE_UNSET;

	switch (id)
	{
	case WV_PROP_COLOR:
		if (initial)
		{
			inherited->color = ctx->doc->def_color;
		}
		else if (kind == WV_VALUE_COLOR)
		{
			inherited->color = v->color;
		}
		break;
	case WV_PROP_FONT_FAMILY:
		if (initial)
		{
			inherited->font_family = wv_empty;
		}
		else if (kind == WV_VALUE_TEXT)
		{
			inherited->font_family = text;
		}
		break;
	case WV_PROP_FONT_WEIGHT: inherited->font_weight = initial ? 400 : font_weight_of(v, inherited->font_weight); break;
	case WV_PROP_FONT_STYLE:
		if (initial)
		{
			inherited->font_style = "normal";
		}
		else if (kind == WV_VALUE_KEYWORD)
		{
			inherited->font_style = v->keyword == 1 ? "italic" : "normal";
		}
		break;
	case WV_PROP_TEXT_DECORATION:
		if (initial)
		{
			inherited->text_decoration = "none";
		}
		else if (kind == WV_VALUE_TEXT)
		{
			inherited->text_decoration = text;
		}
		break;
	case WV_PROP_LINE_HEIGHT:
		if (initial || (kind == WV_VALUE_LENGTH && wv_length_is_predefined(&v->length)))
		{
			inherited->line_height = WV_LINE_HEIGHT_NORMAL;
		}
		else if (kind == WV_VALUE_LENGTH && !v->length.calc && v->length.units == WV_CSS_UNITS_NONE)
		{
			inherited->line_height = WV_LINE_HEIGHT_NUMBER;
			inherited->line_height_value = wv_length_val(&v->length);
		}
		else if (kind == WV_VALUE_LENGTH)
		{
			wv_length length = v->length;
			inherited->line_height = WV_LINE_HEIGHT_PIXELS;
			inherited->line_height_value = (float)wv_doc_cvt_units(ctx->doc, &length, ctx->font_size, ctx->font_size);
		}
		break;
	case WV_PROP_TEXT_ALIGN:
		inherited->text_align = initial ? WV_TEXT_ALIGN_LEFT : (wv_text_align)keyword_of(v, (int)inherited->text_align);
		break;
	case WV_PROP_WHITE_SPACE:
		inherited->white_space = initial ? WV_WHITE_SPACE_NORMAL
		                                 : (wv_white_space)keyword_of(v, (int)inherited->white_space);
		break;
	case WV_PROP_VISIBILITY:
		inherited->visibility = initial ? WV_VISIBILITY_VISIBLE
		                                : (wv_visibility)keyword_of(v, (int)inherited->visibility);
		break;
	case WV_PROP_TEXT_TRANSFORM:
		inherited->text_transform = initial ? WV_TEXT_TRANSFORM_NONE
		                                    : (wv_text_transform)keyword_of(v, (int)inherited->text_transform);
		break;
	case WV_PROP_LIST_STYLE_TYPE:
		inherited->list_style_type = initial ? WV_LIST_STYLE_TYPE_DISC
		                                     : (wv_list_style_type)keyword_of(v, (int)inherited->list_style_type);
		break;
	case WV_PROP_LIST_STYLE_POSITION:
		inherited->list_style_position = initial
		                                     ? WV_LIST_STYLE_POSITION_OUTSIDE
		                                     : (wv_list_style_position)keyword_of(v,
		                                                                          (int)inherited->list_style_position);
		break;
	case WV_PROP_LIST_STYLE_IMAGE:
		if (!inherit && !unset)
		{
			inherited->list_style_image = initial || wv_ieq(text, "none") ? wv_empty : text;
		}
		break;
	case WV_PROP_LIST_STYLE_IMAGE_BASEURL:
		if (kind == WV_VALUE_TEXT)
		{
			inherited->list_style_image_baseurl = text;
		}
		break;
	case WV_PROP_FILL:
		if (initial)
		{
			inherited->fill = wv_empty;
		}
		else if (kind == WV_VALUE_TEXT)
		{
			inherited->fill = text;
		}
		break;
	case WV_PROP_CURSOR:
		if (initial)
		{
			inherited->cursor = "auto";
		}
		else if (kind == WV_VALUE_TEXT)
		{
			inherited->cursor = text;
		}
		break;
	case WV_PROP_TEXT_INDENT:
		if (initial)
		{
			wv_length_from_string(&inherited->text_indent, "0", "0", 0);
		}
		else if (kind == WV_VALUE_LENGTH)
		{
			inherited->text_indent = resolve(ctx, v->length);
		}
		break;
	case WV_PROP_BORDER_COLLAPSE:
		inherited->border_collapse = initial ? WV_BORDER_COLLAPSE_SEPARATE
		                                     : (wv_border_collapse)keyword_of(v, (int)inherited->border_collapse);
		break;
	case WV_PROP_CAPTION_SIDE:
		inherited->caption_side = initial ? WV_CAPTION_SIDE_TOP
		                                  : (wv_caption_side)keyword_of(v, (int)inherited->caption_side);
		break;
	case WV_PROP_POTATO_BORDER_SPACING_X:
		if (initial)
		{
			wv_length_set(&inherited->border_spacing_x, 0, WV_CSS_UNITS_PX);
		}
		else if (kind == WV_VALUE_LENGTH)
		{
			inherited->border_spacing_x = resolve(ctx, v->length);
		}
		break;
	case WV_PROP_POTATO_BORDER_SPACING_Y:
		if (initial)
		{
			wv_length_set(&inherited->border_spacing_y, 0, WV_CSS_UNITS_PX);
		}
		else if (kind == WV_VALUE_LENGTH)
		{
			inherited->border_spacing_y = resolve(ctx, v->length);
		}
		break;
	case WV_PROP_DISPLAY:
		ctx->display_declared = true;
		if (inherit && parent)
		{
			cs->display = parent->display;
			cs->grid_container = parent->grid_container;
			cs->flow_root = parent->flow_root;
		}
		else if (kind == WV_VALUE_KEYWORD)
		{
			switch (v->keyword)
			{
			case WV_CSS_DISPLAY_GRID:
				cs->display = WV_DISPLAY_BLOCK;
				cs->grid_container = true;
				break;
			case WV_CSS_DISPLAY_INLINE_GRID:
				cs->display = WV_DISPLAY_INLINE_BLOCK;
				cs->grid_container = true;
				break;
			case WV_CSS_DISPLAY_FLOW_ROOT:
				cs->display = WV_DISPLAY_BLOCK;
				cs->flow_root = true;
				break;
			case WV_CSS_DISPLAY_CONTENTS: cs->display = WV_DISPLAY_CONTENTS; break;
			default: cs->display = v->keyword >= 0 ? (wv_style_display)v->keyword : WV_DISPLAY_INLINE; break;
			}
		}
		break;
	case WV_PROP_POSITION: OWN_KEYWORD(position, wv_element_position, WV_ELEMENT_POSITION_STATIC); break;
	case WV_PROP_FLOAT: OWN_KEYWORD(float_side, wv_element_float, WV_FLOAT_NONE); break;
	case WV_PROP_CLEAR: OWN_KEYWORD(clear, wv_element_clear, WV_CLEAR_NONE); break;
	case WV_PROP_OVERFLOW: OWN_KEYWORD(overflow, wv_overflow, WV_OVERFLOW_VISIBLE); break;
	case WV_PROP_BOX_SIZING: OWN_KEYWORD(box_sizing, wv_box_sizing, WV_BOX_SIZING_CONTENT_BOX); break;
	case WV_PROP_VERTICAL_ALIGN: OWN_KEYWORD(vertical_align, wv_vertical_align, WV_VA_BASELINE); break;
	case WV_PROP_Z_INDEX: OWN(z_index, kind == WV_VALUE_NUMBER ? v->keyword : 0); break;
	case WV_PROP_WIDTH: OWN_LENGTH(width); break;
	case WV_PROP_HEIGHT: OWN_LENGTH(height); break;
	case WV_PROP_MIN_WIDTH: OWN_LENGTH(min_width); break;
	case WV_PROP_MIN_HEIGHT: OWN_LENGTH(min_height); break;
	case WV_PROP_MAX_WIDTH: OWN_LENGTH(max_width); break;
	case WV_PROP_MAX_HEIGHT: OWN_LENGTH(max_height); break;
	case WV_PROP_LEFT: OWN_LENGTH(offsets.left); break;
	case WV_PROP_RIGHT: OWN_LENGTH(offsets.right); break;
	case WV_PROP_TOP: OWN_LENGTH(offsets.top); break;
	case WV_PROP_BOTTOM: OWN_LENGTH(offsets.bottom); break;
	case WV_PROP_MARGIN_LEFT: OWN_LENGTH(margins.left); break;
	case WV_PROP_MARGIN_RIGHT: OWN_LENGTH(margins.right); break;
	case WV_PROP_MARGIN_TOP: OWN_LENGTH(margins.top); break;
	case WV_PROP_MARGIN_BOTTOM: OWN_LENGTH(margins.bottom); break;
	case WV_PROP_PADDING_LEFT: OWN_LENGTH(padding.left); break;
	case WV_PROP_PADDING_RIGHT: OWN_LENGTH(padding.right); break;
	case WV_PROP_PADDING_TOP: OWN_LENGTH(padding.top); break;
	case WV_PROP_PADDING_BOTTOM: OWN_LENGTH(padding.bottom); break;
	case WV_PROP_BORDER_LEFT_WIDTH: OWN_LENGTH(borders.left.width); break;
	case WV_PROP_BORDER_RIGHT_WIDTH: OWN_LENGTH(borders.right.width); break;
	case WV_PROP_BORDER_TOP_WIDTH: OWN_LENGTH(borders.top.width); break;
	case WV_PROP_BORDER_BOTTOM_WIDTH: OWN_LENGTH(borders.bottom.width); break;
	case WV_PROP_BORDER_LEFT_STYLE: border_style(ctx, &cs->borders.left, FROM_PARENT(borders.left), v); break;
	case WV_PROP_BORDER_RIGHT_STYLE: border_style(ctx, &cs->borders.right, FROM_PARENT(borders.right), v); break;
	case WV_PROP_BORDER_TOP_STYLE: border_style(ctx, &cs->borders.top, FROM_PARENT(borders.top), v); break;
	case WV_PROP_BORDER_BOTTOM_STYLE: border_style(ctx, &cs->borders.bottom, FROM_PARENT(borders.bottom), v); break;
	case WV_PROP_BORDER_LEFT_COLOR:
	case WV_PROP_BORDER_RIGHT_COLOR:
	case WV_PROP_BORDER_TOP_COLOR:
	case WV_PROP_BORDER_BOTTOM_COLOR:
	{
		const int side = id == WV_PROP_BORDER_LEFT_COLOR    ? 0
		                 : id == WV_PROP_BORDER_RIGHT_COLOR ? 1
		                 : id == WV_PROP_BORDER_TOP_COLOR   ? 2
		                                                    : 3;
		wv_border* const sides[] = {&cs->borders.left, &cs->borders.right, &cs->borders.top, &cs->borders.bottom};
		if (inherit && parent)
		{
			const wv_border* const parent_sides[] = {&parent->borders.left, &parent->borders.right,
			                                         &parent->borders.top, &parent->borders.bottom};
			sides[side]->color = parent_sides[side]->color;
			ctx->border_color_set[side] = true;
		}
		else if (kind == WV_VALUE_COLOR)
		{
			sides[side]->color = v->color;
			ctx->border_color_set[side] = true;
		}
		break;
	}
	case WV_PROP_BORDER_TOP_LEFT_RADIUS_X: OWN_RADIUS(top_left_x); break;
	case WV_PROP_BORDER_TOP_LEFT_RADIUS_Y: OWN_RADIUS(top_left_y); break;
	case WV_PROP_BORDER_TOP_RIGHT_RADIUS_X: OWN_RADIUS(top_right_x); break;
	case WV_PROP_BORDER_TOP_RIGHT_RADIUS_Y: OWN_RADIUS(top_right_y); break;
	case WV_PROP_BORDER_BOTTOM_RIGHT_RADIUS_X: OWN_RADIUS(bottom_right_x); break;
	case WV_PROP_BORDER_BOTTOM_RIGHT_RADIUS_Y: OWN_RADIUS(bottom_right_y); break;
	case WV_PROP_BORDER_BOTTOM_LEFT_RADIUS_X: OWN_RADIUS(bottom_left_x); break;
	case WV_PROP_BORDER_BOTTOM_LEFT_RADIUS_Y: OWN_RADIUS(bottom_left_y); break;
	case WV_PROP_BACKGROUND_COLOR:
		if (inherit)
		{
			cs->bg.color = parent ? parent->bg.color : cs->bg.color;
		}
		else if (kind == WV_VALUE_COLOR)
		{
			cs->bg.color = v->color;
		}
		else if (kind == WV_VALUE_KEYWORD)
		{
			cs->bg.color = cs->inherited.color;
		}
		break;
	case WV_PROP_BACKGROUND_IMAGE:
		if (inherit)
		{
			cs->bg.image = parent ? parent->bg.image : wv_empty;
			cs->bg.gradient = parent ? parent->bg.gradient : NULL;
		}
		else if (kind == WV_VALUE_TEXT)
		{
			cs->bg.image = first_url(a, text);
			cs->bg.gradient = wv_gradient_parse(ctx->doc, text, cs->inherited.color, ctx->font_size);
		}
		break;
	case WV_PROP_BACKGROUND_IMAGE_BASEURL:
		if (kind == WV_VALUE_TEXT)
		{
			cs->bg.baseurl = text;
		}
		break;
	case WV_PROP_BACKGROUND_POSITION:
		if (inherit && parent)
		{
			cs->bg.position.x = parent->bg.position.x;
			cs->bg.position.y = parent->bg.position.y;
		}
		else if (kind == WV_VALUE_TEXT)
		{
			parse_background_position(a, text, &cs->bg.position);
			wv_doc_cvt_units(ctx->doc, &cs->bg.position.x, ctx->font_size, 0);
			wv_doc_cvt_units(ctx->doc, &cs->bg.position.y, ctx->font_size, 0);
		}
		break;
	case WV_PROP_BACKGROUND_SIZE:
		if (inherit && parent)
		{
			cs->bg.position.width = parent->bg.position.width;
			cs->bg.position.height = parent->bg.position.height;
		}
		else if (kind == WV_VALUE_TEXT)
		{
			parse_background_size(a, text, &cs->bg.position);
			wv_doc_cvt_units(ctx->doc, &cs->bg.position.width, ctx->font_size, 0);
			wv_doc_cvt_units(ctx->doc, &cs->bg.position.height, ctx->font_size, 0);
		}
		break;
	case WV_PROP_BACKGROUND_REPEAT:
		if (inherit && parent)
		{
			cs->bg.repeat = parent->bg.repeat;
		}
		else if (!initial && !unset)
		{
			cs->bg.repeat = (wv_background_repeat)keyword_of(v, WV_BACKGROUND_REPEAT_REPEAT);
		}
		break;
	case WV_PROP_BACKGROUND_ATTACHMENT:
		if (inherit && parent)
		{
			cs->bg.attachment = parent->bg.attachment;
		}
		else if (!initial && !unset)
		{
			cs->bg.attachment = (wv_background_attachment)keyword_of(v, WV_BACKGROUND_ATTACHMENT_SCROLL);
		}
		break;
	case WV_PROP_BACKGROUND_CLIP:
		if (inherit && parent)
		{
			cs->bg.clip = parent->bg.clip;
		}
		else if (!initial && !unset)
		{
			cs->bg.clip = (wv_background_box)keyword_of(v, WV_BACKGROUND_BOX_BORDER);
		}
		break;
	case WV_PROP_BACKGROUND_ORIGIN:
		if (inherit && parent)
		{
			cs->bg.origin = parent->bg.origin;
		}
		else if (!initial && !unset)
		{
			cs->bg.origin = (wv_background_box)keyword_of(v, WV_BACKGROUND_BOX_PADDING);
		}
		break;
	case WV_PROP_POTATO_MASK_BASEURL:
	case WV_PROP_POTATO_MASK_IMAGE:
	case WV_PROP_POTATO_MASK_POSITION:
	case WV_PROP_POTATO_MASK_REPEAT:
	case WV_PROP_POTATO_MASK_SIZE: apply_mask(ctx, id, v, text); break;
	case WV_PROP_FLEX_DIRECTION: OWN_KEYWORD(flex_direction, wv_flex_direction, WV_FLEX_DIRECTION_ROW); break;
	case WV_PROP_FLEX_WRAP: OWN_KEYWORD(flex_wrap, wv_flex_wrap, WV_FLEX_WRAP_NOWRAP); break;
	case WV_PROP_JUSTIFY_CONTENT:
		OWN_KEYWORD(justify_content, wv_flex_justify_content, WV_FLEX_JUSTIFY_CONTENT_STRETCH);
		break;
	case WV_PROP_ALIGN_CONTENT:
		OWN_KEYWORD(align_content, wv_flex_justify_content, WV_FLEX_JUSTIFY_CONTENT_STRETCH);
		break;
	case WV_PROP_ALIGN_ITEMS: OWN_KEYWORD(align_items, wv_flex_align_items, WV_FLEX_ALIGN_ITEMS_STRETCH); break;
	case WV_PROP_ALIGN_SELF: OWN_KEYWORD(align_self, wv_flex_align_items, WV_FLEX_ALIGN_ITEMS_AUTO); break;
	case WV_PROP_JUSTIFY_ITEMS: OWN_KEYWORD(justify_items, wv_flex_align_items, WV_FLEX_ALIGN_ITEMS_STRETCH); break;
	case WV_PROP_JUSTIFY_SELF: OWN_KEYWORD(justify_self, wv_flex_align_items, WV_FLEX_ALIGN_ITEMS_AUTO); break;
	case WV_PROP_OBJECT_FIT: OWN_KEYWORD(object_fit, wv_object_fit, WV_OBJECT_FIT_FILL); break;
	case WV_PROP_ORDER: OWN(order, kind == WV_VALUE_NUMBER ? wv_px_d((double)v->number) : 0); break;
	case WV_PROP_OPACITY: OWN(see_through, kind == WV_VALUE_NUMBER && v->number <= 0.0f); break;
	case WV_PROP_FLEX_GROW:
		OWN(flex_grow, kind == WV_VALUE_NUMBER && v->number >= 0.0f && v->number <= FLT_MAX ? v->number : 0.0f);
		break;
	case WV_PROP_FLEX_SHRINK:
		OWN(flex_shrink, kind == WV_VALUE_NUMBER && v->number >= 0.0f && v->number <= FLT_MAX ? v->number : 1.0f);
		break;
	case WV_PROP_FLEX_BASIS: OWN_LENGTH(flex_basis); break;
	case WV_PROP_ROW_GAP: OWN_LENGTH(row_gap); break;
	case WV_PROP_COLUMN_GAP: OWN_LENGTH(column_gap); break;
	case WV_PROP_GRID_TEMPLATE_COLUMNS: OWN(grid_template_columns, text); break;
	case WV_PROP_GRID_TEMPLATE_ROWS: OWN(grid_template_rows, text); break;
	case WV_PROP_GRID_TEMPLATE_AREAS: OWN(grid_template_areas, text); break;
	case WV_PROP_GRID_AUTO_COLUMNS: OWN(grid_auto_columns, text); break;
	case WV_PROP_GRID_AUTO_ROWS: OWN(grid_auto_rows, text); break;
	case WV_PROP_GRID_ROW_START: OWN(grid_row_start, text); break;
	case WV_PROP_GRID_ROW_END: OWN(grid_row_end, text); break;
	case WV_PROP_GRID_COLUMN_START: OWN(grid_column_start, text); break;
	case WV_PROP_GRID_COLUMN_END: OWN(grid_column_end, text); break;
	case WV_PROP_CONTENT: OWN(content, text); break;
	/* The font size is computed first; the shorthands were expanded as they were parsed; the rest are not read. */
	case WV_PROP_BORDER_RADIUS_X:
	case WV_PROP_BORDER_RADIUS_Y:
	case WV_PROP_BORDER_SPACING:
	case WV_PROP_BORDER_WIDTH:
	case WV_PROP_FONT_SIZE:
	case WV_PROP_FONT_VARIANT:
	case WV_PROP_GRID_AUTO_FLOW:
	case WV_PROP_COUNT:
	case WV_PROP_UNKNOWN: break;
	}
}

/* ctx is the element's custom properties: a const wv_map* const*. */
static const char* custom_property(void* ctx, const char* name)
{
	const wv_map* const* custom = ctx;
	if (!*custom)
	{
		return NULL;
	}
	char lowered[256];
	size_t n = 0;
	for (; name[n] && n + 1 < sizeof lowered; n++)
	{
		lowered[n] = (char)wv_ascii_lower((unsigned char)name[n]);
	}
	lowered[n] = 0;
	return wv_map_get_s(*custom, lowered);
}

typedef struct resolved_value
{
	const wv_value* value;
	const char* text;
} resolved_value;

/* The part of an expanded shorthand that is id's; unset where the shorthand turned out to be no value. */
static resolved_value expanded_value(const wv_expansion* e, wv_prop id, wv_value* substituted)
{
	const wv_decl* d = wv_style_find(&e->style, id);
	memset(substituted, 0, sizeof *substituted);
	substituted->type = WV_VALUE_UNSET;
	const resolved_value r = {d ? &d->parsed : substituted, d ? d->value : wv_empty};
	return r;
}

/* A declaration's value for this element: as parsed, or for one using var(), parsed again once its variables are
   substituted. */
static resolved_value value_of(wv_document* doc, const wv_computed* cs, const wv_decl* d, wv_value* substituted)
{
	resolved_value r = {&d->parsed, d->value};
	if (d->parsed.type != WV_VALUE_VARIABLE)
	{
		return r;
	}
	dd_arena* a = &doc->styles;
	const wv_map* custom = cs->custom;
	wv_expansion* cached = &doc->expansion;
	if (d->shorthand && cached->value == d->value && cached->shorthand == d->shorthand && cached->custom == custom)
	{
		return expanded_value(cached, d->id, substituted);
	}
	const char* text = wv_trim(a, wv_substitute_var_references(a, d->value, custom_property, &custom));
	if (d->shorthand)
	{
		memset(cached, 0, sizeof *cached);
		cached->value = d->value;
		cached->shorthand = d->shorthand;
		cached->custom = custom;
		wv_style_add_property(&cached->style, a, d->shorthand, text, d->baseurl, false);
		return expanded_value(cached, d->id, substituted);
	}
	if (!text[0])
	{
		memset(substituted, 0, sizeof *substituted);
		substituted->type = WV_VALUE_UNSET;
	}
	else
	{
		*substituted = wv_parse_css_value(d->id, text);
	}
	r.value = substituted;
	r.text = text;
	return r;
}

/* The host's font for the computed font properties. An element whose font properties are its parent's takes the
   parent's handle and metrics, without building the key to look it up. */
static void init_font(wv_document* doc, wv_computed* cs, const wv_computed* parent)
{
	const wv_inherited* font = &cs->inherited;
	if (parent && parent->font && parent->font_size == cs->font_size)
	{
		const wv_inherited* from = &parent->inherited;
		if (from->font_weight == font->font_weight && wv_eq(from->font_family, font->font_family) &&
		    wv_eq(from->font_style, font->font_style) && wv_eq(from->text_decoration, font->text_decoration))
		{
			cs->font = parent->font;
			cs->font_metrics = parent->font_metrics;
			return;
		}
	}
	cs->font = wv_doc_get_font(doc, font->font_family[0] ? font->font_family : "inherit", cs->font_size,
	                           font->font_weight, font->font_style, font->text_decoration, &cs->font_metrics);
}

/* The custom properties: the parent's, with the element's own on top. */
static const wv_map* merge_custom(dd_arena* a, const wv_map* parent, const wv_map* own)
{
	wv_map* merged = dd_arena_alloc(a, sizeof *merged, _Alignof(wv_map));
	if (!merged)
	{
		return parent;
	}
	const wv_map* from[2] = {parent, own};
	for (int m = 0; m < 2; m++)
	{
		for (uint32_t i = 0; from[m] && i < from[m]->cap; i++)
		{
			const wv_map_slot* s = &from[m]->slots[i];
			void** v = s->key ? wv_map_put(merged, a, s->key, s->len) : NULL;
			if (v)
			{
				*v = s->value;
			}
		}
	}
	return merged;
}

void wv_el_compute_style(wv_element* el)
{
	wv_document* doc = el->doc;
	const wv_computed* parent_style = el->parent ? el->parent->css : &initial_style;
	const wv_computed* parent = el->parent ? parent_style : NULL;

	/* The style attribute, the presentational hints and custom properties are this element's own; anything else
	   decided by the same declarations under a parent of the same style comes to the same style. */
	const bool shareable = !el->inline_style && !el->hints && !el->declared.custom.count;
	doc->style_key.len = 0;
	if (shareable && WV_RESERVE(&doc->arena, &doc->style_key, el->declared.values.len + 2))
	{
		doc->style_key.p[doc->style_key.len++] = (uintptr_t)parent_style;
		doc->style_key.p[doc->style_key.len++] = (uintptr_t)el->type;
		for (uint32_t i = 0; i < el->declared.values.len; i++)
		{
			doc->style_key.p[doc->style_key.len++] = (uintptr_t)el->declared.values.p[i];
		}
		void** found = wv_map_find(&doc->style_cache, doc->style_key.p, doc->style_key.len * sizeof(uintptr_t));
		if (found && *found)
		{
			el->css = *found;
			++doc->style_counts.shared;
			return;
		}
	}
	++doc->style_counts.computed;

	wv_computed* cs = new_style(doc, &initial_style);
	if (!cs)
	{
		el->css = parent_style;
		return;
	}
	wv_inherited* inherited = &cs->inherited;
	if (parent)
	{
		*inherited = parent->inherited;
		cs->custom = parent->custom;
	}
	else
	{
		inherited->color = doc->def_color;
	}
	if (el->declared.custom.count)
	{
		cs->custom = merge_custom(&doc->styles, cs->custom, &el->declared.custom);
	}

	/* The font size first: every other length in em is this element's. */
	const int default_size = WV_DEFAULT_FONT_SIZE;
	const int parent_size = parent && parent->font_size ? parent->font_size : default_size;
	wv_value substituted;
	{
		const wv_decl* declared = wv_declared_find(&el->declared, WV_PROP_FONT_SIZE);
		cs->font_size = declared ? font_size_of(value_of(doc, cs, declared, &substituted).value, parent_size,
		                                        default_size, doc)
		                         : parent_size;
	}

	eval_ctx ctx;
	memset(&ctx, 0, sizeof ctx);
	ctx.doc = doc;
	ctx.declared = &el->declared;
	ctx.cs = cs;
	ctx.parent = parent;
	ctx.font_size = cs->font_size;

	for (uint32_t i = 0; i < el->declared.values.len; i++)
	{
		const wv_decl* d = el->declared.values.p[i];
		if (d->id == WV_PROP_FONT_SIZE)
		{
			continue;
		}
		const resolved_value r = value_of(doc, cs, d, &substituted);
		apply_property(&ctx, d->id, r.value, r.text);
	}

	/* An unset border colour, or currentColor, is the element's colour; a border styled none or hidden has no
	   width, for whatever reads its width. */
	wv_border* const sides[] = {&cs->borders.left, &cs->borders.right, &cs->borders.top, &cs->borders.bottom};
	for (int side = 0; side < 4; ++side)
	{
		if (!ctx.border_color_set[side])
		{
			sides[side]->color = inherited->color;
		}
		if (sides[side]->style == WV_BORDER_STYLE_NONE || sides[side]->style == WV_BORDER_STYLE_HIDDEN)
		{
			wv_length_set(&sides[side]->width, 0, WV_CSS_UNITS_PX);
		}
	}

	/* Text that shows a gradient through itself is drawn in one of its colours. */
	if (cs->bg.clip == WV_BACKGROUND_BOX_TEXT && cs->bg.gradient && !inherited->color.alpha)
	{
		inherited->color = cs->bg.gradient->stops[cs->bg.gradient->count / 2].color;
	}

	if (ctx.mask && ctx.mask->image[0])
	{
		cs->mask = ctx.mask;
	}

	/* The element of an <img> is replaced content laid out as an inline block until a rule says otherwise. */
	if (!ctx.display_declared && el->type == WV_EL_IMAGE)
	{
		cs->display = WV_DISPLAY_INLINE_BLOCK;
	}

	/* Grid and flex items are blockified (CSS Display 3), so an inline value on a child of one becomes block rather
	   than collapsing to zero width. The parent box is the nearest ancestor that generates one. */
	const wv_computed* parent_box = parent;
	for (const wv_element* p = el->parent; p && parent_box && parent_box->display == WV_DISPLAY_CONTENTS; p = p->parent)
	{
		parent_box = p->parent ? p->parent->css : NULL;
	}
	if (parent_box && (parent_box->grid_container || parent_box->display == WV_DISPLAY_FLEX ||
	                   parent_box->display == WV_DISPLAY_INLINE_FLEX))
	{
		if (cs->display == WV_DISPLAY_INLINE || cs->display == WV_DISPLAY_INLINE_BLOCK)
		{
			cs->display = WV_DISPLAY_BLOCK;
		}
	}
	if (cs->position == WV_ELEMENT_POSITION_STICKY)
	{
		cs->position = WV_ELEMENT_POSITION_RELATIVE;
		cs->offsets = wv_computed_initial()->offsets;
	}
	/* Floats and absolutely positioned boxes are blockified: a table stays a table and an inline flex container
	   becomes a block-level one. What generates no box has nothing to blockify. */
	if (cs->display != WV_DISPLAY_NONE && cs->display != WV_DISPLAY_CONTENTS &&
	    (cs->position == WV_ELEMENT_POSITION_ABSOLUTE || cs->position == WV_ELEMENT_POSITION_FIXED ||
	     cs->float_side != WV_FLOAT_NONE))
	{
		switch (cs->display)
		{
		case WV_DISPLAY_INLINE_FLEX: cs->display = WV_DISPLAY_FLEX; break;
		case WV_DISPLAY_TABLE:
		case WV_DISPLAY_LIST_ITEM:
		case WV_DISPLAY_BLOCK:
		case WV_DISPLAY_FLEX:
		case WV_DISPLAY_NONE:
		case WV_DISPLAY_CONTENTS: break;
		case WV_DISPLAY_INLINE:
		case WV_DISPLAY_INLINE_BLOCK:
		case WV_DISPLAY_TABLE_CAPTION:
		case WV_DISPLAY_TABLE_CELL:
		case WV_DISPLAY_TABLE_COLUMN:
		case WV_DISPLAY_TABLE_COLUMN_GROUP:
		case WV_DISPLAY_TABLE_FOOTER_GROUP:
		case WV_DISPLAY_TABLE_HEADER_GROUP:
		case WV_DISPLAY_TABLE_ROW:
		case WV_DISPLAY_TABLE_ROW_GROUP:
		case WV_DISPLAY_INLINE_TEXT: cs->display = WV_DISPLAY_BLOCK; break;
		}
	}

	init_font(doc, cs, parent);

	switch (inherited->line_height)
	{
	case WV_LINE_HEIGHT_NORMAL:
		cs->line_height = cs->font_metrics.height;
		cs->line_height_normal = true;
		break;
	case WV_LINE_HEIGHT_NUMBER:
		cs->line_height = wv_px_d((double)(inherited->line_height_value * (float)cs->font_size));
		cs->line_height_normal = false;
		break;
	case WV_LINE_HEIGHT_PIXELS:
		cs->line_height = wv_px_d((double)inherited->line_height_value);
		cs->line_height_normal = false;
		break;
	}

	if (cs->display == WV_DISPLAY_TABLE)
	{
		if (inherited->border_collapse == WV_BORDER_COLLAPSE_SEPARATE)
		{
			wv_length x = inherited->border_spacing_x;
			wv_length y = inherited->border_spacing_y;
			cs->border_spacing_x = wv_doc_cvt_units(doc, &x, cs->font_size, 0);
			cs->border_spacing_y = wv_doc_cvt_units(doc, &y, cs->font_size, 0);
		}
		else
		{
			/* Collapsed borders: a table has no padding, its cells' borders meet its own. */
			wv_length_set(&cs->padding.left, 0, WV_CSS_UNITS_PX);
			wv_length_set(&cs->padding.right, 0, WV_CSS_UNITS_PX);
			wv_length_set(&cs->padding.top, 0, WV_CSS_UNITS_PX);
			wv_length_set(&cs->padding.bottom, 0, WV_CSS_UNITS_PX);
		}
	}

	if (doc->style_key.len)
	{
		void** slot = wv_map_put(&doc->style_cache, &doc->styles, doc->style_key.p,
		                         doc->style_key.len * sizeof(uintptr_t));
		if (slot)
		{
			*slot = cs;
		}
	}
	el->css = cs;
}
