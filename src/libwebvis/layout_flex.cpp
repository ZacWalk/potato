// layout_flex.cpp - The flex formatting context: items sized from their basis, grown and shrunk along the main
// axis, wrapped into lines, justified and aligned.

#include "pch.h"
#include "layout_box.h"
#include "element.h"
#include "document.h"

namespace webvis
{

	int layout_box::layout_flex(const int x, const int y, int max_width)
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
			int w = calc_width(parent_width);
			if (computed().box_sizing == box_sizing_border_box)
				w -= m_padding.left + m_borders.left + m_padding.right + m_borders.right;
			max_width = block_width = w;
		}
		else
		{
			if (max_width) max_width -= content_margins_left() + content_margins_right();
		}

		if (!computed().max_width.is_predefined())
		{
			int mw = computed().max_width.calc_percent(parent_width);
			if (computed().box_sizing == box_sizing_border_box)
				mw -= m_padding.left + m_borders.left + m_padding.right + m_borders.right;
			if (max_width > mw) max_width = mw;
		}

		calc_outlines(parent_width);

		const bool is_row = (computed().flex_direction == flex_direction_row ||
		                     computed().flex_direction == flex_direction_row_reverse);
		const bool is_reverse = (computed().flex_direction == flex_direction_row_reverse ||
		                         computed().flex_direction == flex_direction_column_reverse);

		// Collect flex items (visible children that are in normal flow)
		struct flex_item
		{
			layout_box* el;
			int base_size;
			int min_main;
			int cross_size;
			float grow;
			float shrink;
			int final_main;
			int final_cross;
		};

		std::vector<flex_item> items;

		std::function<int(const layout_box*)> max_content_width = [&](const layout_box* root)
		{
			if (root->is_text_node() || root->is_replaced()) return root->width();

			const bool row_flex = (root->computed().display == display_flex ||
			                       root->computed().display == display_inline_flex) &&
			                      (root->computed().flex_direction == flex_direction_row ||
			                       root->computed().flex_direction == flex_direction_row_reverse);
			int content_width = 0;

			if (row_flex)
			{
				int visible_count = 0;
				for (const auto& child : root->m_children)
				{
					if (child->is_white_space()) continue;
					if (!child->is_text_node() && !child->is_visible()) continue;
					content_width += max_content_width(child.get());
					++visible_count;
				}
				content_width += root->computed().flex_gap * std::max(0, visible_count - 1);
			}
			else
			{
				int inline_width = 0;
				for (const auto& child : root->m_children)
				{
					if (!child->is_text_node() && !child->is_visible()) continue;
					const int child_width = max_content_width(child.get());
					if (child->is_text_node() || child->is_inline_box())
					{
						inline_width += child_width;
					}
					else
					{
						content_width = std::max(content_width, inline_width);
						content_width = std::max(content_width, child_width);
						inline_width = 0;
					}
				}
				content_width = std::max(content_width, inline_width);
			}

			return content_width + root->content_margins_left() + root->content_margins_right();
		};

		std::function<int(const layout_box*)> min_content_width = [&](const layout_box* root)
		{
			if (root->is_text_node() || root->is_replaced()) return root->width();
			int content_width = 0;
			for (const auto& child : root->m_children)
			{
				if (child->is_white_space()) continue;
				if (!child->is_text_node() && !child->is_visible()) continue;
				content_width = std::max(content_width, min_content_width(child.get()));
			}
			return content_width + root->content_margins_left() + root->content_margins_right();
		};

		for (const auto& child : m_children)
		{
			if (child->is_white_space()) continue;
			if (child->get_display() == display_none) continue;
			auto child_pos = child->get_element_position();
			if (child_pos == element_position_absolute || child_pos == element_position_fixed)
			{
				child->render(0, 0, max_width);
				continue;
			}

			flex_item fi;
			fi.el = child.get();
			fi.grow = child->computed().flex_grow;
			fi.shrink = child->computed().flex_shrink;
			fi.min_main = 0;

			// Determine base size
			if (!child->computed().flex_basis.is_predefined() && child->computed().flex_basis.val() > 0)
			{
				fi.base_size = child->computed().flex_basis.has_percent() && is_row
				                   ? child->computed().flex_basis.calc_percent(max_width)
				                   : static_cast<int>(child->computed().flex_basis.val());
			}
			else if (!child->computed().width.is_predefined() && is_row)
			{
				fi.base_size = child->calc_width(max_width);
			}
			else if (!child->computed().height.is_predefined() && !is_row)
			{
				fi.base_size = static_cast<int>(child->computed().height.val());
			}
			else
			{
				// Render to measure intrinsic size
				int rendered = child->render(0, 0, is_row ? 0 : max_width);
				fi.base_size = is_row
				                   ? std::max(rendered, max_content_width(child.get()))
				                   : child->height() + child->content_margins_top() + child->content_margins_bottom();
			}

			fi.final_main = fi.base_size;
			if (is_row)
			{
				// min-width: auto, a flex item's automatic minimum, is its min-content width.
				if (child->computed().min_width.is_predefined()) fi.min_main = min_content_width(child.get());
			}
			fi.cross_size = 0;
			fi.final_cross = 0;
			items.push_back(fi);
		}

		// Wrap items into lines
		struct flex_line
		{
			int start;
			int end;
			int total_main;
			int max_cross;
		};

		std::vector<flex_line> lines;
		int container_main = is_row ? max_width : 0;

		if (computed().flex_wrap == flex_wrap_nowrap || container_main <= 0)
		{
			flex_line line;
			line.start = 0;
			line.end = static_cast<int>(items.size());
			line.total_main = 0;
			line.max_cross = 0;
			for (auto& item : items) line.total_main += item.base_size;
			line.total_main += computed().flex_gap * (std::max(0, static_cast<int>(items.size()) - 1));
			lines.push_back(line);
		}
		else
		{
			int current_main = 0;
			int line_start = 0;
			for (int i = 0; i < static_cast<int>(items.size()); i++)
			{
				int gap = (i > line_start) ? computed().flex_gap : 0;
				if (current_main + gap + items[i].base_size > container_main && i > line_start)
				{
					flex_line line;
					line.start = line_start;
					line.end = i;
					line.total_main = current_main;
					line.max_cross = 0;
					lines.push_back(line);
					line_start = i;
					current_main = items[i].base_size;
				}
				else
				{
					current_main += gap + items[i].base_size;
				}
			}
			flex_line line;
			line.start = line_start;
			line.end = static_cast<int>(items.size());
			line.total_main = current_main;
			line.max_cross = 0;
			lines.push_back(line);
		}

		// Flex grow/shrink
		for (auto& line : lines)
		{
			int free_space = container_main - line.total_main;

			if (free_space > 0)
			{
				float total_grow = 0;
				for (int i = line.start; i < line.end; i++) total_grow += items[i].grow;

				if (total_grow > 0)
				{
					for (int i = line.start; i < line.end; i++)
					{
						items[i].final_main = items[i].base_size + static_cast<int>(static_cast<float>(free_space) *
						                                                            items[i].grow / total_grow);
					}
				}
			}
			else if (free_space < 0)
			{
				int deficit = -free_space;
				while (deficit > 0)
				{
					float total_shrink = 0;
					for (int i = line.start; i < line.end; i++)
					{
						if (items[i].final_main > items[i].min_main)
							total_shrink += items[i].shrink * static_cast<float>(items[i].base_size);
					}
					if (total_shrink <= 0) break;

					int removed = 0;
					for (int i = line.start; i < line.end; i++)
					{
						if (items[i].final_main <= items[i].min_main) continue;
						const float scaled_shrink = items[i].shrink * static_cast<float>(items[i].base_size);
						const int share = std::max(1, static_cast<int>(static_cast<float>(deficit) * scaled_shrink /
						                                               total_shrink));
						const int shrink_amount = std::min(share, items[i].final_main - items[i].min_main);
						items[i].final_main -= shrink_amount;
						removed += shrink_amount;
					}
					if (removed == 0) break;
					deficit -= std::min(deficit, removed);
				}
			}
		}

		// Render items with final sizes and compute cross sizes
		for (auto& item : items)
		{
			if (is_row)
			{
				int item_content_width = item.final_main - item.el->content_margins_left() -
				                         item.el->content_margins_right();
				if (item_content_width < 0) item_content_width = 0;
				item.el->render(0, 0, item.final_main);
				item.el->m_pos.width = item_content_width;
				item.cross_size = item.el->height();
			}
			else
			{
				item.el->render(0, 0, max_width);
				item.cross_size = item.el->width();
			}
		}

		// Compute line cross sizes
		for (auto& line : lines)
		{
			line.max_cross = 0;
			for (int i = line.start; i < line.end; i++)
			{
				if (items[i].cross_size > line.max_cross) line.max_cross = items[i].cross_size;
			}
		}

		// Position items
		int cross_offset = 0;

		for (auto& line : lines)
		{
			int item_count = line.end - line.start;
			int total_gaps = computed().flex_gap * std::max(0, item_count - 1);

			// Recalculate used main space after grow/shrink
			int used_main = total_gaps;
			for (int i = line.start; i < line.end; i++) used_main += items[i].final_main;

			int remaining = container_main - used_main;
			if (remaining < 0) remaining = 0;

			int main_offset = 0;
			int gap_extra = 0;

			switch (computed().justify_content)
			{
			case flex_justify_content_flex_start: main_offset = 0; break;
			case flex_justify_content_flex_end: main_offset = remaining; break;
			case flex_justify_content_center: main_offset = remaining / 2; break;
			case flex_justify_content_space_between:
				if (item_count > 1) gap_extra = remaining / (item_count - 1);
				break;
			case flex_justify_content_space_around:
				if (item_count > 0)
				{
					int space = remaining / item_count;
					main_offset = space / 2;
					gap_extra = space;
				}
				break;
			case flex_justify_content_space_evenly:
				if (item_count > 0)
				{
					int space = remaining / (item_count + 1);
					main_offset = space;
					gap_extra = space;
				}
				break;
			}

			for (int idx = line.start; idx < line.end; idx++)
			{
				int i = is_reverse ? (line.end - 1 - (idx - line.start)) : idx;
				auto& item = items[i];

				// Determine cross position based on align-items
				int item_cross = cross_offset;
				flex_align_items align = computed().align_items;
				if (static_cast<int>(item.el->computed().align_self) >= 0 &&
				    item.el->computed().align_self != flex_align_items_stretch)
				{
					align = item.el->computed().align_self;
				}

				int cross_extra = line.max_cross - item.cross_size;
				switch (align)
				{
				case flex_align_items_flex_start: break;
				case flex_align_items_flex_end: item_cross += cross_extra; break;
				case flex_align_items_center: item_cross += cross_extra / 2; break;
				case flex_align_items_baseline:
					// Approximate: treat as flex-start
					break;
				case flex_align_items_stretch:
					if (is_row && item.el->computed().height.is_predefined())
					{
						int stretch_h = line.max_cross - item.el->content_margins_top() -
						                item.el->content_margins_bottom();
						if (stretch_h > item.el->m_pos.height) item.el->m_pos.height = stretch_h;
					}
					break;
				}

				if (is_row)
				{
					item.el->m_pos.x = main_offset + item.el->content_margins_left();
					item.el->m_pos.y = item_cross + item.el->content_margins_top();
				}
				else
				{
					item.el->m_pos.x = item_cross + item.el->content_margins_left();
					item.el->m_pos.y = main_offset + item.el->content_margins_top();
				}

				main_offset += item.final_main + computed().flex_gap + gap_extra;
			}

			cross_offset += line.max_cross + computed().flex_gap;
		}

		// Set container size
		if (is_row)
		{
			int used_width = 0;
			for (const auto& line : lines) used_width = std::max(used_width, line.total_main);
			m_pos.width = max_width > 0 ? max_width : used_width;

			int total_height = 0;
			for (const auto& line : lines) total_height += line.max_cross;
			total_height += computed().flex_gap * std::max(0, static_cast<int>(lines.size()) - 1);
			m_pos.height = total_height;
		}
		else
		{
			m_pos.width = max_width;

			int total_main = 0;
			for (const auto& line : lines)
			{
				int line_main = 0;
				for (int i = line.start; i < line.end; i++) line_main += items[i].final_main + computed().flex_gap;
				if (!items.empty()) line_main -= computed().flex_gap;
				if (line_main > total_main) total_main = line_main;
			}
			m_pos.height = total_main;
		}

		// Apply min/max height
		if (!computed().min_height.is_predefined())
		{
			int min_h = computed().min_height.calc_percent(0);
			if (m_pos.height < min_h) m_pos.height = min_h;
		}
		if (!computed().max_height.is_predefined())
		{
			int max_h = computed().max_height.calc_percent(0);
			if (m_pos.height > max_h) m_pos.height = max_h;
		}
		if (!computed().height.is_predefined())
		{
			m_pos.height = computed().height.calc_percent(0);
		}

		calc_outlines(parent_width);

		// Handle auto margins for centering
		if (computed().margins.left.is_predefined() && computed().margins.right.is_predefined())
		{
			int extra = parent_width - m_pos.width - content_margins_left() - content_margins_right();
			if (extra > 0)
			{
				m_margins.left = extra / 2;
				m_margins.right = extra - m_margins.left;
				m_pos.x = x + content_margins_left();
			}
		}

		return m_pos.width + content_margins_left() + content_margins_right();
	}

} // namespace webvis
