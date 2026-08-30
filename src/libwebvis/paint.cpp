// paint.cpp - The paint walk: the box tree in CSS 2.1 Appendix E order (backgrounds, floats, inline content,
// positioned boxes by z-index), recorded into a display list (display_list.h) that the document replays; list
// markers and backgrounds; and hit testing, which walks the same order.

#include "pch.h"
#include "layout_box.h"
#include "element.h"
#include "document.h"
#include "display_list.h"

namespace webvis
{

	namespace
	{
		// Whether a side of a border draws anything, as renderer::draw_borders decides.
		bool paints(const css_border& side)
		{
			return side.width.val() != 0 && side.style > border_style_hidden;
		}

		bool paints(const css_borders& borders)
		{
			return paints(borders.left) || paints(borders.right) || paints(borders.top) || paints(borders.bottom);
		}
	}

	void layout_box::draw(display_list& list, const int x, const int y, const position* clip)
	{
		position pos = m_pos;
		pos.x += x;
		pos.y += y;

		if (m_type == el_text || m_type == el_space)
		{
			if (is_white_space() && !m_draw_spaces)
			{
				return;
			}

			if (pos.does_intersect(clip))
			{
				const auto font = get_font();
				const auto& color = computed().inherited.color;
				list.draw_text(m_use_transformed ? std::string_view(m_transformed_text) : m_text, font, color, pos);
			}
		}
		else if (m_type == el_image)
		{
			draw_background(list, x, y, clip);

			if (pos.does_intersect(clip))
			{
				background_paint bg;
				bg.image = m_doc.find_image(image_src());
				bg.clip_box = pos;
				bg.origin_box = pos;
				bg.border_box = pos;
				bg.border_box += m_padding;
				bg.border_box += m_borders;
				bg.repeat = background_repeat_no_repeat;
				bg.image_size.width = pos.width;
				bg.image_size.height = pos.height;
				bg.border_radius = computed().borders.radius;
				bg.position_x = pos.x;
				bg.position_y = pos.y;
				list.draw_background(bg);
			}
		}
		else
		{
			draw_background(list, x, y, clip);

			if (m_marker)
			{
				if (computed().overflow > overflow_visible)
				{
					list.set_clip(pos, true, true);
				}

				draw_list_marker(list, pos);

				if (computed().overflow > overflow_visible)
				{
					list.del_clip();
				}
			}
		}
	}

	void layout_box::draw_background(display_list& list, int x, int y, const position* clip)
	{
		position pos = m_pos;
		pos.x += x;
		pos.y += y;

		position el_pos = pos;
		el_pos += m_padding;
		el_pos += m_borders;

		if (computed().display != display_inline && computed().display != display_table_row)
		{
			if (el_pos.does_intersect(clip))
			{
				const background* bg = get_background();
				if (bg)
				{
					background_paint bg_paint;
					init_background_paint(pos, bg_paint, bg);

					list.draw_background(bg_paint);
				}
				if (paints(computed().borders))
				{
					position border_box = pos;
					border_box += m_padding;
					border_box += m_borders;
					list.draw_borders(computed().borders, border_box, parent() ? false : true);
				}
			}
		}
		else
		{
			const background* bg = get_background();
			if (!bg && !paints(computed().borders)) return;

			position::vector boxes;
			get_inline_boxes(boxes);

			background_paint bg_paint;
			position content_box;

			for (auto box = boxes.begin(); box != boxes.end(); ++box)
			{
				box->x += x;
				box->y += y;

				if (box->does_intersect(clip))
				{
					content_box = *box;
					content_box -= m_borders;
					content_box -= m_padding;

					if (bg)
					{
						init_background_paint(content_box, bg_paint, bg);
					}

					css_borders bdr;

					// set left borders radius for the first box
					if (box == boxes.begin())
					{
						bdr.radius.bottom_left_x = computed().borders.radius.bottom_left_x;
						bdr.radius.bottom_left_y = computed().borders.radius.bottom_left_y;
						bdr.radius.top_left_x = computed().borders.radius.top_left_x;
						bdr.radius.top_left_y = computed().borders.radius.top_left_y;
					}

					// set right borders radius for the last box
					if (box == boxes.end() - 1)
					{
						bdr.radius.bottom_right_x = computed().borders.radius.bottom_right_x;
						bdr.radius.bottom_right_y = computed().borders.radius.bottom_right_y;
						bdr.radius.top_right_x = computed().borders.radius.top_right_x;
						bdr.radius.top_right_y = computed().borders.radius.top_right_y;
					}

					bdr.top = computed().borders.top;
					bdr.bottom = computed().borders.bottom;
					if (box == boxes.begin())
					{
						bdr.left = computed().borders.left;
					}
					if (box == boxes.end() - 1)
					{
						bdr.right = computed().borders.right;
					}

					if (bg)
					{
						bg_paint.border_radius = bdr.radius;
						list.draw_background(bg_paint);
					}

					if (paints(bdr)) list.draw_borders(bdr, *box, false);
				}
			}
		}
	}

	void layout_box::init_background_paint(const position pos, background_paint& bg_paint, const background* bg)
	{
		if (!bg) return;

		bg_paint.attachment = bg->m_attachment;
		// A stand-in for a picture the host cannot draw is no background.
		if (auto image = m_doc.find_image(bg->m_image, bg->m_baseurl); image && !image->stand_in())
			bg_paint.image = std::move(image);
		bg_paint.repeat = bg->m_repeat;
		bg_paint.color = bg->m_color;

		const position content_box = pos;
		position padding_box = pos;
		padding_box += m_padding;
		position border_box = padding_box;
		border_box += m_borders;

		switch (bg->m_clip)
		{
		case background_box_padding: bg_paint.clip_box = padding_box; break;
		case background_box_content: bg_paint.clip_box = content_box; break;
		default: bg_paint.clip_box = border_box; break;
		}

		switch (bg->m_origin)
		{
		case background_box_border: bg_paint.origin_box = border_box; break;
		case background_box_content: bg_paint.origin_box = content_box; break;
		default: bg_paint.origin_box = padding_box; break;
		}

		if (bg_paint.image)
		{
			bg_paint.image_size = image_size(bg_paint.image);

			if (bg_paint.image_size.width && bg_paint.image_size.height)
			{
				size img_new_sz = bg_paint.image_size;
				const double img_ar_width = static_cast<double>(bg_paint.image_size.width) /
				                            static_cast<double>(bg_paint.image_size.height);
				const double img_ar_height = static_cast<double>(bg_paint.image_size.height) /
				                             static_cast<double>(bg_paint.image_size.width);

				if (bg->m_position.width.is_predefined())
				{
					switch (bg->m_position.width.predef())
					{
					case background_size_contain:
						if (static_cast<int>(static_cast<double>(bg_paint.origin_box.width) * img_ar_height) <=
						    bg_paint.origin_box.height)
						{
							img_new_sz.width = bg_paint.origin_box.width;
							img_new_sz.height = static_cast<int>(static_cast<double>(bg_paint.origin_box.width) *
							                                     img_ar_height);
						}
						else
						{
							img_new_sz.height = bg_paint.origin_box.height;
							img_new_sz.width = static_cast<int>(static_cast<double>(bg_paint.origin_box.height) *
							                                    img_ar_width);
						}
						break;
					case background_size_cover:
						if (static_cast<int>(static_cast<double>(bg_paint.origin_box.width) * img_ar_height) >=
						    bg_paint.origin_box.height)
						{
							img_new_sz.width = bg_paint.origin_box.width;
							img_new_sz.height = static_cast<int>(static_cast<double>(bg_paint.origin_box.width) *
							                                     img_ar_height);
						}
						else
						{
							img_new_sz.height = bg_paint.origin_box.height;
							img_new_sz.width = static_cast<int>(static_cast<double>(bg_paint.origin_box.height) *
							                                    img_ar_width);
						}
						break;
					case background_size_auto:
						if (!bg->m_position.height.is_predefined())
						{
							img_new_sz.height = bg->m_position.height.calc_percent(bg_paint.origin_box.height);
							img_new_sz.width = static_cast<int>(static_cast<double>(img_new_sz.height) * img_ar_width);
						}
						break;
					}
				}
				else
				{
					img_new_sz.width = bg->m_position.width.calc_percent(bg_paint.origin_box.width);
					if (bg->m_position.height.is_predefined())
					{
						img_new_sz.height = static_cast<int>(static_cast<double>(img_new_sz.width) * img_ar_height);
					}
					else
					{
						img_new_sz.height = bg->m_position.height.calc_percent(bg_paint.origin_box.height);
					}
				}

				bg_paint.image_size = img_new_sz;
				bg_paint.position_x = bg_paint.origin_box.x + bg->m_position.x.calc_percent(bg_paint.origin_box.width -
				                                                                            bg_paint.image_size.width);
				bg_paint.position_y = bg_paint.origin_box.y + bg->m_position.y.calc_percent(bg_paint.origin_box.height -
				                                                                            bg_paint.image_size.height);
			}
		}
		bg_paint.border_radius = computed().borders.radius;
		bg_paint.border_box = border_box;
		bg_paint.is_root = parent() ? false : true;
	}

	void layout_box::draw_list_marker(display_list& list, const position& pos)
	{
		const auto& marker = *m_marker;
		list_marker lm;
		lm.color = computed().inherited.color;
		lm.marker_type = marker_style();
		lm.pos = marker.m_pos;
		lm.pos.x += pos.x;
		lm.pos.y += pos.y;
		if (!marker.m_text.empty())
		{
			lm.text = marker.m_text;
			lm.font = computed().font;
		}
		else if (!computed().inherited.list_style_image.empty())
		{
			lm.image = css::parse_css_url(computed().inherited.list_style_image);
			lm.baseurl = computed().inherited.list_style_image_baseurl;
		}
		list.draw_list_marker(lm);
	}

	void layout_box::draw_children(display_list& list, const int x, const int y, const position* clip,
	                               const draw_flag flag, const int zindex)
	{
		position pos = m_pos;
		pos.x += x;
		pos.y += y;

		if (computed().display == display_table)
		{
			for (int row = 0; row < grid().rows_count(); row++)
			{
				if (flag == draw_block)
				{
					grid().row(row).el_row->draw_background(list, pos.x, pos.y, clip);
				}
				for (int col = 0; col < grid().cols_count(); col++)
				{
					const table_cell* cell = grid().cell(col, row);
					if (cell->el)
					{
						if (flag == draw_block)
						{
							cell->el->draw(list, pos.x, pos.y, clip);
						}
						cell->el->draw_children(list, pos.x, pos.y, clip, flag, zindex);
					}
				}
			}
		}
		else
		{
			if (computed().overflow > overflow_visible)
			{
				list.set_clip(pos, true, true);
			}

			const auto browser_wnd = m_doc.client_pos();

			for (const auto& child_ptr : m_children)
			{
				auto el = child_ptr.get();
				if (el->is_visible())
				{
					switch (flag)
					{
					case draw_positioned:
						if (el->is_positioned() && el->get_zindex() == zindex)
						{
							if (el->get_element_position() == element_position_fixed)
							{
								list.begin_fixed();
								el->draw(list, browser_wnd.x, browser_wnd.y, clip);
								el->draw_stacking_context(list, browser_wnd.x, browser_wnd.y, clip, true);
								list.end_fixed();
							}
							else
							{
								el->draw(list, pos.x, pos.y, clip);
								el->draw_stacking_context(list, pos.x, pos.y, clip, true);
							}
							el = nullptr;
						}
						break;
					case draw_block:
						if (!el->is_inline_box() && el->get_float() == float_none && !el->is_positioned())
						{
							el->draw(list, pos.x, pos.y, clip);
						}
						break;
					case draw_floats:
						if (el->get_float() != float_none && !el->is_positioned())
						{
							el->draw(list, pos.x, pos.y, clip);
							el->draw_stacking_context(list, pos.x, pos.y, clip, false);
							el = nullptr;
						}
						break;
					case draw_inlines:
						if (el->is_inline_box() && el->get_float() == float_none && !el->is_positioned())
						{
							el->draw(list, pos.x, pos.y, clip);
							if (el->get_display() == display_inline_block)
							{
								el->draw_stacking_context(list, pos.x, pos.y, clip, false);
								el = nullptr;
							}
						}
						break;
					default: break;
					}

					if (el)
					{
						if (flag == draw_positioned)
						{
							if (!el->is_positioned())
							{
								el->draw_children(list, pos.x, pos.y, clip, flag, zindex);
							}
						}
						else
						{
							if (el->get_float() == float_none && el->get_display() != display_inline_block &&
							    !el->is_positioned())
							{
								el->draw_children(list, pos.x, pos.y, clip, flag, zindex);
							}
						}
					}
				}
			}

			if (computed().overflow > overflow_visible)
			{
				list.del_clip();
			}
		}
	}

	void layout_box::draw_stacking_context(display_list& list, const int x, const int y, const position* clip,
	                                       const bool with_positioned)
	{
		if (is_visible())
		{
			std::set<int> zindexes;

			if (with_positioned)
			{
				for (const auto& el : m_positioned)
				{
					zindexes.insert(el->get_zindex());
				}

				for (const auto& idx : zindexes)
				{
					if (idx < 0)
					{
						draw_children(list, x, y, clip, draw_positioned, idx);
					}
				}
			}

			draw_children(list, x, y, clip, draw_block, 0);
			draw_children(list, x, y, clip, draw_floats, 0);
			draw_children(list, x, y, clip, draw_inlines, 0);

			if (with_positioned)
			{
				for (const auto& idx : zindexes)
				{
					if (idx == 0)
					{
						draw_children(list, x, y, clip, draw_positioned, idx);
					}
				}

				for (const auto& idx : zindexes)
				{
					if (idx > 0)
					{
						draw_children(list, x, y, clip, draw_positioned, idx);
					}
				}
			}
		}
	}

	const background* layout_box::get_background(const bool own_only)
	{
		if (own_only)
		{
			// return own background with check for empty one
			if (computed().bg.m_image.empty() && !computed().bg.m_color.alpha)
			{
				return nullptr;
			}
			return &computed().bg;
		}

		if (computed().bg.m_image.empty() && !computed().bg.m_color.alpha)
		{
			// if this is root layout_box (<html>) try to get background from body
			if (!parent())
			{
				for (const auto& child : m_children)
				{
					if (child->is_body())
					{
						// return own body background
						return child->get_background(true);
					}
				}
			}
			return nullptr;
		}

		if (is_body())
		{
			if (!m_parent->get_background(true))
			{
				// parent of body will draw background for body
				return nullptr;
			}
		}

		return &computed().bg;
	}

	bool layout_box::is_point_inside(const int x, const int y)
	{
		if (get_display() != display_inline && get_display() != display_table_row)
		{
			position pos = m_pos;
			pos += m_padding;
			pos += m_borders;

			return pos.is_point_inside(x, y);
		}
		position::vector boxes;
		get_inline_boxes(boxes);

		for (auto box = boxes.begin(); box != boxes.end(); ++box)
		{
			if (box->is_point_inside(x, y))
			{
				return true;
			}
		}
		return false;
	}

	layout_box* layout_box::get_child_by_point(const int x, const int y, const int client_x, const int client_y,
	                                           const draw_flag flag, const int zindex)
	{
		layout_box* ret = nullptr;

		if (computed().overflow > overflow_visible)
		{
			if (!m_pos.is_point_inside(x, y))
			{
				return ret;
			}
		}

		position pos = m_pos;
		pos.x = x - pos.x;
		pos.y = y - pos.y;

		for (auto i = m_children.rbegin(); i != m_children.rend() && !ret; ++i)
		{
			auto el = i->get();

			if (el->is_visible() && el->get_display() != display_inline_text)
			{
				switch (flag)
				{
				case draw_positioned:
					if (el->is_positioned() && el->get_zindex() == zindex)
					{
						if (el->get_element_position() == element_position_fixed)
						{
							ret = el->get_element_by_point(client_x, client_y, client_x, client_y);
							if (!ret && (*i)->is_point_inside(client_x, client_y))
							{
								ret = i->get();
							}
						}
						else
						{
							ret = el->get_element_by_point(pos.x, pos.y, client_x, client_y);
							if (!ret && (*i)->is_point_inside(pos.x, pos.y))
							{
								ret = i->get();
							}
						}
						el = nullptr;
					}
					break;
				case draw_block:
					if (!el->is_inline_box() && el->get_float() == float_none && !el->is_positioned())
					{
						if (el->is_point_inside(pos.x, pos.y))
						{
							ret = el;
						}
					}
					break;
				case draw_floats:
					if (el->get_float() != float_none && !el->is_positioned())
					{
						ret = el->get_element_by_point(pos.x, pos.y, client_x, client_y);

						if (!ret && (*i)->is_point_inside(pos.x, pos.y))
						{
							ret = i->get();
						}
						el = nullptr;
					}
					break;
				case draw_inlines:
					if (el->is_inline_box() && el->get_float() == float_none && !el->is_positioned())
					{
						if (el->get_display() == display_inline_block)
						{
							ret = el->get_element_by_point(pos.x, pos.y, client_x, client_y);
							el = nullptr;
						}
						if (!ret && (*i)->is_point_inside(pos.x, pos.y))
						{
							ret = i->get();
						}
					}
					break;
				default: break;
				}

				if (el && !el->is_positioned())
				{
					if (flag == draw_positioned)
					{
						const auto child = el->get_child_by_point(pos.x, pos.y, client_x, client_y, flag, zindex);

						if (child)
						{
							ret = child;
						}
					}
					else
					{
						if (el->get_float() == float_none && el->get_display() != display_inline_block)
						{
							const auto child = el->get_child_by_point(pos.x, pos.y, client_x, client_y, flag, zindex);

							if (child)
							{
								ret = child;
							}
						}
					}
				}
			}
		}

		return ret;
	}

	layout_box* layout_box::get_element_by_point(const int x, const int y, const int client_x, const int client_y)
	{
		layout_box* ret = nullptr;

		if (is_visible())
		{
			std::set<int> zindexes;

			for (const auto& i : m_positioned)
			{
				zindexes.insert(i->get_zindex());
			}

			for (const auto& idx : zindexes)
			{
				if (idx > 0)
				{
					ret = get_child_by_point(x, y, client_x, client_y, draw_positioned, idx);
					if (ret) return ret;
				}
			}

			for (const auto& idx : zindexes)
			{
				if (idx == 0)
				{
					ret = get_child_by_point(x, y, client_x, client_y, draw_positioned, idx);
					if (ret) return ret;
				}
			}

			ret = get_child_by_point(x, y, client_x, client_y, draw_inlines, 0);
			if (ret) return ret;

			ret = get_child_by_point(x, y, client_x, client_y, draw_floats, 0);
			if (ret) return ret;

			ret = get_child_by_point(x, y, client_x, client_y, draw_block, 0);
			if (ret) return ret;

			for (const auto& idx : zindexes)
			{
				if (idx < 0)
				{
					ret = get_child_by_point(x, y, client_x, client_y, draw_positioned, idx);
					if (ret) return ret;
				}
			}

			if (computed().position == element_position_fixed)
			{
				if (is_point_inside(client_x, client_y))
				{
					ret = this;
				}
			}
			else if (is_point_inside(x, y))
			{
				ret = this;
			}
		}

		return ret;
	}

} // namespace webvis
