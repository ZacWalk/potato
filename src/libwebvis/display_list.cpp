// display_list.cpp - Recording what paint draws, and drawing it again at a scroll offset.

#include "pch.h"
#include "display_list.h"

namespace webvis
{
	namespace
	{
		position moved(position pos, const int dx, const int dy)
		{
			pos.x += dx;
			pos.y += dy;
			return pos;
		}
	}

	const position& display_list::everything()
	{
		static const position all(-100000000, -100000000, 200000000, 200000000);
		return all;
	}

	void display_list::draw_text(const std::string_view text, const font_handle font, const web_color& color,
	                             const position& pos)
	{
		m_items.push_back({pos, kind::text, m_fixed > 0, false, false, static_cast<uint32_t>(m_texts.size())});
		m_texts.push_back({text, font, color});
	}

	void display_list::draw_background(const background_paint& bg)
	{
		// The root's background fills the canvas, wherever the page is scrolled to.
		m_items.push_back({bg.is_root ? everything() : bg.border_box, kind::background, m_fixed > 0, false, false,
		                   static_cast<uint32_t>(m_backgrounds.size())});
		m_backgrounds.push_back(bg);
	}

	void display_list::draw_borders(const css_borders& borders, const position& pos, const bool root)
	{
		m_items.push_back({pos, kind::borders, m_fixed > 0, false, false, static_cast<uint32_t>(m_borders.size())});
		m_borders.push_back({borders, root});
	}

	void display_list::draw_list_marker(const list_marker& marker)
	{
		m_items.push_back(
			{marker.pos, kind::marker, m_fixed > 0, false, false, static_cast<uint32_t>(m_markers.size())});
		m_markers.push_back(marker);
	}

	void display_list::set_clip(const position& pos, const bool valid_x, const bool valid_y)
	{
		m_items.push_back({pos, kind::clip, m_fixed > 0, valid_x, valid_y, 0});
	}

	void display_list::del_clip()
	{
		m_items.push_back({position(), kind::unclip, m_fixed > 0, false, false, 0});
	}

	void display_list::clear()
	{
		m_items.clear();
		m_texts.clear();
		m_backgrounds.clear();
		m_borders.clear();
		m_markers.clear();
		m_fixed = 0;
	}

	void display_list::replay(renderer& r, const int x, const int y, const position* clip) const
	{
		for (const auto& item : m_items)
		{
			const int dx = item.fixed ? 0 : x;
			const int dy = item.fixed ? 0 : y;
			const auto pos = moved(item.pos, dx, dy);

			switch (item.type)
			{
			case kind::clip: r.set_clip(pos, item.valid_x, item.valid_y); continue;
			case kind::unclip: r.del_clip(); continue;
			default: break;
			}
			if (!pos.does_intersect(clip)) continue;

			switch (item.type)
			{
			case kind::text:
			{
				const auto& text = m_texts[item.index];
				r.draw_text(text.text, text.font, text.color, pos);
			}
			break;
			case kind::background:
			{
				auto bg = m_backgrounds[item.index];
				bg.clip_box = moved(bg.clip_box, dx, dy);
				bg.origin_box = moved(bg.origin_box, dx, dy);
				bg.border_box = moved(bg.border_box, dx, dy);
				bg.position_x += dx;
				bg.position_y += dy;
				r.draw_background(r, bg);
			}
			break;
			case kind::borders:
			{
				const auto& borders = m_borders[item.index];
				r.draw_borders(borders.borders, pos, borders.root);
			}
			break;
			case kind::marker:
			{
				auto marker = m_markers[item.index];
				marker.pos = pos;
				r.draw_list_marker(marker);
			}
			break;
			default: break;
			}
		}
	}
}
