// layout_inline.cpp - Inline layout: line boxes and where a line may break, inline boxes and their edges,
// baselines and vertical alignment.

#include "pch.h"
#include "layout_box.h"
#include "element.h"
#include "document.h"

namespace webvis
{

	// An inline box's left padding, border and margin go before its first word only. A word that does not open
	// its parent does not open any ancestor either: `<a><i>two words</i></a>` gave every word the link's edges.
	int layout_box::get_inline_shift_left()
	{
		int ret = 0;

		if (m_parent->get_display() == display_inline)
		{
			const style_display disp = get_display();

			if (disp == display_inline_text || disp == display_inline_block)
			{
				auto parent = m_parent;
				auto el = this;

				while (parent && parent->get_display() == display_inline && parent->is_first_child_inline(el))
				{
					ret += parent->padding_left() + parent->border_left() + parent->margin_left();
					el = parent;
					parent = parent->m_parent;
				}
			}
		}

		return ret;
	}

	int layout_box::get_inline_shift_right()
	{
		int ret = 0;

		if (m_parent->get_display() == display_inline)
		{
			const auto disp = get_display();

			if (disp == display_inline_text || disp == display_inline_block)
			{
				auto parent = m_parent;
				auto el = this;

				while (parent && parent->get_display() == display_inline && parent->is_last_child_inline(el))
				{
					ret += parent->padding_right() + parent->border_right() + parent->margin_right();
					el = parent;
					parent = parent->m_parent;
				}
			}
		}

		return ret;
	}

	int layout_box::get_base_line() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return m_parent->get_base_line();
		}

		if (is_replaced())
		{
			return 0;
		}

		int bl = 0;
		if (!m_boxes.empty())
		{
			bl = m_boxes.back()->baseline() + content_margins_bottom();
		}

		return bl;
	}

	void layout_box::get_inline_boxes(position::vector& boxes)
	{
		if (computed().display == display_table_row)
		{
			for (const auto& el : m_children)
			{
				if (el->get_display() == display_table_cell)
				{
					position pos;

					pos.x = el->left() + el->margin_left();
					pos.y = el->top() - m_padding.top - m_borders.top;
					pos.width = el->right() - pos.x - el->margin_right() - el->margin_left();
					pos.height = el->height() + m_padding.top + m_padding.bottom + m_borders.top + m_borders.bottom;

					boxes.push_back(pos);
				}
			}
		}
		else
		{
			const line_box* old_box = nullptr;
			position pos;
			for (const auto& el : m_children)
			{
				if (!el->skip())
				{
					if (el->m_box)
					{
						if (el->m_box != old_box)
						{
							if (old_box)
							{
								if (boxes.empty())
								{
									pos.x -= m_padding.left + m_borders.left;
									pos.width += m_padding.left + m_borders.left;
								}
								boxes.push_back(pos);
							}
							old_box = el->m_box;
							pos.x = el->left() + el->margin_left();
							pos.y = el->top() - m_padding.top - m_borders.top;
							pos.width = 0;
							pos.height = 0;
						}
						pos.width = el->right() - pos.x - el->margin_right() - el->margin_left();
						pos.height = std::max(pos.height, el->height() + m_padding.top + m_padding.bottom +
						                                      m_borders.top + m_borders.bottom);
					}
					else if (el->get_display() == display_inline)
					{
						position::vector sub_boxes;
						el->get_inline_boxes(sub_boxes);
						if (!sub_boxes.empty())
						{
							sub_boxes.rbegin()->width += el->margin_right();
							if (boxes.empty())
							{
								if (m_padding.left + m_borders.left > 0)
								{
									position padding_box = *sub_boxes.begin();
									padding_box.x -= m_padding.left + m_borders.left + el->margin_left();
									padding_box.width = m_padding.left + m_borders.left + el->margin_left();
									boxes.push_back(padding_box);
								}
							}

							sub_boxes.rbegin()->width += el->margin_right();

							boxes.insert(boxes.end(), sub_boxes.begin(), sub_boxes.end());
						}
					}
				}
			}
			if (pos.width || pos.height)
			{
				if (boxes.empty())
				{
					pos.x -= m_padding.left + m_borders.left;
					pos.width += m_padding.left + m_borders.left;
				}
				boxes.push_back(pos);
			}
			if (!boxes.empty())
			{
				if (m_padding.right + m_borders.right > 0)
				{
					position padding_box = *boxes.rbegin();
					padding_box.x += padding_box.width;
					padding_box.width = m_padding.right + m_borders.right;
					boxes.push_back(padding_box);
				}
			}
		}
	}

	int layout_box::render_inline(layout_box* container, const int max_width)
	{
		if (m_type == el_text || m_type == el_space)
		{
			return 0;
		}

		// An inline box has no position of its own: its content sits in the container's line boxes, and painting
		// offsets that content by this. A box left from a layout as a block - before a late stylesheet made it
		// inline - stretched the page and shifted the text.
		m_pos.clear();

		int ret_width = 0;
		int rw = 0;
		for (const auto& child : m_children)
		{
			rw = container->place_element(child.get(), max_width);

			if (rw > ret_width)
			{
				ret_width = rw;
			}
		}
		return ret_width;
	}

	int layout_box::line_height() const
	{
		if (m_type == el_image)
		{
			return height();
		}

		return computed().line_height;
	}

	bool layout_box::is_first_child_inline(const layout_box* el)
	{
		for (const auto& child : m_children)
		{
			if (!child->is_white_space())
			{
				if (el == child.get())
				{
					return true;
				}
				if (child->get_display() == display_inline)
				{
					if (child->have_inline_child())
					{
						return false;
					}
				}
				else
				{
					return false;
				}
			}
		}
		return false;
	}

	bool layout_box::is_last_child_inline(const layout_box* el)
	{
		for (auto iter = m_children.rbegin(); iter != m_children.rend(); ++iter)
		{
			if (!(*iter)->is_white_space())
			{
				if (el == iter->get())
				{
					return true;
				}
				if ((*iter)->get_display() == display_inline)
				{
					if ((*iter)->have_inline_child())
					{
						return false;
					}
				}
				else
				{
					return false;
				}
			}
		}
		return false;
	}

	void layout_box::apply_vertical_align()
	{
		// What it moved the lines by before, as a table aligns a cell it laid out earlier in the same way.
		if (m_valign_shift)
		{
			for (const auto& box : m_boxes) box->y_shift(-m_valign_shift);
			m_valign_shift = 0;
		}
		if (!m_boxes.empty())
		{
			int add = 0;
			const int content_height = m_boxes.back()->bottom();

			if (m_pos.height > content_height)
			{
				switch (computed().vertical_align)
				{
				case va_middle: add = (m_pos.height - content_height) / 2; break;
				case va_bottom: add = m_pos.height - content_height; break;
				default: add = 0; break;
				}
			}

			if (add)
			{
				for (size_t i = 0; i < m_boxes.size(); i++)
				{
					m_boxes[i]->y_shift(add);
				}
				m_valign_shift = add;
			}
		}
	}

	bool layout_box::have_inline_child()
	{
		for (const auto& child : m_children)
		{
			if (!child->is_white_space())
			{
				return true;
			}
		}

		return false;
	}

	int line_box::height() const
	{
		return m_type == box_block ? m_element->height() : m_height;
	}

	int line_box::width() const
	{
		return m_type == box_block ? m_element->width() : m_width;
	}

	void line_box::add_element(layout_box* el)
	{
		if (m_type == box_block)
		{
			m_element = el;
			el->m_box = this;
		}
		else
		{
			el->m_skip = false;
			el->m_box = nullptr;

			bool add = true;
			if ((m_items.empty() && el->is_white_space()) || el->is_break())
			{
				el->m_skip = true;
			}
			else if (el->is_white_space())
			{
				const layout_box* ws = get_last_space();
				if (ws)
				{
					add = false;
					el->m_skip = true;
				}
			}

			if (add)
			{
				el->m_box = this;
				m_items.push_back(el);

				if (!el->m_skip)
				{
					const int el_shift_left = el->get_inline_shift_left();
					const int el_shift_right = el->get_inline_shift_right();

					el->m_pos.x = m_box_left + m_width + el_shift_left + el->content_margins_left();
					el->m_pos.y = m_box_top + el->content_margins_top();
					m_width += el->width() + el_shift_left + el_shift_right;
				}
			}
		}
	}

	void line_box::finish(const bool last_box)
	{
		if (m_type == box_block)
		{
			if (!m_element) return;

			css_offsets offsets;
			if (m_element->get_element_position(&offsets) == element_position_relative)
			{
				if (!offsets.left.is_predefined())
				{
					m_element->m_pos.x += offsets.left.calc_percent(m_box_right - m_box_left);
				}
				else if (!offsets.right.is_predefined())
				{
					m_element->m_pos.x -= offsets.right.calc_percent(m_box_right - m_box_left);
				}
				if (!offsets.top.is_predefined())
				{
					int h = 0;
					if (offsets.top.units() == css_units_percentage)
					{
						if (m_element->parent())
						{
							m_element->parent()->get_predefined_height(h);
						}
					}
					m_element->m_pos.y += offsets.top.calc_percent(h);
				}
				else if (!offsets.bottom.is_predefined())
				{
					int h = 0;
					if (offsets.bottom.units() == css_units_percentage)
					{
						if (m_element->parent())
						{
							m_element->parent()->get_predefined_height(h);
						}
					}
					m_element->m_pos.y -= offsets.bottom.calc_percent(h);
				}
			}
		}
		else
		{
			if (is_empty() || (!is_empty() && last_box && is_break_only()))
			{
				m_height = 0;
				return;
			}

			for (auto i = m_items.rbegin(); i != m_items.rend(); ++i)
			{
				if ((*i)->is_white_space() || (*i)->is_break())
				{
					if (!(*i)->m_skip)
					{
						(*i)->m_skip = true;
						m_width -= (*i)->width();
					}
				}
				else
				{
					break;
				}
			}

			int base_line = m_font_metrics.base_line();
			int line_height = m_line_height;

			int add_x = 0;
			switch (m_text_align)
			{
			case text_align_right:
				if (m_width < m_box_right - m_box_left)
				{
					add_x = m_box_right - m_box_left - m_width;
				}
				break;
			case text_align_center:
				if (m_width < m_box_right - m_box_left)
				{
					add_x = (m_box_right - m_box_left - m_width) / 2;
				}
				break;
			default: add_x = 0;
			}

			m_height = 0;

			// find line box baseline and line-height
			for (const auto& i : m_items)
			{
				if (i->get_display() == display_inline_text)
				{
					font_metrics fm;
					i->get_font(&fm);
					base_line = std::max(base_line, fm.base_line());
					line_height = std::max(line_height, i->line_height());
					m_height = std::max(m_height, fm.height);
				}
				i->m_pos.x += add_x;
			}

			if (m_height)
			{
				base_line += (line_height - m_height) / 2;
			}

			m_height = line_height;

			int y1 = 0;
			int y2 = m_height;

			for (const auto& i : m_items)
			{
				if (i->get_display() == display_inline_text)
				{
					font_metrics fm;
					i->get_font(&fm);
					i->m_pos.y = m_height - base_line - fm.ascent;
				}
				else
				{
					switch (i->get_vertical_align())
					{
					case va_super:
					case va_sub:
					case va_baseline:
						i->m_pos.y = m_height - base_line - i->height() + i->get_base_line() + i->content_margins_top();
						break;
					case va_top: i->m_pos.y = y1 + i->content_margins_top(); break;
					case va_text_top:
						i->m_pos.y = m_height - base_line - m_font_metrics.ascent + i->content_margins_top();
						break;
					case va_middle:
						i->m_pos.y = m_height - base_line - m_font_metrics.x_height / 2 - i->height() / 2 +
						             i->content_margins_top();
						break;
					case va_bottom: i->m_pos.y = y2 - i->height() + i->content_margins_top(); break;
					case va_text_bottom:
						i->m_pos.y = m_height - base_line + m_font_metrics.descent - i->height() +
						             i->content_margins_top();
						break;
					}
					y1 = std::min(y1, i->top());
					y2 = std::max(y2, i->bottom());
				}
			}

			css_offsets offsets;

			for (const auto& i : m_items)
			{
				i->m_pos.y -= y1;
				i->m_pos.y += m_box_top;

				if (i->get_display() != display_inline_text)
				{
					switch (i->get_vertical_align())
					{
					case va_top: i->m_pos.y = m_box_top + i->content_margins_top(); break;
					case va_bottom: i->m_pos.y = m_box_top + (y2 - y1) - i->height() + i->content_margins_top(); break;
					case va_baseline:
						// TODO: process vertical align "baseline"
						break;
					case va_middle:
						// TODO: process vertical align "middle"
						break;
					case va_sub:
						// TODO: process vertical align "sub"
						break;
					case va_super:
						// TODO: process vertical align "super"
						break;
					case va_text_bottom:
						// TODO: process vertical align "text-bottom"
						break;
					case va_text_top:
						// TODO: process vertical align "text-top"
						break;
					}
				}

				// update position for relative positioned elements

				if (i->get_element_position(&offsets) == element_position_relative)
				{
					if (!offsets.left.is_predefined())
					{
						i->m_pos.x += offsets.left.calc_percent(m_box_right - m_box_left);
					}
					else if (!offsets.right.is_predefined())
					{
						i->m_pos.x -= offsets.right.calc_percent(m_box_right - m_box_left);
					}
					if (!offsets.top.is_predefined())
					{
						// TODO: m_line_height is not correct here
						i->m_pos.y += offsets.top.calc_percent(m_line_height);
					}
					else if (!offsets.bottom.is_predefined())
					{
						// TODO: m_line_height is not correct here
						i->m_pos.y -= offsets.bottom.calc_percent(m_line_height);
					}
				}
			}
			m_height = y2 - y1;
			m_baseline = base_line - y1 - (m_height - line_height);
		}
	}

	bool line_box::can_hold(layout_box* el, const white_space ws) const
	{
		if (m_type == box_block)
		{
			if (m_element || el->is_inline_box())
			{
				return false;
			}
		}
		else
		{
			if (!el->is_inline_box()) return false;

			if (el->is_break())
			{
				return false;
			}

			if (ws == white_space_nowrap || ws == white_space_pre)
			{
				return true;
			}

			if (m_box_left + m_width + el->width() + el->get_inline_shift_left() + el->get_inline_shift_right() >
			    m_box_right)
			{
				return false;
			}
		}

		return true;
	}

	namespace
	{
		uint32_t first_code_point(const std::string_view s)
		{
			const auto c = static_cast<unsigned char>(s.front());
			const size_t length = c < 0x80 ? 1 : c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4;
			if (length == 1 || s.size() < length) return c;
			uint32_t cp = c & (0x7F >> length);
			for (size_t i = 1; i < length; ++i) cp = (cp << 6) | (static_cast<unsigned char>(s[i]) & 0x3F);
			return cp;
		}

		uint32_t last_code_point(const std::string_view s)
		{
			size_t start = s.size() - 1;
			while (start > 0 && (static_cast<unsigned char>(s[start]) & 0xC0) == 0x80) --start;
			return first_code_point(s.substr(start));
		}

		bool is_ideograph(const uint32_t cp)
		{
			return (cp >= 0x2E80 && cp <= 0x9FFF) || (cp >= 0xAC00 && cp <= 0xD7A3) || (cp >= 0xF900 && cp <= 0xFAFF) ||
			       (cp >= 0xFF00 && cp <= 0xFFEF) || (cp >= 0x20000 && cp <= 0x3FFFF);
		}

		// Whether a line may break between two words no space separates, as `<a>tubers</a>.` or `[3]` in three
		// elements: only beside an ideograph, which the scanner splits its words at so lines can, or after a dash.
		bool may_break_between(const std::string_view before, const std::string_view after)
		{
			if (before.empty() || after.empty()) return true;
			const uint32_t last = last_code_point(before);
			return is_ideograph(last) || is_ideograph(first_code_point(after)) || last == '-' ||
			       (last >= 0x2010 && last <= 0x2014);
		}

		bool wraps(const white_space ws)
		{
			return ws == white_space_normal || ws == white_space_pre_wrap || ws == white_space_pre_line;
		}
	}

	// A line breaks after a space whose white-space wraps, and between words only where may_break_between says.
	bool line_box::glued(const layout_box* item, const layout_box* after)
	{
		if (item->m_skip) return false;
		if (item->m_type == el_space) return !wraps(item->get_white_space());
		if (item->m_type != el_text) return false;
		return after->m_type == el_space || !may_break_between(item->m_text, after->m_text);
	}

	size_t line_box::glued_tail(const layout_box* next) const
	{
		size_t count = 0;
		if (m_type != box_line) return count;
		if (next->m_type != el_text && (next->m_type != el_space || wraps(next->get_white_space()))) return count;

		const layout_box* after = next;
		for (auto i = m_items.rbegin(); i != m_items.rend() && glued(*i, after); ++i)
		{
			++count;
			after = *i;
		}
		return count;
	}

	bool line_box::holds_only(const size_t count) const
	{
		return std::none_of(m_items.begin(), m_items.end() - static_cast<ptrdiff_t>(count),
		                    [](const layout_box* el) { return !el->m_skip; });
	}

	void line_box::take_tail(const size_t count, std::vector<layout_box*>& tail)
	{
		const auto first = m_items.end() - static_cast<ptrdiff_t>(count);
		tail.assign(first, m_items.end());
		m_items.erase(first, m_items.end());
		for (auto* el : tail)
		{
			m_width -= el->width() + el->get_inline_shift_left() + el->get_inline_shift_right();
			el->m_box = nullptr;
		}
	}

	bool line_box::is_empty() const
	{
		if (m_type == box_block)
		{
			if (m_element)
			{
				return false;
			}
		}
		else
		{
			if (m_items.empty()) return true;

			for (auto i = m_items.rbegin(); i != m_items.rend(); ++i)
			{
				if (!(*i)->m_skip || (*i)->is_break())
				{
					return false;
				}
			}
		}

		return true;
	}

	int line_box::baseline() const
	{
		if (m_type == box_block)
		{
			if (m_element)
			{
				return m_element->get_base_line();
			}
		}
		else
		{
			return m_baseline;
		}

		return 0;
	}

	void line_box::get_elements(std::vector<layout_box*>& els)
	{
		if (m_type == box_block)
		{
			els.push_back(m_element);
		}
		else
		{
			els.insert(els.begin(), m_items.begin(), m_items.end());
		}
	}

	int line_box::top_margin() const
	{
		if (m_type == box_block)
		{
			if (m_element && m_element->in_normal_flow() && m_element->get_float() == float_none &&
			    m_element->m_margins.top >= 0 && m_element->parent())
			{
				return m_element->m_margins.top;
			}
		}

		return 0;
	}

	int line_box::bottom_margin() const
	{
		if (m_type == box_block)
		{
			if (m_element && m_element->in_normal_flow() && m_element->get_float() == float_none &&
			    m_element->m_margins.bottom >= 0 && m_element->parent())
			{
				return m_element->m_margins.bottom;
			}
		}

		return 0;
	}

	void line_box::y_shift(const int shift)
	{
		if (m_type == box_block)
		{
			m_box_top += shift;
			if (m_element)
			{
				m_element->m_pos.y += shift;
			}
		}
		else
		{
			m_box_top += shift;
			for (auto i = m_items.begin(); i != m_items.end(); ++i)
			{
				(*i)->m_pos.y += shift;
			}
		}
	}

	void line_box::new_width(const int left, const int right, std::vector<layout_box*>& els)
	{
		if (m_type == box_block)
		{
		}
		else
		{
			const int add = left - m_box_left;
			if (add)
			{
				m_box_left = left;
				m_box_right = right;
				m_width = 0;
				auto remove_begin = m_items.end();

				for (auto i = m_items.begin() + 1; i != m_items.end(); ++i)
				{
					layout_box* el = *i;

					if (!el->m_skip)
					{
						if (m_box_left + m_width + el->width() + el->get_inline_shift_right() +
						        el->get_inline_shift_left() >
						    m_box_right)
						{
							remove_begin = i;
							break;
						}
						el->m_pos.x += add;
						m_width += el->width() + el->get_inline_shift_right() + el->get_inline_shift_left();
					}
				}
				if (remove_begin != m_items.end())
				{
					els.insert(els.begin(), remove_begin, m_items.end());
					m_items.erase(remove_begin, m_items.end());

					for (auto i = els.begin(); i != els.end(); ++i)
					{
						(*i)->m_box = nullptr;
					}
				}
			}
		}
	}

	layout_box* line_box::get_last_space()
	{
		layout_box* ret = nullptr;

		for (auto i = m_items.rbegin(); i != m_items.rend() && !ret; ++i)
		{
			if ((*i)->is_white_space() || (*i)->is_break())
			{
				ret = *i;
			}
			else
			{
				break;
			}
		}
		return ret;
	}

	bool line_box::is_break_only() const
	{
		if (m_items.empty()) return true;

		if (m_items.front()->is_break())
		{
			for (auto i = m_items.begin() + 1; i != m_items.end(); ++i)
			{
				if (!(*i)->m_skip)
				{
					return false;
				}
			}
			return true;
		}
		return false;
	}

} // namespace webvis
