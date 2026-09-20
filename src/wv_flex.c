/* wv_flex.c - The flex formatting context: items sized from their basis, grown and shrunk along the main axis,
   wrapped into lines, justified and aligned. */

#include "wv_internal.h"

typedef struct flex_item
{
	wv_box* el;
	int base_size;
	int min_main;
	int cross_size;
	float grow;
	float shrink;
	int final_main;
	int final_cross;
} flex_item;

typedef struct flex_line
{
	int start;
	int end;
	int total_main;
	int max_cross;
} flex_line;

static bool is_row_flex(const wv_box* root)
{
	const wv_computed* cs = root->css;
	return (cs->display == WV_DISPLAY_FLEX || cs->display == WV_DISPLAY_INLINE_FLEX) &&
	       (cs->flex_direction == WV_FLEX_DIRECTION_ROW || cs->flex_direction == WV_FLEX_DIRECTION_ROW_REVERSE);
}

static int max_content_width(const wv_box* root)
{
	if (wv_box_is_text(root) || wv_box_is_replaced(root))
	{
		return wv_box_width(root);
	}
	int content_width = 0;
	if (is_row_flex(root))
	{
		int visible_count = 0;
		for (uint32_t i = 0; i < root->children.len; i++)
		{
			const wv_box* child = root->children.p[i];
			if (wv_box_is_white_space(child) || (!wv_box_is_text(child) && !wv_box_is_visible(child)))
			{
				continue;
			}
			content_width += max_content_width(child);
			++visible_count;
		}
		content_width += root->css->flex_gap * wv_max(0, visible_count - 1);
	}
	else
	{
		int inline_width = 0;
		for (uint32_t i = 0; i < root->children.len; i++)
		{
			const wv_box* child = root->children.p[i];
			if (!wv_box_is_text(child) && !wv_box_is_visible(child))
			{
				continue;
			}
			const int child_width = max_content_width(child);
			if (wv_box_is_text(child) || wv_box_is_inline_box(child))
			{
				inline_width += child_width;
			}
			else
			{
				content_width = wv_max(content_width, inline_width);
				content_width = wv_max(content_width, child_width);
				inline_width = 0;
			}
		}
		content_width = wv_max(content_width, inline_width);
	}
	return content_width + wv_box_cm_left(root) + wv_box_cm_right(root);
}

static int min_content_width(const wv_box* root)
{
	if (wv_box_is_text(root) || wv_box_is_replaced(root))
	{
		return wv_box_width(root);
	}
	int content_width = 0;
	for (uint32_t i = 0; i < root->children.len; i++)
	{
		const wv_box* child = root->children.p[i];
		if (wv_box_is_white_space(child) || (!wv_box_is_text(child) && !wv_box_is_visible(child)))
		{
			continue;
		}
		content_width = wv_max(content_width, min_content_width(child));
	}
	return content_width + wv_box_cm_left(root) + wv_box_cm_right(root);
}

/* The least height a column's item shrinks to, edges included: its min-height, or, when that is auto and the item has
   no height of its own and clips nothing, the height of its content. measured: the item is already laid out. */
static int column_min_height(wv_box* item, int max_width, bool measured)
{
	const wv_computed* cs = item->css;
	const bool automatic = wv_length_is_predefined(&cs->min_height);
	if (automatic && (cs->overflow != WV_OVERFLOW_VISIBLE || !wv_length_is_predefined(&cs->height)))
	{
		return 0;
	}
	if (!measured)
	{
		(void)wv_box_render(item, 0, 0, max_width, false);
	}
	if (automatic)
	{
		return wv_box_height(item);
	}
	int limit = 0;
	return wv_box_height_limit(item, &cs->min_height, &limit)
	           ? wv_add_sat(limit, wv_box_cm_top(item) + wv_box_cm_bottom(item))
	           : 0;
}

/* amount * factor / total, the share of a line's free space or deficit that factor takes. In float, as it always
   was, while that stays finite; in double when a huge flex factor overflows it, where infinity over infinity would
   be NaN. */
static int flex_share(int amount, float factor, float total, double factor_d, double total_d)
{
	const float f = (float)amount * factor / total;
	if (isfinite(total) && isfinite(f))
	{
		return wv_px_d((double)f);
	}
	return wv_px_d((double)amount * factor_d / total_d);
}

static void shrink_line(flex_item* items, const flex_line* line, int deficit)
{
	while (deficit > 0)
	{
		float total_shrink = 0;
		double total_shrink_d = 0.0;
		for (int i = line->start; i < line->end; i++)
		{
			if (items[i].final_main > items[i].min_main)
			{
				total_shrink += items[i].shrink * (float)items[i].base_size;
				total_shrink_d += (double)items[i].shrink * (double)items[i].base_size;
			}
		}
		if (!(total_shrink_d > 0.0))
		{
			break;
		}
		int removed = 0;
		for (int i = line->start; i < line->end; i++)
		{
			if (items[i].final_main <= items[i].min_main)
			{
				continue;
			}
			const float scaled_shrink = items[i].shrink * (float)items[i].base_size;
			const double scaled_shrink_d = (double)items[i].shrink * (double)items[i].base_size;
			const int share = wv_max(1,
			                         flex_share(deficit, scaled_shrink, total_shrink, scaled_shrink_d, total_shrink_d));
			const int shrink_amount = wv_min(share, items[i].final_main - items[i].min_main);
			items[i].final_main -= shrink_amount;
			removed += shrink_amount;
		}
		if (removed == 0)
		{
			break;
		}
		deficit -= wv_min(deficit, removed);
	}
}

static void justify(wv_flex_justify_content jc, int remaining, int item_count, int* main_offset, int* gap_extra)
{
	*main_offset = 0;
	*gap_extra = 0;
	switch (jc)
	{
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

typedef WV_VEC(flex_line) flex_lines;
typedef WV_VEC(flex_item) flex_items;

static bool add_line(dd_arena* a, flex_lines* lines, int start, int end, int total_main)
{
	const flex_line line = {start, end, total_main, 0};
	return WV_PUSH(a, lines, line);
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

	const int edges_x = b->padding.left + b->borders.left + b->padding.right + b->borders.right;
	if (!wv_length_is_predefined(&cs->width))
	{
		int w = wv_box_calc_width(b, parent_width);
		if (cs->box_sizing == WV_BOX_SIZING_BORDER_BOX)
		{
			w -= edges_x;
		}
		max_width = w;
	}
	else if (max_width)
	{
		max_width -= wv_box_cm_left(b) + wv_box_cm_right(b);
	}

	if (!wv_length_is_predefined(&cs->max_width))
	{
		int mw = wv_length_size(&cs->max_width, parent_width);
		if (cs->box_sizing == WV_BOX_SIZING_BORDER_BOX)
		{
			mw -= edges_x;
		}
		if (max_width > mw)
		{
			max_width = mw;
		}
	}

	wv_box_calc_outlines(b, parent_width);

	const bool is_row = cs->flex_direction == WV_FLEX_DIRECTION_ROW ||
	                    cs->flex_direction == WV_FLEX_DIRECTION_ROW_REVERSE;
	const bool is_reverse = cs->flex_direction == WV_FLEX_DIRECTION_ROW_REVERSE ||
	                        cs->flex_direction == WV_FLEX_DIRECTION_COLUMN_REVERSE;
	const int gap = cs->flex_gap;

	/* A row's main size is its width. A column's is its content height when that is definite: with none, there is no
	   free space to share out, and the items keep their sizes. */
	int column_height = 0;
	int definite_height = 0;
	if (!is_row && wv_box_get_predefined_height(b, &definite_height))
	{
		column_height = wv_max(0, definite_height);
	}
	const int container_main = is_row ? max_width : column_height;
	const bool shares_space = is_row || column_height > 0;
	const dd_arena_mark mark = dd_arena_save(scratch);
	flex_items items = {0};
	bool incomplete = false;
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
		const wv_element_position child_pos = wv_box_position(child, NULL);
		if (child_pos == WV_ELEMENT_POSITION_ABSOLUTE || child_pos == WV_ELEMENT_POSITION_FIXED)
		{
			(void)wv_box_render(child, 0, 0, max_width, false);
			continue;
		}

		const wv_computed* ccs = child->css;
		flex_item fi;
		memset(&fi, 0, sizeof fi);
		fi.el = child;
		fi.grow = ccs->flex_grow;
		fi.shrink = ccs->flex_shrink;

		/* The base size. */
		bool measured = false;
		if (!wv_length_is_predefined(&ccs->flex_basis) && wv_length_val(&ccs->flex_basis) > 0)
		{
			fi.base_size = wv_length_has_percent(&ccs->flex_basis) && is_row
			                   ? wv_length_calc_percent(&ccs->flex_basis, max_width)
			                   : (int)wv_length_val(&ccs->flex_basis);
		}
		else if (!wv_length_is_predefined(&ccs->width) && is_row)
		{
			fi.base_size = wv_box_calc_width(child, max_width);
		}
		else
		{
			/* Laid out to measure its intrinsic size, which a column item's own height and edges also decide. */
			const int rendered = wv_box_render(child, 0, 0, is_row ? 0 : max_width, false);
			fi.base_size = is_row ? wv_max(rendered, max_content_width(child)) : wv_box_height(child);
			measured = true;
		}

		fi.final_main = fi.base_size;
		/* min-width: auto, a flex item's automatic minimum, is its min-content width. */
		if (is_row && wv_length_is_predefined(&ccs->min_width))
		{
			fi.min_main = min_content_width(child);
		}
		else if (!is_row)
		{
			fi.min_main = column_min_height(child, max_width, measured);
		}
		if (!WV_PUSH(scratch, &items, fi))
		{
			incomplete = true;
		}
	}

	/* The items wrapped into lines. */
	flex_lines lines = {0};
	const int count = (int)items.len;

	if (cs->flex_wrap == WV_FLEX_WRAP_NOWRAP || container_main <= 0)
	{
		int total = 0;
		for (int i = 0; i < count; i++)
		{
			total = wv_add_sat(total, items.p[i].base_size);
		}
		total = wv_add_sat(total, wv_px_d((double)gap * (double)wv_max(0, count - 1)));
		if (!add_line(scratch, &lines, 0, count, total))
		{
			incomplete = true;
		}
	}
	else
	{
		int current_main = 0;
		int line_start = 0;
		for (int i = 0; i < count; i++)
		{
			const int g = i > line_start ? gap : 0;
			if (wv_add_sat(wv_add_sat(current_main, g), items.p[i].base_size) > container_main && i > line_start)
			{
				if (!add_line(scratch, &lines, line_start, i, current_main))
				{
					incomplete = true;
				}
				line_start = i;
				current_main = items.p[i].base_size;
			}
			else
			{
				current_main = wv_add_sat(wv_add_sat(current_main, g), items.p[i].base_size);
			}
		}
		if (!add_line(scratch, &lines, line_start, count, current_main))
		{
			incomplete = true;
		}
	}
	if (incomplete && b->doc->view.diagnostic != NULL)
	{
		b->doc->view.diagnostic(b->doc->view.ctx, (dd_string)DD_STR("Flex layout is incomplete: out of memory."));
	}

	/* Grown and shrunk. */
	for (uint32_t l = 0; shares_space && l < lines.len; l++)
	{
		const flex_line* line = &lines.p[l];
		const int free_space = container_main - line->total_main;
		if (free_space > 0)
		{
			float total_grow = 0;
			double total_grow_d = 0.0;
			for (int i = line->start; i < line->end; i++)
			{
				total_grow += items.p[i].grow;
				total_grow_d += (double)items.p[i].grow;
			}
			if (total_grow_d > 0.0)
			{
				for (int i = line->start; i < line->end; i++)
				{
					items.p[i].final_main = wv_add_sat(items.p[i].base_size,
					                                   flex_share(free_space, items.p[i].grow, total_grow,
					                                              (double)items.p[i].grow, total_grow_d));
				}
			}
		}
		else if (free_space < 0)
		{
			shrink_line(items.p, line, -free_space);
		}
	}

	/* Laid out at their final sizes, which gives their cross sizes. */
	for (int i = 0; i < count; i++)
	{
		flex_item* item = &items.p[i];
		if (is_row)
		{
			int item_content_width = item->final_main - wv_box_cm_left(item->el) - wv_box_cm_right(item->el);
			if (item_content_width < 0)
			{
				item_content_width = 0;
			}
			(void)wv_box_render(item->el, 0, 0, item->final_main, false);
			item->el->pos.width = item_content_width;
			item->cross_size = wv_box_height(item->el);
		}
		else
		{
			(void)wv_box_render(item->el, 0, 0, max_width, false);
			/* In a column whose height is shared out, an item takes the main size it was given. */
			if (shares_space)
			{
				item->el->pos.height = wv_max(0,
				                              item->final_main - wv_box_cm_top(item->el) - wv_box_cm_bottom(item->el));
			}
			item->cross_size = wv_box_width(item->el);
		}
	}

	for (uint32_t l = 0; l < lines.len; l++)
	{
		flex_line* line = &lines.p[l];
		line->max_cross = 0;
		for (int i = line->start; i < line->end; i++)
		{
			if (items.p[i].cross_size > line->max_cross)
			{
				line->max_cross = items.p[i].cross_size;
			}
		}
	}

	/* Placed. */
	int cross_offset = 0;
	for (uint32_t l = 0; l < lines.len; l++)
	{
		const flex_line* line = &lines.p[l];
		const int item_count = line->end - line->start;
		/* The main space used after growing and shrinking. */
		int used_main = gap * wv_max(0, item_count - 1);
		for (int i = line->start; i < line->end; i++)
		{
			used_main += items.p[i].final_main;
		}
		const int remaining = wv_max(0, container_main - used_main);

		int main_offset = 0;
		int gap_extra = 0;
		justify(cs->justify_content, remaining, item_count, &main_offset, &gap_extra);

		for (int idx = line->start; idx < line->end; idx++)
		{
			const int i = is_reverse ? line->end - 1 - (idx - line->start) : idx;
			flex_item* item = &items.p[i];
			wv_box* el = item->el;

			/* The cross position, from align-items or the item's align-self. */
			int item_cross = cross_offset;
			wv_flex_align_items align = cs->align_items;
			if (el->css->align_self != WV_FLEX_ALIGN_ITEMS_STRETCH)
			{
				align = el->css->align_self;
			}
			const int cross_extra = line->max_cross - item->cross_size;
			switch (align)
			{
			case WV_FLEX_ALIGN_ITEMS_FLEX_START: break;
			case WV_FLEX_ALIGN_ITEMS_FLEX_END: item_cross += cross_extra; break;
			case WV_FLEX_ALIGN_ITEMS_CENTER: item_cross += cross_extra / 2; break;
			case WV_FLEX_ALIGN_ITEMS_BASELINE: break; /* Approximately: as flex-start. */
			case WV_FLEX_ALIGN_ITEMS_STRETCH:
				if (is_row && wv_length_is_predefined(&el->css->height))
				{
					const int stretch_h = line->max_cross - wv_box_cm_top(el) - wv_box_cm_bottom(el);
					if (stretch_h > el->pos.height)
					{
						el->pos.height = stretch_h;
					}
				}
				break;
			}

			if (is_row)
			{
				el->pos.x = main_offset + wv_box_cm_left(el);
				el->pos.y = item_cross + wv_box_cm_top(el);
			}
			else
			{
				el->pos.x = item_cross + wv_box_cm_left(el);
				el->pos.y = main_offset + wv_box_cm_top(el);
			}
			main_offset += item->final_main + gap + gap_extra;
		}
		cross_offset += line->max_cross + gap;
	}

	/* The container's size. */
	if (is_row)
	{
		int used_width = 0;
		int total_height = 0;
		for (uint32_t l = 0; l < lines.len; l++)
		{
			used_width = wv_max(used_width, lines.p[l].total_main);
			total_height += lines.p[l].max_cross;
		}
		b->pos.width = max_width > 0 ? max_width : used_width;
		total_height += gap * wv_max(0, (int)lines.len - 1);
		b->pos.height = total_height;
	}
	else
	{
		b->pos.width = max_width;
		int total_main = 0;
		for (uint32_t l = 0; l < lines.len; l++)
		{
			int line_main = 0;
			for (int i = lines.p[l].start; i < lines.p[l].end; i++)
			{
				line_main += items.p[i].final_main + gap;
			}
			if (items.len)
			{
				line_main -= gap;
			}
			if (line_main > total_main)
			{
				total_main = line_main;
			}
		}
		b->pos.height = total_main;
	}
	dd_arena_restore(scratch, mark);

	/* min-height, max-height and height. */
	int limit = 0;
	if (wv_box_height_limit(b, &cs->min_height, &limit) && b->pos.height < limit)
	{
		b->pos.height = limit;
	}
	if (wv_box_height_limit(b, &cs->max_height, &limit) && b->pos.height > limit)
	{
		b->pos.height = limit;
	}
	if (wv_box_get_predefined_height(b, &definite_height))
	{
		b->pos.height = definite_height;
	}

	wv_box_calc_outlines(b, parent_width);

	/* Auto margins centre it. */
	if (wv_length_is_predefined(&cs->margins.left) && wv_length_is_predefined(&cs->margins.right))
	{
		const int extra = parent_width - b->pos.width - wv_box_cm_left(b) - wv_box_cm_right(b);
		if (extra > 0)
		{
			b->margins.left = extra / 2;
			b->margins.right = extra - b->margins.left;
			b->pos.x = x + wv_box_cm_left(b);
		}
	}

	return b->pos.width + wv_box_cm_left(b) + wv_box_cm_right(b);
}
