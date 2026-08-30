// layout_table.cpp - Table layout (CSS 2.1 17): the grid of rows and cells a table's boxes make, column widths
// from the cells' narrowest and widest layouts, spanning cells, row heights and the separated and collapsed border
// models.

#include "pch.h"
#include "layout_box.h"
#include "element.h"
#include "document.h"

namespace webvis
{

	table_grid& layout_box::grid()
	{
		if (!m_grid) m_grid = std::make_unique<table_grid>();
		return *m_grid;
	}

	void layout_box::init()
	{
		if (computed().display != display_table) return;

		grid().clear();

		go_inside_table table_selector;
		table_rows_selector row_selector;
		table_cells_selector cell_selector;

		elements_iterator<go_inside_table, table_rows_selector> row_iter(this, table_selector, row_selector);

		auto row = row_iter.next(false);
		while (row)
		{
			grid().begin_row(row);

			elements_iterator<go_inside_table, table_cells_selector> cell_iter(row, table_selector, cell_selector);
			auto cell = cell_iter.next();

			while (cell)
			{
				grid().add_cell(cell);

				cell = cell_iter.next(false);
			}
			row = row_iter.next(false);
		}

		grid().finish();
	}

	int layout_box::layout_table(const int x, const int y, int max_width)
	{
		int parent_width = max_width;

		resolve_box_edges(parent_width);

		m_pos.clear();
		m_pos.move_to(x, y);

		m_pos.x += content_margins_left();
		m_pos.y += content_margins_top();

		def_value<int> block_width(0);

		if (!computed().width.is_predefined())
		{
			max_width = block_width = calc_width(parent_width - (content_margins_left() + content_margins_right()));
		}

		// Apply max-width to table
		if (!computed().max_width.is_predefined())
		{
			int mw = computed().max_width.calc_percent(parent_width);
			mw -= content_margins_left() + content_margins_right();
			if (max_width > mw) max_width = mw;
			if (!block_width.is_default() && block_width > mw) block_width = mw;
		}
		else
		{
			if (max_width)
			{
				max_width -= content_margins_left() + content_margins_right();
			}
		}

		calc_outlines(parent_width);

		// Calculate table spacing
		int table_width_spacing = 0;
		if (computed().inherited.border_collapse == border_collapse_separate)
		{
			table_width_spacing = computed().border_spacing_x * (grid().cols_count() + 1);
		}
		else
		{
			table_width_spacing = 0;

			if (grid().cols_count())
			{
				table_width_spacing -= std::min(border_left(), grid().column(0).border_left);
				table_width_spacing -= std::min(border_right(), grid().column(grid().cols_count() - 1).border_right);
			}

			for (int col = 1; col < grid().cols_count(); col++)
			{
				table_width_spacing -= std::min(grid().column(col).border_left, grid().column(col - 1).border_right);
			}
		}

		// Calculate the minimum content width (MCW) of each cell: the formatted content may span any number of lines but may not overflow the cell box.
		// If the specified 'width' (W) of the cell is greater than MCW, W is the minimum cell width. A value of 'auto' means that MCW is the minimum
		// cell width.
		//
		// Also, calculate the "maximum" cell width of each cell: formatting the content without breaking lines other than where explicit line breaks occur.

		if (grid().cols_count() == 1 && !block_width.is_default())
		{
			for (int row = 0; row < grid().rows_count(); row++)
			{
				table_cell* cell = grid().cell(0, row);
				if (cell && cell->el)
				{
					cell->min_width = cell->max_width = cell->el->render(0, 0, max_width - table_width_spacing);
					cell->el->m_pos.width = cell->min_width - cell->el->content_margins_left() -
					                        cell->el->content_margins_right();
				}
			}
		}
		else
		{
			for (int row = 0; row < grid().rows_count(); row++)
			{
				for (int col = 0; col < grid().cols_count(); col++)
				{
					table_cell* cell = grid().cell(col, row);
					if (cell && cell->el)
					{
						if (!grid().column(col).css_width.is_predefined() &&
						    grid().column(col).css_width.units() != css_units_percentage)
						{
							int css_w = grid().column(col).css_width.calc_percent(block_width);
							int el_w = cell->el->render(0, 0, css_w);
							cell->min_width = cell->max_width = std::max(css_w, el_w);
							cell->el->m_pos.width = cell->min_width - cell->el->content_margins_left() -
							                        cell->el->content_margins_right();
						}
						else
						{
							// calculate minimum content width
							cell->min_width = cell->el->measure(1);
							// calculate maximum content width
							cell->max_width = cell->el->render(0, 0, max_width - table_width_spacing);
						}
					}
				}
			}
		}

		// For each column, determine a maximum and minimum column width from the cells that span only that column.
		// The minimum is that required by the cell with the largest minimum cell width (or the column 'width', whichever is larger).
		// The maximum is that required by the cell with the largest maximum cell width (or the column 'width', whichever is larger).

		for (int col = 0; col < grid().cols_count(); col++)
		{
			grid().column(col).max_width = 0;
			grid().column(col).min_width = 0;
			for (int row = 0; row < grid().rows_count(); row++)
			{
				if (grid().cell(col, row)->colspan <= 1)
				{
					grid().column(col).max_width = std::max(grid().column(col).max_width,
					                                        grid().cell(col, row)->max_width);
					grid().column(col).min_width = std::max(grid().column(col).min_width,
					                                        grid().cell(col, row)->min_width);
				}
			}
		}

		// For each cell that spans more than one column, increase the minimum widths of the columns it spans so that together,
		// they are at least as wide as the cell. Do the same for the maximum widths.
		// If possible, widen all spanned columns by approximately the same amount.

		for (int col = 0; col < grid().cols_count(); col++)
		{
			for (int row = 0; row < grid().rows_count(); row++)
			{
				if (grid().cell(col, row)->colspan > 1)
				{
					int max_total_width = grid().column(col).max_width;
					int min_total_width = grid().column(col).min_width;
					for (int col2 = col + 1; col2 < col + grid().cell(col, row)->colspan; col2++)
					{
						max_total_width += grid().column(col2).max_width;
						min_total_width += grid().column(col2).min_width;
					}
					if (min_total_width < grid().cell(col, row)->min_width)
					{
						grid().distribute_min_width(grid().cell(col, row)->min_width - min_total_width, col,
						                            col + grid().cell(col, row)->colspan - 1);
					}
					if (max_total_width < grid().cell(col, row)->max_width)
					{
						grid().distribute_max_width(grid().cell(col, row)->max_width - max_total_width, col,
						                            col + grid().cell(col, row)->colspan - 1);
					}
				}
			}
		}

		// If the 'table' or 'inline-table' layout_box's 'width' property has a computed value (W) other than 'auto', the used width is the
		// greater of W, CAPMIN, and the minimum width required by all the columns plus cell spacing or borders (MIN).
		// If the used width is greater than MIN, the extra width should be distributed over the columns.
		//
		// If the 'table' or 'inline-table' layout_box has 'width: auto', the used width is the greater of the table's containing block width,
		// CAPMIN, and MIN. However, if either CAPMIN or the maximum width required by the columns plus cell spacing or borders (MAX) is
		// less than that of the containing block, use max(MAX, CAPMIN).

		int table_width = 0;

		if (!block_width.is_default())
		{
			table_width = grid().calc_table_width(block_width - table_width_spacing, false);
		}
		else
		{
			table_width = grid().calc_table_width(max_width - table_width_spacing, true);
		}

		table_width += table_width_spacing;
		grid().calc_horizontal_positions(m_borders, computed().inherited.border_collapse, computed().border_spacing_x);

		bool row_span_found = false;

		// render cells with computed width
		for (int row = 0; row < grid().rows_count(); row++)
		{
			grid().row(row).height = 0;
			for (int col = 0; col < grid().cols_count(); col++)
			{
				table_cell* cell = grid().cell(col, row);
				if (cell->el)
				{
					int span_col = col + cell->colspan - 1;
					if (span_col >= grid().cols_count())
					{
						span_col = grid().cols_count() - 1;
					}
					int cell_width = grid().column(span_col).right - grid().column(col).left;

					if (cell->el->m_pos.width !=
					    cell_width - cell->el->content_margins_left() - cell->el->content_margins_right())
					{
						cell->el->render(grid().column(col).left, 0, cell_width);
						cell->el->m_pos.width = cell_width - cell->el->content_margins_left() -
						                        cell->el->content_margins_right();
					}
					else
					{
						cell->el->m_pos.x = grid().column(col).left + cell->el->content_margins_left();
					}

					if (cell->rowspan <= 1)
					{
						grid().row(row).height = std::max(grid().row(row).height, cell->el->height());
					}
					else
					{
						row_span_found = true;
					}
				}
			}
		}

		if (row_span_found)
		{
			for (int col = 0; col < grid().cols_count(); col++)
			{
				for (int row = 0; row < grid().rows_count(); row++)
				{
					table_cell* cell = grid().cell(col, row);
					if (cell->el)
					{
						int span_row = row + cell->rowspan - 1;
						if (span_row >= grid().rows_count())
						{
							span_row = grid().rows_count() - 1;
						}
						if (span_row != row)
						{
							int h = 0;
							for (int i = row; i <= span_row; i++)
							{
								h += grid().row(i).height;
							}
							if (h < cell->el->height())
							{
								grid().row(span_row).height += cell->el->height() - h;
							}
						}
					}
				}
			}
		}

		grid().calc_vertical_positions(m_borders, computed().inherited.border_collapse, computed().border_spacing_y);

		int table_height = 0;
		// place cells vertically
		for (int col = 0; col < grid().cols_count(); col++)
		{
			for (int row = 0; row < grid().rows_count(); row++)
			{
				table_cell* cell = grid().cell(col, row);
				if (cell->el)
				{
					int span_row = row + cell->rowspan - 1;
					if (span_row >= grid().rows_count())
					{
						span_row = grid().rows_count() - 1;
					}
					cell->el->m_pos.y = grid().row(row).top + cell->el->content_margins_top();
					cell->el->m_pos.height = grid().row(span_row).bottom - grid().row(row).top -
					                         cell->el->content_margins_top() - cell->el->content_margins_bottom();
					table_height = std::max(table_height, grid().row(span_row).bottom);
					cell->el->apply_vertical_align();
				}
			}
		}

		if (computed().inherited.border_collapse == border_collapse_collapse)
		{
			if (grid().rows_count())
			{
				table_height -= std::min(border_bottom(), grid().row(grid().rows_count() - 1).border_bottom);
			}
		}
		else
		{
			table_height += computed().border_spacing_y;
		}

		m_pos.width = table_width;

		calc_outlines(parent_width);

		m_pos.move_to(x, y);
		m_pos.x += content_margins_left();
		m_pos.y += content_margins_top();
		m_pos.width = table_width;
		m_pos.height = table_height;

		// The width it takes, as every box's layout returns: its margin box's.
		return table_width + content_margins_left() + content_margins_right();
	}

	void table_grid::add_cell(layout_box* el)
	{
		table_cell cell;
		cell.el = el;
		cell.colspan = safe_stoi(std::string(el->attr("colspan", "1")), 1);
		cell.rowspan = safe_stoi(std::string(el->attr("rowspan", "1")), 1);
		cell.borders = el->get_borders();

		while (is_rowspanned(static_cast<int>(m_cells.size()) - 1, static_cast<int>(m_cells.back().size())))
		{
			m_cells.back().push_back(table_cell());
		}

		m_cells.back().push_back(cell);
		for (int i = 1; i < cell.colspan; i++)
		{
			table_cell empty_cell;
			m_cells.back().push_back(empty_cell);
		}
	}

	void table_grid::begin_row(layout_box* row)
	{
		m_cells.emplace_back();

		m_rows.push_back(table_row(0, row));
	}

	bool table_grid::is_rowspanned(const int r, const int c)
	{
		for (int row = r - 1; row >= 0; row--)
		{
			if (c < static_cast<int>(m_cells[row].size()))
			{
				if (m_cells[row][c].rowspan > 1)
				{
					if (m_cells[row][c].rowspan >= r - row + 1)
					{
						return true;
					}
				}
			}
		}
		return false;
	}

	void table_grid::finish()
	{
		m_rows_count = static_cast<int>(m_cells.size());
		m_cols_count = 0;
		for (int i = 0; i < static_cast<int>(m_cells.size()); i++)
		{
			m_cols_count = std::max(m_cols_count, static_cast<int>(m_cells[i].size()));
		}
		for (int i = 0; i < static_cast<int>(m_cells.size()); i++)
		{
			for (int j = static_cast<int>(m_cells[i].size()); j < m_cols_count; j++)
			{
				table_cell empty_cell;
				m_cells[i].push_back(empty_cell);
			}
		}

		m_columns.clear();
		for (int i = 0; i < m_cols_count; i++)
		{
			m_columns.push_back(table_column(0, 0));
		}

		for (int col = 0; col < m_cols_count; col++)
		{
			for (int row = 0; row < m_rows_count; row++)
			{
				if (cell(col, row)->el)
				{
					// CSS border-collapse: wider border wins
					m_columns[col].border_left = std::max(m_columns[col].border_left, cell(col, row)->borders.left);
					m_columns[col].border_right = std::max(m_columns[col].border_right, cell(col, row)->borders.right);
					m_rows[row].border_top = std::max(m_rows[row].border_top, cell(col, row)->borders.top);
					m_rows[row].border_bottom = std::max(m_rows[row].border_bottom, cell(col, row)->borders.bottom);
				}

				if (cell(col, row)->el && cell(col, row)->colspan <= 1)
				{
					if (!cell(col, row)->el->get_css_width().is_predefined())
					{
						m_columns[col].css_width = cell(col, row)->el->get_css_width();
						break;
					}
				}
			}
		}

		for (int col = 0; col < m_cols_count; col++)
		{
			for (int row = 0; row < m_rows_count; row++)
			{
				if (cell(col, row)->el && cell(col, row)->colspan <= 1)
				{
					cell(col, row)->el->set_css_width(m_columns[col].css_width);
				}
			}
		}
	}

	table_cell* table_grid::cell(const int t_col, const int t_row)
	{
		if (t_col >= 0 && t_col < m_cols_count && t_row >= 0 && t_row < m_rows_count)
		{
			return &m_cells[t_row][t_col];
		}
		return nullptr;
	}

	void table_grid::distribute_max_width(const int width, const int start, const int end)
	{
		table_column_accessor_max_width selector;
		distribute_width(width, start, end, selector);
	}

	void table_grid::distribute_min_width(const int width, const int start, const int end)
	{
		table_column_accessor_min_width selector;
		distribute_width(width, start, end, selector);
	}

	void table_grid::distribute_width(int width, const int start, const int end)
	{
		if (!(start >= 0 && start < m_cols_count && end >= 0 && end < m_cols_count) || start > end)
		{
			return;
		}

		std::vector<table_column*> distribute_columns;

		for (int step = 0; step < 3; step++)
		{
			distribute_columns.clear();

			switch (step)
			{
			case 0:
			{
				// distribute between the columns with width == auto
				for (int col = start; col <= end; col++)
				{
					if (m_columns[col].css_width.is_predefined())
					{
						distribute_columns.push_back(&m_columns[col]);
					}
				}
			}
			break;
			case 1:
			{
				// distribute between the columns with percents
				for (int col = start; col <= end; col++)
				{
					if (!m_columns[col].css_width.is_predefined() &&
					    m_columns[col].css_width.units() == css_units_percentage)
					{
						distribute_columns.push_back(&m_columns[col]);
					}
				}
			}
			break;
			case 2:
			{
				// well distribute between all columns
				for (int col = start; col <= end; col++)
				{
					distribute_columns.push_back(&m_columns[col]);
				}
			}
			break;
			}

			int added_width = 0;

			if (!distribute_columns.empty() || step == 2)
			{
				int cols_width = 0;
				for (auto col = distribute_columns.begin(); col != distribute_columns.end(); ++col)
				{
					cols_width += (*col)->max_width - (*col)->min_width;
				}

				if (cols_width)
				{
					for (auto col = distribute_columns.begin(); col != distribute_columns.end(); ++col)
					{
						const int add = round_f(static_cast<float>(width) *
						                        (static_cast<float>((*col)->max_width - (*col)->min_width) /
						                         static_cast<float>(cols_width)));
						if ((*col)->width + add >= (*col)->min_width)
						{
							(*col)->width += add;
							added_width += add;
						}
						else
						{
							const int sign = add > 0 ? 1 : (add < 0 ? -1 : 0);
							added_width += ((*col)->width - (*col)->min_width) * sign;
							(*col)->width = (*col)->min_width;
						}
					}
					if (added_width < width && step)
					{
						distribute_columns.front()->width += width - added_width;
						added_width = width;
					}
				}
				else
				{
					distribute_columns.back()->width += width;
					added_width = width;
				}
			}

			if (added_width == width)
			{
				break;
			}
			width -= added_width;
		}
	}

	int table_grid::calc_table_width(const int block_width, const bool is_auto)
	{
		// int table_width = 0;

		int min_table_width = 0; // MIN
		int max_table_width = 0; // MAX

		int cur_width = 0;
		int max_w = 0;
		int min_w = 0;

		for (int col = 0; col < m_cols_count; col++)
		{
			min_table_width += m_columns[col].min_width;
			max_table_width += m_columns[col].max_width;

			if (!m_columns[col].css_width.is_predefined())
			{
				m_columns[col].width = m_columns[col].css_width.calc_percent(block_width);
				m_columns[col].width = std::max(m_columns[col].width, m_columns[col].min_width);
			}
			else
			{
				m_columns[col].width = m_columns[col].min_width;
				max_w += m_columns[col].max_width;
				min_w += m_columns[col].min_width;
			}

			cur_width += m_columns[col].width;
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
				for (int col = 0; col < m_cols_count; col++)
				{
					if (m_columns[col].css_width.is_predefined())
					{
						m_columns[col].width = m_columns[col].max_width;
					}
					cur_width += m_columns[col].width;
				}
				if (cur_width == block_width || is_auto)
				{
					return cur_width;
				}
			}
			distribute_width(block_width - cur_width, 0, m_cols_count - 1);
			cur_width = 0;
			for (int col = 0; col < m_cols_count; col++)
			{
				cur_width += m_columns[col].width;
			}
		}
		else
		{
			// Over-constrained: the percentage columns share what the others leave, scaled to total 100%. One that
			// would fall below its minimum keeps the minimum and leaves the sharing, so the rest still fit - a
			// navbox's 1% label column and 100% list column used to overflow by the label's width.
			const auto is_percent = [&](const int col)
			{
				return !m_columns[col].css_width.is_predefined() &&
				       m_columns[col].css_width.units() == css_units_percentage;
			};
			std::vector<bool> pinned(m_cols_count, false);
			for (int pass = 0; pass <= m_cols_count; ++pass)
			{
				int fixed_width = 0;
				float percent = 0;
				for (int col = 0; col < m_cols_count; col++)
				{
					if (is_percent(col) && !pinned[col]) percent += m_columns[col].css_width.val();
					else fixed_width += pinned[col] ? m_columns[col].min_width : m_columns[col].width;
				}
				const float scale = percent > 0 ? static_cast<float>(100.0 / percent) : 0.0f;

				bool changed = false;
				cur_width = 0;
				for (int col = 0; col < m_cols_count; col++)
				{
					if (is_percent(col) && !pinned[col])
					{
						css_length w;
						w.set_value(m_columns[col].css_width.val() * scale, css_units_percentage);
						m_columns[col].width = w.calc_percent(std::max(0, block_width - fixed_width));
						if (m_columns[col].width < m_columns[col].min_width)
						{
							m_columns[col].width = m_columns[col].min_width;
							pinned[col] = true;
							changed = true;
						}
					}
					else if (pinned[col])
					{
						m_columns[col].width = m_columns[col].min_width;
					}
					cur_width += m_columns[col].width;
				}
				if (!changed) break;
			}
		}
		return cur_width;
	}

	void table_grid::clear()
	{
		m_rows_count = 0;
		m_cols_count = 0;
		m_cells.clear();
		m_columns.clear();
		m_rows.clear();
	}

	void table_grid::calc_horizontal_positions(const margins& table_borders, const border_collapse bc,
	                                           const int bdr_space_x)
	{
		if (bc == border_collapse_separate)
		{
			int left = bdr_space_x;
			for (int i = 0; i < m_cols_count; i++)
			{
				m_columns[i].left = left;
				m_columns[i].right = m_columns[i].left + m_columns[i].width;
				left = m_columns[i].right + bdr_space_x;
			}
		}
		else
		{
			int left = 0;
			if (m_cols_count)
			{
				left -= std::min(table_borders.left, m_columns[0].border_left);
			}
			for (int i = 0; i < m_cols_count; i++)
			{
				if (i > 0)
				{
					left -= std::min(m_columns[i - 1].border_right, m_columns[i].border_left);
				}

				m_columns[i].left = left;
				m_columns[i].right = m_columns[i].left + m_columns[i].width;
				left = m_columns[i].right;
			}
		}
	}

	void table_grid::calc_vertical_positions(const margins& table_borders, const border_collapse bc,
	                                         const int bdr_space_y)
	{
		if (bc == border_collapse_separate)
		{
			int top = bdr_space_y;
			for (int i = 0; i < m_rows_count; i++)
			{
				m_rows[i].top = top;
				m_rows[i].bottom = m_rows[i].top + m_rows[i].height;
				top = m_rows[i].bottom + bdr_space_y;
			}
		}
		else
		{
			int top = 0;
			if (m_rows_count)
			{
				top -= std::min(table_borders.top, m_rows[0].border_top);
			}
			for (int i = 0; i < m_rows_count; i++)
			{
				if (i > 0)
				{
					top -= std::min(m_rows[i - 1].border_bottom, m_rows[i].border_top);
				}

				m_rows[i].top = top;
				m_rows[i].bottom = m_rows[i].top + m_rows[i].height;
				top = m_rows[i].bottom;
			}
		}
	}

	int& table_column_accessor_max_width::get(table_column& col)
	{
		return col.max_width;
	}

	int& table_column_accessor_min_width::get(table_column& col)
	{
		return col.min_width;
	}

	int& table_column_accessor_width::get(table_column& col)
	{
		return col.width;
	}

} // namespace webvis
