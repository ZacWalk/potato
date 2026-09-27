/* wv_flex.c - The flex formatting context: items sized from their basis, grown and shrunk along the main axis,
   wrapped into lines, justified and aligned; and the intrinsic widths items are sized from. */

#include "wv_internal.h"

#include <math.h>
#include <stdlib.h>

/* Main sizes count the item's margins, borders and padding. */
typedef struct flex_item
{
	wv_box* el;
	int index;
	int base_size;
	/* base_size without the edges: what an item shrinks in proportion to. */
	int inner_base;
	int min_main;
	int max_main;
	int hypothetical;
	int cross_size;
	double grow;
	double shrink;
	double target;
	bool frozen;
	/* A column's item takes its final main size, whatever its content came to. */
	bool sized;
	int final_main;
} flex_item;

typedef struct flex_line
{
	int start;
	int end;
	int total_main;
	int max_cross;
} flex_line;

static bool is_auto(const wv_length* l)
{
	return wv_length_is_predefined(l);
}

static bool is_px(const wv_length* l)
{
	return !wv_length_is_predefined(l) && !wv_length_has_percent(l);
}

static bool is_flex(const wv_box* b)
{
	return b->css->display == WV_DISPLAY_FLEX || b->css->display == WV_DISPLAY_INLINE_FLEX;
}

static bool flows_in_rows(const wv_computed* cs)
{
	return cs->flex_direction == WV_FLEX_DIRECTION_ROW || cs->flex_direction == WV_FLEX_DIRECTION_ROW_REVERSE;
}

static int frame_x(const wv_box* b)
{
	return b->padding.left + b->borders.left + b->padding.right + b->borders.right;
}

static int cm_x(const wv_box* b)
{
	return wv_box_cm_left(b) + wv_box_cm_right(b);
}

static int cm_y(const wv_box* b)
{
	return wv_box_cm_top(b) + wv_box_cm_bottom(b);
}

/* A width CSS gives b, as its margin box's. */
static int outer_width(const wv_box* b, int size)
{
	const int content = b->css->box_sizing == WV_BOX_SIZING_BORDER_BOX ? wv_max(0, size - frame_x(b)) : size;
	return wv_add_sat(content, cm_x(b));
}

static bool out_of_flow(const wv_box* b)
{
	const wv_element_position position = wv_box_position(b, NULL);
	return position == WV_ELEMENT_POSITION_ABSOLUTE || position == WV_ELEMENT_POSITION_FIXED;
}

static bool counts_in_width(const wv_box* child)
{
	return wv_box_is_text(child) || (wv_box_is_visible(child) && !out_of_flow(child));
}

/* An intrinsic width with b's own width, min-width and max-width applied where they are lengths. */
static int bounded_width(const wv_box* b, int outer)
{
	const wv_computed* cs = b->css;
	if (is_px(&cs->width) && cs->display != WV_DISPLAY_TABLE_CELL)
	{
		outer = outer_width(b, wv_length_size(&cs->width, 0));
	}
	if (is_px(&cs->max_width))
	{
		outer = wv_min(outer, outer_width(b, wv_length_size(&cs->max_width, 0)));
	}
	if (is_px(&cs->min_width) && wv_length_size(&cs->min_width, 0) > 0)
	{
		outer = wv_max(outer, outer_width(b, wv_length_size(&cs->min_width, 0)));
	}
	return outer;
}

static int max_content_width(const wv_box* b)
{
	if (wv_box_is_text(b) || wv_box_is_replaced(b))
	{
		return wv_box_width(b);
	}
	const bool flex = is_flex(b);
	const bool in_a_row = (flex && flows_in_rows(b->css)) || b->css->display == WV_DISPLAY_TABLE_ROW;
	int widest = 0;
	int run = 0;
	int in_run = 0;
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		const wv_box* child = b->children.p[i];
		if (!counts_in_width(child) || (in_a_row && wv_box_is_white_space(child)))
		{
			continue;
		}
		const int width = max_content_width(child);
		const bool inline_level = wv_box_is_text(child) || wv_box_is_inline_box(child) ||
		                          wv_box_float(child) != WV_FLOAT_NONE;
		if (in_a_row || (!flex && inline_level && !wv_box_is_break(child)))
		{
			run = wv_add_sat(run, width);
			in_run++;
			continue;
		}
		widest = wv_max(wv_max(widest, run), width);
		run = 0;
	}
	if (flex && in_a_row)
	{
		run = wv_add_sat(run, wv_px_gaps(wv_gap_of(&b->css->column_gap, 0), wv_max(0, in_run - 1)));
	}
	widest = wv_max(widest, run);
	if (b->css->display == WV_DISPLAY_TABLE)
	{
		widest = wv_max(widest, b->pos.width);
	}
	return bounded_width(b, wv_add_sat(widest, cm_x(b)));
}

static bool keeps_on_one_line(const wv_box* b)
{
	const wv_white_space ws = b->css->inherited.white_space;
	return ws == WV_WHITE_SPACE_NOWRAP || ws == WV_WHITE_SPACE_PRE;
}

/* own: with b's own width, min-width and max-width applied. */
static int min_content_width(const wv_box* b, bool own)
{
	if (wv_box_is_text(b))
	{
		return wv_box_width(b);
	}
	if (wv_box_is_replaced(b))
	{
		/* One sized against its container can give way entirely. */
		const wv_computed* cs = b->css;
		const bool gives_way = wv_length_has_percent(&cs->width) || wv_length_has_percent(&cs->max_width);
		return gives_way ? 0 : wv_box_width(b);
	}
	const bool in_a_row = (is_flex(b) && flows_in_rows(b->css) && b->css->flex_wrap == WV_FLEX_WRAP_NOWRAP) ||
	                      b->css->display == WV_DISPLAY_TABLE_ROW;
	const bool one_line = !is_flex(b) && keeps_on_one_line(b);
	int widest = 0;
	int run = 0;
	int in_run = 0;
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		const wv_box* child = b->children.p[i];
		if (!counts_in_width(child) || (!one_line && wv_box_is_white_space(child)))
		{
			continue;
		}
		const int width = min_content_width(child, true);
		if (in_a_row || (one_line && !wv_box_is_break(child) && (wv_box_is_text(child) || wv_box_is_inline_box(child))))
		{
			run = wv_add_sat(run, width);
			in_run++;
			continue;
		}
		widest = wv_max(wv_max(widest, run), width);
		run = 0;
	}
	if (is_flex(b) && in_a_row)
	{
		run = wv_add_sat(run, wv_px_gaps(wv_gap_of(&b->css->column_gap, 0), wv_max(0, in_run - 1)));
	}
	const int outer = wv_add_sat(wv_max(widest, run), cm_x(b));
	return own ? bounded_width(b, outer) : outer;
}

/* The item's intrinsic and min-content widths, from a layout with no width to fill. Kept for the epoch: the item's own
   layout replaces its memo, so measuring it anew each time its row is laid out would double the work at every level
   of nested rows. */
static wv_measured_item measure_row_item(wv_box* item)
{
	const int epoch = item->doc->layout_epoch;
	if (item->cache && item->cache->row_item.epoch == epoch)
	{
		return item->cache->row_item;
	}
	(void)wv_box_render(item, 0, 0, 0, false);
	const wv_measured_item measured = {epoch, wv_max(min_content_width(item, true), max_content_width(item)),
	                                   min_content_width(item, false)};
	if (item->cache)
	{
		item->cache->row_item = measured;
	}
	return measured;
}

int wv_box_max_content_width(wv_box* b)
{
	return measure_row_item(b).base_size;
}

/* The height of what is in a box laid out at a height of its own. A flex or grid container's children may be stretched
   to that height, so what is in them counts instead. */
static int content_height(const wv_box* b)
{
	int bottom = wv_box_get_floats_height(b, WV_FLOAT_NONE);
	if (b->boxes.len)
	{
		return wv_max(bottom, wv_line_bottom(WV_BACK(&b->boxes)));
	}
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		const wv_box* child = b->children.p[i];
		if (!counts_in_width(child))
		{
			continue;
		}
		const bool own = wv_box_is_text(child) || wv_box_is_replaced(child) || !is_auto(&child->css->height) ||
		                 !wv_box_lays_out_items(b);
		const int height = own ? child->pos.height : wv_min(child->pos.height, content_height(child));
		const int below = child->padding.bottom + child->borders.bottom + child->margins.bottom;
		bottom = wv_max(bottom, wv_px_add(wv_px_add(child->pos.y, height), below));
	}
	return bottom;
}

/* The least height a column's item shrinks to, edges included: its min-height, or, when that is auto and the item clips
   nothing, the height of its content, if its own height is no less. The item is already laid out. */
static int column_min_height(const wv_box* item)
{
	const wv_computed* cs = item->css;
	if (is_auto(&cs->min_height))
	{
		if (cs->overflow != WV_OVERFLOW_VISIBLE)
		{
			return 0;
		}
		if (is_auto(&cs->height) || wv_box_is_replaced(item) || cs->display == WV_DISPLAY_TABLE)
		{
			return wv_box_height(item);
		}
		return wv_min(wv_box_height(item), wv_add_sat(content_height(item), cm_y(item)));
	}
	int limit = 0;
	return wv_box_height_limit(item, &cs->min_height, &limit) ? wv_add_sat(limit, cm_y(item)) : 0;
}

/* The main sizes of a line's items in `room`, less its gaps: each grows or shrinks by its factors' share, and one that
   meets its least or greatest size keeps it while the others share again (CSS Flexbox 9.7). */
static void resolve_main_sizes(flex_item* items, const flex_line* line, int room)
{
	double hypothetical = 0.0;
	for (int i = line->start; i < line->end; i++)
	{
		hypothetical += items[i].hypothetical;
	}
	const bool growing = hypothetical < (double)room;
	double initial_free = (double)room;
	for (int i = line->start; i < line->end; i++)
	{
		flex_item* item = &items[i];
		const double factor = growing ? item->grow : item->shrink;
		item->frozen = !(factor > 0.0) ||
		               (growing ? item->base_size > item->hypothetical : item->base_size < item->hypothetical);
		item->target = item->frozen ? item->hypothetical : item->base_size;
		initial_free -= item->target;
	}

	/* Each pass freezes an item at least. */
	for (int pass = line->start; pass < line->end; pass++)
	{
		double free_space = (double)room;
		double factors = 0.0;
		double weights = 0.0;
		for (int i = line->start; i < line->end; i++)
		{
			const flex_item* item = &items[i];
			free_space -= item->frozen ? item->target : item->base_size;
			if (!item->frozen)
			{
				factors += growing ? item->grow : item->shrink;
				weights += growing ? item->grow : item->shrink * item->inner_base;
			}
		}
		if (!(factors > 0.0))
		{
			break;
		}
		if (factors < 1.0 && fabs(initial_free * factors) < fabs(free_space))
		{
			free_space = initial_free * factors;
		}
		double violation = 0.0;
		for (int i = line->start; i < line->end; i++)
		{
			flex_item* item = &items[i];
			if (item->frozen)
			{
				continue;
			}
			const double weight = growing ? item->grow : item->shrink * item->inner_base;
			const double wanted = item->base_size + (weights > 0.0 ? free_space * (weight / weights) : 0.0);
			item->target = fmax(fmin(wanted, item->max_main), item->min_main);
			violation += item->target - wanted;
		}
		for (int i = line->start; i < line->end; i++)
		{
			flex_item* item = &items[i];
			if (!item->frozen)
			{
				item->frozen = fabs(violation) < 0.001 ||
				               (violation > 0.0 ? item->target <= item->min_main : item->target >= item->max_main);
			}
		}
	}

	/* In whole pixels that add up to what the shares do. */
	double edge = 0.0;
	double rounded = 0.0;
	for (int i = line->start; i < line->end; i++)
	{
		edge += items[i].target;
		const double next = floor(edge + 0.01);
		items[i].final_main = wv_px_d(next - rounded);
		rounded = next;
	}
}

void wv_justify(wv_flex_justify_content jc, int remaining, int item_count, int* main_offset, int* gap_extra)
{
	*main_offset = 0;
	*gap_extra = 0;
	switch (jc)
	{
	case WV_FLEX_JUSTIFY_CONTENT_STRETCH:
	case WV_FLEX_JUSTIFY_CONTENT_FLEX_START: break;
	case WV_FLEX_JUSTIFY_CONTENT_FLEX_END: *main_offset = remaining; break;
	case WV_FLEX_JUSTIFY_CONTENT_CENTER: *main_offset = remaining / 2; break;
	case WV_FLEX_JUSTIFY_CONTENT_SPACE_BETWEEN:
		if (item_count > 1)
		{
			*gap_extra = remaining / (item_count - 1);
		}
		break;
	case WV_FLEX_JUSTIFY_CONTENT_SPACE_AROUND:
		if (item_count > 0)
		{
			const int space = remaining / item_count;
			*main_offset = space / 2;
			*gap_extra = space;
		}
		break;
	case WV_FLEX_JUSTIFY_CONTENT_SPACE_EVENLY:
		if (item_count > 0)
		{
			const int space = remaining / (item_count + 1);
			*main_offset = space;
			*gap_extra = space;
		}
		break;
	}
}

static wv_flex_align_items align_of(const wv_box* item, const wv_computed* container)
{
	const wv_flex_align_items align = item->css->align_self;
	return align == WV_FLEX_ALIGN_ITEMS_AUTO ? container->align_items : align;
}

static int auto_count(const wv_length* lo, const wv_length* hi)
{
	return (is_auto(lo) ? 1 : 0) + (is_auto(hi) ? 1 : 0);
}

/* Where an item starts in `extra` spare pixels across its line: its auto margins take them before its alignment. */
static int cross_start(wv_flex_align_items align, const wv_length* lo, const wv_length* hi, int extra)
{
	if (extra > 0 && auto_count(lo, hi) > 0)
	{
		return is_auto(lo) ? (is_auto(hi) ? extra / 2 : extra) : 0;
	}
	switch (align)
	{
	case WV_FLEX_ALIGN_ITEMS_FLEX_END: return extra;
	case WV_FLEX_ALIGN_ITEMS_CENTER: return extra / 2;
	case WV_FLEX_ALIGN_ITEMS_FLEX_START:
	case WV_FLEX_ALIGN_ITEMS_BASELINE: /* Approximately: as flex-start. */
	case WV_FLEX_ALIGN_ITEMS_STRETCH:
	case WV_FLEX_ALIGN_ITEMS_AUTO: break;
	}
	return 0;
}

static bool stretches_height(const wv_box* item, wv_flex_align_items align)
{
	const wv_computed* cs = item->css;
	return align == WV_FLEX_ALIGN_ITEMS_STRETCH && is_auto(&cs->height) &&
	       auto_count(&cs->margins.top, &cs->margins.bottom) == 0;
}

static bool is_item(const wv_box* child)
{
	return !wv_box_is_white_space(child) && wv_box_display(child) != WV_DISPLAY_NONE && !out_of_flow(child);
}

static void stretch_row(wv_box* b, int extra)
{
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		wv_box* child = b->children.p[i];
		if (!is_item(child))
		{
			continue;
		}
		const wv_flex_align_items align = align_of(child, b->css);
		if (stretches_height(child, align))
		{
			const int old = b->pos.height - extra - cm_y(child);
			/* One shorter than its line was held by its max-height. */
			if (child->pos.height >= old)
			{
				wv_box_stretch(child, wv_add_sat(child->pos.height, extra));
			}
			continue;
		}
		const wv_css_margins* margins = &child->css->margins;
		child->pos.y += cross_start(align, &margins->top, &margins->bottom, extra);
	}
}

static void stretch_column(wv_box* b, int extra)
{
	double grow = 0.0;
	int autos = 0;
	int count = 0;
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		const wv_box* child = b->children.p[i];
		if (is_item(child))
		{
			grow += fmin((double)child->css->flex_grow, 1e9);
			autos += auto_count(&child->css->margins.top, &child->css->margins.bottom);
			count++;
		}
	}
	int offset = 0;
	int between = 0;
	if (!(grow > 0.0) && autos == 0)
	{
		wv_justify(b->css->justify_content, extra, count, &offset, &between);
	}
	double shift = offset;
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		wv_box* child = b->children.p[i];
		if (!is_item(child))
		{
			continue;
		}
		if (grow > 0.0)
		{
			child->pos.y += (int)shift;
			const double share = (double)extra * fmin((double)child->css->flex_grow, 1e9) / grow;
			if (share >= 1.0)
			{
				wv_box_stretch(child, wv_add_sat(child->pos.height, (int)share));
			}
			shift += share;
		}
		else if (autos > 0)
		{
			const double share = (double)extra / autos;
			shift += is_auto(&child->css->margins.top) ? share : 0.0;
			child->pos.y += (int)shift;
			shift += is_auto(&child->css->margins.bottom) ? share : 0.0;
		}
		else
		{
			child->pos.y += (int)shift;
			shift += between;
		}
	}
}

/* Whether how b lays out what is in it depends on its own height. */
static bool depends_on_height(const wv_box* b)
{
	if (b->css->grid_container)
	{
		return true;
	}
	for (uint32_t i = 0; i < b->children.len; i++)
	{
		const wv_box* child = b->children.p[i];
		if (is_item(child) && !wv_box_is_text(child) && wv_length_has_percent(&child->css->height))
		{
			return true;
		}
	}
	return false;
}

/* Laid out again at the height it was stretched to, where it is. Within others being laid out so, each is laid out
   once more for every one of them, so only so many deep. */
static void relayout_at_height(wv_box* b, int height)
{
	const wv_pos pos = b->pos;
	const wv_margins margins = b->margins;
	const int available = b->cache && b->cache->memo.max_width > 0 ? b->cache->memo.max_width : pos.width;
	b->given_height = height;
	b->has_given_height = true;
	++b->doc->stretch_depth;
	(void)wv_box_render_given(b, 0, 0, available, pos.width);
	--b->doc->stretch_depth;
	b->has_given_height = false;
	b->pos = pos;
	b->pos.height = height;
	b->margins = margins;
}

void wv_box_stretch(wv_box* b, int height)
{
	const int extra = height - b->pos.height;
	if (extra > 0 && b->doc->stretch_depth < 2 && !wv_box_is_text(b) && !wv_box_is_replaced(b) &&
	    b->css->display != WV_DISPLAY_TABLE && b->type != WV_EL_TABLE_WRAPPER && depends_on_height(b))
	{
		relayout_at_height(b, height);
		return;
	}
	b->pos.height = height;
	if (extra <= 0 || wv_box_is_text(b) || !is_flex(b) || b->flex_lines != 1)
	{
		return;
	}
	if (flows_in_rows(b->css))
	{
		stretch_row(b, extra);
	}
	else if (b->css->flex_direction == WV_FLEX_DIRECTION_COLUMN)
	{
		stretch_column(b, extra);
	}
	/* Its memo describes the children where they were. */
	if (b->cache)
	{
		b->cache->memo.epoch = -1;
	}
}

typedef WV_VEC(flex_line) flex_lines;
typedef WV_VEC(flex_item) flex_items;

static bool add_line(dd_arena* a, flex_lines* lines, int start, int end, int total_main)
{
	const flex_line line = {start, end, total_main, 0};
	return WV_PUSH(a, lines, line);
}

static int by_order(const void* a, const void* b)
{
	const flex_item* x = (const flex_item*)a;
	const flex_item* y = (const flex_item*)b;
	const int ox = x->el->css->order;
	const int oy = y->el->css->order;
	return ox != oy ? (ox < oy ? -1 : 1) : x->index - y->index;
}

/* A row's item: its base, least and greatest widths in a container `width` wide. */
static void size_row_item(flex_item* fi, int width)
{
	wv_box* child = fi->el;
	const wv_computed* cs = child->css;
	const wv_length* basis = &cs->flex_basis;
	const bool measuring = width <= 0;

	wv_measured_item measured = {0};
	const bool by_basis = !is_auto(basis) && !(measuring && wv_length_has_percent(basis));
	const bool by_width = !by_basis && !is_auto(&cs->width) && !(measuring && wv_length_has_percent(&cs->width));
	const bool automatic = is_auto(&cs->min_width);
	const bool clips = cs->overflow != WV_OVERFLOW_VISIBLE && !wv_box_is_replaced(child);
	if ((!by_basis && !by_width) || (automatic && !clips))
	{
		measured = measure_row_item(child);
	}
	wv_box_resolve_box_edges(child, width);

	fi->base_size = by_basis   ? outer_width(child, wv_length_size(basis, width))
	                : by_width ? outer_width(child, wv_length_size(&cs->width, width))
	                           : measured.base_size;
	fi->max_main = WV_MAX_PX;
	if (!is_auto(&cs->max_width) && !(measuring && wv_length_has_percent(&cs->max_width)))
	{
		fi->max_main = outer_width(child, wv_length_size(&cs->max_width, width));
	}
	if (!automatic)
	{
		fi->min_main = outer_width(child, wv_length_size(&cs->min_width, width));
	}
	else
	{
		/* min-width: auto, a flex item's automatic minimum, is its min-content width, or its width if that is less. */
		fi->min_main = clips ? cm_x(child) : wv_min(measured.min_content, fi->max_main);
		if (!clips && !is_auto(&cs->width) && !measuring)
		{
			fi->min_main = wv_min(fi->min_main, outer_width(child, wv_length_size(&cs->width, width)));
		}
	}
}

/* Lays a column's item out in a container `width` wide: across it when it stretches, else as wide as its content. */
static void render_column_item(wv_box* child, const wv_computed* container, int width)
{
	const wv_computed* cs = child->css;
	int given = -1;
	const bool table = cs->display == WV_DISPLAY_TABLE || child->type == WV_EL_TABLE_WRAPPER;
	if (width > 0 && is_auto(&cs->width) && !table)
	{
		const bool stretch = align_of(child, container) == WV_FLEX_ALIGN_ITEMS_STRETCH &&
		                     auto_count(&cs->margins.left, &cs->margins.right) == 0;
		int outer = width;
		if (!stretch)
		{
			outer = wv_min(outer, measure_row_item(child).base_size);
		}
		wv_box_resolve_box_edges(child, width);
		if (!is_auto(&cs->max_width))
		{
			outer = wv_min(outer, outer_width(child, wv_length_size(&cs->max_width, width)));
		}
		if (!is_auto(&cs->min_width))
		{
			outer = wv_max(outer, outer_width(child, wv_length_size(&cs->min_width, width)));
		}
		given = wv_max(0, outer - cm_x(child));
	}
	(void)wv_box_render_given(child, 0, 0, width, given);
}

/* A column's item: its base, least and greatest heights. main: the container's content height, 0 when it is not
   definite, when an item's basis of nothing or of a percentage is its content. */
static void size_column_item(flex_item* fi, const wv_computed* container, int width, int main)
{
	wv_box* child = fi->el;
	const wv_computed* cs = child->css;
	const wv_length* basis = &cs->flex_basis;
	render_column_item(child, container, width);
	fi->base_size = wv_box_height(child);
	if (!is_auto(basis) && (main > 0 || (!wv_length_has_percent(basis) && wv_length_val(basis) > 0)))
	{
		const int frame = cs->box_sizing == WV_BOX_SIZING_BORDER_BOX
		                      ? child->padding.top + child->padding.bottom + child->borders.top + child->borders.bottom
		                      : 0;
		fi->base_size = wv_add_sat(wv_max(0, wv_length_size(basis, main) - frame), cm_y(child));
		fi->sized = true;
	}
	fi->min_main = column_min_height(child);
	int limit = 0;
	fi->max_main = wv_box_height_limit(child, &cs->max_height, &limit) ? wv_add_sat(limit, cm_y(child)) : WV_MAX_PX;
}

static void undo_auto_margins(wv_box* el)
{
	const wv_css_margins* margins = &el->css->margins;
	el->margins.left = is_auto(&margins->left) ? 0 : el->margins.left;
	el->margins.right = is_auto(&margins->right) ? 0 : el->margins.right;
	el->margins.top = is_auto(&margins->top) ? 0 : el->margins.top;
	el->margins.bottom = is_auto(&margins->bottom) ? 0 : el->margins.bottom;
}

int wv_box_layout_flex(wv_box* b, int x, int y, int max_width)
{
	const wv_computed* cs = b->css;
	const int parent_width = max_width;
	dd_arena* scratch = &b->doc->scratch;

	wv_box_resolve_box_edges(b, parent_width);

	memset(&b->pos, 0, sizeof b->pos);
	b->pos.x = x + wv_box_cm_left(b);
	b->pos.y = y + wv_box_cm_top(b);

	const bool measuring = max_width <= 0;
	const bool given = b->given_width >= 0;
	const bool has_width = !is_auto(&cs->width) && !(measuring && wv_length_has_percent(&cs->width));
	bool fits = false;
	int min_width = 0;
	if (given)
	{
		max_width = b->given_width;
	}
	else
	{
		if (has_width)
		{
			max_width = outer_width(b, wv_box_calc_width(b, parent_width)) - cm_x(b);
		}
		else if (max_width)
		{
			max_width = wv_max(0, max_width - cm_x(b));
			fits = cs->display == WV_DISPLAY_INLINE_FLEX || cs->float_side != WV_FLOAT_NONE || out_of_flow(b);
		}
		if (!is_auto(&cs->max_width) && !(measuring && wv_length_has_percent(&cs->max_width)))
		{
			max_width = wv_min(max_width, outer_width(b, wv_length_size(&cs->max_width, parent_width)) - cm_x(b));
		}
		min_width = wv_max(0, outer_width(b, wv_length_size(&cs->min_width, parent_width)) - cm_x(b));
		if (!measuring || is_px(&cs->min_width))
		{
			max_width = wv_max(max_width, min_width);
		}
	}

	wv_box_calc_outlines(b, parent_width);

	const bool is_row = flows_in_rows(cs);
	const bool is_reverse = cs->flex_direction == WV_FLEX_DIRECTION_ROW_REVERSE ||
	                        cs->flex_direction == WV_FLEX_DIRECTION_COLUMN_REVERSE;

	/* A row's main size is its width. A column's is its content height when that is definite: with none, there is no
	   free space to share out, and the items keep their sizes. */
	int height = 0;
	int least_height = 0;
	const bool height_definite = wv_box_get_predefined_height(b, &height);
	height = height_definite ? wv_max(0, height) : 0;
	(void)wv_box_height_limit(b, &cs->min_height, &least_height);
	int max_height = 0;
	if (wv_box_height_limit(b, &cs->max_height, &max_height) && height_definite)
	{
		height = wv_min(height, max_height);
	}
	height = height_definite ? wv_max(height, least_height) : 0;
	const int gap = is_row ? wv_gap_of(&cs->column_gap, max_width) : wv_gap_of(&cs->row_gap, height);
	const int line_gap = is_row ? wv_gap_of(&cs->row_gap, height) : wv_gap_of(&cs->column_gap, max_width);

	const dd_arena_mark mark = dd_arena_save(scratch);
	flex_items items = {0};
	bool incomplete = false;
	bool ordered = false;
	/* Pre-sizing only saves growth: a push it fails to make room for is latched below. */
	(void)WV_RESERVE(scratch, &items, b->children.len);

	/* The flex items: the visible children in normal flow. */
	for (uint32_t c = 0; c < b->children.len; c++)
	{
		wv_box* child = b->children.p[c];
		if (wv_box_is_white_space(child) || wv_box_display(child) == WV_DISPLAY_NONE)
		{
			continue;
		}
		if (out_of_flow(child))
		{
			(void)wv_box_render(child, 0, 0, max_width, false);
			continue;
		}

		flex_item fi;
		memset(&fi, 0, sizeof fi);
		fi.el = child;
		fi.index = (int)c;
		/* Bounded, so that a sum of them stays finite. */
		fi.grow = fmin(fmax((double)child->css->flex_grow, 0.0), 1e30);
		fi.shrink = fmin(fmax((double)child->css->flex_shrink, 0.0), 1e30);
		ordered = ordered || child->css->order != 0;
		if (is_row)
		{
			size_row_item(&fi, max_width);
		}
		else
		{
			size_column_item(&fi, cs, max_width, height);
		}
		fi.inner_base = wv_max(0, fi.base_size - (is_row ? cm_x(child) : cm_y(child)));
		fi.hypothetical = wv_max(wv_min(fi.base_size, fi.max_main), fi.min_main);
		fi.final_main = fi.hypothetical;
		if (!WV_PUSH(scratch, &items, fi))
		{
			incomplete = true;
		}
	}
	const int count = (int)items.len;
	if (ordered && count > 1)
	{
		qsort(items.p, items.len, sizeof *items.p, by_order);
	}

	int content_main = wv_px_gaps(gap, wv_max(0, count - 1));
	int content_cross = 0;
	for (int i = 0; i < count; i++)
	{
		content_main = wv_add_sat(content_main, items.p[i].hypothetical);
		if (!is_row)
		{
			content_cross = wv_max(content_cross, wv_box_width(items.p[i].el));
		}
	}
	if (fits)
	{
		const int content = is_row ? content_main : content_cross;
		const int fitted = wv_max(wv_min(max_width, content), min_width);
		if (!is_row && fitted < max_width)
		{
			for (int i = 0; i < count; i++)
			{
				render_column_item(items.p[i].el, cs, fitted);
			}
		}
		max_width = fitted;
	}
	/* A row being measured is as long as its items would like it to be. */
	const bool free_row = is_row && measuring && max_width <= 0;
	int container_main = free_row ? content_main : is_row ? max_width : height;
	bool shares_space = is_row ? !free_row : height > 0;
	if (!shares_space && content_main < least_height)
	{
		container_main = least_height;
		shares_space = true;
	}

	/* The items wrapped into lines. */
	flex_lines lines = {0};
	int line_start = 0;
	int current_main = 0;
	for (int i = 0; i < count; i++)
	{
		const int with_item = wv_add_sat(wv_add_sat(current_main, i > line_start ? gap : 0), items.p[i].hypothetical);
		if (cs->flex_wrap != WV_FLEX_WRAP_NOWRAP && container_main > 0 && i > line_start && with_item > container_main)
		{
			incomplete = !add_line(scratch, &lines, line_start, i, current_main) || incomplete;
			line_start = i;
			current_main = items.p[i].hypothetical;
			continue;
		}
		current_main = with_item;
	}
	incomplete = !add_line(scratch, &lines, line_start, count, current_main) || incomplete;
	if (incomplete && b->doc->view.diagnostic != NULL)
	{
		b->doc->view.diagnostic(b->doc->view.ctx, (dd_string)DD_STR("Flex layout is incomplete: out of memory."));
	}
	b->flex_lines = (int)lines.len;

	for (uint32_t l = 0; shares_space && l < lines.len; l++)
	{
		const flex_line* line = &lines.p[l];
		const int gaps = wv_px_gaps(gap, wv_max(0, line->end - line->start - 1));
		resolve_main_sizes(items.p, line, container_main - gaps);
	}

	/* Laid out at their final sizes, which gives their cross sizes. */
	for (int i = 0; i < count; i++)
	{
		flex_item* item = &items.p[i];
		wv_box* el = item->el;
		if (is_row)
		{
			const bool table = el->css->display == WV_DISPLAY_TABLE || el->type == WV_EL_TABLE_WRAPPER;
			const int content = wv_max(0, item->final_main - cm_x(el));
			(void)wv_box_render_given(el, 0, 0, table ? item->final_main : max_width, table ? -1 : content);
			undo_auto_margins(el);
			el->pos.width = content;
			item->cross_size = wv_box_height(el);
			continue;
		}
		undo_auto_margins(el);
		if (shares_space || item->sized)
		{
			wv_box_stretch(el, wv_max(0, item->final_main - cm_y(el)));
		}
		item->cross_size = wv_box_width(el);
	}

	int cross_total = wv_px_gaps(line_gap, wv_max(0, (int)lines.len - 1));
	for (uint32_t l = 0; l < lines.len; l++)
	{
		flex_line* line = &lines.p[l];
		for (int i = line->start; i < line->end; i++)
		{
			line->max_cross = wv_max(line->max_cross, items.p[i].cross_size);
		}
		cross_total = wv_px_add(cross_total, line->max_cross);
	}

	/* The lines share the room their container has across them. */
	const int cross_room = is_row ? (height_definite ? height : least_height) : max_width;
	const int cross_spare = cross_room - cross_total;
	const bool places_lines = cs->flex_wrap != WV_FLEX_WRAP_NOWRAP &&
	                          cs->align_content != WV_FLEX_JUSTIFY_CONTENT_STRETCH;
	int cross_offset = 0;
	int cross_between = 0;
	if (places_lines)
	{
		wv_justify(cs->align_content, wv_max(0, cross_spare), (int)lines.len, &cross_offset, &cross_between);
	}
	for (uint32_t l = 0; !places_lines && l < lines.len; l++)
	{
		if (cross_spare > 0)
		{
			lines.p[l].max_cross += cross_spare / (int)lines.len;
		}
		else if (lines.len == 1 && cross_room > 0 && (height_definite || !is_row))
		{
			lines.p[l].max_cross = cross_room;
		}
	}

	/* Placed. */
	for (uint32_t l = 0; l < lines.len; l++)
	{
		const flex_line* line = &lines.p[l];
		const int item_count = line->end - line->start;
		int used_main = wv_px_gaps(gap, wv_max(0, item_count - 1));
		int autos = 0;
		for (int i = line->start; i < line->end; i++)
		{
			const wv_css_margins* margins = &items.p[i].el->css->margins;
			used_main = wv_px_add(used_main, items.p[i].final_main);
			autos += is_row ? auto_count(&margins->left, &margins->right) : auto_count(&margins->top, &margins->bottom);
		}
		const int remaining = wv_max(0, container_main - used_main);
		const int whole_main = wv_max(container_main, used_main);

		int main_offset = 0;
		int gap_extra = 0;
		int auto_share = 0;
		if (autos > 0)
		{
			auto_share = remaining / autos;
		}
		else
		{
			wv_justify(cs->justify_content, remaining, item_count, &main_offset, &gap_extra);
		}

		for (int i = line->start; i < line->end; i++)
		{
			flex_item* item = &items.p[i];
			wv_box* el = item->el;
			const wv_css_margins* margins = &el->css->margins;
			const wv_flex_align_items align = align_of(el, cs);

			if (is_row && stretches_height(el, align) && line->max_cross > item->cross_size)
			{
				int stretched = line->max_cross - cm_y(el);
				int limit = 0;
				if (wv_box_height_limit(el, &el->css->max_height, &limit))
				{
					stretched = wv_min(stretched, limit);
				}
				if (stretched > el->pos.height)
				{
					wv_box_stretch(el, stretched);
				}
			}
			const wv_length* cross_lo = is_row ? &margins->top : &margins->left;
			const wv_length* cross_hi = is_row ? &margins->bottom : &margins->right;
			const int item_cross = cross_offset +
			                       cross_start(align, cross_lo, cross_hi, line->max_cross - item->cross_size);

			main_offset = wv_px_add(main_offset, is_auto(is_row ? &margins->left : &margins->top) ? auto_share : 0);
			const int item_main = is_reverse ? whole_main - main_offset - item->final_main : main_offset;
			el->pos.x = (is_row ? item_main : item_cross) + wv_box_cm_left(el);
			el->pos.y = (is_row ? item_cross : item_main) + wv_box_cm_top(el);
			main_offset = wv_px_add(main_offset, is_auto(is_row ? &margins->right : &margins->bottom) ? auto_share : 0);
			main_offset = wv_px_add(wv_px_add(main_offset, item->final_main), gap + gap_extra);
		}
		cross_offset = wv_px_add(wv_px_add(cross_offset, line->max_cross), line_gap + cross_between);
	}

	/* The container's size: what its content takes, then its own height and limits. */
	int used_width = is_row ? 0 : content_cross;
	int used_height = 0;
	for (uint32_t l = 0; l < lines.len; l++)
	{
		const flex_line* line = &lines.p[l];
		if (is_row)
		{
			used_width = wv_max(used_width, line->total_main);
			used_height = wv_px_add(used_height, line->max_cross);
			continue;
		}
		int line_main = wv_px_gaps(gap, wv_max(0, line->end - line->start - 1));
		for (int i = line->start; i < line->end; i++)
		{
			line_main = wv_px_add(line_main, items.p[i].final_main);
		}
		used_height = wv_max(used_height, line_main);
	}
	if (is_row)
	{
		used_height = wv_px_add(used_height, wv_px_gaps(line_gap, wv_max(0, (int)lines.len - 1)));
	}
	dd_arena_restore(scratch, mark);

	b->pos.width = max_width > 0 ? max_width : used_width;
	b->pos.height = height_definite ? height : wv_max(used_height, least_height);
	if (!height_definite && !is_auto(&cs->max_height) && wv_box_height_limit(b, &cs->max_height, &max_height))
	{
		b->pos.height = wv_max(wv_min(b->pos.height, max_height), least_height);
	}

	wv_box_calc_outlines(b, parent_width);

	/* Auto margins centre it, or push it to one side. */
	const int margins_auto = auto_count(&cs->margins.left, &cs->margins.right);
	if (margins_auto > 0 && !given && !fits)
	{
		undo_auto_margins(b);
		const int extra = wv_max(0, parent_width - b->pos.width - cm_x(b));
		if (is_auto(&cs->margins.left))
		{
			b->margins.left = extra / margins_auto;
		}
		if (is_auto(&cs->margins.right))
		{
			b->margins.right = extra - (is_auto(&cs->margins.left) ? b->margins.left : 0);
		}
		b->pos.x = x + wv_box_cm_left(b);
		return b->pos.width + cm_x(b);
	}

	/* A container that fills its parent asks only for what its content takes, which is what its parent shrinks to. */
	const int taken = has_width || given || fits ? b->pos.width : wv_max(wv_min(used_width, b->pos.width), min_width);
	return taken + cm_x(b);
}
