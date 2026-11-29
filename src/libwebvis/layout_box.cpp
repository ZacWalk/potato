// layout_box.cpp - The box tree: building it from the styled DOM (anonymous boxes, display: contents, list
// markers, table fix-up and caption wrappers, text runs) and the accessors every formatting context shares.

#include "pch.h"
#include "layout_box.h"
#include "element.h"
#include "document.h"

namespace webvis
{

	layout_box::layout_box(document& doc, element* el, const enum element_type type,
	                       std::shared_ptr<const computed_style> css) :
		m_type(type), m_doc(doc), m_element(el), m_css(std::move(css))
	{
	}

	layout_box::~layout_box()
	{
		if (m_element && m_element->m_layout == this) m_element->m_layout = nullptr;
	}

	std::unique_ptr<layout_box> layout_box::build(element& root)
	{
		auto box = std::make_unique<layout_box>(root.m_doc, &root, root.m_type, root.m_css);
		root.m_layout = box.get();
		box->build_children(root);
		return box;
	}

	void layout_box::forget_boxes(element& el)
	{
		el.m_layout = nullptr;
		for (const auto& child : el.m_children) forget_boxes(*child);
	}

	void layout_box::build_children(element& el)
	{
		init_edges();

		m_children.reserve(el.m_children.size());
		bool after_space = false;
		add_child_boxes(el, after_space);

		fix_table_children();
		init();
	}

	void layout_box::init_edges()
	{
		const auto& cs = computed();
		m_margins.left = cs.margins.left.calc_percent(0);
		m_margins.right = cs.margins.right.calc_percent(0);
		m_margins.top = cs.margins.top.calc_percent(0);
		m_margins.bottom = cs.margins.bottom.calc_percent(0);
		m_padding.left = cs.padding.left.calc_percent(0);
		m_padding.right = cs.padding.right.calc_percent(0);
		m_padding.top = cs.padding.top.calc_percent(0);
		m_padding.bottom = cs.padding.bottom.calc_percent(0);
		m_borders.left = cs.borders.left.width.calc_percent(0);
		m_borders.right = cs.borders.right.width.calc_percent(0);
		m_borders.top = cs.borders.top.width.calc_percent(0);
		m_borders.bottom = cs.borders.bottom.width.calc_percent(0);
	}

	std::unique_ptr<layout_box> layout_box::make_anonymous(const style_display display, const element_type type)
	{
		auto box = std::make_unique<layout_box>(m_doc, nullptr, type, anonymous_style(m_doc, m_css, display));
		box->m_parent = this;
		return box;
	}

	namespace
	{
		bool is_row_group(const style_display d)
		{
			return d == display_table_row_group || d == display_table_header_group || d == display_table_footer_group;
		}

		// What a table holds directly: row groups, rows, captions and columns.
		bool is_proper_table_child(const style_display d)
		{
			return is_row_group(d) || d == display_table_row || d == display_table_caption ||
			       d == display_table_column || d == display_table_column_group;
		}
	}

	void layout_box::fix_table_children()
	{
		const auto display = computed().display;

		if (display == display_table || is_row_group(display) || display == display_table_row)
		{
			// A table holds row groups, rows and captions, a row group rows, and a row cells: any other run of
			// children goes in an anonymous row, or cell, and spaces between them are dropped.
			const auto fits = [&](const style_display d)
			{
				if (display == display_table) return is_proper_table_child(d);
				return is_row_group(display) ? d == display_table_row : d == display_table_cell;
			};
			std::erase_if(m_children, [](const auto& child) { return child->m_type == el_space; });
			if (std::ranges::all_of(m_children, [&](const auto& child) { return fits(child->get_display()); })) return;

			auto children = std::move(m_children);
			m_children.clear();
			layout_box* run = nullptr;
			for (auto& child : children)
			{
				if (child->m_type == el_space) continue;
				if (fits(child->get_display()))
				{
					run = nullptr;
					m_children.push_back(std::move(child));
					continue;
				}
				if (!run)
				{
					m_children.push_back(
						make_anonymous(display == display_table_row ? display_table_cell : display_table_row));
					run = m_children.back().get();
				}
				child->m_parent = run;
				run->m_children.push_back(std::move(child));
			}
			for (const auto& child : m_children)
			{
				if (child->m_type == el_anonymous) child->fix_table_children();
			}
			return;
		}

		// Elsewhere a run of cells goes in an anonymous row, and a run of rows, row groups and captions in an
		// anonymous table; the spaces between them are dropped.
		const auto part = [](const layout_box& child)
		{
			const auto d = child.get_display();
			return is_proper_table_child(d) || d == display_table_cell;
		};
		if (std::ranges::none_of(m_children, [&](const auto& child) { return part(*child); })) return;

		auto children = std::move(m_children);
		m_children.clear();

		layout_box* table = nullptr;
		layout_box* row = nullptr;
		for (size_t i = 0; i < children.size(); ++i)
		{
			auto& child = children[i];
			if (table && child->m_type == el_space)
			{
				// A space between two table parts is dropped; one that ends the run is not.
				size_t next = i + 1;
				while (next < children.size() && children[next]->m_type == el_space) ++next;
				if (next < children.size() && part(*children[next])) continue;
			}
			if (!part(*child))
			{
				table = nullptr;
				row = nullptr;
				m_children.push_back(std::move(child));
				continue;
			}
			if (!table)
			{
				m_children.push_back(make_anonymous(display_table));
				table = m_children.back().get();
			}
			if (child->get_display() == display_table_cell)
			{
				if (!row)
				{
					table->m_children.push_back(table->make_anonymous(display_table_row));
					row = table->m_children.back().get();
				}
				child->m_parent = row;
				row->m_children.push_back(std::move(child));
				continue;
			}
			row = nullptr;
			child->m_parent = table;
			table->m_children.push_back(std::move(child));
		}
		for (auto& child : m_children)
		{
			if (child->m_type == el_anonymous && child->computed().display == display_table)
			{
				child->init();
				child = wrap_captions(std::move(child));
			}
		}
	}

	std::unique_ptr<layout_box> layout_box::wrap_captions(std::unique_ptr<layout_box> table)
	{
		if (table->computed().display != display_table || std::ranges::none_of(table->m_children, [](const auto& child)
		{ return child->get_display() == display_table_caption; }))
		{
			return table;
		}

		// The wrapper is the table element's principal box: what places it, and what its events and geometry are.
		auto wrapper = std::make_unique<layout_box>(m_doc, table->m_element, el_table_wrapper,
		                                            table_wrapper_style(m_doc, table->m_css));
		wrapper->m_parent = this;
		wrapper->m_split_style = true;
		wrapper->init_edges();
		if (table->m_element) table->m_element->m_layout = wrapper.get();
		table->m_element = nullptr;
		table->m_css = table_box_style(m_doc, table->m_css);
		table->m_split_style = true;
		table->init_edges();

		std::vector<std::unique_ptr<layout_box>> rest;
		std::vector<std::unique_ptr<layout_box>> below;
		for (auto& child : table->m_children)
		{
			if (child->get_display() != display_table_caption)
			{
				rest.push_back(std::move(child));
				continue;
			}
			child->m_parent = wrapper.get();
			if (child->computed().inherited.caption_side == caption_side_bottom) below.push_back(std::move(child));
			else wrapper->m_children.push_back(std::move(child));
		}
		table->m_children = std::move(rest);
		table->m_parent = wrapper.get();
		wrapper->m_children.push_back(std::move(table));
		for (auto& child : below) wrapper->m_children.push_back(std::move(child));
		return wrapper;
	}

	void layout_box::add_child_boxes(element& el, bool& after_space)
	{
		// The style of el's runs of text, looked up for the first.
		std::shared_ptr<const computed_style> text_style;
		// The number of the last list item, counted as element::list_item_ordinal() counts them one by one.
		int ordinal = 0;
		int step = 0;
		for (const auto& child_ptr : el.m_children)
		{
			auto& child = *child_ptr;
			if (!child.is_text_node() && child.computed().display == display_list_item)
			{
				if (!step)
				{
					const bool reversed = el.m_attrs.contains("reversed");
					step = reversed ? -1 : 1;
					const auto start = el.get_attr("start");
					ordinal = !start.empty() ? safe_stoi(std::string(start), 1)
					          : reversed ? static_cast<int>(std::ranges::count_if(el.m_children, [](const auto& item)
					{ return item->computed().display == display_list_item; }))
					                     : 1;
					ordinal -= step;
				}
				const auto value = child.get_attr("value");
				ordinal = value.empty() ? ordinal + step : safe_stoi(std::string(value), ordinal + step);
			}

			// Spaces that collapse into the one before them generate no box.
			const bool space = child.is_white_space();
			const bool collapsed = space && after_space;
			after_space = space;
			if (collapsed || child.m_skip || (!child.is_text_node() && child.computed().display == display_none))
			{
				forget_boxes(child);
				continue;
			}
			if (!child.is_text_node() && child.computed().display == display_contents)
			{
				child.m_layout = nullptr;
				after_space = false;
				add_child_boxes(child, after_space);
				continue;
			}

			// A run of text has its element's inherited properties, wherever its box lands.
			if (child.is_text_node() && !text_style) text_style = anonymous_style(m_doc, el.m_css, display_inline);
			auto box = std::make_unique<layout_box>(m_doc, &child, child.m_type,
			                                        child.is_text_node() ? text_style : child.m_css);
			box->m_parent = this;
			child.m_layout = box.get();
			if (child.is_text_node())
			{
				box->m_text = child.m_text;
				box->init_text();
				m_children.push_back(std::move(box));
			}
			else
			{
				box->build_children(child);
				if (box->marker_style() != list_style_type_none)
				{
					auto& marker = box->m_marker;
					marker = std::make_unique<layout_box>(m_doc, nullptr, el_marker, box->m_css);
					marker->m_parent = box.get();
					marker->m_transformed_text = child.list_marker_text(ordinal);
					marker->m_text = marker->m_transformed_text;
					if (!marker->m_text.empty())
					{
						marker->m_size = {m_doc.text_width(marker->m_text, box->computed().font),
						                  box->computed().font_metrics.height};
					}
				}
				m_children.push_back(wrap_captions(std::move(box)));
			}
		}
	}

	void layout_box::init_text()
	{
		m_text_transform = computed().inherited.text_transform;
		m_use_transformed = false;
		m_transformed_text.clear();

		if (m_text_transform != text_transform_none)
		{
			m_transformed_text = m_text;
			m_use_transformed = true;
			transform_text(m_transformed_text, m_text_transform);
		}

		if (is_white_space())
		{
			m_transformed_text = " ";
			m_use_transformed = true;
		}
		else if (m_text == "\t")
		{
			m_transformed_text = " ";
			m_use_transformed = true;
		}
		else if (m_text == "\n" || m_text == "\r")
		{
			m_transformed_text.clear();
			m_use_transformed = true;
		}

		font_metrics fm;
		const auto font = get_font(&fm);

		if (is_break())
		{
			m_size.height = 0;
			m_size.width = 0;
		}
		else
		{
			m_size.height = fm.height;
			m_size.width = m_doc.text_width(m_use_transformed ? std::string_view(m_transformed_text) : m_text, font);
		}

		m_draw_spaces = fm.draw_spaces;
	}

	element* layout_box::event_target() const
	{
		for (auto* box = this; box; box = box->m_parent)
		{
			auto* el = box->m_element;
			if (!el || el->is_text_node()) continue;
			// Generated content belongs to the element that generated it.
			while (el && (el->type() == el_before || el->type() == el_after)) el = el->parent();
			if (el) return el;
		}
		return nullptr;
	}

	std::string_view layout_box::attr(const std::string_view name, const std::string_view def) const
	{
		return m_element ? m_element->get_attr(name, def) : def;
	}

	const std::string& layout_box::tag() const
	{
		return m_element ? m_element->get_tag_name() : empty;
	}

	const std::string& layout_box::image_src() const
	{
		return m_element ? m_element->src() : empty;
	}

	void layout_box::get_redraw_boxes(position::vector& boxes)
	{
		// The document position of the parent's content box.
		int x = 0;
		int y = 0;
		for (const auto* box = m_parent; box; box = box->m_parent)
		{
			x += box->m_pos.x;
			y += box->m_pos.y;
		}

		if (get_display() == display_inline || get_display() == display_table_row)
		{
			position::vector inline_boxes;
			get_inline_boxes(inline_boxes);
			for (auto& pos : inline_boxes)
			{
				pos.x += x;
				pos.y += y;
				boxes.push_back(pos);
			}
		}
		else
		{
			position pos = m_pos;
			if (computed().position != element_position_fixed)
			{
				pos.x += x;
				pos.y += y;
			}
			pos += m_padding;
			pos += m_borders;
			boxes.push_back(pos);
		}
	}

	void layout_box::mark_dirty()
	{
		for (auto* box = this; box; box = box->m_parent)
		{
			if (box->m_cache)
			{
				box->m_cache->memo.epoch = -1;
				box->m_cache->measured[0].epoch = -1;
				box->m_cache->measured[1].epoch = -1;
			}
		}
	}

	style_change layout_box::apply_restyle(element& el)
	{
		auto needed = style_change::none;
		// False when the tree has to be built again.
		std::function<bool(element&)> visit = [&](element& e)
		{
			if (e.is_text_node() || e.m_skip) return true;
			auto* box = e.m_layout;
			// No box: hidden by display: none, which its subtree is too, unless the restyle showed it; or
			// display: contents; or generated content the restyle made again.
			if (!box) return e.computed().display == display_none;
			if (box->m_split_style) return false;

			bool fonts = false;
			const auto change = compare_styles(*box->m_css, *e.m_css, fonts);
			if (change == style_change::boxes) return false;
			for (const auto& child : box->m_children)
			{
				// Anonymous boxes inherit what changed, and generated content the restyle made again has left
				// boxes whose elements are gone: the tree is built again for both.
				if (change != style_change::none && child->m_type == el_anonymous) return false;
				if (!child->m_element && child->m_type != el_anonymous && child->m_type != el_table_wrapper)
					return false;
			}

			if (change != style_change::none)
			{
				box->m_css = e.m_css;
				if (box->m_marker) box->m_marker->m_css = e.m_css;
				bool resized = false;
				for (const auto& child : box->m_children)
				{
					if (!child->is_text_node() || child->m_element->m_parent != &e) continue;
					child->m_css = anonymous_style(box->m_doc, e.m_css, display_inline);
					if (!fonts) continue;
					const auto before = child->m_size;
					child->init_text();
					resized = resized || child->m_size.width != before.width || child->m_size.height != before.height;
				}
				if (change == style_change::layout || resized)
				{
					box->mark_dirty();
					needed = style_change::layout;
				}
				else if (needed == style_change::none)
				{
					needed = style_change::paint;
				}
			}

			for (const auto& child : e.m_children)
			{
				if (!visit(*child)) return false;
			}
			return true;
		};
		return visit(el) ? needed : style_change::boxes;
	}

	void layout_box::image_arrived(const std::string& url)
	{
		const auto shows = [&](const std::string& src, const std::string& base)
		{
			return !src.empty() && m_doc.image_url(src, base) == url;
		};
		if ((m_type == el_image && shows(image_src(), empty)) ||
		    (m_marker && !computed().inherited.list_style_image.empty() &&
		     shows(css::parse_css_url(computed().inherited.list_style_image),
		           computed().inherited.list_style_image_baseurl)))
		{
			mark_dirty();
		}
		for (const auto& child : m_children) child->image_arrived(url);
	}

	bool layout_box::is_ancestor(const layout_box* el) const
	{
		for (auto* box = m_parent; box; box = box->m_parent)
		{
			if (box == el) return true;
		}
		return false;
	}

	position layout_box::get_placement() const
	{
		position pos = m_pos;
		auto cur_el = parent();

		while (cur_el)
		{
			pos.x += cur_el->m_pos.x;
			pos.y += cur_el->m_pos.y;
			cur_el = cur_el->parent();
		}
		return pos;
	}

	bool layout_box::is_inline_box() const
	{
		const style_display d = get_display();

		return d == display_inline || d == display_inline_block || d == display_inline_flex || d == display_inline_text;
	}

	void layout_box::get_content_size(size& sz, const int max_width)
	{
		if (m_type == el_text || m_type == el_space)
		{
			sz = m_size;
		}
		else if (m_type == el_image)
		{
			sz = image_size(m_doc.find_image(image_src()));
		}
		else
		{
			sz.height = 0;

			if (computed().display == display_block)
			{
				sz.width = max_width;
			}
			else
			{
				sz.width = 0;
			}
		}
	}

	font_handle layout_box::get_font(font_metrics* fm)
	{
		if (fm)
		{
			*fm = computed().font_metrics;
		}

		return computed().font;
	}

	bool layout_box::is_white_space() const
	{
		if (m_type == el_space)
		{
			const auto ws = get_white_space();

			return ws == white_space_normal || ws == white_space_nowrap || ws == white_space_pre_line;
		}

		return false;
	}

	int layout_box::get_font_size() const
	{
		return computed().font_size;
	}

	bool layout_box::is_break() const
	{
		if (m_type == el_space)
		{
			const auto ws = get_white_space();

			if (ws == white_space_pre || ws == white_space_pre_line || ws == white_space_pre_wrap)
			{
				if (m_text == "\n")
				{
					return true;
				}
			}

			return false;
		}

		return m_type == el_break;
	}

	bool layout_box::is_replaced() const
	{
		return m_type == el_image || m_type == el_svg;
	}

	style_display layout_box::get_display() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return display_inline_text;
		}

		return computed().display;
	}

	element_float layout_box::get_float() const
	{
		return computed().float_side;
	}

	white_space layout_box::get_white_space() const
	{
		return computed().inherited.white_space;
	}

	vertical_align layout_box::get_vertical_align() const
	{
		return computed().vertical_align;
	}

	css_length layout_box::get_css_left() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return css_length();
		}

		return computed().offsets.left;
	}

	css_length layout_box::get_css_right() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return css_length();
		}

		return computed().offsets.right;
	}

	css_length layout_box::get_css_top() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return css_length();
		}

		return computed().offsets.top;
	}

	css_length layout_box::get_css_bottom() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return css_length();
		}

		return computed().offsets.bottom;
	}

	css_offsets layout_box::get_css_offsets() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			auto p = parent();

			while (p && p->get_display() == display_inline)
			{
				if (p->get_element_position() == element_position_relative)
				{
					return p->get_css_offsets();
				}
				p = p->parent();
			}
		}

		return computed().offsets;
	}

	element_clear layout_box::get_clear() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return clear_none;
		}

		return computed().clear;
	}

	css_length layout_box::get_css_width() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return css_length();
		}

		return m_column_width ? *m_column_width : computed().width;
	}

	css_length layout_box::get_css_height() const
	{
		if (m_type == el_text || m_type == el_space)
		{
			return css_length();
		}

		return computed().height;
	}

	void layout_box::set_css_width(const css_length& w)
	{
		m_column_width = w;
	}

	element_position layout_box::get_element_position(css_offsets* offsets) const
	{
		if (m_type == el_text || m_type == el_space)
		{
			auto p = parent();
			while (p && p->get_display() == display_inline)
			{
				if (p->get_element_position() == element_position_relative)
				{
					if (offsets)
					{
						*offsets = p->get_css_offsets();
					}
					return element_position_relative;
				}
				p = p->parent();
			}
			return element_position_static;
		}

		if (offsets && computed().position != element_position_static)
		{
			*offsets = computed().offsets;
		}
		return computed().position;
	}

	visibility layout_box::get_visibility() const
	{
		return computed().inherited.visibility;
	}

	int layout_box::get_zindex() const
	{
		return computed().z_index;
	}

	overflow layout_box::get_overflow() const
	{
		return computed().overflow;
	}

	// Parses the An+B microsyntax: "odd", "even", "3", "n", "2n", "-n+3", "2n + 1".
	void layout_box::calc_document_size(size& sz, const int x /*= 0*/, const int y /*= 0*/)
	{
		if (is_visible() && computed().position != element_position_fixed)
		{
			sz.width = std::max(sz.width, x + right());
			sz.height = std::max(sz.height, y + bottom());

			if (computed().overflow == overflow_visible)
			{
				for (const auto& el : m_children)
				{
					el->calc_document_size(sz, x + m_pos.x, y + m_pos.y);
				}
			}

			// root layout_box (<html>) must to cover entire window
			if (!parent())
			{
				const position client_pos = m_doc.client_pos();
				m_pos.height = std::max(sz.height, client_pos.height) - content_margins_top() -
				               content_margins_bottom();
				m_pos.width = std::max(sz.width, client_pos.width) - content_margins_left() - content_margins_right();
			}
		}
	}

	void layout_box::get_redraw_box(position& pos, const int x /*= 0*/, const int y /*= 0*/)
	{
		if (is_visible())
		{
			const int p_left = std::min(pos.left(), x + m_pos.left() - m_padding.left - m_borders.left);
			const int p_right = std::max(pos.right(), x + m_pos.right() + m_padding.left + m_borders.left);
			const int p_top = std::min(pos.top(), y + m_pos.top() - m_padding.top - m_borders.top);
			const int p_bottom = std::max(pos.bottom(), y + m_pos.bottom() + m_padding.bottom + m_borders.bottom);

			pos.x = p_left;
			pos.y = p_top;
			pos.width = p_right - p_left;
			pos.height = p_bottom - p_top;

			if (computed().overflow == overflow_visible)
			{
				for (const auto& el : m_children)
				{
					if (el->get_element_position() != element_position_fixed)
					{
						el->get_redraw_box(pos, x + m_pos.x, y + m_pos.y);
					}
				}
			}
		}
	}

} // namespace webvis
