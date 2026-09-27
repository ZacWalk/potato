/* wv_block.c - Block layout: the wv_box_render dispatch over the formatting contexts, the block formatting
   context (block and inline-level children placed in turn, margins collapsed, floats beside line boxes,
   clearance), replaced boxes, list markers and absolutely positioned and fixed boxes. */

#include "wv_internal.h"

static int layout_block(wv_box* b, int x, int y, int max_width, bool second_pass);
static int layout_replaced(wv_box* b, int x, int y, int max_width);
static void place_marker(wv_box* b);

static void remember_width(wv_box* b, int available, int width)
{
	const int epoch = b->doc->layout_epoch;
	wv_measured_width* measured = b->cache->measured;
	int at = 0;
	while (at < WV_MEASURED_WIDTHS - 1 && (measured[at].epoch != epoch || measured[at].available != available))
	{
		++at;
	}
	for (; at > 0; at--)
	{
		measured[at] = measured[at - 1];
	}
	measured[0].epoch = epoch;
	measured[0].available = available;
	measured[0].width = width;
}

/* The height a percentage of it or of its container's is of, or -1: what a layout reads from above besides a width. */
static int definite_height(const wv_box* b)
{
	int height = 0;
	const bool depends = b->has_given_height || wv_length_has_percent(&b->css->height);
	return depends && wv_box_get_predefined_height(b, &height) ? height : -1;
}

/* Lays this box out at (x, y) in its parent's content box, no wider than max_width, and returns the width it
   takes: its margin box's. The formatting context its display gives decides how; a second pass is a
   shrink-to-fit box laid out again at the width the first found. */
static int render_box(wv_box* b, int x, int y, int max_width, bool second_pass, int given)
{
	if (wv_box_is_text(b))
	{
		return 0;
	}
	wv_document* doc = b->doc;

	/* A box that holds its floats is laid out from what it is given and its own subtree alone. Given the same
	   again, with nothing in it changed since (mark_dirty) and nothing it reads from the document (the epoch), it
	   would come out the same, so it is put back as that layout left it - before its parent placed it - and moved
	   to where it is asked to be now. */
	const int epoch = doc->layout_epoch;
	const bool contained = wv_box_is_floats_holder(b);
	const int definite = contained ? definite_height(b) : -1;
	if (contained && b->cache && b->cache->memo.epoch == epoch && b->cache->memo.definite_height == definite &&
	    b->cache->memo.max_width == max_width && b->cache->memo.second_pass == second_pass &&
	    b->cache->memo.given_width == given)
	{
		const wv_layout_memo* memo = &b->cache->memo;
		b->pos = memo->pos;
		b->pos.x += x - memo->x;
		b->pos.y += y - memo->y;
		b->margins = memo->margin;
		b->padding = memo->padding;
		b->borders = memo->border;
		b->given_width = given;
		++doc->layout_counts.reused;
		return memo->width;
	}

	++doc->layout_counts.laid_out;
	b->given_width = given;
	int width = 0;
	if (b->css->display == WV_DISPLAY_TABLE)
	{
		width = wv_box_layout_table(b, x, y, max_width);
	}
	else if (wv_box_is_replaced(b))
	{
		width = layout_replaced(b, x, y, max_width);
	}
	else if (b->css->display == WV_DISPLAY_FLEX || b->css->display == WV_DISPLAY_INLINE_FLEX)
	{
		width = wv_box_layout_flex(b, x, y, max_width);
	}
	else
	{
		width = layout_block(b, x, y, max_width, second_pass);
	}

	if (contained)
	{
		if (!b->cache)
		{
			b->cache = (wv_layout_cache*)dd_arena_alloc(&doc->boxes, sizeof *b->cache, 8);
			if (b->cache)
			{
				b->cache->memo.epoch = -1;
				for (int i = 0; i < WV_MEASURED_WIDTHS; i++)
				{
					b->cache->measured[i].epoch = -1;
				}
				b->cache->row_item.epoch = -1;
			}
		}
		if (b->cache)
		{
			wv_layout_memo* memo = &b->cache->memo;
			memo->epoch = epoch;
			memo->x = x;
			memo->y = y;
			memo->max_width = max_width;
			memo->second_pass = second_pass;
			memo->given_width = given;
			memo->definite_height = definite;
			memo->width = width;
			memo->pos = b->pos;
			memo->margin = b->margins;
			memo->padding = b->padding;
			memo->border = b->borders;
			if (!second_pass && given < 0)
			{
				remember_width(b, max_width, width);
			}
		}
	}
	else if (b->cache)
	{
		b->cache->memo.epoch = -1;
	}
	return width;
}

int wv_box_render(wv_box* b, int x, int y, int max_width, bool second_pass)
{
	return render_box(b, x, y, max_width, second_pass, -1);
}

int wv_box_render_given(wv_box* b, int x, int y, int max_width, int given)
{
	return render_box(b, x, y, max_width, false, given);
}

int wv_box_measure(wv_box* b, int available)
{
	const int epoch = b->doc->layout_epoch;
	if (b->cache)
	{
		for (int i = 0; i < WV_MEASURED_WIDTHS; i++)
		{
			const wv_measured_width* measured = &b->cache->measured[i];
			if (measured->epoch == epoch && measured->available == available)
			{
				return measured->width;
			}
		}
	}
	return wv_box_render(b, 0, 0, available, false);
}

static const wv_image* list_image_of(const wv_box* b)
{
	const char* list_image = b->css->inherited.list_style_image;
	if (wv_empty_s(list_image))
	{
		return NULL;
	}
	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	const wv_image* image = wv_doc_find_image(b->doc, wv_css_parse_url(scratch, list_image),
	                                          b->css->inherited.list_style_image_baseurl);
	dd_arena_restore(scratch, mark);
	return image;
}

static bool is_form_control(const wv_box* b)
{
	const char* tag = wv_box_tag(b);
	return wv_eq(tag, "input") || wv_eq(tag, "textarea") || wv_eq(tag, "select") || wv_eq(tag, "button");
}

static int edges_x(const wv_box* b)
{
	return b->padding.left + b->borders.left + b->padding.right + b->borders.right;
}

static int edges_y(const wv_box* b)
{
	return b->padding.top + b->borders.top + b->padding.bottom + b->borders.bottom;
}

/* A size the CSS width (vertical false) or height names for b, as its content size: a border-box size loses the box's
   own edges. */
static int content_size(const wv_box* b, int size, bool vertical)
{
	if (b->css->box_sizing != WV_BOX_SIZING_BORDER_BOX)
	{
		return size;
	}
	return wv_max(0, size - (vertical ? edges_y(b) : edges_x(b)));
}

bool wv_box_height_limit(const wv_box* b, const wv_length* l, int* limit)
{
	if (wv_length_is_predefined(l))
	{
		return false;
	}
	/* A percentage is of the parent's content height, and does not constrain when that is not definite. */
	int base = 0;
	if (wv_length_has_percent(l) && (!b->parent || !wv_box_get_predefined_height(b->parent, &base)))
	{
		return false;
	}
	*limit = wv_max(0, content_size(b, wv_length_size(l, base), true));
	return true;
}

static int layout_block(wv_box* b, int x, int y, int max_width, bool second_pass)
{
	const wv_computed* cs = b->css;
	const int parent_width = max_width;

	/* Also restores the margins a previous layout collapsed. */
	wv_box_resolve_box_edges(b, parent_width);

	memset(&b->pos, 0, sizeof b->pos);
	b->pos.x = x + wv_box_cm_left(b);
	b->pos.y = y + wv_box_cm_top(b);

	int ret_width = 0;
	bool block_width_set = false;

	const bool given = b->given_width >= 0;
	/* With no width to be a percentage of, as when it is measured, a percentage is as good as none. */
	const bool measuring = max_width <= 0;
	if (given)
	{
		ret_width = max_width = b->given_width;
		block_width_set = true;
	}
	else if (cs->display != WV_DISPLAY_TABLE_CELL && !wv_length_is_predefined(&cs->width) &&
	         !(measuring && wv_length_has_percent(&cs->width)))
	{
		int w = wv_box_calc_width(b, parent_width);
		if (cs->box_sizing == WV_BOX_SIZING_BORDER_BOX)
		{
			w -= edges_x(b);
		}
		ret_width = max_width = w;
		block_width_set = true;
	}
	else if (max_width)
	{
		max_width -= wv_box_cm_left(b) + wv_box_cm_right(b);
	}

	/* max-width */
	if (!given && !wv_length_is_predefined(&cs->max_width) && !(measuring && wv_length_has_percent(&cs->max_width)))
	{
		int mw = wv_length_size(&cs->max_width, parent_width);
		if (cs->box_sizing == WV_BOX_SIZING_BORDER_BOX)
		{
			mw -= edges_x(b);
		}
		if (max_width > mw)
		{
			max_width = mw;
		}
	}
	const int min_width = given ? 0 : content_size(b, wv_length_size(&cs->min_width, parent_width), false);
	if (max_width > 0 && min_width > max_width)
	{
		max_width = min_width;
	}

	b->floats_left.len = 0;
	b->floats_right.len = 0;
	b->boxes.len = 0;
	b->valign_shift = 0;
	wv_int_cache_invalidate(&b->cache_line_left);
	wv_int_cache_invalidate(&b->cache_line_right);

	wv_box_calc_outlines(b, parent_width);

	if (cs->grid_container)
	{
		/* A grid places its items in its own tracks rather than in line and block boxes. */
		const bool fits = !block_width_set && !second_pass && max_width > 0 &&
		                  (cs->display == WV_DISPLAY_INLINE_BLOCK || cs->float_side != WV_FLOAT_NONE ||
		                   cs->position == WV_ELEMENT_POSITION_ABSOLUTE || cs->position == WV_ELEMENT_POSITION_FIXED);
		ret_width = wv_max(ret_width, wv_box_layout_grid(b, max_width, fits));
	}
	else
	{
		for (uint32_t i = 0; i < b->children.len; i++)
		{
			wv_box* el = b->children.p[i];
			const wv_element_position el_position = wv_box_position(el, NULL);
			if ((el_position == WV_ELEMENT_POSITION_ABSOLUTE || el_position == WV_ELEMENT_POSITION_FIXED) &&
			    second_pass)
			{
				continue;
			}
			const int rw = wv_box_place_element(b, el, max_width);
			if (rw > ret_width)
			{
				ret_width = rw;
			}
		}
		b->pos.height = 0;
		(void)wv_box_finish_last_box(b, true);
	}

	b->pos.width = !block_width_set && wv_box_is_inline_box(b) ? ret_width : max_width;
	wv_box_calc_outlines(b, parent_width);

	if (b->boxes.len)
	{
		if (wv_box_collapse_top_margin(b))
		{
			const int old_top = b->margins.top;
			b->margins.top = wv_max(wv_line_top_margin(b->boxes.p[0]), b->margins.top);
			if (b->margins.top != old_top)
			{
				wv_box_update_floats(b, b->margins.top - old_top, b);
			}
		}
		wv_line_box* last = WV_BACK(&b->boxes);
		if (wv_box_collapse_bottom_margin(b))
		{
			b->margins.bottom = wv_max(wv_line_bottom_margin(last), b->margins.bottom);
			b->pos.height = wv_line_bottom(last) - wv_line_bottom_margin(last);
		}
		else
		{
			b->pos.height = wv_line_bottom(last);
		}
	}

	if (is_form_control(b) && wv_length_is_predefined(&cs->height))
	{
		b->pos.height = wv_max(b->pos.height, cs->line_height);
	}

	/* The floats' height counts in the block's. */
	if (wv_box_is_floats_holder(b))
	{
		const int floats_height = wv_box_get_floats_height(b, WV_FLOAT_NONE);
		if (floats_height > b->pos.height)
		{
			b->pos.height = floats_height;
		}
	}

	/* The final position. */
	b->pos.x = x + wv_box_cm_left(b);
	b->pos.y = y + wv_box_cm_top(b);

	int block_height = 0;
	if (wv_box_get_predefined_height(b, &block_height))
	{
		b->pos.height = block_height;
	}

	int min_height = 0;
	(void)wv_box_height_limit(b, &cs->min_height, &min_height);

	if (cs->display == WV_DISPLAY_LIST_ITEM)
	{
		const wv_image* image = list_image_of(b);
		if (image)
		{
			const wv_size sz = wv_image_size(image);
			if (min_height < sz.height)
			{
				min_height = sz.height;
			}
		}
	}

	if (min_height > b->pos.height)
	{
		b->pos.height = min_height;
	}

	/* max-height */
	int max_height = 0;
	if (wv_box_height_limit(b, &cs->max_height, &max_height) && b->pos.height > max_height)
	{
		b->pos.height = max_height;
	}

	if (min_width != 0)
	{
		if (min_width > b->pos.width)
		{
			b->pos.width = min_width;
		}
		if (min_width > ret_width)
		{
			ret_width = min_width;
		}
	}

	ret_width += wv_box_cm_left(b) + wv_box_cm_right(b);

	/* Laid out again at the width it found. */
	if (ret_width < max_width + wv_box_cm_left(b) + wv_box_cm_right(b) && !second_pass && b->parent)
	{
		if (cs->display == WV_DISPLAY_INLINE_BLOCK || b->type == WV_EL_TABLE_WRAPPER ||
		    (wv_length_is_predefined(&cs->width) &&
		     (cs->float_side != WV_FLOAT_NONE || cs->display == WV_DISPLAY_TABLE ||
		      cs->position == WV_ELEMENT_POSITION_ABSOLUTE || cs->position == WV_ELEMENT_POSITION_FIXED)))
		{
			(void)wv_box_render(b, x, y, ret_width, true);
			b->pos.width = ret_width - (wv_box_cm_left(b) + wv_box_cm_right(b));
			if (b->type == WV_EL_TABLE_WRAPPER && cs->float_side == WV_FLOAT_NONE)
			{
				/* Centred, or set right, by its auto margins in the width it had, as its table would be. */
				wv_box_calc_outlines(b, parent_width);
				b->pos.x = x + wv_box_cm_left(b);
			}
		}
	}

	if (b->marker)
	{
		place_marker(b);
	}
	return ret_width;
}

static int scaled(int by, int num, int den)
{
	return (int)((float)by * (float)num / (float)den);
}

wv_size wv_svg_natural_size(const char* viewbox)
{
	const wv_size icon = {24, 24};
	const size_t len = strlen(viewbox);
	float side[4] = {0};
	size_t pos = 0;
	for (int i = 0; i < 4; i++)
	{
		while (pos < len && (wv_is_space(viewbox[pos]) || viewbox[pos] == ','))
		{
			pos++;
		}
		if (!wv_css_scan_number(viewbox, len, &pos, &side[i]))
		{
			return icon;
		}
	}
	if (!(side[2] > 0.0f) || !(side[3] > 0.0f))
	{
		return icon;
	}
	const wv_size shaped = {icon.width, wv_max(1, wv_px_d((double)icon.width * (double)side[3] / (double)side[2]))};
	return shaped;
}

/* The size a picture or drawing has without CSS. */
static wv_size natural_size(const wv_box* b)
{
	if (b->type == WV_EL_SVG)
	{
		return wv_svg_natural_size(wv_box_attr(b, "viewbox", wv_empty));
	}
	if (b->type == WV_EL_FIELD)
	{
		return wv_field_natural_size(b);
	}
	wv_size sz = wv_image_size(wv_doc_find_image(b->doc, wv_box_image_src(b), NULL));
	if (sz.width <= 0 || sz.height <= 0)
	{
		/* Until the bitmap arrives, its width and height attributes stand for its natural size, as they give a
		   browser its aspect ratio: a picture styled height: auto keeps its height. */
		const int attr_width = wv_stoi(wv_box_attr(b, "width", NULL), 0);
		const int attr_height = wv_stoi(wv_box_attr(b, "height", NULL), 0);
		if (attr_width > 0 && attr_height > 0)
		{
			sz.width = attr_width;
			sz.height = attr_height;
		}
	}
	return sz;
}

/* size within b's CSS min and max widths. */
static int limited_width(const wv_box* b, int size, int parent_width)
{
	const wv_computed* cs = b->css;
	/* Measured with no width, it is as wide as it would like to be. */
	if (!wv_length_is_predefined(&cs->max_width) && !(parent_width <= 0 && wv_length_has_percent(&cs->max_width)))
	{
		size = wv_min(size, content_size(b, wv_length_size(&cs->max_width, parent_width), false));
	}
	return wv_max(size, content_size(b, wv_length_size(&cs->min_width, parent_width), false));
}

static int limited_height(const wv_box* b, int size)
{
	int limit = 0;
	if (wv_box_height_limit(b, &b->css->max_height, &limit))
	{
		size = wv_min(size, limit);
	}
	return wv_box_height_limit(b, &b->css->min_height, &limit) ? wv_max(size, limit) : size;
}

/* A picture, drawing or form control: the size CSS gives it, what it does not give following from its natural shape,
   or for a control its natural size. */
static int layout_replaced(wv_box* b, int x, int y, int max_width)
{
	const wv_computed* cs = b->css;
	const int parent_width = max_width;
	const wv_size sz = natural_size(b);
	const bool shaped = b->type != WV_EL_FIELD;

	/* Also restores the margins as they were before a collapse. */
	wv_box_resolve_box_edges(b, parent_width);

	int height = 0;
	const bool has_height = wv_box_get_predefined_height(b, &height);
	const bool given = b->given_width >= 0;
	const bool has_width = given || (!wv_length_is_predefined(&cs->width) &&
	                                 !(parent_width <= 0 && wv_length_has_percent(&cs->width)));
	int width = 0;
	if (given)
	{
		width = b->given_width;
	}
	else if (has_width)
	{
		width = limited_width(b, content_size(b, wv_length_size(&cs->width, parent_width), false), parent_width);
	}
	if (has_height)
	{
		height = limited_height(b, height);
	}

	if (has_width && !has_height)
	{
		height = limited_height(b, shaped && sz.width ? scaled(width, sz.height, sz.width) : sz.height);
	}
	else if (has_height && !has_width)
	{
		width = limited_width(b, shaped && sz.height ? scaled(height, sz.width, sz.height) : sz.width, parent_width);
	}
	else if (!has_width)
	{
		width = limited_width(b, sz.width, parent_width);
		height = shaped && sz.width ? scaled(width, sz.height, sz.width) : sz.height;
		const int limited = limited_height(b, height);
		if (limited != height)
		{
			width = shaped && height ? limited_width(b, scaled(limited, width, height), parent_width) : width;
			height = limited;
		}
	}
	b->pos.width = width;
	b->pos.height = height;

	wv_box_calc_outlines(b, parent_width);

	b->pos.x = x + wv_box_cm_left(b);
	b->pos.y = y + wv_box_cm_top(b);

	return b->pos.width + wv_box_cm_left(b) + wv_box_cm_right(b);
}

static bool collapses(const wv_box* b, int border, int padding, int margin)
{
	const wv_computed* cs = b->css;
	return !border && !padding && wv_box_in_normal_flow(b) && wv_box_float(b) == WV_FLOAT_NONE && margin >= 0 &&
	       b->parent && !wv_box_lays_out_items(b->parent) && !cs->grid_container && !cs->flow_root &&
	       cs->overflow == WV_OVERFLOW_VISIBLE;
}

bool wv_box_collapse_top_margin(const wv_box* b)
{
	return collapses(b, b->borders.top, b->padding.top, b->margins.top);
}

bool wv_box_collapse_bottom_margin(const wv_box* b)
{
	return collapses(b, b->borders.bottom, b->padding.bottom, b->margins.bottom);
}

bool wv_box_get_predefined_height(const wv_box* b, int* p_height)
{
	if (b->has_given_height)
	{
		*p_height = b->given_height;
		return true;
	}
	wv_length h = wv_box_css_height(b);
	if (wv_length_is_predefined(&h))
	{
		*p_height = b->pos.height;
		return false;
	}
	if (wv_length_has_percent(&h))
	{
		if (!b->parent)
		{
			*p_height = content_size(b, wv_length_calc_percent(&h, b->doc->client_pos.height), true);
			return true;
		}
		int ph = 0;
		if (wv_box_get_predefined_height(b->parent, &ph))
		{
			*p_height = content_size(b, wv_length_calc_percent(&h, ph), true);
			return true;
		}
		*p_height = b->pos.height;
		return false;
	}
	*p_height = content_size(b, wv_doc_cvt_units(b->doc, &h, b->css->font_size, 0), true);
	return true;
}

int wv_box_calc_width(const wv_box* b, int def_val)
{
	wv_length w = wv_box_css_width(b);
	if (wv_length_is_predefined(&w))
	{
		return def_val;
	}
	if (wv_length_has_percent(&w))
	{
		if (!b->parent)
		{
			return wv_length_size(&w, b->doc->client_pos.width);
		}
		return wv_length_size(&w, def_val);
	}
	return wv_max(0, wv_doc_cvt_units(b->doc, &w, b->css->font_size, 0));
}

static bool clears(wv_element_float side, wv_element_clear clear)
{
	switch (side)
	{
	case WV_FLOAT_NONE: return true;
	case WV_FLOAT_LEFT: return clear == WV_CLEAR_LEFT || clear == WV_CLEAR_BOTH;
	case WV_FLOAT_RIGHT: return clear == WV_CLEAR_RIGHT || clear == WV_CLEAR_BOTH;
	}
	return false;
}

int wv_box_get_floats_height(const wv_box* b, wv_element_float el_float)
{
	if (!wv_box_is_floats_holder(b))
	{
		return wv_box_get_floats_height(b->parent, el_float) - b->pos.y;
	}
	int h = 0;
	for (uint32_t i = 0; i < b->floats_left.len; i++)
	{
		const wv_floated_box* fb = &b->floats_left.p[i];
		if (clears(el_float, fb->clear_floats))
		{
			h = wv_max(h, el_float == WV_FLOAT_NONE ? wv_pos_bottom(fb->pos) : fb->pos.y);
		}
	}
	for (uint32_t i = 0; i < b->floats_right.len; i++)
	{
		const wv_floated_box* fb = &b->floats_right.p[i];
		if (clears(el_float, fb->clear_floats))
		{
			h = wv_max(h, el_float == WV_FLOAT_NONE ? wv_pos_bottom(fb->pos) : fb->pos.y);
		}
	}
	return h;
}

int wv_box_get_left_floats_height(const wv_box* b)
{
	if (!wv_box_is_floats_holder(b))
	{
		return wv_box_get_left_floats_height(b->parent) - b->pos.y;
	}
	int h = 0;
	for (uint32_t i = 0; i < b->floats_left.len; i++)
	{
		h = wv_max(h, wv_pos_bottom(b->floats_left.p[i].pos));
	}
	return h;
}

int wv_box_get_right_floats_height(const wv_box* b)
{
	if (!wv_box_is_floats_holder(b))
	{
		return wv_box_get_right_floats_height(b->parent) - b->pos.y;
	}
	int h = 0;
	for (uint32_t i = 0; i < b->floats_right.len; i++)
	{
		h = wv_max(h, wv_pos_bottom(b->floats_right.p[i].pos));
	}
	return h;
}

int wv_box_get_line_left(wv_box* b, int y)
{
	if (wv_box_is_floats_holder(b))
	{
		if (b->cache_line_left.is_valid && b->cache_line_left.hash == y)
		{
			return b->cache_line_left.val;
		}
		int w = 0;
		for (uint32_t i = 0; i < b->floats_left.len; i++)
		{
			const wv_pos pos = b->floats_left.p[i].pos;
			if (y >= pos.y && y < wv_pos_bottom(pos))
			{
				w = wv_max(w, wv_pos_right(pos));
				if (w < wv_pos_right(pos))
				{
					break;
				}
			}
		}
		wv_int_cache_set(&b->cache_line_left, y, w);
		return w;
	}
	int w = wv_box_get_line_left(b->parent, y + b->pos.y);
	if (w < 0)
	{
		w = 0;
	}
	return w - (w ? b->pos.x : 0);
}

int wv_box_get_line_right(wv_box* b, int y, int def_right)
{
	if (wv_box_is_text(b))
	{
		return def_right;
	}
	if (wv_box_is_floats_holder(b))
	{
		if (b->cache_line_right.is_valid && b->cache_line_right.hash == y)
		{
			if (b->cache_line_right.is_default)
			{
				return def_right;
			}
			return wv_min(b->cache_line_right.val, def_right);
		}
		int w = def_right;
		b->cache_line_right.is_default = true;
		for (uint32_t i = 0; i < b->floats_right.len; i++)
		{
			const wv_pos pos = b->floats_right.p[i].pos;
			if (y >= pos.y && y < wv_pos_bottom(pos))
			{
				w = wv_min(w, pos.x);
				b->cache_line_right.is_default = false;
				if (w > pos.x)
				{
					break;
				}
			}
		}
		wv_int_cache_set(&b->cache_line_right, y, w);
		return w;
	}
	return wv_box_get_line_right(b->parent, y + b->pos.y, def_right + b->pos.x) - b->pos.x;
}

void wv_box_get_line_left_right(wv_box* b, int y, int def_right, int* ln_left, int* ln_right)
{
	if (wv_box_is_floats_holder(b))
	{
		*ln_left = wv_box_get_line_left(b, y);
		*ln_right = wv_box_get_line_right(b, y, def_right);
		return;
	}
	wv_box_get_line_left_right(b->parent, y + b->pos.y, def_right + b->pos.x, ln_left, ln_right);
	*ln_right -= b->pos.x;
	if (*ln_left < 0)
	{
		*ln_left = 0;
	}
	else if (*ln_left)
	{
		*ln_left -= b->pos.x;
	}
}

static bool has_line_box(const wv_box* b)
{
	for (uint32_t i = 0; i < b->boxes.len; i++)
	{
		if (b->boxes.p[i]->type == WV_BOX_LINE)
		{
			return true;
		}
	}
	return false;
}

static int place_all(wv_box* b, const wv_box_vec* els, int max_width)
{
	int ret_width = 0;
	for (uint32_t i = 0; i < els->len; i++)
	{
		const int rw = wv_box_place_element(b, els->p[i], max_width);
		if (rw > ret_width)
		{
			ret_width = rw;
		}
	}
	return ret_width;
}

static int fix_line_width(wv_box* b, int max_width, wv_element_float flt)
{
	if (!b->boxes.len)
	{
		return 0;
	}
	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	int ret_width = 0;

	wv_box_vec els = {0};
	wv_line_get_elements(WV_BACK(&b->boxes), &els, scratch);
	bool was_cleared = false;
	if (els.len && wv_box_clear(els.p[0]) != WV_CLEAR_NONE)
	{
		const wv_element_clear clear = wv_box_clear(els.p[0]);
		was_cleared = clear == WV_CLEAR_BOTH || (flt == WV_FLOAT_LEFT && clear == WV_CLEAR_LEFT) ||
		              (flt == WV_FLOAT_RIGHT && clear == WV_CLEAR_RIGHT);
	}

	if (!was_cleared)
	{
		b->boxes.len--;
		ret_width = place_all(b, &els, max_width);
	}
	else
	{
		wv_line_box* last = WV_BACK(&b->boxes);
		const int line_top = last->type == WV_BOX_LINE ? wv_line_top(last) : wv_line_bottom(last);

		int line_left = 0;
		int line_right = max_width;
		wv_box_get_line_left_right(b, line_top, max_width, &line_left, &line_right);

		if (last->type == WV_BOX_LINE)
		{
			if (b->boxes.len == 1 && wv_box_marker_style(b) != WV_LIST_STYLE_TYPE_NONE &&
			    b->css->inherited.list_style_position == WV_LIST_STYLE_POSITION_INSIDE)
			{
				line_left += b->css->font_size;
			}
			if (wv_length_val(&b->css->inherited.text_indent) != 0 && !has_line_box(b))
			{
				line_left += wv_length_calc_percent(&b->css->inherited.text_indent, max_width);
			}
		}

		wv_box_vec wrapped = {0};
		wv_line_new_width(last, line_left, line_right, &wrapped, scratch);
		ret_width = place_all(b, &wrapped, max_width);
	}

	dd_arena_restore(scratch, mark);
	return ret_width;
}

static void insert_float(wv_box* b, bool left, wv_floated_box fb)
{
	dd_arena* a = &b->doc->boxes;
	if (left)
	{
		for (uint32_t i = 0; i < b->floats_left.len; i++)
		{
			if (wv_pos_right(fb.pos) > wv_pos_right(b->floats_left.p[i].pos))
			{
				(void)WV_INSERT(a, &b->floats_left, i, fb);
				return;
			}
		}
		(void)WV_PUSH(a, &b->floats_left, fb);
		return;
	}
	for (uint32_t i = 0; i < b->floats_right.len; i++)
	{
		if (fb.pos.x < b->floats_right.p[i].pos.x)
		{
			(void)WV_INSERT(a, &b->floats_right, i, fb);
			return;
		}
	}
	(void)WV_PUSH(a, &b->floats_right, fb);
}

void wv_box_add_float(wv_box* b, wv_box* el, int x, int y)
{
	if (!wv_box_is_floats_holder(b))
	{
		wv_box_add_float(b->parent, el, x + b->pos.x, y + b->pos.y);
		return;
	}
	wv_floated_box fb;
	fb.pos.x = wv_box_left(el) + x;
	fb.pos.y = wv_box_top(el) + y;
	fb.pos.width = wv_box_width(el);
	fb.pos.height = wv_box_height(el);
	fb.float_side = wv_box_float(el);
	fb.clear_floats = wv_box_clear(el);
	fb.el = el;

	if (fb.float_side == WV_FLOAT_LEFT)
	{
		insert_float(b, true, fb);
		wv_int_cache_invalidate(&b->cache_line_left);
	}
	else if (fb.float_side == WV_FLOAT_RIGHT)
	{
		insert_float(b, false, fb);
		wv_int_cache_invalidate(&b->cache_line_right);
	}
}

static void add_point(wv_int_vec* points, dd_arena* a, int v)
{
	for (uint32_t i = 0; i < points->len; i++)
	{
		if (points->p[i] == v)
		{
			return;
		}
	}
	(void)WV_PUSH(a, points, v);
}

static int compare_ints(const void* l, const void* r)
{
	const int a = *(const int*)l;
	const int b = *(const int*)r;
	return a < b ? -1 : a > b;
}

int wv_box_find_next_line_top(wv_box* b, int top, int width, int def_right)
{
	if (!wv_box_is_floats_holder(b))
	{
		return wv_box_find_next_line_top(b->parent, top + b->pos.y, width, def_right + b->pos.x) - b->pos.y;
	}
	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	int new_top = top;
	wv_int_vec points = {0};

	for (int side = 0; side < 2; side++)
	{
		const wv_floated_box* p = side ? b->floats_right.p : b->floats_left.p;
		const uint32_t n = side ? b->floats_right.len : b->floats_left.len;
		for (uint32_t i = 0; i < n; i++)
		{
			if (p[i].pos.y >= top)
			{
				add_point(&points, scratch, p[i].pos.y);
			}
			if (wv_pos_bottom(p[i].pos) >= top)
			{
				add_point(&points, scratch, wv_pos_bottom(p[i].pos));
			}
		}
	}

	if (points.len)
	{
		qsort(points.p, points.len, sizeof *points.p, compare_ints);
		new_top = WV_BACK(&points);
		for (uint32_t i = 0; i < points.len; i++)
		{
			int pos_left = 0;
			int pos_right = def_right;
			wv_box_get_line_left_right(b, points.p[i], def_right, &pos_left, &pos_right);
			if (pos_right - pos_left >= width)
			{
				new_top = points.p[i];
				break;
			}
		}
	}
	dd_arena_restore(scratch, mark);
	return new_top;
}

void wv_box_add_positioned(wv_box* b, wv_box* el)
{
	if (b->css->position != WV_ELEMENT_POSITION_STATIC || !b->parent)
	{
		(void)WV_PUSH(&b->doc->boxes, &b->positioned, el);
	}
	else
	{
		wv_box_add_positioned(b->parent, el);
	}
}

/* The margins and padding against the containing block's width, before the content width is taken from it: a
   percentage used to count as nothing until after layout, so a block with margin: 0 10% overflowed its container
   by both margins. Auto margins are zero until calc_outlines shares out the room left. */
void wv_box_resolve_box_edges(wv_box* b, int parent_width)
{
	const wv_computed* p = b->css;
	b->margins.left = wv_length_is_predefined(&p->margins.left)
	                      ? 0
	                      : wv_length_calc_percent(&p->margins.left, parent_width);
	b->margins.right = wv_length_is_predefined(&p->margins.right)
	                       ? 0
	                       : wv_length_calc_percent(&p->margins.right, parent_width);
	b->margins.top = wv_length_is_predefined(&p->margins.top) ? 0
	                                                          : wv_length_calc_percent(&p->margins.top, parent_width);
	b->margins.bottom = wv_length_is_predefined(&p->margins.bottom)
	                        ? 0
	                        : wv_length_calc_percent(&p->margins.bottom, parent_width);
	if (p->display != WV_DISPLAY_TABLE || p->inherited.border_collapse != WV_BORDER_COLLAPSE_COLLAPSE)
	{
		b->padding.left = wv_length_calc_percent(&p->padding.left, parent_width);
		b->padding.right = wv_length_calc_percent(&p->padding.right, parent_width);
		b->padding.top = wv_length_calc_percent(&p->padding.top, parent_width);
		b->padding.bottom = wv_length_calc_percent(&p->padding.bottom, parent_width);
	}
}

void wv_box_calc_outlines(wv_box* b, int parent_width)
{
	const wv_computed* cs = b->css;
	b->padding.left = wv_length_calc_percent(&cs->padding.left, parent_width);
	b->padding.right = wv_length_calc_percent(&cs->padding.right, parent_width);

	b->borders.left = wv_length_size(&cs->borders.left.width, parent_width);
	b->borders.right = wv_length_size(&cs->borders.right.width, parent_width);

	b->margins.left = wv_length_calc_percent(&cs->margins.left, parent_width);
	b->margins.right = wv_length_calc_percent(&cs->margins.right, parent_width);

	b->margins.top = wv_length_calc_percent(&cs->margins.top, parent_width);
	b->margins.bottom = wv_length_calc_percent(&cs->margins.bottom, parent_width);

	b->padding.top = wv_length_calc_percent(&cs->padding.top, parent_width);
	b->padding.bottom = wv_length_calc_percent(&cs->padding.bottom, parent_width);

	if (cs->display != WV_DISPLAY_BLOCK && cs->display != WV_DISPLAY_TABLE)
	{
		return;
	}
	const bool auto_left = wv_length_is_predefined(&cs->margins.left);
	const bool auto_right = wv_length_is_predefined(&cs->margins.right);
	const int el_width = b->pos.width + b->borders.left + b->borders.right + b->padding.left + b->padding.right;
	if (auto_left && auto_right)
	{
		if (el_width <= parent_width)
		{
			b->margins.left = (parent_width - el_width) / 2;
			b->margins.right = parent_width - el_width - b->margins.left;
		}
		else
		{
			b->margins.left = 0;
			b->margins.right = 0;
		}
	}
	else if (auto_left && !auto_right)
	{
		b->margins.left = parent_width - (el_width + b->margins.right);
		if (b->margins.left < 0)
		{
			b->margins.left = 0;
		}
	}
	else if (!auto_left && auto_right)
	{
		b->margins.right = parent_width - (el_width + b->margins.left);
		if (b->margins.right < 0)
		{
			b->margins.right = 0;
		}
	}
}

static int last_line_top(const wv_box* b)
{
	if (!b->boxes.len)
	{
		return 0;
	}
	const wv_line_box* last = WV_BACK(&b->boxes);
	return last->type == WV_BOX_LINE ? last->box_top : wv_line_bottom(last);
}

/* How far a block moves up into the margin above it: the smaller of its top margin and the one before it, which
   collapse; or its whole top margin into this box's, which it collapses through. */
static int collapse_shift(const wv_box* b, int margin_top)
{
	if (b->boxes.len == 1)
	{
		return wv_box_collapse_top_margin(b) ? margin_top : -1;
	}
	const int prev_margin = wv_line_bottom_margin(b->boxes.p[b->boxes.len - 2]);
	return prev_margin > margin_top ? margin_top : prev_margin;
}

static int place_in_flow(wv_box* b, wv_box* el, int max_width)
{
	int ret_width = 0;
	int line_top = b->boxes.len ? WV_BACK(&b->boxes)->box_top : 0;
	int line_left = 0;
	int line_right = max_width;
	wv_box_get_line_left_right(b, line_top, max_width, &line_left, &line_right);

	switch (wv_box_display(el))
	{
	case WV_DISPLAY_INLINE_BLOCK:
	case WV_DISPLAY_INLINE_FLEX: (void)wv_box_render(el, line_left, line_top, line_right, false); break;
	case WV_DISPLAY_BLOCK:
	case WV_DISPLAY_FLEX:
		if (wv_box_is_replaced(el) || wv_box_is_floats_holder(el))
		{
			const wv_length w = wv_box_css_width(el);
			const wv_length h = wv_box_css_height(el);
			el->pos.width = wv_length_calc_percent(&w, line_right - line_left);
			el->pos.height = wv_length_calc_percent(&h, 0);
			if (el->pos.width || el->pos.height)
			{
				wv_box_calc_outlines(el, line_right - line_left);
			}
		}
		break;
	case WV_DISPLAY_INLINE_TEXT:
	{
		wv_size sz;
		wv_box_get_content_size(el, &sz, line_right);
		el->pos.width = sz.width;
		el->pos.height = sz.height;
	}
	break;
	case WV_DISPLAY_NONE:
	case WV_DISPLAY_INLINE:
	case WV_DISPLAY_LIST_ITEM:
	case WV_DISPLAY_TABLE:
	case WV_DISPLAY_TABLE_CAPTION:
	case WV_DISPLAY_TABLE_CELL:
	case WV_DISPLAY_TABLE_COLUMN:
	case WV_DISPLAY_TABLE_COLUMN_GROUP:
	case WV_DISPLAY_TABLE_FOOTER_GROUP:
	case WV_DISPLAY_TABLE_HEADER_GROUP:
	case WV_DISPLAY_TABLE_ROW:
	case WV_DISPLAY_TABLE_ROW_GROUP:
	case WV_DISPLAY_CONTENTS: break;
	}

	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	bool add_box = true;
	/* Words before el that no break may separate from it go to the next line with it. */
	wv_box_vec carried = {0};
	if (b->boxes.len)
	{
		wv_line_box* line = WV_BACK(&b->boxes);
		if (wv_line_can_hold(line, el, b->css->inherited.white_space))
		{
			add_box = false;
		}
		else
		{
			const size_t glued = wv_line_glued_tail(line, el);
			if (glued)
			{
				/* When they are all the line holds, it cannot break at all, and el overflows it. */
				if (wv_line_holds_only(line, glued))
				{
					add_box = false;
				}
				else if (!wv_line_take_tail(line, glued, &carried, scratch))
				{
					add_box = false;
					if (b->doc->view.diagnostic != NULL)
					{
						b->doc->view.diagnostic(b->doc->view.ctx,
						                        (dd_string)DD_STR("Line wrapping stopped: out of memory."));
					}
				}
			}
		}
	}
	if (add_box)
	{
		line_top = wv_box_new_box(b, el, max_width);
		if (b->boxes.len)
		{
			for (uint32_t i = 0; i < carried.len; i++)
			{
				wv_line_add_element(WV_BACK(&b->boxes), carried.p[i]);
			}
		}
	}
	else if (b->boxes.len)
	{
		line_top = WV_BACK(&b->boxes)->box_top;
	}
	dd_arena_restore(scratch, mark);
	if (!b->boxes.len)
	{
		return 0;
	}

	line_left = 0;
	line_right = max_width;
	wv_box_get_line_left_right(b, line_top, max_width, &line_left, &line_right);

	const int margin_before = el->margins.top;
	int shifted = 0;
	if (!wv_box_is_inline_box(el))
	{
		const int shift = collapse_shift(b, margin_before);
		if (shift >= 0)
		{
			line_top -= shift;
			wv_line_y_shift(WV_BACK(&b->boxes), -shift);
			shifted = shift;
		}
	}

	switch (wv_box_display(el))
	{
	case WV_DISPLAY_TABLE:
	case WV_DISPLAY_LIST_ITEM: ret_width = wv_box_render(el, line_left, line_top, line_right - line_left, false); break;
	case WV_DISPLAY_TABLE_CAPTION:
	{
		/* A caption is as wide as its table, so it adds only its narrowest width to a shrink-to-fit one: a
		   thumbnail's figure is as wide as its picture, not as its caption's longest line. */
		const int narrowest = wv_box_measure(el, 1);
		(void)wv_box_render(el, 0, line_top, max_width, false);
		ret_width = narrowest;
	}
	break;
	case WV_DISPLAY_BLOCK:
	case WV_DISPLAY_FLEX:
	case WV_DISPLAY_TABLE_CELL:
	case WV_DISPLAY_TABLE_ROW:
		if (wv_box_is_replaced(el) || wv_box_is_floats_holder(el))
		{
			ret_width = wv_box_render(el, line_left, line_top, line_right - line_left, false) + line_left +
			            (max_width - line_right);
		}
		else
		{
			ret_width = wv_box_render(el, 0, line_top, max_width, false);
		}
		break;
	case WV_DISPLAY_INLINE_FLEX:
		ret_width = wv_box_render(el, line_left, line_top, line_right - line_left, false);
		break;
	case WV_DISPLAY_NONE:
	case WV_DISPLAY_INLINE:
	case WV_DISPLAY_INLINE_BLOCK:
	case WV_DISPLAY_TABLE_COLUMN:
	case WV_DISPLAY_TABLE_COLUMN_GROUP:
	case WV_DISPLAY_TABLE_FOOTER_GROUP:
	case WV_DISPLAY_TABLE_HEADER_GROUP:
	case WV_DISPLAY_TABLE_ROW_GROUP:
	case WV_DISPLAY_INLINE_TEXT:
	case WV_DISPLAY_CONTENTS: ret_width = 0; break;
	}

	/* The margin its layout found its first child's collapsing into it collapses with the one above too, which
	   its last layout's margin stood in for until now. */
	if (!wv_box_is_inline_box(el) && el->margins.top != margin_before)
	{
		const int shift = wv_max(0, collapse_shift(b, el->margins.top));
		if (shift != shifted)
		{
			wv_line_y_shift(WV_BACK(&b->boxes), shifted - shift);
			el->pos.y += shifted - shift;
			wv_box_update_floats(b, shifted - shift, el);
		}
	}

	wv_line_add_element(WV_BACK(&b->boxes), el);

	if (wv_box_is_inline_box(el) && !el->skip)
	{
		ret_width = wv_box_right(el) + (max_width - line_right);
	}
	return ret_width;
}

int wv_box_place_element(wv_box* b, wv_box* el, int max_width)
{
	if (wv_box_display(el) == WV_DISPLAY_NONE)
	{
		return 0;
	}
	if (wv_box_display(el) == WV_DISPLAY_INLINE)
	{
		return wv_box_render_inline(el, b, max_width);
	}

	const wv_element_position el_position = wv_box_position(el, NULL);
	if (el_position == WV_ELEMENT_POSITION_ABSOLUTE || el_position == WV_ELEMENT_POSITION_FIXED)
	{
		int line_top = 0;
		if (b->boxes.len)
		{
			const wv_line_box* last = WV_BACK(&b->boxes);
			if (last->type == WV_BOX_LINE)
			{
				line_top = last->box_top;
				if (!wv_line_is_empty(last))
				{
					line_top += wv_box_line_height(b);
				}
			}
			else
			{
				line_top = wv_line_bottom(last);
			}
		}
		(void)wv_box_render(el, 0, line_top, max_width, false);
		return 0;
	}

	int ret_width = 0;
	switch (wv_box_float(el))
	{
	case WV_FLOAT_LEFT:
	{
		const int line_top = wv_box_get_cleared_top(b, el, last_line_top(b));
		int line_left = 0;
		int line_right = max_width;
		wv_box_get_line_left_right(b, line_top, max_width, &line_left, &line_right);

		(void)wv_box_render(el, line_left, line_top, line_right, false);
		if (wv_box_right(el) > line_right)
		{
			const int new_top = wv_box_find_next_line_top(b, wv_box_top(el), wv_box_width(el), max_width);
			el->pos.x = wv_box_get_line_left(b, new_top) + wv_box_cm_left(el);
			el->pos.y = new_top + wv_box_cm_top(el);
		}
		wv_box_add_float(b, el, 0, 0);
		ret_width = fix_line_width(b, max_width, WV_FLOAT_LEFT);
		if (!ret_width)
		{
			ret_width = wv_box_right(el);
		}
	}
	break;
	case WV_FLOAT_RIGHT:
	{
		const int line_top = wv_box_get_cleared_top(b, el, last_line_top(b));
		int line_left = 0;
		int line_right = max_width;
		wv_box_get_line_left_right(b, line_top, max_width, &line_left, &line_right);

		(void)wv_box_render(el, 0, line_top, line_right, false);
		if (line_left + wv_box_width(el) > line_right)
		{
			const int new_top = wv_box_find_next_line_top(b, wv_box_top(el), wv_box_width(el), max_width);
			el->pos.x = wv_box_get_line_right(b, new_top, max_width) - wv_box_width(el) + wv_box_cm_left(el);
			el->pos.y = new_top + wv_box_cm_top(el);
		}
		else
		{
			el->pos.x = line_right - wv_box_width(el) + wv_box_cm_left(el);
		}
		wv_box_add_float(b, el, 0, 0);
		ret_width = fix_line_width(b, max_width, WV_FLOAT_RIGHT);
		if (!ret_width)
		{
			line_left = 0;
			line_right = max_width;
			wv_box_get_line_left_right(b, line_top, max_width, &line_left, &line_right);
			ret_width = max_width - line_right;
		}
	}
	break;
	case WV_FLOAT_NONE: ret_width = place_in_flow(b, el, max_width); break;
	}
	return ret_width;
}

int wv_box_finish_last_box(wv_box* b, bool end_of_render)
{
	int line_top = 0;
	if (b->boxes.len)
	{
		wv_line_finish(WV_BACK(&b->boxes), end_of_render);
		if (wv_line_is_empty(WV_BACK(&b->boxes)))
		{
			line_top = WV_BACK(&b->boxes)->box_top;
			b->boxes.len--;
		}
		if (b->boxes.len)
		{
			line_top = wv_line_bottom(WV_BACK(&b->boxes));
		}
	}
	return line_top;
}

/* A new line box at the end of b's, reusing one an earlier layout made. */
static wv_line_box* push_line(wv_box* b, wv_box_type type, int top, int left, int right, int line_height,
                              wv_font_metrics fm, wv_text_align align)
{
	dd_arena* a = &b->doc->boxes;
	wv_line_box* l = NULL;
	if (b->boxes.len < b->lines_made)
	{
		l = b->boxes.p[b->boxes.len++];
	}
	else
	{
		l = (wv_line_box*)dd_arena_alloc(a, sizeof *l, 8);
		if (l == NULL || !WV_PUSH(a, &b->boxes, l))
		{
			return NULL;
		}
		b->lines_made = b->boxes.len;
	}
	l->type = type;
	l->arena = a;
	l->box_top = top;
	l->box_left = left;
	l->box_right = right;
	l->element = NULL;
	l->items.len = 0;
	l->height = 0;
	l->width = 0;
	l->font_metrics = fm;
	l->line_height = line_height;
	l->baseline = 0;
	l->text_align = align;
	return l;
}

int wv_box_new_box(wv_box* b, const wv_box* el, int max_width)
{
	int line_top = wv_box_get_cleared_top(b, el, wv_box_finish_last_box(b, false));

	int line_left = 0;
	int line_right = max_width;
	wv_box_get_line_left_right(b, line_top, max_width, &line_left, &line_right);

	if (wv_box_is_inline_box(el) || wv_box_is_floats_holder(el))
	{
		if (wv_box_width(el) > line_right - line_left)
		{
			line_top = wv_box_find_next_line_top(b, line_top, wv_box_width(el), max_width);
			line_left = 0;
			line_right = max_width;
			wv_box_get_line_left_right(b, line_top, max_width, &line_left, &line_right);
		}
	}

	int first_line_margin = 0;
	if (!b->boxes.len && wv_box_marker_style(b) != WV_LIST_STYLE_TYPE_NONE &&
	    b->css->inherited.list_style_position == WV_LIST_STYLE_POSITION_INSIDE)
	{
		first_line_margin = b->css->font_size;
	}

	if (wv_box_is_inline_box(el))
	{
		int text_indent = 0;
		if (wv_length_val(&b->css->inherited.text_indent) != 0 && !has_line_box(b))
		{
			text_indent = wv_length_calc_percent(&b->css->inherited.text_indent, max_width);
		}
		wv_font_metrics fm;
		(void)wv_box_get_font(b, &fm);
		(void)push_line(b, WV_BOX_LINE, line_top, line_left + first_line_margin + text_indent, line_right,
		                wv_box_line_height(b), fm, b->css->inherited.text_align);
	}
	else
	{
		(void)push_line(b, WV_BOX_BLOCK, line_top, line_left, line_right, wv_box_line_height(b), b->css->font_metrics,
		                b->css->inherited.text_align);
	}
	return line_top;
}

int wv_box_get_cleared_top(wv_box* b, const wv_box* el, int line_top)
{
	int fh = 0;
	switch (wv_box_clear(el))
	{
	case WV_CLEAR_LEFT: fh = wv_box_get_left_floats_height(b); break;
	case WV_CLEAR_RIGHT: fh = wv_box_get_right_floats_height(b); break;
	case WV_CLEAR_BOTH: fh = wv_box_get_floats_height(b, WV_FLOAT_NONE); break;
	case WV_CLEAR_NONE:
		if (wv_box_float(el) != WV_FLOAT_NONE)
		{
			fh = wv_box_get_floats_height(b, wv_box_float(el));
		}
		break;
	}
	return fh && fh > line_top ? fh : line_top;
}

bool wv_box_is_floats_holder(const wv_box* b)
{
	if (wv_box_is_text(b))
	{
		return false;
	}
	const wv_computed* cs = b->css;
	return cs->display == WV_DISPLAY_INLINE_BLOCK || cs->display == WV_DISPLAY_FLEX ||
	       cs->display == WV_DISPLAY_INLINE_FLEX || cs->display == WV_DISPLAY_TABLE_CELL ||
	       cs->display == WV_DISPLAY_TABLE_CAPTION || cs->display == WV_DISPLAY_TABLE || cs->grid_container ||
	       cs->flow_root || (b->parent && wv_box_lays_out_items(b->parent)) || !b->parent || wv_box_is_body(b) ||
	       cs->float_side != WV_FLOAT_NONE || cs->position == WV_ELEMENT_POSITION_ABSOLUTE ||
	       cs->position == WV_ELEMENT_POSITION_FIXED || cs->overflow > WV_OVERFLOW_VISIBLE;
}

/* Where the marker goes, relative to this list item's content box. */
static void place_marker(wv_box* b)
{
	wv_box* marker = b->marker;
	const bool outside = b->css->inherited.list_style_position == WV_LIST_STYLE_POSITION_OUTSIDE;
	if (marker->text_len)
	{
		/* Set before the first line, as a bullet is, and level with its text. */
		marker->pos.width = marker->size.width;
		marker->pos.height = marker->size.height;
		marker->pos.x = outside ? -marker->pos.width : 0;
		marker->pos.y = (wv_box_line_height(b) - b->css->font_metrics.height) / 2;
		return;
	}

	wv_size img_size = {0, 0};
	const wv_image* image = list_image_of(b);
	if (image)
	{
		img_size = wv_image_size(image);
	}

	const int ln_height = wv_box_line_height(b);
	const int sz_font = b->css->font_size;
	wv_pos* pos = &marker->pos;
	pos->x = 0;
	pos->width = sz_font - sz_font * 2 / 3;
	pos->height = sz_font - sz_font * 2 / 3;
	pos->y = ln_height / 2 - pos->height / 2;

	if (img_size.width && img_size.height)
	{
		if (pos->y + img_size.height > b->pos.height)
		{
			pos->y = b->pos.height - img_size.height;
		}
		if (img_size.width > pos->width)
		{
			pos->x -= img_size.width - pos->width;
		}
		pos->width = img_size.width;
		pos->height = img_size.height;
	}
	if (outside)
	{
		pos->x -= sz_font;
	}
}

bool wv_box_fetch_positioned(wv_box* b)
{
	bool ret = false;
	b->positioned.len = 0;
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		wv_box* el = b->children.p[i];
		const wv_element_position position = wv_box_position(el, NULL);
		if (position != WV_ELEMENT_POSITION_STATIC)
		{
			wv_box_add_positioned(b, el);
		}
		if (position == WV_ELEMENT_POSITION_ABSOLUTE || position == WV_ELEMENT_POSITION_FIXED)
		{
			ret = true;
		}
		if (wv_box_fetch_positioned(el))
		{
			ret = true;
		}
	}
	return ret;
}

/* Where a positioned box starts on one axis, from its offsets in a containing block `size` long; false where neither
   offset places it, so it stays where the flow would have had it. */
static bool place_axis(int* start, const wv_length* lo, const wv_length* hi, int size, int length, int cm_lo, int cm_hi,
                       bool centred)
{
	const bool from_lo = !wv_length_is_predefined(lo);
	const bool from_hi = !wv_length_is_predefined(hi);
	const int at_lo = from_lo ? wv_length_calc_percent(lo, size) : 0;
	const int at_hi = from_hi ? size - wv_length_calc_percent(hi, size) - length - cm_hi : 0;
	if (from_lo)
	{
		*start = at_lo + cm_lo;
		if (from_hi && centred && at_hi > *start)
		{
			*start += (at_hi - *start) / 2;
		}
		return true;
	}
	if (from_hi)
	{
		*start = at_hi;
	}
	return from_hi;
}

static bool both_auto(const wv_length* lo, const wv_length* hi)
{
	return wv_length_is_predefined(lo) && wv_length_is_predefined(hi);
}

/* Sizes an absolutely positioned or fixed box against its containing block, which it was laid out before the size
   of, and lays it out again where that changes it. */
static void size_positioned(wv_box* el, int cb_width, int cb_height)
{
	const wv_computed* cs = el->css;
	const wv_css_offsets* at = &cs->offsets;
	const bool replaced = wv_box_is_replaced(el);
	const bool table = cs->display == WV_DISPLAY_TABLE || el->type == WV_EL_TABLE_WRAPPER;
	const int cm_x = wv_box_cm_left(el) + wv_box_cm_right(el);
	const int cm_y = wv_box_cm_top(el) + wv_box_cm_bottom(el);
	const int room_x =
		wv_max(0, cb_width - (wv_length_is_predefined(&at->left) ? 0 : wv_length_calc_percent(&at->left, cb_width)) -
	                  (wv_length_is_predefined(&at->right) ? 0 : wv_length_calc_percent(&at->right, cb_width)));
	const int room_y =
		wv_max(0, cb_height - (wv_length_is_predefined(&at->top) ? 0 : wv_length_calc_percent(&at->top, cb_height)) -
	                  (wv_length_is_predefined(&at->bottom) ? 0 : wv_length_calc_percent(&at->bottom, cb_height)));

	int width = el->pos.width;
	bool fit = false;
	if (!wv_length_is_predefined(&cs->width))
	{
		width = limited_width(el, content_size(el, wv_length_size(&cs->width, cb_width), false), cb_width);
	}
	else if (!replaced && !wv_length_is_predefined(&at->left) && !wv_length_is_predefined(&at->right))
	{
		width = limited_width(el, wv_max(0, room_x - cm_x), cb_width);
	}
	else
	{
		fit = !replaced && el->parent && room_x != el->parent->pos.width;
	}

	int height = 0;
	bool has_height = false;
	if (wv_length_has_percent(&cs->height))
	{
		height = content_size(el, wv_length_calc_percent(&cs->height, cb_height), true);
		has_height = true;
	}
	else if (wv_length_is_predefined(&cs->height) && !replaced && !table && !wv_length_is_predefined(&at->top) &&
	         !wv_length_is_predefined(&at->bottom))
	{
		height = wv_max(0, room_y - cm_y);
		has_height = true;
	}
	if (has_height)
	{
		el->given_height = limited_height(el, height);
		el->has_given_height = true;
	}
	if (fit || table)
	{
		(void)wv_box_render(el, 0, 0, table && !fit ? wv_px_add(width, cm_x) : room_x, false);
	}
	else if (width != el->pos.width || (has_height && height != el->pos.height))
	{
		(void)wv_box_render_given(el, 0, 0, cb_width, width);
		el->pos.width = width;
	}
	el->has_given_height = false;
}

void wv_box_render_positioned(wv_box* b, wv_render_type rt)
{
	if (wv_box_is_text(b))
	{
		return;
	}
	const wv_pos wnd_position = b->doc->client_pos;

	for (uint32_t i = 0; i < b->positioned.len; i++)
	{
		wv_box* el = b->positioned.p[i];
		const wv_element_position el_position = wv_box_position(el, NULL);

		bool process = false;
		if (wv_box_display(el) != WV_DISPLAY_NONE)
		{
			if (el_position == WV_ELEMENT_POSITION_ABSOLUTE)
			{
				process = rt != WV_RENDER_FIXED_ONLY;
			}
			else if (el_position == WV_ELEMENT_POSITION_FIXED)
			{
				process = rt != WV_RENDER_NO_FIXED;
			}
		}

		if (process)
		{
			/* A fixed box is placed in the window, any other in the padding box of its nearest positioned ancestor, or
			   with none in the first window full. */
			const bool fixed = el_position == WV_ELEMENT_POSITION_FIXED;
			const bool window = fixed || !b->parent;
			const int cb_width = window ? wnd_position.width : b->pos.width + b->padding.left + b->padding.right;
			const int cb_height = window ? wnd_position.height : b->pos.height + b->padding.top + b->padding.bottom;
			const wv_pos flow = el->pos;
			size_positioned(el, cb_width, cb_height);
			el->pos.x = flow.x;
			el->pos.y = flow.y;

			const wv_css_offsets* at = &el->css->offsets;
			const wv_css_margins* margins = &el->css->margins;
			const bool placed_x = place_axis(&el->pos.x, &at->left, &at->right, cb_width, el->pos.width,
			                                 wv_box_cm_left(el), wv_box_cm_right(el),
			                                 both_auto(&margins->left, &margins->right));
			const bool placed_y = place_axis(&el->pos.y, &at->top, &at->bottom, cb_height, el->pos.height,
			                                 wv_box_cm_top(el), wv_box_cm_bottom(el),
			                                 both_auto(&margins->top, &margins->bottom));
			if (!fixed)
			{
				/* A position is within its parent's content box. */
				int offset_x = b->padding.left;
				int offset_y = b->padding.top;
				for (const wv_box* cur = el->parent; cur && cur != b; cur = cur->parent)
				{
					offset_x += cur->pos.x;
					offset_y += cur->pos.y;
				}
				el->pos.x -= placed_x ? offset_x : 0;
				el->pos.y -= placed_y ? offset_y : 0;
			}

			if (el_position == WV_ELEMENT_POSITION_FIXED)
			{
				wv_pos fixed_pos = {0, 0, 0, 0};
				wv_box_get_redraw_box(el, &fixed_pos, 0, 0);
				wv_doc_add_fixed_box(b->doc, fixed_pos);
			}
		}

		wv_box_render_positioned(el, WV_RENDER_ALL);
	}

	/* Stable, by z-index. */
	for (uint32_t i = 1; i < b->positioned.len; i++)
	{
		wv_box* el = b->positioned.p[i];
		uint32_t j = i;
		while (j > 0 && wv_box_zindex(b->positioned.p[j - 1]) > wv_box_zindex(el))
		{
			b->positioned.p[j] = b->positioned.p[j - 1];
			--j;
		}
		b->positioned.p[j] = el;
	}
}

void wv_box_update_floats(wv_box* b, int dy, wv_box* parent)
{
	if (!wv_box_is_floats_holder(b))
	{
		wv_box_update_floats(b->parent, dy, parent);
		return;
	}
	bool reset_cache = false;
	for (uint32_t i = b->floats_left.len; i-- > 0;)
	{
		wv_floated_box* fb = &b->floats_left.p[i];
		if (wv_box_is_ancestor(fb->el, parent))
		{
			reset_cache = true;
			fb->pos.y += dy;
		}
	}
	if (reset_cache)
	{
		wv_int_cache_invalidate(&b->cache_line_left);
	}
	reset_cache = false;
	for (uint32_t i = b->floats_right.len; i-- > 0;)
	{
		wv_floated_box* fb = &b->floats_right.p[i];
		if (wv_box_is_ancestor(fb->el, parent))
		{
			reset_cache = true;
			fb->pos.y += dy;
		}
	}
	if (reset_cache)
	{
		wv_int_cache_invalidate(&b->cache_line_right);
	}
}
