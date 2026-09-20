/* wv_table.c - Table layout (CSS 2.1 17): the grid of rows and cells a table's boxes make, column widths from the
   cells' narrowest and widest layouts, spanning cells, row heights and the separated and collapsed border models. */

#include "wv_internal.h"

static wv_table_cell empty_cell(void)
{
	wv_table_cell c;
	memset(&c, 0, sizeof c);
	c.colspan = 1;
	c.rowspan = 1;
	return c;
}

wv_table_grid* wv_box_grid(wv_box* b)
{
	if (!b->grid)
	{
		b->grid = (wv_table_grid*)dd_arena_alloc(&b->doc->boxes, sizeof *b->grid, 8);
	}
	return b->grid;
}

static wv_table_cell* grid_cell(wv_table_grid* g, int col, int row)
{
	if (col >= 0 && col < g->cols_count && row >= 0 && row < g->rows_count)
	{
		return &g->cells.p[row].p[col];
	}
	return NULL;
}

static void grid_clear(wv_table_grid* g)
{
	g->rows_count = 0;
	g->cols_count = 0;
	g->cells.len = 0;
	g->columns.len = 0;
	g->rows.len = 0;
}

static void grid_begin_row(wv_table_grid* g, dd_arena* a, wv_box* row)
{
	const wv_table_cell_row cells = {0};
	(void)WV_PUSH(a, &g->cells, cells);
	wv_table_row r;
	memset(&r, 0, sizeof r);
	r.el_row = row;
	(void)WV_PUSH(a, &g->rows, r);
}

static bool grid_is_rowspanned(const wv_table_grid* g, int r, int c)
{
	for (int row = r - 1; row >= 0; row--)
	{
		const wv_table_cell_row* cells = &g->cells.p[row];
		if (c < (int)cells->len && cells->p[c].rowspan > 1 && cells->p[c].rowspan >= r - row + 1)
		{
			return true;
		}
	}
	return false;
}

/* A span is clamped as HTML clamps it, so a huge value cannot make the grid grow without bound. */
enum
{
	WV_TABLE_MAX_COLSPAN = 1000,
	WV_TABLE_MAX_ROWSPAN = 65534,
};

static int span_attr(const wv_box* el, const char* name, int max)
{
	const long v = wv_stol(wv_box_attr(el, name, "1"), 10, 1);
	return (int)(v < 1 ? 1 : v > max ? max : v);
}

static void grid_add_cell(wv_table_grid* g, dd_arena* a, wv_box* el)
{
	if (!g->cells.len)
	{
		return;
	}
	wv_table_cell cell = empty_cell();
	cell.el = el;
	cell.colspan = span_attr(el, "colspan", WV_TABLE_MAX_COLSPAN);
	cell.rowspan = span_attr(el, "rowspan", WV_TABLE_MAX_ROWSPAN);
	cell.borders = el->borders;

	wv_table_cell_row* back = &WV_BACK(&g->cells);
	while (grid_is_rowspanned(g, (int)g->cells.len - 1, (int)back->len))
	{
		if (!WV_PUSH(a, back, empty_cell()))
		{
			return;
		}
	}
	(void)WV_PUSH(a, back, cell);
	for (int i = 1; i < cell.colspan; i++)
	{
		(void)WV_PUSH(a, back, empty_cell());
	}
}

static void grid_finish(wv_table_grid* g, dd_arena* a)
{
	g->rows_count = (int)g->cells.len;
	g->cols_count = 0;
	for (uint32_t i = 0; i < g->cells.len; i++)
	{
		g->cols_count = wv_max(g->cols_count, (int)g->cells.p[i].len);
	}
	for (uint32_t i = 0; i < g->cells.len; i++)
	{
		while ((int)g->cells.p[i].len < g->cols_count)
		{
			if (!WV_PUSH(a, &g->cells.p[i], empty_cell()))
			{
				break;
			}
		}
	}
	/* What the arena refused, the grid does without. */
	for (uint32_t i = 0; i < g->cells.len; i++)
	{
		g->cols_count = wv_min(g->cols_count, (int)g->cells.p[i].len);
	}
	g->rows_count = wv_min(g->rows_count, (int)g->rows.len);

	g->columns.len = 0;
	for (int i = 0; i < g->cols_count; i++)
	{
		wv_table_column col;
		memset(&col, 0, sizeof col);
		col.css_width = wv_length_predef_of(0);
		if (!WV_PUSH(a, &g->columns, col))
		{
			g->cols_count = i;
			break;
		}
	}

	for (int col = 0; col < g->cols_count; col++)
	{
		wv_table_column* column = &g->columns.p[col];
		for (int row = 0; row < g->rows_count; row++)
		{
			const wv_table_cell* cell = grid_cell(g, col, row);
			if (cell->el)
			{
				/* CSS border-collapse: the wider border wins. */
				column->border_left = wv_max(column->border_left, cell->borders.left);
				column->border_right = wv_max(column->border_right, cell->borders.right);
				g->rows.p[row].border_top = wv_max(g->rows.p[row].border_top, cell->borders.top);
				g->rows.p[row].border_bottom = wv_max(g->rows.p[row].border_bottom, cell->borders.bottom);
			}
			if (cell->el && cell->colspan <= 1)
			{
				const wv_length w = wv_box_css_width(cell->el);
				if (!wv_length_is_predefined(&w))
				{
					column->css_width = w;
					break;
				}
			}
		}
	}

	for (int col = 0; col < g->cols_count; col++)
	{
		for (int row = 0; row < g->rows_count; row++)
		{
			const wv_table_cell* cell = grid_cell(g, col, row);
			if (cell->el && cell->colspan <= 1)
			{
				wv_box_set_css_width(cell->el, g->columns.p[col].css_width);
			}
		}
	}
}

void wv_box_init_table(wv_box* b)
{
	if (b->css->display != WV_DISPLAY_TABLE)
	{
		return;
	}
	wv_table_grid* g = wv_box_grid(b);
	if (!g)
	{
		return;
	}
	dd_arena* a = &b->doc->boxes;
	dd_arena* scratch = &b->doc->scratch;
	const dd_arena_mark mark = dd_arena_save(scratch);
	grid_clear(g);

	wv_box_iter row_iter;
	wv_box_iter_init(&row_iter, b, wv_box_pick_row_group, wv_box_pick_row, scratch);
	for (wv_box* row = wv_box_iter_next(&row_iter, false); row; row = wv_box_iter_next(&row_iter, false))
	{
		grid_begin_row(g, a, row);
		wv_box_iter cell_iter;
		wv_box_iter_init(&cell_iter, row, wv_box_pick_row_group, wv_box_pick_cell, scratch);
		for (wv_box* cell = wv_box_iter_next(&cell_iter, true); cell; cell = wv_box_iter_next(&cell_iter, false))
		{
			grid_add_cell(g, a, cell);
		}
	}
	grid_finish(g, a);
	dd_arena_restore(scratch, mark);
}

typedef enum column_field
{
	FIELD_MIN_WIDTH,
	FIELD_MAX_WIDTH,
} column_field;

static int* column_field_of(wv_table_column* col, column_field field)
{
	switch (field)
	{
	case FIELD_MIN_WIDTH: return &col->min_width;
	case FIELD_MAX_WIDTH: return &col->max_width;
	}
	return &col->width;
}

/* width shared among the columns start to end in proportion to their widest, added to the field named. */
static void distribute_field(wv_table_grid* g, int width, int start, int end, column_field field)
{
	if (!(start >= 0 && start < g->cols_count && end >= 0 && end < g->cols_count) || start > end)
	{
		return;
	}
	int cols_width = 0;
	for (int col = start; col <= end; col++)
	{
		cols_width += g->columns.p[col].max_width;
	}
	int add = width / (end - start + 1);
	int added_width = 0;
	for (int col = start; col <= end; col++)
	{
		if (cols_width)
		{
			add = wv_round_f((float)width * ((float)g->columns.p[col].max_width / (float)cols_width));
		}
		added_width += add;
		*column_field_of(&g->columns.p[col], field) += add;
	}
	if (added_width < width)
	{
		*column_field_of(&g->columns.p[start], field) += width - added_width;
	}
}

static bool is_percent_col(const wv_table_column* col)
{
	return !wv_length_is_predefined(&col->css_width) && col->css_width.units == WV_CSS_UNITS_PERCENTAGE;
}

static void distribute_width(wv_table_grid* g, dd_arena* scratch, int width, int start, int end)
{
	if (!(start >= 0 && start < g->cols_count && end >= 0 && end < g->cols_count) || start > end)
	{
		return;
	}
	const dd_arena_mark mark = dd_arena_save(scratch);
	WV_VEC(wv_table_column*) cols = {0};

	for (int step = 0; step < 3; step++)
	{
		cols.len = 0;
		for (int col = start; col <= end; col++)
		{
			wv_table_column* c = &g->columns.p[col];
			/* The auto columns first, then those in percent, then all of them. */
			const bool take = step == 0 ? wv_length_is_predefined(&c->css_width) : step == 1 ? is_percent_col(c) : true;
			if (take)
			{
				(void)WV_PUSH(scratch, &cols, c);
			}
		}

		int added_width = 0;
		if (cols.len)
		{
			int cols_width = 0;
			for (uint32_t i = 0; i < cols.len; i++)
			{
				cols_width += cols.p[i]->max_width - cols.p[i]->min_width;
			}
			if (cols_width)
			{
				for (uint32_t i = 0; i < cols.len; i++)
				{
					wv_table_column* c = cols.p[i];
					const int add = wv_round_f((float)width *
					                           ((float)(c->max_width - c->min_width) / (float)cols_width));
					if (c->width + add >= c->min_width)
					{
						c->width += add;
						added_width += add;
					}
					else
					{
						const int sign = add > 0 ? 1 : (add < 0 ? -1 : 0);
						added_width += (c->width - c->min_width) * sign;
						c->width = c->min_width;
					}
				}
				if (added_width < width && step)
				{
					cols.p[0]->width += width - added_width;
					added_width = width;
				}
			}
			else
			{
				WV_BACK(&cols)->width += width;
				added_width = width;
			}
		}

		if (added_width == width)
		{
			break;
		}
		width -= added_width;
	}
	dd_arena_restore(scratch, mark);
}

static int calc_table_width(wv_table_grid* g, dd_arena* scratch, int block_width, bool is_auto)
{
	int cur_width = 0;
	int max_w = 0;
	int min_w = 0;

	for (int col = 0; col < g->cols_count; col++)
	{
		wv_table_column* c = &g->columns.p[col];
		if (!wv_length_is_predefined(&c->css_width))
		{
			c->width = wv_max(wv_length_calc_percent(&c->css_width, block_width), c->min_width);
		}
		else
		{
			c->width = c->min_width;
			max_w += c->max_width;
			min_w += c->min_width;
		}
		cur_width += c->width;
	}

	if (cur_width == block_width)
	{
		return cur_width;
	}

	if (cur_width < block_width)
	{
		if (cur_width - min_w + max_w <= block_width)
		{
			cur_width = 0;
			for (int col = 0; col < g->cols_count; col++)
			{
				wv_table_column* c = &g->columns.p[col];
				if (wv_length_is_predefined(&c->css_width))
				{
					c->width = c->max_width;
				}
				cur_width += c->width;
			}
			if (cur_width == block_width || is_auto)
			{
				return cur_width;
			}
		}
		distribute_width(g, scratch, block_width - cur_width, 0, g->cols_count - 1);
		cur_width = 0;
		for (int col = 0; col < g->cols_count; col++)
		{
			cur_width += g->columns.p[col].width;
		}
		return cur_width;
	}

	/* Over-constrained: the percentage columns share what the others leave, scaled to total 100%. One that would
	   fall below its minimum keeps the minimum and leaves the sharing, so the rest still fit - a navbox's 1% label
	   column and 100% list column used to overflow by the label's width. */
	const dd_arena_mark mark = dd_arena_save(scratch);
	bool* pinned = (bool*)dd_arena_array(scratch, (size_t)g->cols_count + 1, sizeof(bool), 1);
	if (!pinned)
	{
		return cur_width;
	}
	for (int pass = 0; pass <= g->cols_count; ++pass)
	{
		int fixed_width = 0;
		float percent = 0;
		for (int col = 0; col < g->cols_count; col++)
		{
			const wv_table_column* c = &g->columns.p[col];
			if (is_percent_col(c) && !pinned[col])
			{
				percent += wv_length_val(&c->css_width);
			}
			else
			{
				fixed_width += pinned[col] ? c->min_width : c->width;
			}
		}
		const float scale = percent > 0.0f ? 100.0f / percent : 0.0f;

		bool changed = false;
		cur_width = 0;
		for (int col = 0; col < g->cols_count; col++)
		{
			wv_table_column* c = &g->columns.p[col];
			if (is_percent_col(c) && !pinned[col])
			{
				wv_length w = {0};
				wv_length_set(&w, wv_length_val(&c->css_width) * scale, WV_CSS_UNITS_PERCENTAGE);
				c->width = wv_length_calc_percent(&w, wv_max(0, block_width - fixed_width));
				if (c->width < c->min_width)
				{
					c->width = c->min_width;
					pinned[col] = true;
					changed = true;
				}
			}
			else if (pinned[col])
			{
				c->width = c->min_width;
			}
			cur_width += c->width;
		}
		if (!changed)
		{
			break;
		}
	}
	dd_arena_restore(scratch, mark);
	return cur_width;
}

static void calc_horizontal_positions(wv_table_grid* g, wv_margins table_borders, wv_border_collapse bc,
                                      int bdr_space_x)
{
	int left = 0;
	switch (bc)
	{
	case WV_BORDER_COLLAPSE_SEPARATE:
		left = bdr_space_x;
		for (int i = 0; i < g->cols_count; i++)
		{
			wv_table_column* c = &g->columns.p[i];
			c->left = left;
			c->right = c->left + c->width;
			left = c->right + bdr_space_x;
		}
		break;
	case WV_BORDER_COLLAPSE_COLLAPSE:
		if (g->cols_count)
		{
			left -= wv_min(table_borders.left, g->columns.p[0].border_left);
		}
		for (int i = 0; i < g->cols_count; i++)
		{
			wv_table_column* c = &g->columns.p[i];
			if (i > 0)
			{
				left -= wv_min(g->columns.p[i - 1].border_right, c->border_left);
			}
			c->left = left;
			c->right = c->left + c->width;
			left = c->right;
		}
		break;
	}
}

static void calc_vertical_positions(wv_table_grid* g, wv_margins table_borders, wv_border_collapse bc, int bdr_space_y)
{
	int top = 0;
	switch (bc)
	{
	case WV_BORDER_COLLAPSE_SEPARATE:
		top = bdr_space_y;
		for (int i = 0; i < g->rows_count; i++)
		{
			wv_table_row* r = &g->rows.p[i];
			r->top = top;
			r->bottom = r->top + r->height;
			top = r->bottom + bdr_space_y;
		}
		break;
	case WV_BORDER_COLLAPSE_COLLAPSE:
		if (g->rows_count)
		{
			top -= wv_min(table_borders.top, g->rows.p[0].border_top);
		}
		for (int i = 0; i < g->rows_count; i++)
		{
			wv_table_row* r = &g->rows.p[i];
			if (i > 0)
			{
				top -= wv_min(g->rows.p[i - 1].border_bottom, r->border_top);
			}
			r->top = top;
			r->bottom = r->top + r->height;
			top = r->bottom;
		}
		break;
	}
}

int wv_box_layout_table(wv_box* b, int x, int y, int max_width)
{
	wv_table_grid* g = wv_box_grid(b);
	if (!g)
	{
		return 0;
	}
	dd_arena* scratch = &b->doc->scratch;
	const wv_computed* cs = b->css;
	const int parent_width = max_width;

	wv_box_resolve_box_edges(b, parent_width);

	memset(&b->pos, 0, sizeof b->pos);
	b->pos.x = x + wv_box_cm_left(b);
	b->pos.y = y + wv_box_cm_top(b);

	int block_width = 0;
	bool block_width_set = false;
	if (!wv_length_is_predefined(&cs->width))
	{
		max_width = block_width = wv_box_calc_width(b, parent_width - (wv_box_cm_left(b) + wv_box_cm_right(b)));
		block_width_set = true;
	}

	/* max-width */
	if (!wv_length_is_predefined(&cs->max_width))
	{
		int mw = wv_length_calc_percent(&cs->max_width, parent_width);
		mw -= wv_box_cm_left(b) + wv_box_cm_right(b);
		if (max_width > mw)
		{
			max_width = mw;
		}
		if (block_width_set && block_width > mw)
		{
			block_width = mw;
		}
	}
	else if (max_width)
	{
		max_width -= wv_box_cm_left(b) + wv_box_cm_right(b);
	}

	wv_box_calc_outlines(b, parent_width);

	const int cols = g->cols_count;
	const int rows = g->rows_count;
	const wv_border_collapse collapse = cs->inherited.border_collapse;

	/* The table's spacing. */
	int table_width_spacing = 0;
	if (collapse == WV_BORDER_COLLAPSE_SEPARATE)
	{
		table_width_spacing = cs->border_spacing_x * (cols + 1);
	}
	else
	{
		if (cols)
		{
			table_width_spacing -= wv_min(b->borders.left, g->columns.p[0].border_left);
			table_width_spacing -= wv_min(b->borders.right, g->columns.p[cols - 1].border_right);
		}
		for (int col = 1; col < cols; col++)
		{
			table_width_spacing -= wv_min(g->columns.p[col].border_left, g->columns.p[col - 1].border_right);
		}
	}

	/* Each cell's minimum content width (MCW): its content on any number of lines, not overflowing the cell box.
	   A specified width (W) greater than MCW is the cell's minimum width; auto leaves MCW. Its "maximum" width
	   too: its content broken only where explicit line breaks are. */
	if (cols == 1 && block_width_set)
	{
		for (int row = 0; row < rows; row++)
		{
			wv_table_cell* cell = grid_cell(g, 0, row);
			if (cell && cell->el)
			{
				cell->min_width = wv_box_render(cell->el, 0, 0, max_width - table_width_spacing, false);
				cell->max_width = cell->min_width;
				cell->el->pos.width = cell->min_width - wv_box_cm_left(cell->el) - wv_box_cm_right(cell->el);
			}
		}
	}
	else
	{
		for (int row = 0; row < rows; row++)
		{
			for (int col = 0; col < cols; col++)
			{
				wv_table_cell* cell = grid_cell(g, col, row);
				if (!cell || !cell->el)
				{
					continue;
				}
				const wv_length* css_width = &g->columns.p[col].css_width;
				if (!wv_length_is_predefined(css_width) && css_width->units != WV_CSS_UNITS_PERCENTAGE)
				{
					const int css_w = wv_length_calc_percent(css_width, block_width);
					const int el_w = wv_box_render(cell->el, 0, 0, css_w, false);
					cell->min_width = cell->max_width = wv_max(css_w, el_w);
					cell->el->pos.width = cell->min_width - wv_box_cm_left(cell->el) - wv_box_cm_right(cell->el);
				}
				else
				{
					cell->min_width = wv_box_measure(cell->el, 1);
					cell->max_width = wv_box_render(cell->el, 0, 0, max_width - table_width_spacing, false);
				}
			}
		}
	}

	/* Each column's widest and narrowest from the cells that span it alone, or its width, whichever is larger. */
	for (int col = 0; col < cols; col++)
	{
		wv_table_column* c = &g->columns.p[col];
		c->max_width = 0;
		c->min_width = 0;
		for (int row = 0; row < rows; row++)
		{
			const wv_table_cell* cell = grid_cell(g, col, row);
			if (cell->colspan <= 1)
			{
				c->max_width = wv_max(c->max_width, cell->max_width);
				c->min_width = wv_max(c->min_width, cell->min_width);
			}
		}
	}

	/* A cell spanning columns widens them, about evenly, until together they are as wide as it, at its narrowest
	   and at its widest. */
	for (int col = 0; col < cols; col++)
	{
		for (int row = 0; row < rows; row++)
		{
			const wv_table_cell* cell = grid_cell(g, col, row);
			if (cell->colspan <= 1)
			{
				continue;
			}
			int max_total_width = g->columns.p[col].max_width;
			int min_total_width = g->columns.p[col].min_width;
			for (int col2 = col + 1; col2 < col + cell->colspan; col2++)
			{
				if (col2 < cols)
				{
					max_total_width += g->columns.p[col2].max_width;
					min_total_width += g->columns.p[col2].min_width;
				}
			}
			if (min_total_width < cell->min_width)
			{
				distribute_field(g, cell->min_width - min_total_width, col, col + cell->colspan - 1, FIELD_MIN_WIDTH);
			}
			if (max_total_width < cell->max_width)
			{
				distribute_field(g, cell->max_width - max_total_width, col, col + cell->colspan - 1, FIELD_MAX_WIDTH);
			}
		}
	}

	/* A table with a width (W) is the greater of W, CAPMIN and what its columns need with the spacing or borders
	   (MIN), the extra shared over the columns. With width: auto it is the greater of its containing block's
	   width, CAPMIN and MIN; but when CAPMIN or what its columns need at their widest (MAX) is less than the
	   containing block, max(MAX, CAPMIN). */
	int table_width = block_width_set ? calc_table_width(g, scratch, block_width - table_width_spacing, false)
	                                  : calc_table_width(g, scratch, max_width - table_width_spacing, true);
	table_width += table_width_spacing;
	calc_horizontal_positions(g, b->borders, collapse, cs->border_spacing_x);

	bool row_span_found = false;

	/* The cells laid out at their columns' widths. */
	for (int row = 0; row < rows; row++)
	{
		g->rows.p[row].height = 0;
		for (int col = 0; col < cols; col++)
		{
			wv_table_cell* cell = grid_cell(g, col, row);
			if (!cell->el)
			{
				continue;
			}
			int span_col = col + cell->colspan - 1;
			if (span_col >= cols)
			{
				span_col = cols - 1;
			}
			const int cell_width = g->columns.p[span_col].right - g->columns.p[col].left;
			const int cm = wv_box_cm_left(cell->el) + wv_box_cm_right(cell->el);
			if (cell->el->pos.width != cell_width - cm)
			{
				(void)wv_box_render(cell->el, g->columns.p[col].left, 0, cell_width, false);
				cell->el->pos.width = cell_width - cm;
			}
			else
			{
				cell->el->pos.x = g->columns.p[col].left + wv_box_cm_left(cell->el);
			}

			if (cell->rowspan <= 1)
			{
				g->rows.p[row].height = wv_max(g->rows.p[row].height, wv_box_height(cell->el));
			}
			else
			{
				row_span_found = true;
			}
		}
	}

	if (row_span_found)
	{
		for (int col = 0; col < cols; col++)
		{
			for (int row = 0; row < rows; row++)
			{
				const wv_table_cell* cell = grid_cell(g, col, row);
				if (!cell->el)
				{
					continue;
				}
				int span_row = row + cell->rowspan - 1;
				if (span_row >= rows)
				{
					span_row = rows - 1;
				}
				if (span_row != row)
				{
					int h = 0;
					for (int i = row; i <= span_row; i++)
					{
						h += g->rows.p[i].height;
					}
					if (h < wv_box_height(cell->el))
					{
						g->rows.p[span_row].height += wv_box_height(cell->el) - h;
					}
				}
			}
		}
	}

	calc_vertical_positions(g, b->borders, collapse, cs->border_spacing_y);

	int table_height = 0;
	/* The cells placed down their rows. */
	for (int col = 0; col < cols; col++)
	{
		for (int row = 0; row < rows; row++)
		{
			wv_table_cell* cell = grid_cell(g, col, row);
			if (!cell->el)
			{
				continue;
			}
			int span_row = row + cell->rowspan - 1;
			if (span_row >= rows)
			{
				span_row = rows - 1;
			}
			wv_box* el = cell->el;
			el->pos.y = g->rows.p[row].top + wv_box_cm_top(el);
			el->pos.height = g->rows.p[span_row].bottom - g->rows.p[row].top - wv_box_cm_top(el) - wv_box_cm_bottom(el);
			table_height = wv_max(table_height, g->rows.p[span_row].bottom);
			wv_box_apply_vertical_align(el);
		}
	}

	if (collapse == WV_BORDER_COLLAPSE_COLLAPSE)
	{
		if (rows)
		{
			table_height -= wv_min(b->borders.bottom, g->rows.p[rows - 1].border_bottom);
		}
	}
	else
	{
		table_height += cs->border_spacing_y;
	}

	b->pos.width = table_width;
	wv_box_calc_outlines(b, parent_width);

	b->pos.x = x + wv_box_cm_left(b);
	b->pos.y = y + wv_box_cm_top(b);
	b->pos.width = table_width;
	b->pos.height = table_height;

	/* The width it takes, as every box's layout returns: its margin box's. */
	return table_width + wv_box_cm_left(b) + wv_box_cm_right(b);
}
