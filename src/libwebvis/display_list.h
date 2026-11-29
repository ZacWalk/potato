// display_list.h - What paint draws, in the order it draws it. The paint walk over the box tree records it once
// for each layout (paint.cpp); replay() draws it through a renderer with the page scrolled to any offset, skipping
// what falls outside the area being drawn. Text items view the box tree's text, so a list lives no longer than the
// box tree it was recorded from.

#pragma once
#include "core.h"
#include "style.h"

namespace webvis
{
	class display_list
	{
	public:
		// What the paint walk draws, in document coordinates; between begin_fixed() and end_fixed(), in the
		// viewport's, as a fixed box stays where it is while the page scrolls.
		void draw_text(std::string_view text, font_handle font, const web_color& color, const position& pos);
		void draw_background(const background_paint& bg);
		void draw_borders(const css_borders& borders, const position& pos, bool root);
		void draw_list_marker(const list_marker& marker);
		void set_clip(const position& pos, bool valid_x, bool valid_y);
		void del_clip();
		void begin_fixed() { ++m_fixed; }
		void end_fixed() { --m_fixed; }

		void clear();
		size_t size() const { return m_items.size(); }

		// Draws the list with the document's origin at (x, y): only what may touch `clip`, and every clip, so the
		// renderer's clip stack is as the paint walk left it.
		void replay(renderer& r, int x, int y, const position* clip) const;

		// A clip that holds everything: the paint walk records the whole page.
		static const position& everything();

	private:
		enum class kind : uint8_t
		{
			text,
			background,
			borders,
			marker,
			clip,
			unclip,
		};

		// One drawing operation: where it draws, which culling tests and replay moves, and its details in the
		// table its kind names, at `index`. Text, by far the most items, keeps its own small.
		struct item
		{
			position pos;
			kind type;
			bool fixed;
			// A clip's: whether it clips across, and down.
			bool valid_x = false;
			bool valid_y = false;
			uint32_t index = 0;
		};
		struct text_item
		{
			std::string_view text;
			font_handle font;
			web_color color;
		};
		struct borders_item
		{
			css_borders borders;
			bool root;
		};

		std::vector<item> m_items;
		std::vector<text_item> m_texts;
		std::vector<background_paint> m_backgrounds;
		std::vector<borders_item> m_borders;
		std::vector<list_marker> m_markers;
		int m_fixed = 0;
	};
}
