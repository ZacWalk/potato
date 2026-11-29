// layout_block.cpp - Block layout: the render() dispatch over the formatting contexts, the block formatting
// context (block and inline-level children placed in turn, margins collapsed, floats beside line boxes, clearance),
// replaced boxes, list markers and absolutely positioned and fixed boxes.

#include "pch.h"
#include "layout_box.h"
#include "element.h"
#include "document.h"

namespace webvis
{

	// Lays this box out at (x, y) in its parent's content box, no wider than max_width, and returns the width it
	// takes: its margin box's. The formatting context its display gives decides how; a second pass is a
	// shrink-to-fit box laid out again at the width the first found.
	int layout_box::render(const int x, const int y, const int max_width, const bool second_pass)
	{
		if (is_text_node()) return 0;

		// A box that holds its floats is laid out from what it is given and its own subtree alone. Given the same
		// again, with nothing in it changed since (mark_dirty) and nothing it reads from the document (the epoch),
		// it would come out the same, so it is put back as that layout left it - before its parent placed it - and
		// moved to where it is asked to be now.
		const int epoch = m_doc.layout_epoch();
		const bool contained = is_floats_holder();
		if (contained && m_cache && m_cache->memo.epoch == epoch && m_cache->memo.max_width == max_width &&
		    m_cache->memo.second_pass == second_pass)
		{
			const auto& memo = m_cache->memo;
			m_pos = memo.pos;
			m_pos.x += x - memo.x;
			m_pos.y += y - memo.y;
			m_margins = memo.margin;
			m_padding = memo.padding;
			m_borders = memo.border;
			++m_doc.m_layout_counts.reused;
			return memo.width;
		}

		++m_doc.m_layout_counts.laid_out;
		int width = 0;
		if (computed().display == display_table) width = layout_table(x, y, max_width);
		else if (m_type == el_image) width = layout_image(x, y, max_width);
		else if (m_type == el_svg) width = layout_svg(x, y, max_width);
		else if (computed().display == display_flex || computed().display == display_inline_flex)
			width = layout_flex(x, y, max_width);
		else width = layout_block(x, y, max_width, second_pass);

		if (contained)
		{
			if (!m_cache) m_cache = std::make_unique<layout_cache>();
			m_cache->memo = {epoch, x, y, max_width, second_pass, width, m_pos, m_margins, m_padding, m_borders};
			if (!second_pass) remember_width(max_width, width);
		}
		else if (m_cache)
		{
			m_cache->memo.epoch = -1;
		}
		return width;
	}

	int layout_box::measure(const int available)
	{
		const int epoch = m_doc.layout_epoch();
		if (m_cache)
		{
			for (const auto& measured : m_cache->measured)
			{
				if (measured.epoch == epoch && measured.available == available) return measured.width;
			}
		}
		return render(0, 0, available);
	}

	void layout_box::remember_width(const int available, const int width)
	{
		const int epoch = m_doc.layout_epoch();
		auto& measured = m_cache->measured;
		if (measured[0].epoch == epoch && measured[0].available == available)
		{
			measured[0].width = width;
			return;
		}
		measured[1] = measured[0];
		measured[0] = {epoch, available, width};
	}

	int layout_box::layout_block(const int x, const int y, int max_width, const bool second_pass)
	{
		int parent_width = max_width;

		// Also restores the margins a previous layout collapsed.
		resolve_box_edges(parent_width);

		m_pos.clear();
		m_pos.move_to(x, y);

		m_pos.x += content_margins_left();
		m_pos.y += content_margins_top();

		int ret_width = 0;

		def_value<int> block_width(0);

		if (computed().display != display_table_cell && !computed().width.is_predefined())
		{
			int w = calc_width(parent_width);
			if (computed().box_sizing == box_sizing_border_box)
			{
				w -= m_padding.left + m_borders.left + m_padding.right + m_borders.right;
			}
			ret_width = max_width = block_width = w;
		}
		else
		{
			if (max_width)
			{
				max_width -= content_margins_left() + content_margins_right();
			}
		}

		// check for max-width
		if (!computed().max_width.is_predefined())
		{
			int mw = computed().max_width.calc_percent(parent_width);
			if (computed().box_sizing == box_sizing_border_box)
			{
				mw -= m_padding.left + m_borders.left + m_padding.right + m_borders.right;
			}
			if (max_width > mw)
			{
				max_width = mw;
			}
		}

		m_floats_left.clear();
		m_floats_right.clear();
		m_boxes.clear();
		m_valign_shift = 0;
		m_cache_line_left.invalidate();
		m_cache_line_right.invalidate();

		calc_outlines(parent_width);

		if (computed().grid_container)
		{
			// A grid places its items in its own tracks rather than in line and block boxes.
			ret_width = std::max(ret_width, layout_grid(max_width));
		}
		else
		{
			for (const auto& el : m_children)
			{
				auto el_position = el->get_element_position();
				if ((el_position == element_position_absolute || el_position == element_position_fixed) && second_pass)
					continue;

				int rw = place_element(el.get(), max_width);
				if (rw > ret_width)
				{
					ret_width = rw;
				}
			}

			m_pos.height = 0;

			finish_last_box(true);
		}

		if (block_width.is_default() && is_inline_box())
		{
			m_pos.width = ret_width;
		}
		else
		{
			m_pos.width = max_width;
		}
		calc_outlines(parent_width);

		if (!m_boxes.empty())
		{
			if (collapse_top_margin())
			{
				int old_top = m_margins.top;
				m_margins.top = std::max(m_boxes.front()->top_margin(), m_margins.top);
				if (m_margins.top != old_top)
				{
					update_floats(m_margins.top - old_top, this);
				}
			}
			if (collapse_bottom_margin())
			{
				m_margins.bottom = std::max(m_boxes.back()->bottom_margin(), m_margins.bottom);
				m_pos.height = m_boxes.back()->bottom() - m_boxes.back()->bottom_margin();
			}
			else
			{
				m_pos.height = m_boxes.back()->bottom();
			}
		}

		if ((tag() == "input" || tag() == "textarea" || tag() == "select" || tag() == "button") &&
		    computed().height.is_predefined())
		{
			m_pos.height = std::max(m_pos.height, computed().line_height);
		}

		// add the floats height to the block height
		if (is_floats_holder())
		{
			int floats_height = get_floats_height();
			if (floats_height > m_pos.height)
			{
				m_pos.height = floats_height;
			}
		}

		// calculate the final position

		m_pos.move_to(x, y);
		m_pos.x += content_margins_left();
		m_pos.y += content_margins_top();

		int block_height = 0;
		if (get_predefined_height(block_height))
		{
			m_pos.height = block_height;
		}

		int min_height = 0;
		if (!computed().min_height.is_predefined() && computed().min_height.units() == css_units_percentage)
		{
			if (m_parent)
			{
				if (m_parent->get_predefined_height(block_height))
				{
					min_height = computed().min_height.calc_percent(block_height);
				}
			}
		}
		else
		{
			min_height = static_cast<int>(computed().min_height.val());
		}
		if (min_height != 0 && computed().box_sizing == box_sizing_border_box)
		{
			min_height -= m_padding.top + m_borders.top + m_padding.bottom + m_borders.bottom;
			if (min_height < 0) min_height = 0;
		}

		if (computed().display == display_list_item)
		{
			const auto& list_image = computed().inherited.list_style_image;

			if (!list_image.empty())
			{
				auto sz = image_size(
					m_doc.find_image(css::parse_css_url(list_image), computed().inherited.list_style_image_baseurl));

				if (min_height < sz.height)
				{
					min_height = sz.height;
				}
			}
		}

		if (min_height > m_pos.height)
		{
			m_pos.height = min_height;
		}

		// Apply max-height to block elements
		if (!computed().max_height.is_predefined())
		{
			int max_height = computed().max_height.calc_percent(0);
			if (computed().max_height.units() == css_units_percentage && m_parent)
			{
				if (m_parent->get_predefined_height(block_height))
				{
					max_height = computed().max_height.calc_percent(block_height);
				}
			}
			if (max_height != 0 && computed().box_sizing == box_sizing_border_box)
			{
				max_height -= m_padding.top + m_borders.top + m_padding.bottom + m_borders.bottom;
				if (max_height < 0) max_height = 0;
			}
			if (m_pos.height > max_height)
			{
				m_pos.height = max_height;
			}
		}

		int min_width = computed().min_width.calc_percent(parent_width);

		if (min_width != 0 && computed().box_sizing == box_sizing_border_box)
		{
			min_width -= m_padding.left + m_borders.left + m_padding.right + m_borders.right;
			if (min_width < 0) min_width = 0;
		}

		if (min_width != 0)
		{
			if (min_width > m_pos.width)
			{
				m_pos.width = min_width;
			}
			if (min_width > ret_width)
			{
				ret_width = min_width;
			}
		}

		ret_width += content_margins_left() + content_margins_right();

		// re-render with new width
		if (ret_width < max_width && !second_pass && m_parent)
		{
			if (computed().display == display_inline_block || m_type == el_table_wrapper ||
			    (computed().width.is_predefined() &&
			     (computed().float_side != float_none || computed().display == display_table ||
			      computed().position == element_position_absolute || computed().position == element_position_fixed)))
			{
				render(x, y, ret_width, true);
				m_pos.width = ret_width - (content_margins_left() + content_margins_right());
				if (m_type == el_table_wrapper && computed().float_side == float_none)
				{
					// Centred, or set right, by its auto margins in the width it had, as its table would be.
					calc_outlines(parent_width);
					m_pos.x = x + content_margins_left();
				}
			}
		}

		if (m_marker) place_marker();
		return ret_width;
	}

	int layout_box::layout_image(const int x, const int y, const int max_width)
	{
		int parent_width = max_width;

		// restore margins after collapse
		m_margins.top = computed().margins.top.calc_percent(0);
		m_margins.bottom = computed().margins.bottom.calc_percent(0);

		m_pos.move_to(x, y);

		auto sz = image_size(m_doc.find_image(image_src()));
		if (sz.width <= 0 || sz.height <= 0)
		{
			// Until the bitmap arrives, its width and height attributes stand for its natural size, as they
			// give a browser its aspect ratio: a picture styled height: auto keeps its height.
			const int attr_width = safe_stoi(std::string(attr("width")), 0);
			const int attr_height = safe_stoi(std::string(attr("height")), 0);
			if (attr_width > 0 && attr_height > 0) sz = {attr_width, attr_height};
		}

		m_pos.width = sz.width;
		m_pos.height = sz.height;

		if (computed().height.is_predefined() && computed().width.is_predefined())
		{
			m_pos.height = sz.height;
			m_pos.width = sz.width;

			// check for max-height
			if (!computed().max_width.is_predefined())
			{
				int width_limit = computed().max_width.calc_percent(parent_width);
				if (m_pos.width > width_limit)
				{
					m_pos.width = width_limit;
				}
				if (sz.width)
				{
					m_pos.height = static_cast<int>(static_cast<float>(m_pos.width) * static_cast<float>(sz.height) /
					                                static_cast<float>(sz.width));
				}
				else
				{
					m_pos.height = sz.height;
				}
			}

			// check for max-height
			if (!computed().max_height.is_predefined())
			{
				int max_height = computed().max_height.calc_percent(0);
				if (m_pos.height > max_height)
				{
					m_pos.height = max_height;
				}
				if (sz.height)
				{
					m_pos.width = static_cast<int>(m_pos.height * static_cast<float>(sz.width) /
					                               static_cast<float>(sz.height));
				}
				else
				{
					m_pos.width = sz.width;
				}
			}
		}
		else if (!computed().height.is_predefined() && computed().width.is_predefined())
		{
			m_pos.height = static_cast<int>(computed().height.val());

			// check for max-height
			if (!computed().max_height.is_predefined())
			{
				int max_height = computed().max_height.calc_percent(0);
				if (m_pos.height > max_height)
				{
					m_pos.height = max_height;
				}
			}

			if (sz.height)
			{
				m_pos.width = static_cast<int>(m_pos.height * static_cast<float>(sz.width) /
				                               static_cast<float>(sz.height));
			}
			else
			{
				m_pos.width = sz.width;
			}
		}
		else if (computed().height.is_predefined() && !computed().width.is_predefined())
		{
			m_pos.width = computed().width.calc_percent(parent_width);

			// check for max-width
			if (!computed().max_width.is_predefined())
			{
				int width_limit = computed().max_width.calc_percent(parent_width);
				if (m_pos.width > width_limit)
				{
					m_pos.width = width_limit;
				}
			}

			if (sz.width)
			{
				m_pos.height = static_cast<int>(static_cast<float>(m_pos.width) * static_cast<float>(sz.height) /
				                                static_cast<float>(sz.width));
			}
			else
			{
				m_pos.height = sz.height;
			}
		}
		else
		{
			m_pos.width = computed().width.calc_percent(parent_width);
			m_pos.height = static_cast<int>(computed().height.val());

			// check for max-height
			if (!computed().max_height.is_predefined())
			{
				int max_height = computed().max_height.calc_percent(0);
				if (m_pos.height > max_height)
				{
					m_pos.height = max_height;
				}
			}

			// check for max-height
			if (!computed().max_width.is_predefined())
			{
				int width_limit = computed().max_width.calc_percent(parent_width);
				if (m_pos.width > width_limit)
				{
					m_pos.width = width_limit;
				}
			}
		}

		calc_outlines(parent_width);

		m_pos.x += content_margins_left();
		m_pos.y += content_margins_top();

		return m_pos.width + content_margins_left() + content_margins_right();
	}

	int layout_box::layout_svg(const int x, const int y, const int max_width)
	{
		int parent_width = max_width;

		m_margins.top = computed().margins.top.calc_percent(0);
		m_margins.bottom = computed().margins.bottom.calc_percent(0);

		m_pos.move_to(x, y);

		// Use CSS width/height (set from attributes in parse_attributes)
		m_pos.width = computed().width.is_predefined() ? 24 : static_cast<int>(computed().width.val());
		m_pos.height = computed().height.is_predefined() ? 24 : static_cast<int>(computed().height.val());

		if (!computed().max_width.is_predefined())
		{
			int mw = computed().max_width.calc_percent(parent_width);
			if (m_pos.width > mw) m_pos.width = mw;
		}
		if (!computed().max_height.is_predefined())
		{
			int mh = computed().max_height.calc_percent(0);
			if (m_pos.height > mh) m_pos.height = mh;
		}

		calc_outlines(parent_width);

		m_pos.x += content_margins_left();
		m_pos.y += content_margins_top();

		return m_pos.width + content_margins_left() + content_margins_right();
	}

	bool layout_box::collapse_top_margin() const
	{
		if (!m_borders.top && !m_padding.top && in_normal_flow() && get_float() == float_none && m_margins.top >= 0 &&
		    parent() && !parent()->lays_out_items() && !computed().grid_container && !computed().flow_root &&
		    computed().overflow == overflow_visible)
		{
			return true;
		}
		return false;
	}

	bool layout_box::collapse_bottom_margin() const
	{
		if (!m_borders.bottom && !m_padding.bottom && in_normal_flow() && get_float() == float_none &&
		    m_margins.bottom >= 0 && parent() && !parent()->lays_out_items() && !computed().grid_container &&
		    !computed().flow_root && computed().overflow == overflow_visible)
		{
			return true;
		}
		return false;
	}

	bool layout_box::get_predefined_height(int& p_height) const
	{
		css_length h = get_css_height();
		if (h.is_predefined())
		{
			p_height = m_pos.height;
			return false;
		}
		if (h.has_percent())
		{
			if (!m_parent)
			{
				const position client_pos = m_doc.client_pos();
				p_height = h.calc_percent(client_pos.height);
				return true;
			}
			int ph = 0;
			if (m_parent->get_predefined_height(ph))
			{
				p_height = h.calc_percent(ph);
				return true;
			}
			p_height = m_pos.height;
			return false;
		}
		p_height = m_doc.cvt_units(h, get_font_size());
		return true;
	}

	int layout_box::calc_width(const int defVal) const
	{
		css_length w = get_css_width();
		if (w.is_predefined())
		{
			return defVal;
		}
		if (w.has_percent())
		{
			if (!m_parent)
			{
				const position client_pos = m_doc.client_pos();
				return w.calc_percent(client_pos.width);
			}
			const int pw = m_parent->calc_width(defVal);
			return w.calc_percent(pw);
		}
		return m_doc.cvt_units(w, get_font_size());
	}

	int layout_box::get_floats_height(const element_float el_float) const
	{
		if (is_floats_holder())
		{
			int h = 0;

			bool process = false;

			for (auto i = m_floats_left.begin(); i != m_floats_left.end(); ++i)
			{
				process = false;
				switch (el_float)
				{
				case float_none: process = true; break;
				case float_left:
					if (i->clear_floats == clear_left || i->clear_floats == clear_both)
					{
						process = true;
					}
					break;
				case float_right:
					if (i->clear_floats == clear_right || i->clear_floats == clear_both)
					{
						process = true;
					}
					break;
				}
				if (process)
				{
					if (el_float == float_none)
					{
						h = std::max(h, i->pos.bottom());
					}
					else
					{
						h = std::max(h, i->pos.top());
					}
				}
			}

			for (auto i = m_floats_right.begin(); i != m_floats_right.end(); ++i)
			{
				process = false;
				switch (el_float)
				{
				case float_none: process = true; break;
				case float_left:
					if (i->clear_floats == clear_left || i->clear_floats == clear_both)
					{
						process = true;
					}
					break;
				case float_right:
					if (i->clear_floats == clear_right || i->clear_floats == clear_both)
					{
						process = true;
					}
					break;
				}
				if (process)
				{
					if (el_float == float_none)
					{
						h = std::max(h, i->pos.bottom());
					}
					else
					{
						h = std::max(h, i->pos.top());
					}
				}
			}

			return h;
		}
		const int h = m_parent->get_floats_height(el_float);
		return h - m_pos.y;
	}

	int layout_box::get_left_floats_height() const
	{
		if (is_floats_holder())
		{
			int h = 0;
			if (!m_floats_left.empty())
			{
				for (auto el = m_floats_left.begin(); el != m_floats_left.end(); ++el)
				{
					h = std::max(h, el->pos.bottom());
				}
			}
			return h;
		}
		const int h = m_parent->get_left_floats_height();
		return h - m_pos.y;
	}

	int layout_box::get_right_floats_height() const
	{
		if (is_floats_holder())
		{
			int h = 0;
			if (!m_floats_right.empty())
			{
				for (auto el = m_floats_right.begin(); el != m_floats_right.end(); ++el)
				{
					h = std::max(h, el->pos.bottom());
				}
			}
			return h;
		}
		const int h = m_parent->get_right_floats_height();
		return h - m_pos.y;
	}

	int layout_box::get_line_left(const int y)
	{
		if (is_floats_holder())
		{
			if (m_cache_line_left.is_valid && m_cache_line_left.hash == y)
			{
				return m_cache_line_left.val;
			}

			int w = 0;
			for (auto el = m_floats_left.begin(); el != m_floats_left.end(); ++el)
			{
				if (y >= el->pos.top() && y < el->pos.bottom())
				{
					w = std::max(w, el->pos.right());
					if (w < el->pos.right())
					{
						break;
					}
				}
			}
			m_cache_line_left.set_value(y, w);
			return w;
		}
		int w = m_parent->get_line_left(y + m_pos.y);
		if (w < 0)
		{
			w = 0;
		}
		return w - (w ? m_pos.x : 0);
	}

	int layout_box::get_line_right(const int y, const int def_right)
	{
		if (m_type == el_text || m_type == el_space)
		{
			return def_right;
		}

		if (is_floats_holder())
		{
			if (m_cache_line_right.is_valid && m_cache_line_right.hash == y)
			{
				if (m_cache_line_right.is_default)
				{
					return def_right;
				}
				return std::min(m_cache_line_right.val, def_right);
			}

			int w = def_right;
			m_cache_line_right.is_default = true;
			for (auto el = m_floats_right.begin(); el != m_floats_right.end(); ++el)
			{
				if (y >= el->pos.top() && y < el->pos.bottom())
				{
					w = std::min(w, el->pos.left());
					m_cache_line_right.is_default = false;
					if (w > el->pos.left())
					{
						break;
					}
				}
			}
			m_cache_line_right.set_value(y, w);
			return w;
		}
		const int w = m_parent->get_line_right(y + m_pos.y, def_right + m_pos.x);
		return w - m_pos.x;
	}

	void layout_box::get_line_left_right(const int y, const int def_right, int& ln_left, int& ln_right)
	{
		if (is_floats_holder())
		{
			ln_left = get_line_left(y);
			ln_right = get_line_right(y, def_right);
		}
		else
		{
			m_parent->get_line_left_right(y + m_pos.y, def_right + m_pos.x, ln_left, ln_right);
			ln_right -= m_pos.x;

			if (ln_left < 0)
			{
				ln_left = 0;
			}
			else if (ln_left)
			{
				ln_left -= m_pos.x;
			}
		}
	}

	int layout_box::fix_line_width(const int max_width, const element_float flt)
	{
		int ret_width = 0;
		if (!m_boxes.empty())
		{
			std::vector<layout_box*> els;
			m_boxes.back()->get_elements(els);
			bool was_cleared = false;
			if (!els.empty() && els.front()->get_clear() != clear_none)
			{
				if (els.front()->get_clear() == clear_both)
				{
					was_cleared = true;
				}
				else
				{
					if ((flt == float_left && els.front()->get_clear() == clear_left) ||
					    (flt == float_right && els.front()->get_clear() == clear_right))
					{
						was_cleared = true;
					}
				}
			}

			if (!was_cleared)
			{
				m_boxes.pop_back();

				for (auto i = els.begin(); i != els.end(); ++i)
				{
					const int rw = place_element(*i, max_width);
					if (rw > ret_width)
					{
						ret_width = rw;
					}
				}
			}
			else
			{
				int line_top = 0;
				if (m_boxes.back()->get_type() == box_line)
				{
					line_top = m_boxes.back()->top();
				}
				else
				{
					line_top = m_boxes.back()->bottom();
				}

				int line_left = 0;
				int line_right = max_width;
				get_line_left_right(line_top, max_width, line_left, line_right);

				if (m_boxes.back()->get_type() == box_line)
				{
					if (m_boxes.size() == 1 && marker_style() != list_style_type_none &&
					    computed().inherited.list_style_position == list_style_position_inside)
					{
						const int sz_font = get_font_size();
						line_left += sz_font;
					}

					if (computed().inherited.text_indent.val() != 0)
					{
						bool line_box_found = false;
						for (auto iter = m_boxes.begin(); iter < m_boxes.end(); ++iter)
						{
							if ((*iter)->get_type() == box_line)
							{
								line_box_found = true;
								break;
							}
						}
						if (!line_box_found)
						{
							line_left += computed().inherited.text_indent.calc_percent(max_width);
						}
					}
				}

				std::vector<layout_box*> wrapped;
				m_boxes.back()->new_width(line_left, line_right, wrapped);
				for (auto i = wrapped.begin(); i != wrapped.end(); ++i)
				{
					const int rw = place_element(*i, max_width);
					if (rw > ret_width)
					{
						ret_width = rw;
					}
				}
			}
		}

		return ret_width;
	}

	void layout_box::add_float(layout_box* el, const int x, const int y)
	{
		if (is_floats_holder())
		{
			floated_box fb;
			fb.pos.x = el->left() + x;
			fb.pos.y = el->top() + y;
			fb.pos.width = el->width();
			fb.pos.height = el->height();
			fb.float_side = el->get_float();
			fb.clear_floats = el->get_clear();
			fb.el = el;

			if (fb.float_side == float_left)
			{
				if (m_floats_left.empty())
				{
					m_floats_left.push_back(fb);
				}
				else
				{
					bool inserted = false;
					for (auto i = m_floats_left.begin(); i != m_floats_left.end(); ++i)
					{
						if (fb.pos.right() > i->pos.right())
						{
							m_floats_left.insert(i, fb);
							inserted = true;
							break;
						}
					}
					if (!inserted)
					{
						m_floats_left.push_back(fb);
					}
				}
				m_cache_line_left.invalidate();
			}
			else if (fb.float_side == float_right)
			{
				if (m_floats_right.empty())
				{
					m_floats_right.push_back(fb);
				}
				else
				{
					bool inserted = false;
					for (auto i = m_floats_right.begin(); i != m_floats_right.end(); ++i)
					{
						if (fb.pos.left() < i->pos.left())
						{
							m_floats_right.insert(i, fb);
							inserted = true;
							break;
						}
					}
					if (!inserted)
					{
						m_floats_right.push_back(fb);
					}
				}
				m_cache_line_right.invalidate();
			}
		}
		else
		{
			m_parent->add_float(el, x + m_pos.x, y + m_pos.y);
		}
	}

	int layout_box::find_next_line_top(const int top, const int width, const int def_right)
	{
		if (is_floats_holder())
		{
			int new_top = top;
			std::vector<int> points;

			for (auto el = m_floats_left.begin(); el != m_floats_left.end(); ++el)
			{
				if (el->pos.top() >= top)
				{
					if (find(points.begin(), points.end(), el->pos.top()) == points.end())
					{
						points.push_back(el->pos.top());
					}
				}
				if (el->pos.bottom() >= top)
				{
					if (find(points.begin(), points.end(), el->pos.bottom()) == points.end())
					{
						points.push_back(el->pos.bottom());
					}
				}
			}

			for (auto el = m_floats_right.begin(); el != m_floats_right.end(); ++el)
			{
				if (el->pos.top() >= top)
				{
					if (find(points.begin(), points.end(), el->pos.top()) == points.end())
					{
						points.push_back(el->pos.top());
					}
				}
				if (el->pos.bottom() >= top)
				{
					if (find(points.begin(), points.end(), el->pos.bottom()) == points.end())
					{
						points.push_back(el->pos.bottom());
					}
				}
			}

			if (!points.empty())
			{
				sort(points.begin(), points.end(), std::less<int>());
				new_top = points.back();

				for (auto i = points.begin(); i != points.end(); ++i)
				{
					int pos_left = 0;
					int pos_right = def_right;
					get_line_left_right(*i, def_right, pos_left, pos_right);

					if (pos_right - pos_left >= width)
					{
						new_top = *i;
						break;
					}
				}
			}
			return new_top;
		}
		const int new_top = m_parent->find_next_line_top(top + m_pos.y, width, def_right + m_pos.x);
		return new_top - m_pos.y;
	}

	void layout_box::add_positioned(layout_box* el)
	{
		if (computed().position != element_position_static || !m_parent)
		{
			m_positioned.push_back(el);
		}
		else
		{
			m_parent->add_positioned(el);
		}
	}

	// The margins and padding against the containing block's width, before the content width is taken from it: a
	// percentage used to count as nothing until after layout, so a block with margin: 0 10% overflowed its
	// container by both margins. Auto margins are zero until calc_outlines shares out the room left.
	void layout_box::resolve_box_edges(const int parent_width)
	{
		const auto& p = computed();
		m_margins.left = p.margins.left.is_predefined() ? 0 : p.margins.left.calc_percent(parent_width);
		m_margins.right = p.margins.right.is_predefined() ? 0 : p.margins.right.calc_percent(parent_width);
		m_margins.top = p.margins.top.is_predefined() ? 0 : p.margins.top.calc_percent(parent_width);
		m_margins.bottom = p.margins.bottom.is_predefined() ? 0 : p.margins.bottom.calc_percent(parent_width);
		if (computed().display != display_table || computed().inherited.border_collapse != border_collapse_collapse)
		{
			m_padding.left = p.padding.left.calc_percent(parent_width);
			m_padding.right = p.padding.right.calc_percent(parent_width);
			m_padding.top = p.padding.top.calc_percent(parent_width);
			m_padding.bottom = p.padding.bottom.calc_percent(parent_width);
		}
	}

	void layout_box::calc_outlines(const int parent_width)
	{
		m_padding.left = computed().padding.left.calc_percent(parent_width);
		m_padding.right = computed().padding.right.calc_percent(parent_width);

		m_borders.left = computed().borders.left.width.calc_percent(parent_width);
		m_borders.right = computed().borders.right.width.calc_percent(parent_width);

		m_margins.left = computed().margins.left.calc_percent(parent_width);
		m_margins.right = computed().margins.right.calc_percent(parent_width);

		m_margins.top = computed().margins.top.calc_percent(parent_width);
		m_margins.bottom = computed().margins.bottom.calc_percent(parent_width);

		m_padding.top = computed().padding.top.calc_percent(parent_width);
		m_padding.bottom = computed().padding.bottom.calc_percent(parent_width);

		if (computed().display == display_block || computed().display == display_table)
		{
			if (computed().margins.left.is_predefined() && computed().margins.right.is_predefined())
			{
				const int el_width = m_pos.width + m_borders.left + m_borders.right + m_padding.left + m_padding.right;
				if (el_width <= parent_width)
				{
					m_margins.left = (parent_width - el_width) / 2;
					m_margins.right = parent_width - el_width - m_margins.left;
				}
				else
				{
					m_margins.left = 0;
					m_margins.right = 0;
				}
			}
			else if (computed().margins.left.is_predefined() && !computed().margins.right.is_predefined())
			{
				const int el_width = m_pos.width + m_borders.left + m_borders.right + m_padding.left + m_padding.right +
				                     m_margins.right;
				m_margins.left = parent_width - el_width;
				if (m_margins.left < 0) m_margins.left = 0;
			}
			else if (!computed().margins.left.is_predefined() && computed().margins.right.is_predefined())
			{
				const int el_width = m_pos.width + m_borders.left + m_borders.right + m_padding.left + m_padding.right +
				                     m_margins.left;
				m_margins.right = parent_width - el_width;
				if (m_margins.right < 0) m_margins.right = 0;
			}
		}
	}

	int layout_box::place_element(layout_box* el, const int max_width)
	{
		if (el->get_display() == display_none) return 0;

		if (el->get_display() == display_inline)
		{
			return el->render_inline(this, max_width);
		}

		const auto el_position = el->get_element_position();

		if (el_position == element_position_absolute || el_position == element_position_fixed)
		{
			int line_top = 0;
			if (!m_boxes.empty())
			{
				if (m_boxes.back()->get_type() == box_line)
				{
					line_top = m_boxes.back()->top();
					if (!m_boxes.back()->is_empty())
					{
						line_top += line_height();
					}
				}
				else
				{
					line_top = m_boxes.back()->bottom();
				}
			}

			el->render(0, line_top, max_width);
			el->m_pos.x += el->content_margins_left();
			el->m_pos.y += el->content_margins_top();

			return 0;
		}

		int ret_width = 0;

		switch (el->get_float())
		{
		case float_left:
		{
			int line_top = 0;
			if (!m_boxes.empty())
			{
				if (m_boxes.back()->get_type() == box_line)
				{
					line_top = m_boxes.back()->top();
				}
				else
				{
					line_top = m_boxes.back()->bottom();
				}
			}
			line_top = get_cleared_top(el, line_top);
			int line_left = 0;
			int line_right = max_width;
			get_line_left_right(line_top, max_width, line_left, line_right);

			el->render(line_left, line_top, line_right);
			if (el->right() > line_right)
			{
				const int new_top = find_next_line_top(el->top(), el->width(), max_width);
				el->m_pos.x = get_line_left(new_top) + el->content_margins_left();
				el->m_pos.y = new_top + el->content_margins_top();
			}
			add_float(el, 0, 0);
			ret_width = fix_line_width(max_width, float_left);
			if (!ret_width)
			{
				ret_width = el->right();
			}
		}
		break;
		case float_right:
		{
			int line_top = 0;
			if (!m_boxes.empty())
			{
				if (m_boxes.back()->get_type() == box_line)
				{
					line_top = m_boxes.back()->top();
				}
				else
				{
					line_top = m_boxes.back()->bottom();
				}
			}
			line_top = get_cleared_top(el, line_top);
			int line_left = 0;
			int line_right = max_width;
			get_line_left_right(line_top, max_width, line_left, line_right);

			el->render(0, line_top, line_right);

			if (line_left + el->width() > line_right)
			{
				const int new_top = find_next_line_top(el->top(), el->width(), max_width);
				el->m_pos.x = get_line_right(new_top, max_width) - el->width() + el->content_margins_left();
				el->m_pos.y = new_top + el->content_margins_top();
			}
			else
			{
				el->m_pos.x = line_right - el->width() + el->content_margins_left();
			}
			add_float(el, 0, 0);
			ret_width = fix_line_width(max_width, float_right);

			if (!ret_width)
			{
				line_left = 0;
				line_right = max_width;
				get_line_left_right(line_top, max_width, line_left, line_right);

				ret_width = ret_width + (max_width - line_right);
			}
		}
		break;
		default:
		{
			int line_top = 0;
			if (!m_boxes.empty())
			{
				line_top = m_boxes.back()->top();
			}
			int line_left = 0;
			int line_right = max_width;
			get_line_left_right(line_top, max_width, line_left, line_right);

			switch (el->get_display())
			{
			case display_inline_block:
			case display_inline_flex: el->render(line_left, line_top, line_right); break;
			case display_block:
			case display_flex:
				if (el->is_replaced() || el->is_floats_holder())
				{
					el->m_pos.width = el->get_css_width().calc_percent(line_right - line_left);
					el->m_pos.height = el->get_css_height().calc_percent(0);
					if (el->m_pos.width || el->m_pos.height)
					{
						el->calc_outlines(line_right - line_left);
					}
				}
				break;
			case display_inline_text:
			{
				size sz;
				el->get_content_size(sz, line_right);
				el->m_pos = sz;
			}
			break;
			default: break;
			}

			bool add_box = true;
			// Words before el that no break may separate from it go to the next line with it.
			std::vector<layout_box*> carried;
			if (!m_boxes.empty())
			{
				auto& line = *m_boxes.back();
				if (line.can_hold(el, computed().inherited.white_space))
				{
					add_box = false;
				}
				else if (const size_t glued = line.glued_tail(el))
				{
					// When they are all the line holds, it cannot break at all, and el overflows it.
					if (line.holds_only(glued)) add_box = false;
					else line.take_tail(glued, carried);
				}
			}
			if (add_box)
			{
				line_top = new_box(el, max_width);
				for (auto* word : carried) m_boxes.back()->add_element(word);
			}
			else if (!m_boxes.empty())
			{
				line_top = m_boxes.back()->top();
			}

			line_left = 0;
			line_right = max_width;
			get_line_left_right(line_top, max_width, line_left, line_right);

			// How far a block moves up into the margin above it: the smaller of its top margin and the one before
			// it, which collapse; or its whole top margin into this box's, which it collapses through.
			const auto collapse_shift = [&](const int margin_top)
			{
				if (m_boxes.size() == 1) return collapse_top_margin() ? margin_top : -1;
				const int prev_margin = m_boxes[m_boxes.size() - 2]->bottom_margin();
				return prev_margin > margin_top ? margin_top : prev_margin;
			};
			const int margin_before = el->margin_top();
			int shifted = 0;
			if (!el->is_inline_box())
			{
				const int shift = collapse_shift(margin_before);
				if (shift >= 0)
				{
					line_top -= shift;
					m_boxes.back()->y_shift(-shift);
					shifted = shift;
				}
			}

			switch (el->get_display())
			{
			case display_table:
			case display_list_item: ret_width = el->render(line_left, line_top, line_right - line_left); break;
			case display_table_caption:
			{
				// A caption is as wide as its table, so it adds only its narrowest width to a shrink-to-fit one:
				// a thumbnail's figure is as wide as its picture, not as its caption's longest line.
				const int narrowest = el->measure(1);
				el->render(0, line_top, max_width);
				ret_width = narrowest;
			}
			break;
			case display_block:
			case display_flex:
			case display_table_cell:
			case display_table_row:
				if (el->is_replaced() || el->is_floats_holder())
				{
					ret_width = el->render(line_left, line_top, line_right - line_left) + line_left +
					            (max_width - line_right);
				}
				else
				{
					ret_width = el->render(0, line_top, max_width);
				}
				break;
			case display_inline_flex: ret_width = el->render(line_left, line_top, line_right - line_left); break;
			default: ret_width = 0; break;
			}

			// The margin its layout found its first child's collapsing into it collapses with the one above too,
			// which its last layout's margin stood in for until now.
			if (!el->is_inline_box() && el->margin_top() != margin_before)
			{
				const int shift = std::max(0, collapse_shift(el->margin_top()));
				if (shift != shifted)
				{
					m_boxes.back()->y_shift(shifted - shift);
					el->m_pos.y += shifted - shift;
					update_floats(shifted - shift, el);
				}
			}

			m_boxes.back()->add_element(el);

			if (el->is_inline_box() && !el->skip())
			{
				ret_width = el->right() + (max_width - line_right);
			}
		}
		break;
		}

		return ret_width;
	}

	int layout_box::finish_last_box(const bool end_of_render)
	{
		int line_top = 0;

		if (!m_boxes.empty())
		{
			m_boxes.back()->finish(end_of_render);

			if (m_boxes.back()->is_empty())
			{
				line_top = m_boxes.back()->top();
				m_boxes.pop_back();
			}

			if (!m_boxes.empty())
			{
				line_top = m_boxes.back()->bottom();
			}
		}
		return line_top;
	}

	int layout_box::new_box(const layout_box* el, const int max_width)
	{
		int line_top = get_cleared_top(el, finish_last_box());

		int line_left = 0;
		int line_right = max_width;
		get_line_left_right(line_top, max_width, line_left, line_right);

		if (el->is_inline_box() || el->is_floats_holder())
		{
			if (el->width() > line_right - line_left)
			{
				line_top = find_next_line_top(line_top, el->width(), max_width);
				line_left = 0;
				line_right = max_width;
				get_line_left_right(line_top, max_width, line_left, line_right);
			}
		}

		int first_line_margin = 0;
		if (m_boxes.empty() && marker_style() != list_style_type_none &&
		    computed().inherited.list_style_position == list_style_position_inside)
		{
			const int sz_font = get_font_size();
			first_line_margin = sz_font;
		}

		if (el->is_inline_box())
		{
			int text_indent = 0;
			if (computed().inherited.text_indent.val() != 0)
			{
				bool line_box_found = false;
				for (auto iter = m_boxes.begin(); iter != m_boxes.end(); ++iter)
				{
					if ((*iter)->get_type() == box_line)
					{
						line_box_found = true;
						break;
					}
				}
				if (!line_box_found)
				{
					text_indent = computed().inherited.text_indent.calc_percent(max_width);
				}
			}

			font_metrics fm;
			get_font(&fm);

			m_boxes.push_back(std::make_unique<line_box>(box_line, line_top,
			                                             line_left + first_line_margin + text_indent, line_right,
			                                             line_height(), fm, computed().inherited.text_align));
		}
		else
		{
			m_boxes.push_back(std::make_unique<line_box>(box_block, line_top, line_left, line_right, line_height(),
			                                             computed().font_metrics, computed().inherited.text_align));
		}

		return line_top;
	}

	int layout_box::get_cleared_top(const layout_box* el, int line_top)
	{
		switch (el->get_clear())
		{
		case clear_left:
		{
			const int fh = get_left_floats_height();
			if (fh && fh > line_top)
			{
				line_top = fh;
			}
		}
		break;
		case clear_right:
		{
			const int fh = get_right_floats_height();
			if (fh && fh > line_top)
			{
				line_top = fh;
			}
		}
		break;
		case clear_both:
		{
			const int fh = get_floats_height();
			if (fh && fh > line_top)
			{
				line_top = fh;
			}
		}
		break;
		default:
			if (el->get_float() != float_none)
			{
				const int fh = get_floats_height(el->get_float());
				if (fh && fh > line_top)
				{
					line_top = fh;
				}
			}
			break;
		}
		return line_top;
	}

	bool layout_box::is_floats_holder() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return false;
		}

		return computed().display == display_inline_block || computed().display == display_flex ||
		       computed().display == display_inline_flex || computed().display == display_table_cell ||
		       computed().display == display_table_caption || computed().display == display_table ||
		       computed().grid_container || computed().flow_root || (m_parent && m_parent->lays_out_items()) ||
		       !m_parent || is_body() || computed().float_side != float_none ||
		       computed().position == element_position_absolute || computed().position == element_position_fixed ||
		       computed().overflow > overflow_visible;
	}

	void layout_box::place_marker()
	{
		auto& marker = *m_marker;
		const bool outside = computed().inherited.list_style_position == list_style_position_outside;
		if (!marker.m_text.empty())
		{
			// Set before the first line, as a bullet is, and level with its text.
			marker.m_pos.width = marker.m_size.width;
			marker.m_pos.height = marker.m_size.height;
			marker.m_pos.x = outside ? -marker.m_pos.width : 0;
			marker.m_pos.y = (line_height() - computed().font_metrics.height) / 2;
			return;
		}

		const auto& list_image = computed().inherited.list_style_image;
		size img_size;
		if (!list_image.empty())
		{
			img_size = image_size(
				m_doc.find_image(css::parse_css_url(list_image), computed().inherited.list_style_image_baseurl));
		}

		const int ln_height = line_height();
		const int sz_font = get_font_size();
		auto& pos = marker.m_pos;
		pos.x = 0;
		pos.width = sz_font - sz_font * 2 / 3;
		pos.height = sz_font - sz_font * 2 / 3;
		pos.y = ln_height / 2 - pos.height / 2;

		if (img_size.width && img_size.height)
		{
			if (pos.y + img_size.height > m_pos.height)
			{
				pos.y = m_pos.height - img_size.height;
			}
			if (img_size.width > pos.width)
			{
				pos.x -= img_size.width - pos.width;
			}

			pos.width = img_size.width;
			pos.height = img_size.height;
		}
		if (outside)
		{
			pos.x -= sz_font;
		}
	}

	bool layout_box::fetch_positioned()
	{
		bool ret = false;

		m_positioned.clear();

		for (const auto& el : m_children)
		{
			if (el->get_element_position() != element_position_static)
			{
				add_positioned(el.get());
			}
			if (!ret && (el->get_element_position() == element_position_absolute ||
			             el->get_element_position() == element_position_fixed))
			{
				ret = true;
			}
			if (el->fetch_positioned())
			{
				ret = true;
			}
		}
		return ret;
	}

	void layout_box::render_positioned(const render_type rt)
	{
		if (m_type == el_text || m_type == el_space)
		{
			return;
		}

		const position wnd_position = m_doc.client_pos();

		for (const auto& el : m_positioned)
		{
			const element_position el_position = el->get_element_position();

			bool process = false;
			if (el->get_display() != display_none)
			{
				if (el_position == element_position_absolute)
				{
					if (rt != render_fixed_only)
					{
						process = true;
					}
				}
				else if (el_position == element_position_fixed)
				{
					if (rt != render_no_fixed)
					{
						process = true;
					}
				}
			}

			if (process)
			{
				int parent_height = 0;
				int parent_width = 0;
				if (el_position == element_position_fixed)
				{
					parent_height = wnd_position.height;
					parent_width = wnd_position.width;
				}
				else
				{
					if (el->parent())
					{
						parent_height = el->parent()->height();
						parent_width = el->parent()->width();
					}
				}

				css_length css_left = el->get_css_left();
				css_length css_right = el->get_css_right();
				css_length css_top = el->get_css_top();
				css_length css_bottom = el->get_css_bottom();

				bool need_render = false;

				css_length el_w = el->get_css_width();
				css_length el_h = el->get_css_height();
				if (el_w.has_percent() && parent_width)
				{
					const int w = el_w.calc_percent(parent_width);
					if (el->m_pos.width != w)
					{
						need_render = true;
						el->m_pos.width = w;
					}
				}

				if (el_h.has_percent() && parent_height)
				{
					const int h = el_h.calc_percent(parent_height);
					if (el->m_pos.height != h)
					{
						need_render = true;
						el->m_pos.height = h;
					}
				}

				bool cvt_x = false;
				bool cvt_y = false;

				if (el_position == element_position_fixed)
				{
					if (!css_left.is_predefined() || !css_right.is_predefined())
					{
						if (!css_left.is_predefined() && css_right.is_predefined())
						{
							el->m_pos.x = css_left.calc_percent(parent_width) + el->content_margins_left();
						}
						else if (css_left.is_predefined() && !css_right.is_predefined())
						{
							el->m_pos.x = parent_width - css_right.calc_percent(parent_width) - el->m_pos.width -
							              el->content_margins_right();
						}
						else
						{
							el->m_pos.x = css_left.calc_percent(parent_width) + el->content_margins_left();
							el->m_pos.width = parent_width - css_left.calc_percent(parent_width) -
							                  css_right.calc_percent(parent_width) -
							                  (el->content_margins_left() + el->content_margins_right());
							need_render = true;
						}
					}

					if (!css_top.is_predefined() || !css_bottom.is_predefined())
					{
						if (!css_top.is_predefined() && css_bottom.is_predefined())
						{
							el->m_pos.y = css_top.calc_percent(parent_height) + el->content_margins_top();
						}
						else if (css_top.is_predefined() && !css_bottom.is_predefined())
						{
							el->m_pos.y = parent_height - css_bottom.calc_percent(parent_height) - el->m_pos.height -
							              el->content_margins_bottom();
						}
						else
						{
							el->m_pos.y = css_top.calc_percent(parent_height) + el->content_margins_top();
							el->m_pos.height = parent_height - css_top.calc_percent(parent_height) -
							                   css_bottom.calc_percent(parent_height) -
							                   (el->content_margins_top() + el->content_margins_bottom());
							need_render = true;
						}
					}
				}
				else
				{
					if (!css_left.is_predefined() || !css_right.is_predefined())
					{
						if (!css_left.is_predefined() && css_right.is_predefined())
						{
							el->m_pos.x = css_left.calc_percent(parent_width) + el->content_margins_left() -
							              m_padding.left;
						}
						else if (css_left.is_predefined() && !css_right.is_predefined())
						{
							el->m_pos.x = m_pos.width + m_padding.right - css_right.calc_percent(parent_width) -
							              el->m_pos.width - el->content_margins_right();
						}
						else
						{
							el->m_pos.x = css_left.calc_percent(parent_width) + el->content_margins_left() -
							              m_padding.left;
							el->m_pos.width = m_pos.width + m_padding.left + m_padding.right -
							                  css_left.calc_percent(parent_width) -
							                  css_right.calc_percent(parent_width) -
							                  (el->content_margins_left() + el->content_margins_right());
							need_render = true;
						}
						cvt_x = true;
					}

					if (!css_top.is_predefined() || !css_bottom.is_predefined())
					{
						if (!css_top.is_predefined() && css_bottom.is_predefined())
						{
							el->m_pos.y = css_top.calc_percent(parent_height) + el->content_margins_top() -
							              m_padding.top;
						}
						else if (css_top.is_predefined() && !css_bottom.is_predefined())
						{
							el->m_pos.y = m_pos.height + m_padding.bottom - css_bottom.calc_percent(parent_height) -
							              el->m_pos.height - el->content_margins_bottom();
						}
						else
						{
							el->m_pos.y = css_top.calc_percent(parent_height) + el->content_margins_top() -
							              m_padding.top;
							el->m_pos.height = m_pos.height + m_padding.top + m_padding.bottom -
							                   css_top.calc_percent(parent_height) -
							                   css_bottom.calc_percent(parent_height) -
							                   (el->content_margins_top() + el->content_margins_bottom());
							need_render = true;
						}
						cvt_y = true;
					}
				}

				if (cvt_x || cvt_y)
				{
					int offset_x = 0;
					int offset_y = 0;
					auto cur_el = el->parent();
					const auto pThis = this;

					while (cur_el && cur_el != pThis)
					{
						offset_x += cur_el->m_pos.x;
						offset_y += cur_el->m_pos.y;
						cur_el = cur_el->parent();
					}
					if (cvt_x) el->m_pos.x -= offset_x;
					if (cvt_y) el->m_pos.y -= offset_y;
				}

				if (need_render)
				{
					const position pos = el->m_pos;
					el->render(el->left(), el->top(), el->width(), true);
					el->m_pos = pos;
				}

				if (el_position == element_position_fixed)
				{
					position fixed_pos;
					el->get_redraw_box(fixed_pos);
					m_doc.add_fixed_box(fixed_pos);
				}
			}

			el->render_positioned();
		}

		if (!m_positioned.empty())
		{
			std::stable_sort(m_positioned.begin(), m_positioned.end(), element_zindex_sort());
		}
	}

	void layout_box::update_floats(const int dy, layout_box* parent)
	{
		if (is_floats_holder())
		{
			bool reset_cache = false;
			for (auto fb = m_floats_left.rbegin(); fb != m_floats_left.rend(); ++fb)
			{
				if (fb->el->is_ancestor(parent))
				{
					reset_cache = true;
					fb->pos.y += dy;
				}
			}
			if (reset_cache)
			{
				m_cache_line_left.invalidate();
			}
			reset_cache = false;
			for (auto fb = m_floats_right.rbegin(); fb != m_floats_right.rend(); ++fb)
			{
				if (fb->el->is_ancestor(parent))
				{
					reset_cache = true;
					fb->pos.y += dy;
				}
			}
			if (reset_cache)
			{
				m_cache_line_right.invalidate();
			}
		}
		else
		{
			m_parent->update_floats(dy, parent);
		}
	}

} // namespace webvis
